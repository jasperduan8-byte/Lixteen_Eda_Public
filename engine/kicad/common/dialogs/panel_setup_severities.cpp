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
#include <lixteen_ui_fonts.h>
#include <widgets/ui_common.h>
#include <pgm_base.h>
#include <settings/common_settings.h>
#include <rc_item.h>
#include <dialogs/panel_setup_severities.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include "confirm.h"

#include <algorithm>
#include <cmath>
#include <memory>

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
        wxAutoBufferedPaintDC     dc( this );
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
                                      FromDIP( 12 ) );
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

    const wxFont stFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    m_statsLabel = new wxStaticText( m_topBar, wxID_ANY, wxEmptyString );
    m_statsLabel->SetFont( stFont );
    filterRow->Add( m_statsLabel, 0, wxALIGN_CENTER_VERTICAL );

    topCol->Add( filterRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxBoxSizer*   presetRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* batchLbl  = new wxStaticText( m_topBar, wxID_ANY, _( "批量模式：" ) );
    batchLbl->SetName( wxS( "LixteenMacMuted" ) );
    batchLbl->SetFont( stFont );
    presetRow->Add( batchLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    auto sizePresetBtn = [&]( wxButton* aBtn, int aMinW )
    {
        if( !aBtn )
            return;
        const int    tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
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
    // Zero-HWND Virtual Categorized Severity Canvas (eliminates ~368 child HWNDs!)
    // =========================================================================
    m_scrollWin = new wxScrolledWindow( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxTAB_TRAVERSAL | wxVSCROLL | wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE );
    m_scrollWin->SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_scrollWin->SetScrollRate( 0, FromDIP( LixteenScaleUiDip( 14 ) ) );
    m_scrollWin->Bind( wxEVT_PAINT, &PANEL_SETUP_SEVERITIES::onScrollPaint, this );
    m_scrollWin->Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    m_scrollWin->Bind( wxEVT_LEFT_DOWN, &PANEL_SETUP_SEVERITIES::onScrollLeftDown, this );
    m_scrollWin->Bind( wxEVT_LEFT_DCLICK, &PANEL_SETUP_SEVERITIES::onScrollLeftDown, this );
    m_scrollWin->Bind( wxEVT_MOTION, &PANEL_SETUP_SEVERITIES::onScrollMotion, this );
    m_scrollWin->Bind( wxEVT_LEAVE_WINDOW, &PANEL_SETUP_SEVERITIES::onScrollLeave, this );
    m_scrollWin->Bind( wxEVT_SIZE, [this]( wxSizeEvent& aEvt ) {
        aEvt.Skip();
        recomputeVirtualLayout();
        if( m_scrollWin )
            m_scrollWin->Refresh( false );
    } );

    wxString currentCategory = _( "常规规则检查" );
    auto ensureCard = [&]( const wxString& aCatTitle )
    {
        CategoryCard meta;
        meta.title = aCatTitle;
        m_cards.push_back( std::move( meta ) );
        m_categoryChoice->Append( aCatTitle );
    };

    auto lookupInitialSev = [&]( int aCode, bool aPinMap ) -> SEVERITY
    {
        auto it = m_severities.find( aCode );
        const SEVERITY raw = ( it != m_severities.end() ) ? it->second : RPT_SEVERITY_ERROR;
        if( aPinMap )
            return ( raw == RPT_SEVERITY_IGNORE ) ? RPT_SEVERITY_IGNORE : RPT_SEVERITY_ERROR;
        if( raw == RPT_SEVERITY_WARNING || raw == RPT_SEVERITY_IGNORE )
            return raw;
        return RPT_SEVERITY_ERROR;
    };

    for( const RC_ITEM& item : m_items )
    {
        const int      errorCode = item.GetErrorCode();
        const wxString msg       = item.GetErrorText( true );
        const wxString rawMsg    = item.GetErrorText( false );
        const wxString key       = item.GetSettingsKey();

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

        const CategoryCard& cardMeta = m_cards.back();
        RuleRowEntry        rowEntry;
        rowEntry.errorCode      = errorCode;
        rowEntry.displayText    = msg;
        rowEntry.categoryTitle  = cardMeta.title;
        rowEntry.searchHaystack = ( cardMeta.title + wxT( " " ) + msg + wxT( " " ) + rawMsg + wxT( " " ) + key ).Lower();
        rowEntry.currentSev     = lookupInitialSev( errorCode, false );
        rowEntry.categoryIdx    = m_cards.size() - 1;
        rowEntry.isPinMapRow    = false;
        rowEntry.visible        = true;
        m_rows.push_back( std::move( rowEntry ) );
    }

    if( m_pinMapSpecialCase )
    {
        if( m_cards.empty() )
            ensureCard( currentCategory );

        const CategoryCard& cardMeta  = m_cards.back();
        const int           errorCode = m_pinMapSpecialCase->GetErrorCode();
        const wxString      msg       = m_pinMapSpecialCase->GetErrorText( true );
        const wxString      rawMsg    = m_pinMapSpecialCase->GetErrorText( false );

        RuleRowEntry rowEntry;
        rowEntry.errorCode      = errorCode;
        rowEntry.displayText    = msg;
        rowEntry.categoryTitle  = cardMeta.title;
        rowEntry.searchHaystack = ( cardMeta.title + wxT( " " ) + msg + wxT( " " ) + rawMsg ).Lower();
        rowEntry.currentSev     = lookupInitialSev( errorCode, true );
        rowEntry.categoryIdx    = m_cards.size() - 1;
        rowEntry.isPinMapRow    = true;
        rowEntry.visible        = true;
        m_rows.push_back( std::move( rowEntry ) );
    }

    panelSizer->Add( m_scrollWin, 1, wxEXPAND, 0 );

    Bind( wxEVT_IDLE,
          [this]( wxIdleEvent& )
          {
              if( m_lastLoaded != m_severities )
              {
                  wxWindow* dialog        = wxGetTopLevelParent( this );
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


void PANEL_SETUP_SEVERITIES::recomputeVirtualLayout()
{
    if( !m_scrollWin )
        return;

    const int clientW    = std::max( FromDIP( 540 ), m_scrollWin->GetClientSize().x );
    const int sidePad    = FromDIP( 8 );
    const int cardW      = std::max( FromDIP( 360 ), clientW - sidePad * 2 );
    const int cardGap    = FromDIP( 10 );
    const int hdrH       = FromDIP( LixteenScaleUiDip( 38 ) );
    const int rowH       = FromDIP( LixteenScaleUiDip( 31 ) );
    const int rowGap     = FromDIP( 2 );
    const int cardBotPad = FromDIP( 8 );

    const int optWStd    = FromDIP( LixteenScaleUiDip( 78 ) );
    const int optWPinMap = FromDIP( LixteenScaleUiDip( 176 ) );
    const int optRight   = sidePad + cardW - FromDIP( 14 );

    int curY = FromDIP( 4 );

    for( size_t ci = 0; ci < m_cards.size(); ++ci )
    {
        CategoryCard& card = m_cards[ci];
        card.visibleCount  = 0;
        card.totalCount    = 0;
        for( const auto& r : m_rows )
        {
            if( r.categoryIdx == ci )
            {
                ++card.totalCount;
                if( r.visible )
                    ++card.visibleCount;
            }
        }

        if( card.visibleCount == 0 )
        {
            card.cardRect = wxRect();
            continue;
        }

        const int cardTop = curY;
        int       rowY    = cardTop + hdrH + FromDIP( 4 );
        size_t    visIdx  = 0;

        for( auto& r : m_rows )
        {
            if( r.categoryIdx != ci )
                continue;
            if( !r.visible )
            {
                r.rowRect = wxRect();
                for( auto& rc : r.optRects )
                    rc = wxRect();
                continue;
            }

            r.evenStripe = ( ( visIdx++ % 2 ) == 1 );
            r.rowRect    = wxRect( sidePad + FromDIP( 6 ), rowY, cardW - FromDIP( 12 ), rowH );

            if( r.isPinMapRow )
            {
                const int ignX = optRight - optWStd;
                const int mapX = ignX - FromDIP( 10 ) - optWPinMap;
                r.optRects[0]  = wxRect( mapX, rowY + FromDIP( 2 ), optWPinMap, rowH - FromDIP( 4 ) );
                r.optRects[1]  = wxRect();
                r.optRects[2]  = wxRect( ignX, rowY + FromDIP( 2 ), optWStd, rowH - FromDIP( 4 ) );
            }
            else
            {
                const int ignX  = optRight - optWStd;
                const int warnX = ignX - FromDIP( 8 ) - optWStd;
                const int errX  = warnX - FromDIP( 8 ) - optWStd;
                r.optRects[0]   = wxRect( errX, rowY + FromDIP( 2 ), optWStd, rowH - FromDIP( 4 ) );
                r.optRects[1]   = wxRect( warnX, rowY + FromDIP( 2 ), optWStd, rowH - FromDIP( 4 ) );
                r.optRects[2]   = wxRect( ignX, rowY + FromDIP( 2 ), optWStd, rowH - FromDIP( 4 ) );
            }

            rowY += rowH + rowGap;
        }

        const int cardH = ( rowY - cardTop ) + cardBotPad;
        card.cardRect   = wxRect( sidePad, cardTop, cardW, cardH );
        curY            = cardTop + cardH + cardGap;
    }

    m_scrollWin->SetVirtualSize( clientW, std::max( curY + FromDIP( 6 ), m_scrollWin->GetClientSize().y ) );
}


void PANEL_SETUP_SEVERITIES::onScrollPaint( wxPaintEvent& )
{
    if( !m_scrollWin )
        return;

    wxAutoBufferedPaintDC     dc( m_scrollWin );
    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxSize              clientSz = m_scrollWin->GetClientSize();

    dc.SetBackground( wxBrush( pal.chromeBg ) );
    dc.Clear();

    if( clientSz.x <= 8 || clientSz.y <= 8 )
        return;

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scrollWin->GetViewStart( &vx, &vy );
    m_scrollWin->GetScrollPixelsPerUnit( &ux, &uy );
    const int scrollY = vy * uy;

    const wxColour stripeBg = pal.dark ? wxColour( 43, 45, 52 ) : pal.subBarBg;
    const wxColour errCol   = pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 220, 38, 38 );
    const wxColour warnCol  = pal.dark ? wxColour( 251, 191, 36 )  : wxColour( 217, 119, 6 );
    const wxColour ignCol   = pal.dark ? wxColour( 148, 163, 184 ) : wxColour( 100, 116, 139 );
    const wxColour mapCol   = pal.accentBlue;

    // Pass 1: Vector rounded cards, stripes, hover pills & Sequoia radio indicators via wxGraphicsContext
    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double cardRad = static_cast<double>( FromDIP( 12 ) );
            const double rowRad  = static_cast<double>( FromDIP( 6 ) );

            for( const auto& card : m_cards )
            {
                if( card.cardRect.IsEmpty() )
                    continue;
                const int cy = card.cardRect.y - scrollY;
                if( cy + card.cardRect.height < 0 || cy > clientSz.y )
                    continue;

                gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
                gc->DrawRoundedRectangle( card.cardRect.x + 0.5, cy + 0.5,
                                          card.cardRect.width - 1.0, card.cardRect.height - 1.0,
                                          cardRad );

                const double divY = cy + FromDIP( LixteenScaleUiDip( 36 ) ) + 0.5;
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
                gc->StrokeLine( card.cardRect.x + FromDIP( 12 ), divY,
                                card.cardRect.GetRight() - FromDIP( 12 ), divY );
            }

            for( size_t ri = 0; ri < m_rows.size(); ++ri )
            {
                const RuleRowEntry& row = m_rows[ri];
                if( !row.visible || row.rowRect.IsEmpty() )
                    continue;
                const int ry = row.rowRect.y - scrollY;
                if( ry + row.rowRect.height < 0 || ry > clientSz.y )
                    continue;

                if( row.evenStripe )
                {
                    gc->SetBrush( gc->CreateBrush( wxBrush( stripeBg ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( row.rowRect.x, ry,
                                              row.rowRect.width, row.rowRect.height, rowRad );
                }

                const int activeOpt = ( row.currentSev == RPT_SEVERITY_WARNING ) ? 1
                                    : ( row.currentSev == RPT_SEVERITY_IGNORE ? 2 : 0 );

                for( int k = 0; k < 3; ++k )
                {
                    const wxRect& orc = row.optRects[k];
                    if( orc.IsEmpty() )
                        continue;

                    const int    oy       = orc.y - scrollY;
                    const bool   selected = ( activeOpt == k );
                    const bool   hovered  = ( static_cast<int>( ri ) == m_hoverRow && m_hoverOpt == k );
                    const wxColour accent = ( k == 0 ) ? ( row.isPinMapRow ? mapCol : errCol )
                                          : ( k == 1 ? warnCol : ignCol );

                    if( selected || hovered )
                    {
                        const wxColour pillBg( accent.Red(), accent.Green(), accent.Blue(),
                                               static_cast<unsigned char>( selected ? ( pal.dark ? 44 : 28 )
                                                                                    : ( pal.dark ? 24 : 16 ) ) );
                        gc->SetBrush( gc->CreateBrush( wxBrush( pillBg ) ) );
                        if( selected )
                            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( accent, 1.0 ) ) );
                        else
                            gc->SetPen( *wxTRANSPARENT_PEN );
                        gc->DrawRoundedRectangle( orc.x + 0.5, oy + 0.5,
                                                  orc.width - 1.0, orc.height - 1.0,
                                                  static_cast<double>( FromDIP( 6 ) ) );
                    }

                    const double rOuter = static_cast<double>( FromDIP( 7 ) );
                    const double rCx    = orc.x + FromDIP( 13 );
                    const double rCy    = oy + orc.height * 0.5;
                    if( selected )
                    {
                        gc->SetBrush( gc->CreateBrush( wxBrush( accent ) ) );
                        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( accent, 1.2 ) ) );
                        gc->DrawEllipse( rCx - rOuter, rCy - rOuter, rOuter * 2.0, rOuter * 2.0 );

                        const double rDot = static_cast<double>( FromDIP( 3 ) );
                        gc->SetBrush( gc->CreateBrush( wxBrush( *wxWHITE ) ) );
                        gc->SetPen( *wxTRANSPARENT_PEN );
                        gc->DrawEllipse( rCx - rDot, rCy - rDot, rDot * 2.0, rDot * 2.0 );
                    }
                    else
                    {
                        gc->SetBrush( gc->CreateBrush( wxBrush( pal.inputBg ) ) );
                        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( hovered ? accent : pal.hairline, 1.2 ) ) );
                        gc->DrawEllipse( rCx - rOuter, rCy - rOuter, rOuter * 2.0, rOuter * 2.0 );
                    }
                }
            }
        }
    }

    // Pass 2: Native GDI ClearType text rendering with Resource Han Rounded CN
    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
    const wxFont hdrFont = LixteenScaleFontForMemoryDC(
            m_scrollWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD ) );
    const wxFont cntFont = LixteenScaleFontForMemoryDC(
            m_scrollWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) );
    const wxFont rowFont = LixteenScaleFontForMemoryDC(
            m_scrollWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_PRIMARY ) );
    const wxFont optFontNorm = LixteenScaleFontForMemoryDC(
            m_scrollWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL ) );
    const wxFont optFontBold = LixteenScaleFontForMemoryDC(
            m_scrollWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD ) );

    const wxString stdLabels[3]    = { _( "Error" ), _( "Warning" ), _( "Ignore" ) };
    const wxString pinMapLabels[3] = { _( "From Pin Conflicts Map" ), wxEmptyString, _( "Ignore" ) };

    for( const auto& card : m_cards )
    {
        if( card.cardRect.IsEmpty() )
            continue;
        const int cy = card.cardRect.y - scrollY;
        if( cy + card.cardRect.height < 0 || cy > clientSz.y )
            continue;

        const int hdrBandH = FromDIP( LixteenScaleUiDip( 36 ) );
        dc.SetFont( hdrFont );
        dc.SetTextForeground( pal.textPrimary );
        int tw = 0, th = 0;
        dc.GetTextExtent( card.title, &tw, &th );
        dc.DrawText( card.title, card.cardRect.x + FromDIP( 14 ), cy + ( hdrBandH - th ) / 2 );

        const wxString cntStr = wxString::Format( _( "%zu / %zu 项" ), card.visibleCount, card.totalCount );
        dc.SetFont( cntFont );
        dc.SetTextForeground( pal.textSecondary );
        dc.GetTextExtent( cntStr, &tw, &th );
        dc.DrawText( cntStr, card.cardRect.GetRight() - FromDIP( 14 ) - tw, cy + ( hdrBandH - th ) / 2 );
    }

    for( const auto& row : m_rows )
    {
        if( !row.visible || row.rowRect.IsEmpty() )
            continue;
        const int ry = row.rowRect.y - scrollY;
        if( ry + row.rowRect.height < 0 || ry > clientSz.y )
            continue;

        const int leftX   = row.rowRect.x + FromDIP( 10 );
        const int rightLim = row.optRects[0].IsEmpty()
                                 ? ( row.rowRect.GetRight() - FromDIP( 12 ) )
                                 : ( row.optRects[0].x - FromDIP( 12 ) );
        const int availW = std::max( 24, rightLim - leftX );

        dc.SetFont( rowFont );
        dc.SetTextForeground( pal.textPrimary );
        const wxString fitted = wxControl::Ellipsize( row.displayText, dc, wxELLIPSIZE_END, availW );
        int tw = 0, th = 0;
        dc.GetTextExtent( fitted, &tw, &th );
        dc.DrawText( fitted, leftX, ry + ( row.rowRect.height - th ) / 2 );

        const int activeOpt = ( row.currentSev == RPT_SEVERITY_WARNING ) ? 1
                            : ( row.currentSev == RPT_SEVERITY_IGNORE ? 2 : 0 );

        for( int k = 0; k < 3; ++k )
        {
            const wxRect& orc = row.optRects[k];
            if( orc.IsEmpty() )
                continue;
            const wxString& lbl = row.isPinMapRow ? pinMapLabels[k] : stdLabels[k];
            if( lbl.IsEmpty() )
                continue;

            const bool selected = ( activeOpt == k );
            dc.SetFont( selected ? optFontBold : optFontNorm );
            dc.SetTextForeground( selected ? pal.textPrimary : pal.textSecondary );
            dc.GetTextExtent( lbl, &tw, &th );
            const int oy = orc.y - scrollY;
            dc.DrawText( lbl, orc.x + FromDIP( 25 ), oy + ( orc.height - th ) / 2 );
        }
    }
}


