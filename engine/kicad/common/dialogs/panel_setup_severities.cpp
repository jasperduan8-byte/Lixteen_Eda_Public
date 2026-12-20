/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

#include <widgets/paged_dialog.h>
#include <lixteen_theme_bridge.h>
#include <widgets/ui_common.h>
#include <pgm_base.h>
#include <settings/common_settings.h>
#include <rc_item.h>
#include <dialogs/panel_setup_severities.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include "confirm.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif

namespace
{
class SeverityCardPanel : public wxPanel
{
public:
    SeverityCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &SeverityCardPanel::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
        const wxColour            outerBg  = pal.chromeBg;
        const wxColour            cardBg   = pal.cardBg;
        const wxColour            hairline = pal.hairline;

        const wxSize sz = GetClientSize();
        dc.SetBackground( wxBrush( outerBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5,
                                      std::max( 2.0, sz.x - 1.0 ),
                                      std::max( 2.0, sz.y - 1.0 ),
                                      FromDIP( 10 ) );
        }
    }
};

static void syncMswSevTheme( wxWindow* aWin, bool /*aDark*/ )
{
    LixteenSyncMswControlSubtree( aWin );
}
} // namespace


PANEL_SETUP_SEVERITIES::PANEL_SETUP_SEVERITIES( wxWindow* aParentWindow,
                                                std::vector<std::reference_wrapper<RC_ITEM>> aItems,
                                                std::map<int, SEVERITY>& aSeverities,
                                                RC_ITEM* aPinMapSpecialCase ) :
        wxPanel( aParentWindow ),
        m_severities( aSeverities ),
        m_items( std::move( aItems ) ),
        m_pinMapSpecialCase( aPinMapSpecialCase ),
        m_initialSeverities( aSeverities )
{
    m_isDark = PgmOrNull() && Pgm().GetCommonSettings()
               && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );

    wxBoxSizer* panelSizer = new wxBoxSizer( wxVERTICAL );

    // =========================================================================
    // Top Search + Category Filter + Stats + Batch Mode Toolbar
    // =========================================================================
    m_topBar = new SeverityCardPanel( this );
    wxBoxSizer* topCol = new wxBoxSizer( wxVERTICAL );
    m_topBar->SetSizer( topCol );

    wxBoxSizer* filterRow = new wxBoxSizer( wxHORIZONTAL );
    m_searchCtrl = new wxTextCtrl( m_topBar, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize( FromDIP( 220 ), FromDIP( 28 ) ) );
    m_searchCtrl->SetHint( _( "搜索规则名称或英文关键词..." ) );
    m_searchCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { applyFilterAndRefresh(); } );
    filterRow->Add( m_searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxArrayString cats;
    cats.Add( _( "全部分类" ) );
    m_categoryChoice = new wxChoice( m_topBar, wxID_ANY, wxDefaultPosition,
                                     wxSize( FromDIP( 168 ), -1 ), cats );
    m_categoryChoice->SetSelection( 0 );
    m_categoryChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { applyFilterAndRefresh(); } );
    filterRow->Add( m_categoryChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_statsLabel = new wxStaticText( m_topBar, wxID_ANY, wxEmptyString );
    wxFont stFont = m_statsLabel->GetFont();
    stFont.SetPointSize( std::max( 8, stFont.GetPointSize() - 1 ) );
    stFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    m_statsLabel->SetFont( stFont );
    filterRow->Add( m_statsLabel, 0, wxALIGN_CENTER_VERTICAL );

    topCol->Add( filterRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxBoxSizer* presetRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* batchLbl = new wxStaticText( m_topBar, wxID_ANY, _( "批量模式：" ) );
    batchLbl->SetName( wxS( "LixteenMacMuted" ) );
    batchLbl->SetFont( stFont );
    presetRow->Add( batchLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    auto sizePresetBtn = [&]( wxButton* aBtn, int aMinW )
    {
        if( !aBtn )
            return;
        const int tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
        const wxSize sz( std::max( FromDIP( aMinW ), tw + FromDIP( 24 ) ), FromDIP( 28 ) );
        aBtn->SetMinSize( sz );
        aBtn->SetSize( sz );
    };

    m_presetDefaultBtn = new wxButton( m_topBar, wxID_ANY, _( "恢复打开前设置" ),
                                       wxDefaultPosition, wxDefaultSize );
    m_presetDefaultBtn->SetFont( stFont );
    sizePresetBtn( m_presetDefaultBtn, 114 );
    m_presetDefaultBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplySeverityPreset( 0 ); } );
    presetRow->Add( m_presetDefaultBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_presetStrictBtn = new wxButton( m_topBar, wxID_ANY, _( "严格量产 (警告升错误)" ),
                                      wxDefaultPosition, wxDefaultSize );
    m_presetStrictBtn->SetFont( stFont );
    sizePresetBtn( m_presetStrictBtn, 166 );
    m_presetStrictBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplySeverityPreset( 1 ); } );
    presetRow->Add( m_presetStrictBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_presetRelaxedBtn = new wxButton( m_topBar, wxID_ANY, _( "布局初期 (丝印/悬空降警告)" ),
                                       wxDefaultPosition, wxDefaultSize );
    m_presetRelaxedBtn->SetFont( stFont );
    sizePresetBtn( m_presetRelaxedBtn, 204 );
    m_presetRelaxedBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplySeverityPreset( 2 ); } );
    presetRow->Add( m_presetRelaxedBtn, 0, wxALIGN_CENTER_VERTICAL );

    topCol->Add( presetRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );
    panelSizer->Add( m_topBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // =========================================================================
    // Scrollable Categorized Severity Cards
    // =========================================================================
    m_scrollWin = new wxScrolledWindow( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxTAB_TRAVERSAL | wxVSCROLL );
    m_scrollWin->SetScrollRate( 0, FromDIP( 12 ) );

    wxBoxSizer* scrollWinSizer = new wxBoxSizer( wxVERTICAL );
    m_scrollWin->SetSizer( scrollWinSizer );

    wxString severities[]  = { _( "Error" ), _( "Warning" ), _( "Ignore" ) };
    int      severityCount = 3;
    int      baseID        = 1000;

    wxBoxSizer* currentCardBody = nullptr;
    wxString    currentCategory = _( "常规规则检查" );

    auto ensureCard = [&]( const wxString& aCatTitle )
    {
        SeverityCardPanel* card = new SeverityCardPanel( m_scrollWin );
        wxBoxSizer*        box  = new wxBoxSizer( wxVERTICAL );
        card->SetSizer( box );

        wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
        wxStaticText* heading = new wxStaticText( card, wxID_ANY, aCatTitle );
        wxFont hf = heading->GetFont();
        hf.SetWeight( wxFONTWEIGHT_BOLD );
        heading->SetFont( hf );
        hdrRow->Add( heading, 1, wxALIGN_CENTER_VERTICAL );

        wxStaticText* countLbl = new wxStaticText( card, wxID_ANY, wxEmptyString );
        countLbl->SetName( wxS( "LixteenMacMuted" ) );
        wxFont cf = countLbl->GetFont();
        cf.SetPointSize( std::max( 8, cf.GetPointSize() - 1 ) );
        countLbl->SetFont( cf );
        hdrRow->Add( countLbl, 0, wxALIGN_CENTER_VERTICAL );

        box->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

        wxPanel* div = new wxPanel( card, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
        div->SetName( wxS( "LixteenHairline" ) );
        box->Add( div, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

        currentCardBody = new wxBoxSizer( wxVERTICAL );
        box->Add( currentCardBody, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );

        scrollWinSizer->Add( card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );

        CategoryCard meta;
        meta.title       = aCatTitle;
        meta.cardPanel   = card;
        meta.headerLabel = heading;
        meta.countLabel  = countLbl;
        m_cards.push_back( meta );
        m_categoryChoice->Append( aCatTitle );
    };

    for( const RC_ITEM& item : m_items )
    {
        int      errorCode = item.GetErrorCode();
        wxString msg       = item.GetErrorText( true );
        wxString rawMsg    = item.GetErrorText( false );
        wxString key       = item.GetSettingsKey();

        if( m_pinMapSpecialCase && errorCode == m_pinMapSpecialCase->GetErrorCode() )
            continue;

        if( errorCode == 0 )
        {
            currentCategory = msg.IsEmpty() ? _( "其他检查" ) : msg;
            ensureCard( currentCategory );
            continue;
        }

        if( msg.IsEmpty() )
            continue;

        if( m_cards.empty() )
            ensureCard( currentCategory );

        CategoryCard& cardMeta = m_cards.back();
        wxPanel*      rowPanel = new wxPanel( cardMeta.cardPanel, wxID_ANY, wxDefaultPosition,
                                              wxDefaultSize, wxBORDER_NONE );
        wxBoxSizer*   rowSizer = new wxBoxSizer( wxHORIZONTAL );

        wxStaticText* errorLabel = new wxStaticText( rowPanel, wxID_ANY, msg );
        rowSizer->Add( errorLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        wxBoxSizer* radioSizer = new wxBoxSizer( wxHORIZONTAL );
        for( int i = 0; i < severityCount; ++i )
        {
            KI_MAC_RADIOBUTTON* rb = new KI_MAC_RADIOBUTTON(
                    rowPanel,
                    baseID + errorCode * 10 + i,
                    severities[i],
                    wxDefaultPosition, wxDefaultSize,
                    i == 0 ? wxRB_GROUP : 0 );
            rb->Bind( wxEVT_RADIOBUTTON, [this]( wxCommandEvent& ) { updateStatsLabel(); } );
            m_buttonMap[errorCode][i] = rb;
            radioSizer->Add( rb, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP( 18 ) );
        }

        rowSizer->Add( radioSizer, 0, wxALIGN_CENTER_VERTICAL );
        rowPanel->SetSizer( rowSizer );
        rowPanel->SetMinSize( wxSize( -1, FromDIP( 28 ) ) );
        currentCardBody->Add( rowPanel, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP( 1 ) );

        RuleRowEntry rowEntry;
        rowEntry.errorCode      = errorCode;
        rowEntry.categoryTitle  = cardMeta.title;
        rowEntry.searchHaystack = ( cardMeta.title + wxT( " " ) + msg + wxT( " " ) + rawMsg + wxT( " " ) + key ).Lower();
        rowEntry.rowPanel       = rowPanel;
        rowEntry.label          = errorLabel;
        rowEntry.categoryIdx    = m_cards.size() - 1;
        rowEntry.visible        = true;
        m_rows.push_back( rowEntry );
    }

    if( m_pinMapSpecialCase )
    {
        if( m_cards.empty() )
            ensureCard( currentCategory );

        CategoryCard& cardMeta         = m_cards.back();
        wxString      pinMapSeverities[] = { _( "From Pin Conflicts Map" ), wxT( "" ), _( "Ignore" ) };
        int           errorCode        = m_pinMapSpecialCase->GetErrorCode();
        wxString      msg              = m_pinMapSpecialCase->GetErrorText( true );
        wxString      rawMsg           = m_pinMapSpecialCase->GetErrorText( false );

        wxPanel*    rowPanel = new wxPanel( cardMeta.cardPanel, wxID_ANY, wxDefaultPosition,
                                            wxDefaultSize, wxBORDER_NONE );
        wxBoxSizer* rowSizer = new wxBoxSizer( wxHORIZONTAL );

        wxStaticText* errorLabel = new wxStaticText( rowPanel, wxID_ANY, msg );
        rowSizer->Add( errorLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        wxBoxSizer* radioSizer = new wxBoxSizer( wxHORIZONTAL );
        for( size_t i = 0; i < 3; ++i )
        {
            if( pinMapSeverities[i].IsEmpty() )
            {
                radioSizer->AddSpacer( FromDIP( 18 ) );
            }
            else
            {
                KI_MAC_RADIOBUTTON* rb = new KI_MAC_RADIOBUTTON(
                        rowPanel,
                        baseID + errorCode * 10 + static_cast<int>( i ),
                        pinMapSeverities[i],
                        wxDefaultPosition, wxDefaultSize,
                        i == 0 ? wxRB_GROUP : 0 );
                rb->Bind( wxEVT_RADIOBUTTON, [this]( wxCommandEvent& ) { updateStatsLabel(); } );
                m_buttonMap[errorCode][i] = rb;
                radioSizer->Add( rb, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP( 14 ) );
            }
        }

        rowSizer->Add( radioSizer, 0, wxALIGN_CENTER_VERTICAL );
        rowPanel->SetSizer( rowSizer );
        rowPanel->SetMinSize( wxSize( -1, FromDIP( 28 ) ) );
        currentCardBody->Add( rowPanel, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP( 1 ) );

        RuleRowEntry rowEntry;
        rowEntry.errorCode      = errorCode;
        rowEntry.categoryTitle  = cardMeta.title;
        rowEntry.searchHaystack = ( cardMeta.title + wxT( " " ) + msg + wxT( " " ) + rawMsg ).Lower();
        rowEntry.rowPanel       = rowPanel;
        rowEntry.label          = errorLabel;
        rowEntry.categoryIdx    = m_cards.size() - 1;
        rowEntry.visible        = true;
        m_rows.push_back( rowEntry );
    }

    scrollWinSizer->FitInside( m_scrollWin );
    panelSizer->Add( m_scrollWin, 1, wxEXPAND, 0 );

    Bind( wxEVT_IDLE,
          [this]( wxIdleEvent& )
          {
              if( m_lastLoaded != m_severities )
              {
                  wxWindow* dialog = wxGetTopLevelParent( this );
                  wxWindow* topLevelFocus = wxGetTopLevelParent( wxWindow::FindFocus() );

                  if( topLevelFocus == dialog )
                      checkReload();
              }
          } );

    SetSizer( panelSizer );
    ApplyThemeColors( m_isDark );
    applyFilterAndRefresh();
    Layout();
    panelSizer->Fit( this );
}


void PANEL_SETUP_SEVERITIES::ApplyThemeColors( bool aDark )
{
    m_isDark = aDark;

    const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
    const bool                isDark    = pal.dark;
    m_isDark                            = isDark;
    const wxColour            dlgBg     = pal.chromeBg;
    const wxColour            cardBg    = pal.cardBg;
    const wxColour            stripeBg  = isDark ? wxColour( 45, 45, 51 ) : pal.subBarBg;
    const wxColour            inputBg   = pal.inputBg;
    const wxColour            capsuleBg = pal.btnCapsuleBg;
    const wxColour            textMain  = pal.textPrimary;
    const wxColour            textMuted = pal.textSecondary;
    const wxColour            accentFg  = pal.accentBlueSoftFg;
    const wxColour            hairline  = pal.hairline;

    SetBackgroundColour( dlgBg );
    SetForegroundColour( textMain );

    if( m_scrollWin )
    {
        m_scrollWin->SetBackgroundColour( dlgBg );
        syncMswSevTheme( m_scrollWin, aDark );
    }

    if( m_topBar )
    {
        m_topBar->SetBackgroundColour( cardBg );
        m_topBar->SetForegroundColour( textMain );
        for( wxWindow* ch : m_topBar->GetChildren() )
        {
            if( dynamic_cast<wxTextCtrl*>( ch ) || dynamic_cast<wxChoice*>( ch ) )
            {
                ch->SetBackgroundColour( inputBg );
                ch->SetForegroundColour( textMain );
                syncMswSevTheme( ch, aDark );
            }
            else if( dynamic_cast<wxButton*>( ch ) )
            {
                ch->SetBackgroundColour( capsuleBg );
                ch->SetForegroundColour( textMain );
                syncMswSevTheme( ch, aDark );
            }
            else if( wxStaticText* st = dynamic_cast<wxStaticText*>( ch ) )
            {
                st->SetBackgroundColour( cardBg );
                if( ch == m_statsLabel )
                    st->SetForegroundColour( accentFg );
                else
                    st->SetForegroundColour( ch->GetName() == wxS( "LixteenMacMuted" ) ? textMuted : textMain );
            }
        }
    }

    for( auto& card : m_cards )
    {
        if( card.cardPanel )
        {
            card.cardPanel->SetBackgroundColour( cardBg );
            for( wxWindow* ch : card.cardPanel->GetChildren() )
            {
                if( ch->GetName() == wxS( "LixteenHairline" ) )
                    ch->SetBackgroundColour( hairline );
            }
        }
        if( card.headerLabel )
        {
            card.headerLabel->SetBackgroundColour( cardBg );
            card.headerLabel->SetForegroundColour( textMain );
        }
        if( card.countLabel )
        {
            card.countLabel->SetBackgroundColour( cardBg );
            card.countLabel->SetForegroundColour( textMuted );
        }
    }

    std::vector<int> visPerCard( m_cards.size(), 0 );
    for( auto& row : m_rows )
    {
        if( !row.rowPanel )
            continue;

        const bool even = row.visible && ( ( visPerCard[row.categoryIdx]++ % 2 ) == 1 );
        const wxColour rowBg = even ? stripeBg : cardBg;
        row.rowPanel->SetBackgroundColour( rowBg );

        if( row.label )
        {
            row.label->SetBackgroundColour( rowBg );
            row.label->SetForegroundColour( textMain );
        }

        auto it = m_buttonMap.find( row.errorCode );
        if( it != m_buttonMap.end() )
        {
            for( int k = 0; k < 3; ++k )
            {
                if( it->second[k] )
                {
                    it->second[k]->SetBackgroundColour( rowBg );
                    it->second[k]->SetForegroundColour( textMain );
                }
            }
        }
    }

    Refresh();
}


void PANEL_SETUP_SEVERITIES::SetFilterQuery( const wxString& aQuery )
{
    if( m_searchCtrl )
        m_searchCtrl->ChangeValue( aQuery );

    if( m_categoryChoice && aQuery.IsEmpty() )
        m_categoryChoice->SetSelection( 0 );

    applyFilterAndRefresh();
}


size_t PANEL_SETUP_SEVERITIES::GetVisibleRuleRowCount() const
{
    size_t count = 0;
    for( const auto& r : m_rows )
    {
        if( r.visible )
            ++count;
    }
    return count;
}


size_t PANEL_SETUP_SEVERITIES::GetTotalRuleRowCount() const
{
    return m_rows.size();
}


void PANEL_SETUP_SEVERITIES::applyFilterAndRefresh()
{
    wxString query = m_searchCtrl ? m_searchCtrl->GetValue() : wxString();
    query.Trim( true ).Trim( false );
    const wxString qLower = query.Lower();

    const int catSel = m_categoryChoice ? m_categoryChoice->GetSelection() : 0;
    const wxString selectedCat = ( catSel > 0 && m_categoryChoice )
                                     ? m_categoryChoice->GetStringSelection()
                                     : wxString();

    std::vector<size_t> cardVisibleCounts( m_cards.size(), 0 );
    std::vector<size_t> cardTotalCounts( m_cards.size(), 0 );

    for( auto& row : m_rows )
    {
        if( row.categoryIdx < cardTotalCounts.size() )
            ++cardTotalCounts[row.categoryIdx];

        const bool catOk = selectedCat.IsEmpty() || ( row.categoryTitle == selectedCat );
        const bool qOk   = qLower.IsEmpty() || ( row.searchHaystack.Find( qLower ) != wxNOT_FOUND );
        row.visible      = catOk && qOk;

        if( row.rowPanel )
            row.rowPanel->Show( row.visible );

        if( row.visible && row.categoryIdx < cardVisibleCounts.size() )
            ++cardVisibleCounts[row.categoryIdx];
    }

    for( size_t i = 0; i < m_cards.size(); ++i )
    {
        if( m_cards[i].cardPanel )
            m_cards[i].cardPanel->Show( cardVisibleCounts[i] > 0 );

        if( m_cards[i].countLabel )
        {
            m_cards[i].countLabel->SetLabel(
                    wxString::Format( _( "%zu / %zu 项" ), cardVisibleCounts[i], cardTotalCounts[i] ) );
        }
    }

    if( m_scrollWin )
    {
        m_scrollWin->Layout();
        m_scrollWin->FitInside();
        m_scrollWin->Scroll( 0, 0 );
    }

    ApplyThemeColors( m_isDark );
    updateStatsLabel();
    Layout();
}


void PANEL_SETUP_SEVERITIES::updateStatsLabel()
{
    if( !m_statsLabel )
        return;

    size_t nErr = 0, nWarn = 0, nIgn = 0;

    for( const auto& row : m_rows )
    {
        auto it = m_buttonMap.find( row.errorCode );
        if( it == m_buttonMap.end() )
            continue;

        if( it->second[0] && it->second[0]->GetValue() )
            ++nErr;
        else if( it->second[1] && it->second[1]->GetValue() )
            ++nWarn;
        else if( it->second[2] && it->second[2]->GetValue() )
            ++nIgn;
    }

    m_statsLabel->SetLabel( wxString::Format( _( "错误: %zu  ·  警告: %zu  ·  忽略: %zu" ),
                                              nErr, nWarn, nIgn ) );
    if( m_topBar )
        m_topBar->Layout();
}


void PANEL_SETUP_SEVERITIES::ApplySeverityPreset( int aPresetMode )
{
    if( aPresetMode == 0 )
    {
        ImportSettingsFrom( m_initialSeverities );
        updateStatsLabel();
        return;
    }

    for( const auto& row : m_rows )
    {
        auto it = m_buttonMap.find( row.errorCode );
        if( it == m_buttonMap.end() )
            continue;

        if( m_pinMapSpecialCase && row.errorCode == m_pinMapSpecialCase->GetErrorCode() )
            continue;

        if( aPresetMode == 1 ) // 严格量产：全部警告升错误
        {
            if( it->second[1] && it->second[1]->GetValue() && it->second[0] )
                it->second[0]->SetValue( true );
        }
        else if( aPresetMode == 2 ) // 布局初期：丝印/文字/外框/悬空线及过孔降警告
        {
            const wxString& h = row.searchHaystack;
            const bool isLayoutNonBlocking =
                    ( h.Find( wxS( "silk" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "丝印" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "courtyard" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "装配" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "阻焊" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "mask" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "dangling" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "悬空" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "thermal" ) ) != wxNOT_FOUND )
                    || ( h.Find( wxS( "热焊盘" ) ) != wxNOT_FOUND );

            if( isLayoutNonBlocking && it->second[0] && it->second[0]->GetValue() && it->second[1] )
                it->second[1]->SetValue( true );
        }
    }

    updateStatsLabel();
}


void PANEL_SETUP_SEVERITIES::checkReload()
{
    m_lastLoaded = m_severities;

    if( IsOK( m_parent, _( "The violation severities have been changed outside the Setup dialog.\n"
                           "Do you wish to reload them?" ) ) )
    {
        TransferDataToWindow();
    }
}


void PANEL_SETUP_SEVERITIES::ImportSettingsFrom( std::map<int, SEVERITY>& aSettings )
{
    for( const RC_ITEM& item : m_items )
    {
        int errorCode = item.GetErrorCode();

        wxRadioButton* button = nullptr;

        switch( aSettings[ errorCode ] )
        {
        case RPT_SEVERITY_ERROR:   button = m_buttonMap[ errorCode ][0]; break;
        case RPT_SEVERITY_WARNING: button = m_buttonMap[ errorCode ][1]; break;
        case RPT_SEVERITY_IGNORE:  button = m_buttonMap[ errorCode ][2]; break;
        default: break;
        }

        if( button )    // this entry must actually exist
            button->SetValue( true );
    }

    if( m_pinMapSpecialCase )
    {
        int pinMapCode  = m_pinMapSpecialCase->GetErrorCode();
        int newSeverity = aSettings[ pinMapCode ];

        if( m_buttonMap[ pinMapCode ][0] )
            m_buttonMap[ pinMapCode ][0]->SetValue( newSeverity != RPT_SEVERITY_IGNORE );
        if( m_buttonMap[ pinMapCode ][2] )
            m_buttonMap[ pinMapCode ][2]->SetValue( newSeverity == RPT_SEVERITY_IGNORE );
    }

    updateStatsLabel();
}


bool PANEL_SETUP_SEVERITIES::TransferDataToWindow()
{
    for( const RC_ITEM& item : m_items )
    {
        int errorCode = item.GetErrorCode();

        if( !m_buttonMap[ errorCode ][0] )  // this entry does not actually exist
            continue;

        if( m_pinMapSpecialCase && errorCode == m_pinMapSpecialCase->GetErrorCode() )
            continue;

        switch( m_severities[ errorCode ] )
        {
        case RPT_SEVERITY_ERROR:   m_buttonMap[ errorCode ][0]->SetValue( true ); break;
        case RPT_SEVERITY_WARNING: m_buttonMap[ errorCode ][1]->SetValue( true ); break;
        case RPT_SEVERITY_IGNORE:  m_buttonMap[ errorCode ][2]->SetValue( true ); break;
        default:                                                                  break;
        }
    }

    if( m_pinMapSpecialCase )
    {
        int pinMapCode = m_pinMapSpecialCase->GetErrorCode();
        int severity   = m_severities[pinMapCode];

        if( m_buttonMap[ pinMapCode ][0] )
            m_buttonMap[ pinMapCode ][0]->SetValue( severity != RPT_SEVERITY_IGNORE );
        if( m_buttonMap[ pinMapCode ][2] )
            m_buttonMap[ pinMapCode ][2]->SetValue( severity == RPT_SEVERITY_IGNORE );
    }

    m_lastLoaded = m_severities;
    updateStatsLabel();
    return true;
}


bool PANEL_SETUP_SEVERITIES::TransferDataFromWindow()
{
    for( const RC_ITEM& item : m_items )
    {
        int errorCode = item.GetErrorCode();

        if( m_pinMapSpecialCase && m_pinMapSpecialCase->GetErrorCode() == errorCode )
            continue;

        if( !m_buttonMap[ errorCode ][0] )  // this entry does not actually exist
            continue;

        SEVERITY severity = RPT_SEVERITY_UNDEFINED;

        if( m_buttonMap[ errorCode ][0]->GetValue() )
            severity = RPT_SEVERITY_ERROR;
        else if( m_buttonMap[ errorCode ][1]->GetValue() )
            severity = RPT_SEVERITY_WARNING;
        else if( m_buttonMap[ errorCode ][2]->GetValue() )
            severity = RPT_SEVERITY_IGNORE;

        m_severities[ errorCode ] = severity;
    }

    if( m_pinMapSpecialCase )
    {
        int      pinMapCode = m_pinMapSpecialCase->GetErrorCode();
        SEVERITY severity   = RPT_SEVERITY_UNDEFINED;

        if( m_buttonMap[ pinMapCode ][0] && m_buttonMap[ pinMapCode ][0]->GetValue() )
            severity = RPT_SEVERITY_ERROR;
        else if( m_buttonMap[ pinMapCode ][2] && m_buttonMap[ pinMapCode ][2]->GetValue() )
            severity = RPT_SEVERITY_IGNORE;

        m_severities[ pinMapCode ] = severity;
    }

    m_lastLoaded = m_severities;
    return true;
}