void PANEL_SETUP_SEVERITIES::onScrollLeftDown( wxMouseEvent& aEvt )
{
    aEvt.Skip();
    if( !m_scrollWin )
        return;

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scrollWin->GetViewStart( &vx, &vy );
    m_scrollWin->GetScrollPixelsPerUnit( &ux, &uy );
    const wxPoint vpt( aEvt.GetX(), aEvt.GetY() + vy * uy );

    for( auto& row : m_rows )
    {
        if( !row.visible || !row.rowRect.Contains( vpt ) )
            continue;

        for( int k = 0; k < 3; ++k )
        {
            if( !row.optRects[k].IsEmpty() && row.optRects[k].Contains( vpt ) )
            {
                const SEVERITY nextSev = ( k == 0 ) ? RPT_SEVERITY_ERROR
                                       : ( k == 1 ? RPT_SEVERITY_WARNING : RPT_SEVERITY_IGNORE );
                if( row.currentSev != nextSev )
                {
                    row.currentSev = nextSev;
                    updateStatsLabel();
                    wxRect dirty = row.rowRect;
                    dirty.y -= vy * uy;
                    dirty.Inflate( 2, 2 );
                    m_scrollWin->RefreshRect( dirty, false );
                }
                return;
            }
        }
        break;
    }
}


void PANEL_SETUP_SEVERITIES::onScrollMotion( wxMouseEvent& aEvt )
{
    aEvt.Skip();
    if( !m_scrollWin )
        return;

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scrollWin->GetViewStart( &vx, &vy );
    m_scrollWin->GetScrollPixelsPerUnit( &ux, &uy );
    const wxPoint vpt( aEvt.GetX(), aEvt.GetY() + vy * uy );

    int newRow = -1;
    int newOpt = -1;
    for( size_t ri = 0; ri < m_rows.size(); ++ri )
    {
        const auto& row = m_rows[ri];
        if( !row.visible || !row.rowRect.Contains( vpt ) )
            continue;
        for( int k = 0; k < 3; ++k )
        {
            if( !row.optRects[k].IsEmpty() && row.optRects[k].Contains( vpt ) )
            {
                newRow = static_cast<int>( ri );
                newOpt = k;
                break;
            }
        }
        break;
    }

    if( newRow != m_hoverRow || newOpt != m_hoverOpt )
    {
        m_hoverRow = newRow;
        m_hoverOpt = newOpt;
        m_scrollWin->SetCursor( wxCursor( newOpt >= 0 ? wxCURSOR_HAND : wxCURSOR_ARROW ) );
        m_scrollWin->Refresh( false );
    }
}


void PANEL_SETUP_SEVERITIES::onScrollLeave( wxMouseEvent& aEvt )
{
    aEvt.Skip();
    if( m_hoverRow != -1 || m_hoverOpt != -1 )
    {
        m_hoverRow = -1;
        m_hoverOpt = -1;
        if( m_scrollWin )
        {
            m_scrollWin->SetCursor( wxCursor( wxCURSOR_ARROW ) );
            m_scrollWin->Refresh( false );
        }
    }
}


void PANEL_SETUP_SEVERITIES::ApplyThemeColors( bool aDark )
{
    m_isDark = aDark;

    const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
    m_isDark                            = pal.dark;
    const wxColour            dlgBg     = pal.chromeBg;
    const wxColour            cardBg    = pal.cardBg;
    const wxColour            inputBg   = pal.inputBg;
    const wxColour            capsuleBg = pal.btnCapsuleBg;
    const wxColour            textMain  = pal.textPrimary;
    const wxColour            textMuted = pal.textSecondary;
    const wxColour            accentFg  = pal.accentBlueSoftFg;

    SetBackgroundColour( dlgBg );
    SetForegroundColour( textMain );

    if( m_scrollWin )
    {
        m_scrollWin->SetBackgroundColour( dlgBg );
        syncMswSevTheme( m_scrollWin, pal.dark );
        m_scrollWin->Refresh( false );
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
                syncMswSevTheme( ch, pal.dark );
            }
            else if( dynamic_cast<wxButton*>( ch ) )
            {
                ch->SetBackgroundColour( capsuleBg );
                ch->SetForegroundColour( textMain );
                syncMswSevTheme( ch, pal.dark );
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

    Refresh( false );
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

    const int      catSel      = m_categoryChoice ? m_categoryChoice->GetSelection() : 0;
    const wxString selectedCat = ( catSel > 0 && m_categoryChoice )
                                     ? m_categoryChoice->GetStringSelection()
                                     : wxString();

    for( auto& row : m_rows )
    {
        const bool catOk = selectedCat.IsEmpty() || ( row.categoryTitle == selectedCat );
        const bool qOk   = qLower.IsEmpty() || ( row.searchHaystack.Find( qLower ) != wxNOT_FOUND );
        row.visible      = catOk && qOk;
    }

    m_hoverRow = -1;
    m_hoverOpt = -1;
    recomputeVirtualLayout();
    if( m_scrollWin )
    {
        m_scrollWin->Scroll( 0, 0 );
        m_scrollWin->Refresh( false );
    }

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
        if( row.currentSev == RPT_SEVERITY_WARNING )
            ++nWarn;
        else if( row.currentSev == RPT_SEVERITY_IGNORE )
            ++nIgn;
        else
            ++nErr;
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

    for( auto& row : m_rows )
    {
        if( row.isPinMapRow )
            continue;

        if( aPresetMode == 1 ) // 严格量产：全部警告升错误
        {
            if( row.currentSev == RPT_SEVERITY_WARNING )
                row.currentSev = RPT_SEVERITY_ERROR;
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

            if( isLayoutNonBlocking && row.currentSev == RPT_SEVERITY_ERROR )
                row.currentSev = RPT_SEVERITY_WARNING;
        }
    }

    updateStatsLabel();
    if( m_scrollWin )
        m_scrollWin->Refresh( false );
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
    for( auto& row : m_rows )
    {
        auto it = aSettings.find( row.errorCode );
        if( it == aSettings.end() )
            continue;

        if( row.isPinMapRow )
            row.currentSev = ( it->second == RPT_SEVERITY_IGNORE ) ? RPT_SEVERITY_IGNORE : RPT_SEVERITY_ERROR;
        else if( it->second == RPT_SEVERITY_ERROR || it->second == RPT_SEVERITY_WARNING || it->second == RPT_SEVERITY_IGNORE )
            row.currentSev = it->second;
    }

    updateStatsLabel();
    if( m_scrollWin )
        m_scrollWin->Refresh( false );
}


bool PANEL_SETUP_SEVERITIES::TransferDataToWindow()
{
    ImportSettingsFrom( m_severities );
    m_lastLoaded = m_severities;
    return true;
}


bool PANEL_SETUP_SEVERITIES::TransferDataFromWindow()
{
    for( const auto& row : m_rows )
    {
        if( row.isPinMapRow )
            m_severities[row.errorCode] = ( row.currentSev == RPT_SEVERITY_IGNORE )
                                              ? RPT_SEVERITY_IGNORE
                                              : RPT_SEVERITY_ERROR;
        else
            m_severities[row.errorCode] = row.currentSev;
    }

    m_lastLoaded = m_severities;
    return true;
}
