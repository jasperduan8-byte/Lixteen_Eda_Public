/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2020 Jon Evans <jon@craftyjon.com>
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <widgets/appearance_controls.h>
#include "appearance_nets_widgets.h"

#include <bitmaps.h>
#include <board.h>
#include <lixteen_perf_scope.h>
#include <kiway.h>
#include <board_design_settings.h>
#include <base_units.h>
#include <pcb_board_outline.h>
#include <project/net_settings.h>
#include <pad.h>
#include <pcb_track.h>
#include <eda_list_dialog.h>
#include <eda_pattern_match.h>
#include <string_utils.h>
#include <footprint_edit_frame.h>
#include <confirm.h>
#include <pcb_display_options.h>
#include <pcb_edit_frame.h>
#include <pcb_painter.h>
#include <pcbnew_settings.h>
#include <footprint_editor_settings.h>
#include <project.h>
#include <project/project_local_settings.h>
#include <settings/color_settings.h>
#include <settings/settings_manager.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <widgets/bitmap_button.h>
#include <widgets/bitmap_toggle.h>
#include <widgets/wx_collapsible_pane.h>
#include <widgets/color_swatch.h>
#include <widgets/grid_bitmap_toggle.h>
#include <widgets/grid_color_swatch_helpers.h>
#include <widgets/grid_text_helpers.h>
#include <widgets/indicator_icon.h>
#include <widgets/ui_common.h>
#include <widgets/wx_infobar.h>
#include <widgets/wx_grid.h>
#include <dialogs/eda_view_switcher.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/hyperlink.h>
#include <wx/msgdlg.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/statline.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/bmpbuttn.h>        // needed on wxMSW for OnSetFocus()
#include <wx/dcbuffer.h>
#include <core/profile.h>
#include <lixteen_theme_bridge.h>
#include <pgm_base.h>

#include <algorithm>
#include <cmath>


namespace
{

// Crisp Apple Sequoia segmented tab bar for PCB Appearance panel ("图层 | 对象 | 网络")
// Guarantees generous horizontal margins, centered equal-width pills, and 3-theme parity.
class AppearanceSegmentedTabBar final : public wxPanel
{
public:
    AppearanceSegmentedTabBar( wxWindow* aParent, std::vector<wxString> aLabels,
                               std::function<void( int )> aOnSelect ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE ),
            m_labels( std::move( aLabels ) ),
            m_onSelect( std::move( aOnSelect ) )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        const int h = FromDIP( 36 );
        SetMinSize( wxSize( FromDIP( 120 ), h ) );
        SetMaxSize( wxSize( -1, h ) );
        SetCursor( wxCursor( wxCURSOR_HAND ) );

        Bind( wxEVT_PAINT, &AppearanceSegmentedTabBar::onPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_MOTION, &AppearanceSegmentedTabBar::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& )
        {
            if( m_hoverIndex != -1 )
            {
                m_hoverIndex = -1;
                Refresh( false );
            }
        } );
        Bind( wxEVT_LEFT_DOWN, &AppearanceSegmentedTabBar::onLeftDown, this );
    }

    void SetLabels( std::vector<wxString> aLabels )
    {
        m_labels = std::move( aLabels );
        if( m_selected >= static_cast<int>( m_labels.size() ) )
            m_selected = std::max( 0, static_cast<int>( m_labels.size() ) - 1 );
        Refresh( false );
    }

    void SetSelectedIndex( int aIdx )
    {
        if( aIdx >= 0 && aIdx < static_cast<int>( m_labels.size() ) && m_selected != aIdx )
        {
            m_selected = aIdx;
            Refresh( false );
        }
    }

    int GetSelectedIndex() const { return m_selected; }

private:
    wxRect trackRect() const
    {
        const wxSize sz   = GetClientSize();
        const int    padX = FromDIP( 8 );
        const int    padT = FromDIP( 5 );
        const int    padB = FromDIP( 4 );
        return wxRect( padX, padT, std::max( FromDIP( 60 ), sz.x - padX * 2 ),
                       std::max( FromDIP( 22 ), sz.y - padT - padB ) );
    }

    int hitTab( const wxPoint& aPt ) const
    {
        if( m_labels.empty() )
            return -1;
        const wxRect tr = trackRect();
        if( !tr.Contains( aPt ) )
            return -1;
        const int n   = static_cast<int>( m_labels.size() );
        const int idx = std::clamp( ( ( aPt.x - tr.x ) * n ) / std::max( 1, tr.width ), 0, n - 1 );
        return idx;
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        const int h = hitTab( aEvt.GetPosition() );
        if( h != m_hoverIndex )
        {
            m_hoverIndex = h;
            Refresh( false );
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        const int idx = hitTab( aEvt.GetPosition() );
        if( idx >= 0 && idx != m_selected )
        {
            m_selected = idx;
            Refresh( false );
            if( m_onSelect )
                m_onSelect( idx );
        }
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const wxSize              sz  = GetClientSize();
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

        dc.SetBrush( wxBrush( pal.chromeBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( wxRect( wxPoint( 0, 0 ), sz ) );
        if( sz.x <= 16 || sz.y <= 12 || m_labels.empty() )
            return;

        const wxRect tr = trackRect();
        const int    n  = static_cast<int>( m_labels.size() );
        const double segW = static_cast<double>( tr.width ) / static_cast<double>( n );
        const double trRad = FromDIP( 7 );
        const double padIn = FromDIP( 2 );

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                // Recessed segmented track
                gc->SetBrush( wxBrush( pal.pillSlotBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( tr.x, tr.y, tr.width, tr.height, trRad );

                // Subtle vertical dividers between unselected tabs
                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                for( int i = 1; i < n; ++i )
                {
                    if( i == m_selected || i - 1 == m_selected || i == m_hoverIndex || i - 1 == m_hoverIndex )
                        continue;
                    const double dx = tr.x + segW * i;
                    gc->StrokeLine( dx, tr.y + FromDIP( 6 ), dx, tr.GetBottom() - FromDIP( 5 ) );
                }

                // Hovered inactive pill
                if( m_hoverIndex >= 0 && m_hoverIndex < n && m_hoverIndex != m_selected )
                {
                    const double hx = tr.x + segW * m_hoverIndex + padIn;
                    const double hw = std::max( 4.0, segW - padIn * 2.0 );
                    gc->SetBrush( wxBrush( pal.btnHoverBg ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( hx, tr.y + padIn, hw, tr.height - padIn * 2.0,
                                              std::max( 4.0, trRad - 1.5 ) );
                }

                // Active elevated macOS pill
                const double ax = tr.x + segW * m_selected + padIn;
                const double aw = std::max( 4.0, segW - padIn * 2.0 );
                const double ah = tr.height - padIn * 2.0;
                const double ar = std::max( 4.0, trRad - 1.5 );
                if( !pal.dark )
                {
                    gc->SetBrush( wxBrush( wxColour( 0, 0, 0, 18 ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( ax, tr.y + padIn + 1.0, aw, ah, ar );
                }
                gc->SetBrush( wxBrush( pal.pillActiveBg ) );
                gc->SetPen( wxPen( pal.dark ? wxColour( 255, 255, 255, 24 ) : wxColour( 0, 0, 0, 14 ), 1.0 ) );
                gc->DrawRoundedRectangle( ax, tr.y + padIn, aw, ah, ar );

                // Clean subtle bottom hairline
                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                gc->StrokeLine( 0.0, sz.y - 0.5, static_cast<double>( sz.x ), sz.y - 0.5 );
            }
        }

        // Crisp native GDI centered ClearType text
        const wxFont normF = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.5 );
        const wxFont boldF = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, -0.5 );
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        for( int i = 0; i < n; ++i )
        {
            const bool active = ( i == m_selected );
            const bool hover  = ( i == m_hoverIndex );
            dc.SetFont( active ? boldF : normF );
            dc.SetTextForeground( active ? pal.accentBlue : ( hover ? pal.textPrimary : pal.textSecondary ) );
            int tw = 0, th = 0;
            dc.GetTextExtent( m_labels[static_cast<size_t>( i )], &tw, &th );
            const int segX = tr.x + static_cast<int>( std::lround( segW * i ) );
            const int segIw = static_cast<int>( std::lround( segW ) );
            dc.DrawText( m_labels[static_cast<size_t>( i )],
                         segX + ( segIw - tw ) / 2,
                         tr.y + ( tr.height - th ) / 2 );
        }
    }

    std::vector<wxString>      m_labels;
    std::function<void( int )> m_onSelect;
    int                        m_selected   = 0;
    int                        m_hoverIndex = -1;
};

wxString LayerCategoryTitle( APPEARANCE_CONTROLS::LAYER_CATEGORY aCat )
{
    switch( aCat )
    {
    case APPEARANCE_CONTROLS::LAYER_CATEGORY::COPPER:
        return wxString::FromUTF8( "信号与铜箔层" );
    case APPEARANCE_CONTROLS::LAYER_CATEGORY::SILK_OUTLINE:
        return wxString::FromUTF8( "丝印与板框层" );
    case APPEARANCE_CONTROLS::LAYER_CATEGORY::MASK_PASTE:
        return wxString::FromUTF8( "阻焊与钢网层" );
    case APPEARANCE_CONTROLS::LAYER_CATEGORY::FAB_COURTYARD:
        return wxString::FromUTF8( "装配与工艺层" );
    case APPEARANCE_CONTROLS::LAYER_CATEGORY::USER_DOCS:
    default:
        return wxString::FromUTF8( "标注与自定义层" );
    }
}


APPEARANCE_CONTROLS::LAYER_CATEGORY ClassifyNonCuLayer( PCB_LAYER_ID aLayer )
{
    switch( aLayer )
    {
    case F_SilkS:
    case B_SilkS:
    case Edge_Cuts:
    case Margin:
        return APPEARANCE_CONTROLS::LAYER_CATEGORY::SILK_OUTLINE;

    case F_Mask:
    case B_Mask:
    case F_Paste:
    case B_Paste:
    case F_Adhes:
    case B_Adhes:
        return APPEARANCE_CONTROLS::LAYER_CATEGORY::MASK_PASTE;

    case F_Fab:
    case B_Fab:
    case F_CrtYd:
    case B_CrtYd:
        return APPEARANCE_CONTROLS::LAYER_CATEGORY::FAB_COURTYARD;

    default:
        return APPEARANCE_CONTROLS::LAYER_CATEGORY::USER_DOCS;
    }
}


class AppearanceCategoryHeaderPanel final : public wxPanel
{
public:
    AppearanceCategoryHeaderPanel(
            wxWindow* aParent,
            APPEARANCE_CONTROLS::LAYER_CATEGORY aCategory,
            const wxString& aTitle,
            const wxFont& aFont,
            const wxColour& aBgColor,
            bool aExpanded,
            std::function<void( APPEARANCE_CONTROLS::LAYER_CATEGORY )> aOnToggleExpand,
            std::function<void( APPEARANCE_CONTROLS::LAYER_CATEGORY, bool )> aOnToggleAll ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
            m_category( aCategory ),
            m_title( aTitle ),
            m_expanded( aExpanded ),
            m_onToggleExpand( std::move( aOnToggleExpand ) ),
            m_onToggleAll( std::move( aOnToggleAll ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetBackgroundColour( aBgColor );
        SetFont( aFont );
        SetMinSize( wxSize( -1, FromDIP( 28 ) ) );
        SetToolTip( wxString::FromUTF8( "点击展开/折叠分类，右侧复选框控制整组显隐" ) );

        Bind( wxEVT_PAINT, &AppearanceCategoryHeaderPanel::onPaint, this );
        Bind( wxEVT_LEFT_DOWN, &AppearanceCategoryHeaderPanel::onLeftDown, this );
        Bind( wxEVT_MOTION, &AppearanceCategoryHeaderPanel::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, &AppearanceCategoryHeaderPanel::onLeave, this );
    }

    void SetState( int aVisibleCount, int aTotalCount, bool aExpanded )
    {
        if( m_visibleCount == aVisibleCount && m_totalCount == aTotalCount && m_expanded == aExpanded )
            return;

        m_visibleCount = aVisibleCount;
        m_totalCount   = aTotalCount;
        m_expanded     = aExpanded;
        Refresh();
    }

private:
    int checkboxHitX() const
    {
        const wxSize sz = GetClientSize();
        return std::max( FromDIP( 40 ), sz.x - FromDIP( 8 ) - FromDIP( 16 ) );
    }

    void onLeftDown( wxMouseEvent& aEvent )
    {
        if( aEvent.GetX() >= checkboxHitX() - FromDIP( 4 ) )
        {
            if( m_onToggleAll )
                m_onToggleAll( m_category, m_visibleCount < m_totalCount );
        }
        else if( m_onToggleExpand )
        {
            m_onToggleExpand( m_category );
        }
    }

    void onMotion( wxMouseEvent& aEvent )
    {
        const bool checkHot = ( aEvent.GetX() >= checkboxHitX() - FromDIP( 4 ) );
        if( !m_hovered || m_checkHovered != checkHot )
        {
            m_hovered      = true;
            m_checkHovered = checkHot;
            Refresh();
        }
        aEvent.Skip();
    }

    void onLeave( wxMouseEvent& aEvent )
    {
        if( m_hovered || m_checkHovered )
        {
            m_hovered      = false;
            m_checkHovered = false;
            Refresh();
        }
        aEvent.Skip();
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize sz = GetClientSize();
        if( sz.x <= 0 || sz.y <= 0 )
            return;

        wxColour baseBg = GetBackgroundColour();
        if( !baseBg.IsOk() && GetParent() )
            baseBg = GetParent()->GetBackgroundColour();
        if( !baseBg.IsOk() )
            baseBg = wxColour( 255, 255, 255 );

        const std::uint32_t baseRgba   = baseBg.GetRGBA();
        const int           fontTenths = LixteenGetUiFontTenths();
        const int           flags = ( m_expanded ? 1 : 0 ) | ( m_hovered ? 2 : 0 ) | ( m_checkHovered ? 4 : 0 );

        if( m_cachedHeaderBmp.IsOk() && m_cachedHeaderSz == sz && m_cachedBaseBgRgba == baseRgba
            && m_cachedFontTenths == fontTenths && m_cachedVis == m_visibleCount
            && m_cachedTot == m_totalCount && m_cachedFlags == flags )
        {
            dc.DrawBitmap( m_cachedHeaderBmp, 0, 0, false );
            return;
        }

        wxBitmap   bmp( sz.x, sz.y, 24 );
        wxMemoryDC memDc( bmp );

        const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
        const wxColour            stripBg   = m_hovered ? pal.btnHoverBg : pal.chromeBg;
        const wxColour            borderCol = pal.hairline;
        const wxColour            titleCol  = pal.textPrimary;
        const wxColour            mutedCol  = pal.textSecondary;
        const wxColour            pillBg    = pal.pillSlotBg;

        memDc.SetBrush( wxBrush( stripBg ) );
        memDc.SetPen( *wxTRANSPARENT_PEN );
        memDc.DrawRectangle( 0, 0, sz.x, sz.y );

        memDc.SetPen( wxPen( borderCol, 1 ) );
        memDc.DrawLine( 0, sz.y - 1, sz.x, sz.y - 1 );

        if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( memDc ) } )
        {
            gc->SetPen( wxPen( mutedCol, std::max( 1.2, FromDIP( 15 ) / 10.0 ) ) );
            wxGraphicsPath path = gc->CreatePath();
            const double   cx   = FromDIP( 11 );
            const double   cy   = sz.y * 0.5;
            const double   d    = FromDIP( 3 );

            if( m_expanded )
            {
                path.MoveToPoint( cx - d, cy - d * 0.45 );
                path.AddLineToPoint( cx, cy + d * 0.65 );
                path.AddLineToPoint( cx + d, cy - d * 0.45 );
            }
            else
            {
                path.MoveToPoint( cx - d * 0.45, cy - d );
                path.AddLineToPoint( cx + d * 0.65, cy );
                path.AddLineToPoint( cx - d * 0.45, cy + d );
            }

            gc->StrokePath( path );
        }

        const int    checkSide = FromDIP( 16 );
        const int    checkX    = std::max( FromDIP( 40 ), sz.x - FromDIP( 8 ) - checkSide );
        const wxRect checkRect( checkX, ( sz.y - checkSide ) / 2, checkSide, checkSide );

        const wxString badge     = wxString::Format( wxS( "%d/%d" ), m_visibleCount, m_totalCount );
        const wxFont   badgeFont = LixteenScaleFontForMemoryDC(
                this, memDc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD ) );
        memDc.SetFont( badgeFont );
        const wxSize badgeExt = memDc.GetTextExtent( badge );
        const int    pillW    = badgeExt.x + FromDIP( 10 );
        const int    pillH    = std::min( sz.y - FromDIP( 4 ), badgeExt.y + FromDIP( 4 ) );
        const int    pillX    = std::max( FromDIP( 30 ), checkX - FromDIP( 8 ) - pillW );
        const int    pillY    = ( sz.y - pillH ) / 2;

        if( std::unique_ptr<wxGraphicsContext> pillGc{ wxGraphicsContext::Create( memDc ) } )
        {
            pillGc->SetBrush( wxBrush( pillBg ) );
            pillGc->SetPen( *wxTRANSPARENT_PEN );
            pillGc->DrawRoundedRectangle( pillX, pillY, pillW, pillH, pillH * 0.45 );
        }

        memDc.SetTextForeground( mutedCol );
        memDc.DrawText( badge, pillX + ( pillW - badgeExt.x ) / 2, pillY + ( pillH - badgeExt.y ) / 2 );

        const wxFont titleFont = LixteenScaleFontForMemoryDC(
                this, memDc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD ) );
        memDc.SetFont( titleFont );
        memDc.SetTextForeground( titleCol );
        const wxSize titleExt  = memDc.GetTextExtent( m_title );
        const int    titleX    = FromDIP( 21 );
        const int    titleMaxW = std::max( 0, pillX - titleX - FromDIP( 6 ) );

        if( titleMaxW > 0 )
        {
            memDc.SetClippingRegion( titleX, 0, titleMaxW, sz.y );
            memDc.DrawText( m_title, titleX, ( sz.y - titleExt.y ) / 2 );
            memDc.DestroyClippingRegion();
        }

        int triState = 0;
        if( m_totalCount > 0 )
        {
            if( m_visibleCount >= m_totalCount )
                triState = 1;
            else if( m_visibleCount > 0 )
                triState = 2;
        }

        KIUI::DrawMacCheckboxIcon( memDc, checkRect, stripBg, triState, m_checkHovered, false );
        memDc.SelectObject( wxNullBitmap );

        m_cachedHeaderBmp  = std::move( bmp );
        m_cachedHeaderSz   = sz;
        m_cachedBaseBgRgba = baseRgba;
        m_cachedFontTenths = fontTenths;
        m_cachedVis        = m_visibleCount;
        m_cachedTot        = m_totalCount;
        m_cachedFlags      = flags;

        dc.DrawBitmap( m_cachedHeaderBmp, 0, 0, false );
    }

    APPEARANCE_CONTROLS::LAYER_CATEGORY m_category;
    wxString m_title;
    int      m_visibleCount = 0;
    int      m_totalCount   = 0;
    bool     m_expanded     = true;
    bool     m_hovered      = false;
    bool     m_checkHovered = false;
    wxBitmap      m_cachedHeaderBmp;
    wxSize        m_cachedHeaderSz;
    std::uint32_t m_cachedBaseBgRgba = 0;
    int           m_cachedFontTenths = 0;
    int           m_cachedVis        = -1;
    int           m_cachedTot        = -1;
    int           m_cachedFlags      = -1;
    std::function<void( APPEARANCE_CONTROLS::LAYER_CATEGORY )>       m_onToggleExpand;
    std::function<void( APPEARANCE_CONTROLS::LAYER_CATEGORY, bool )> m_onToggleAll;
};


class AppearanceSectionHeaderPanel final : public wxPanel
{
public:
    AppearanceSectionHeaderPanel( wxWindow* aParent, const wxString& aTitle, const wxFont& aFont,
                                  const wxColour& aBgColor, bool aTopDivider ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
            m_title( aTitle ),
            m_topDivider( aTopDivider )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetBackgroundColour( aBgColor );
        SetFont( aFont );
        SetMinSize( wxSize( -1, FromDIP( aTopDivider ? 26 : 22 ) ) );

        Bind( wxEVT_PAINT, &AppearanceSectionHeaderPanel::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize sz = GetClientSize();
        if( sz.x <= 0 || sz.y <= 0 )
            return;

        wxColour baseBg = GetBackgroundColour();
        if( !baseBg.IsOk() && GetParent() )
            baseBg = GetParent()->GetBackgroundColour();
        if( !baseBg.IsOk() )
            baseBg = wxColour( 255, 255, 255 );

        const bool     isDark    = ( 0.299 * baseBg.Red() + 0.587 * baseBg.Green() + 0.114 * baseBg.Blue() ) < 128.0;
        const LIXTEEN_UI_PALETTE& uiPal     = LixteenGetActiveUiPalette();
        const wxColour            divider   = isDark ? wxColour( 50, 50, 56 ) : wxColour( 226, 228, 234 );
        const wxColour            labelCol  = uiPal.textToolbarIdle;

        dc.SetBrush( wxBrush( baseBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        if( m_topDivider )
        {
            dc.SetPen( wxPen( divider, 1 ) );
            dc.DrawLine( FromDIP( 6 ), FromDIP( 3 ), sz.x - FromDIP( 6 ), FromDIP( 3 ) );
        }

        const wxFont hdrFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD );
        dc.SetFont( hdrFont );
        dc.SetTextForeground( labelCol );

        const wxSize ext = dc.GetTextExtent( m_title );
        const int    top = m_topDivider ? FromDIP( 6 ) : FromDIP( 2 );
        const int    y   = top + std::max( 0, ( sz.y - top - ext.y ) / 2 );
        dc.DrawText( m_title, FromDIP( 6 ), y );
    }

    wxString m_title;
    bool     m_topDivider = false;
};


class OpacityMiniPillButton final : public wxPanel
{
public:
    OpacityMiniPillButton( wxWindow* aParent, const wxString& aLabel, const wxFont& aFont,
                           const wxColour& aPanelBg, bool aAccent, std::function<void()> aOnClick ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
            m_label( aLabel ),
            m_panelBg( aPanelBg ),
            m_accent( aAccent ),
            m_onClick( std::move( aOnClick ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetBackgroundColour( aPanelBg );
        SetFont( aFont );
        SetCursor( wxCursor( wxCURSOR_HAND ) );
        SetMinSize( wxSize( FromDIP( 74 ), FromDIP( 24 ) ) );

        Bind( wxEVT_PAINT, &OpacityMiniPillButton::onPaint, this );
        Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& aEvt )
        {
            m_hover = true;
            Refresh();
            aEvt.Skip();
        } );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& aEvt )
        {
            m_hover = false;
            if( !HasCapture() )
                m_pressed = false;
            Refresh();
            aEvt.Skip();
        } );
        Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& )
        {
            m_pressed = true;
            if( !HasCapture() )
                CaptureMouse();
            Refresh();
        } );
        Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& aEvt )
        {
            const bool wasPressed = m_pressed;
            m_pressed             = false;
            if( HasCapture() )
                ReleaseMouse();
            Refresh();

            const wxPoint pt = aEvt.GetPosition();
            const wxRect  rc( wxPoint( 0, 0 ), GetClientSize() );
            if( wasPressed && rc.Contains( pt ) && m_onClick )
                m_onClick();
        } );
        Bind( wxEVT_MOUSE_CAPTURE_LOST, [this]( wxMouseCaptureLostEvent& )
        {
            m_pressed = false;
            m_hover   = false;
            Refresh();
        } );
    }

    void SetPanelBg( const wxColour& aBg )
    {
        m_panelBg = aBg;
        SetBackgroundColour( aBg );
        Refresh();
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize sz = GetClientSize();
        if( sz.x <= 0 || sz.y <= 0 )
            return;

        wxColour baseBg = m_panelBg.IsOk() ? m_panelBg : GetBackgroundColour();
        if( !baseBg.IsOk() )
            baseBg = wxColour( 255, 255, 255 );

        dc.SetBrush( wxBrush( baseBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

        wxColour fillCol;
        wxColour borderCol;
        wxColour textCol;

        if( m_accent )
        {
            if( m_pressed )
            {
                fillCol   = pal.accentBlue;
                borderCol = pal.accentBlue;
                textCol   = wxColour( 255, 255, 255 );
            }
            else if( m_hover )
            {
                fillCol   = pal.accentBlue;
                borderCol = pal.accentBlue;
                textCol   = wxColour( 255, 255, 255 );
            }
            else
            {
                fillCol   = pal.accentBlueSoftBg;
                borderCol = pal.accentBlue;
                textCol   = pal.accentBlueSoftFg;
            }
        }
        else
        {
            if( m_pressed )
            {
                fillCol   = pal.btnPressBg;
                borderCol = pal.accentBlue;
                textCol   = pal.textPrimary;
            }
            else if( m_hover )
            {
                fillCol   = pal.btnHoverBg;
                borderCol = pal.hairline;
                textCol   = pal.textPrimary;
            }
            else
            {
                fillCol   = pal.btnCapsuleBg;
                borderCol = pal.btnCapsuleBorder;
                textCol   = pal.textPrimary;
            }
        }

        const double radius = FromDIP( 6 );
        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
            gc->SetPen( gc->CreatePen( wxPen( borderCol, 1 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 1.0, sz.x - 1.0 ),
                                      std::max( 1.0, sz.y - 1.0 ), radius );
        }
        else
        {
            dc.SetBrush( wxBrush( fillCol ) );
            dc.SetPen( wxPen( borderCol, 1 ) );
            dc.DrawRoundedRectangle( 0, 0, sz.x, sz.y, radius );
        }

        const wxFont btnFont = LixteenMakeRoleFont(
                LIXTEEN_FONT_ROLE::BADGE_MICRO, m_accent ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL );
        dc.SetFont( btnFont );
        dc.SetTextForeground( textCol );

        const wxSize ext = dc.GetTextExtent( m_label );
        const int    x   = std::max( FromDIP( 4 ), ( sz.x - ext.x ) / 2 );
        const int    y   = std::max( 0, ( sz.y - ext.y ) / 2 );
        dc.DrawText( m_label, x, y );
    }

    wxString              m_label;
    wxColour              m_panelBg;
    bool                  m_accent  = false;
    bool                  m_hover   = false;
    bool                  m_pressed = false;
    std::function<void()> m_onClick;
};

} // namespace


NET_GRID_TABLE::NET_GRID_TABLE( PCB_BASE_FRAME* aFrame, wxColor aBackgroundColor ) :
        wxGridTableBase(),
        m_frame( aFrame )
{
    m_defaultAttr = new wxGridCellAttr;
    m_defaultAttr->SetBackgroundColour( aBackgroundColor );

    m_labelAttr = new wxGridCellAttr;
    m_labelAttr->SetRenderer( new GRID_CELL_ESCAPED_TEXT_RENDERER );
    m_labelAttr->SetBackgroundColour( aBackgroundColor );
}


NET_GRID_TABLE::~NET_GRID_TABLE()
{
    m_defaultAttr->DecRef();
    m_labelAttr->DecRef();
}


wxGridCellAttr* NET_GRID_TABLE::GetAttr( int aRow, int aCol, wxGridCellAttr::wxAttrKind )
{
    wxGridCellAttr* attr = nullptr;

    switch( aCol )
    {
    case COL_COLOR:      attr = m_defaultAttr; break;
    case COL_VISIBILITY: attr = m_defaultAttr; break;
    case COL_LABEL:      attr = m_labelAttr;   break;
    default:             wxFAIL;
    }

    if( attr )
        attr->IncRef();

    return attr;
}


wxString NET_GRID_TABLE::GetValue( int aRow, int aCol )
{
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );

    switch( aCol )
    {
    case COL_COLOR:      return m_nets[aRow].color.ToCSSString();
    case COL_VISIBILITY: return m_nets[aRow].visible ? wxT( "1" ) : wxT( "0" );
    case COL_LABEL:      return m_nets[aRow].name;
    default:             return wxEmptyString;
    }
}


void NET_GRID_TABLE::SetValue( int aRow, int aCol, const wxString& aValue )
{
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );

    NET_GRID_ENTRY& net = m_nets[aRow];

    switch( aCol )
    {
    case COL_COLOR:
        net.color.SetFromWxString( aValue );
        updateNetColor( net );
        break;

    case COL_VISIBILITY:
        net.visible = ( aValue != wxT( "0" ) );
        updateNetVisibility( net );
        break;

    case COL_LABEL:
        net.name = aValue;
        break;

    default:
        break;
    }
}


wxString NET_GRID_TABLE::GetTypeName( int aRow, int aCol )
{
    switch( aCol )
    {
    case COL_COLOR:      return wxT( "COLOR4D" );
    case COL_VISIBILITY: return wxGRID_VALUE_BOOL;
    case COL_LABEL:      return wxGRID_VALUE_STRING;
    default:             return wxGRID_VALUE_STRING;
    }
}


bool NET_GRID_TABLE::GetValueAsBool( int aRow, int aCol )
{
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );
    wxASSERT( aCol == COL_VISIBILITY );

    return m_nets[aRow].visible;
}


void NET_GRID_TABLE::SetValueAsBool( int aRow, int aCol, bool aValue )
{
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );
    wxASSERT( aCol == COL_VISIBILITY );

    m_nets[aRow].visible = aValue;
    updateNetVisibility( m_nets[aRow] );
}


void* NET_GRID_TABLE::GetValueAsCustom( int aRow, int aCol, const wxString& aTypeName )
{
    wxASSERT( aCol == COL_COLOR );
    wxASSERT( aTypeName == wxT( "COLOR4D" ) );
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );

    return ColorToVoid( m_nets[aRow].color );
}


void NET_GRID_TABLE::SetValueAsCustom( int aRow, int aCol, const wxString& aTypeName, void* aValue )
{
    wxASSERT( aCol == COL_COLOR );
    wxASSERT( aTypeName == wxT( "COLOR4D" ) );
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );

    m_nets[aRow].color = VoidToColor( aValue );
    updateNetColor( m_nets[aRow] );
}


NET_GRID_ENTRY& NET_GRID_TABLE::GetEntry( int aRow )
{
    wxASSERT( static_cast<size_t>( aRow ) < m_nets.size() );
    return m_nets[aRow];
}


int NET_GRID_TABLE::GetRowByNetcode( int aCode ) const
{
    auto it = std::find_if( m_nets.cbegin(), m_nets.cend(),
            [aCode]( const NET_GRID_ENTRY& aEntry )
            {
                return aEntry.code == aCode;
            } );

    if( it == m_nets.cend() )
        return -1;

    return std::distance( m_nets.cbegin(), it );
}


void NET_GRID_TABLE::Rebuild()
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    const NETNAMES_MAP&         nets  = board->GetNetInfo().NetsByName();
    KIGFX::RENDER_SETTINGS*     renderSettings = m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings();
    KIGFX::PCB_RENDER_SETTINGS* rs = static_cast<KIGFX::PCB_RENDER_SETTINGS*>( renderSettings );

    std::set<int>&                 hiddenNets = rs->GetHiddenNets();
    std::map<int, KIGFX::COLOR4D>& netColors  = rs->GetNetColorMap();

    int deleted = (int) m_nets.size();
    m_nets.clear();

    if( GetView() )
    {
        wxGridTableMessage msg( this, wxGRIDTABLE_NOTIFY_ROWS_DELETED, 0, deleted );
        GetView()->ProcessTableMessage( msg );
    }

    for( const std::pair<const wxString, NETINFO_ITEM*>& pair : nets )
    {
        int netCode = pair.second->GetNetCode();

        if( netCode > 0 && !pair.first.StartsWith( wxT( "unconnected-(" ) ) )
        {
            COLOR4D color = netColors.count( netCode ) ? netColors.at( netCode )
                                                       : COLOR4D::UNSPECIFIED;

            bool visible = hiddenNets.count( netCode ) == 0;

            m_nets.emplace_back( NET_GRID_ENTRY( netCode, pair.first, color, visible ) );
        }
    }

    // TODO(JE) move to ::Compare so we can re-sort easily
    std::sort( m_nets.begin(), m_nets.end(),
               []( const NET_GRID_ENTRY& a, const NET_GRID_ENTRY& b )
               {
                 return a.name < b.name;
               } );

    if( GetView() )
    {
        wxGridTableMessage msg( this, wxGRIDTABLE_NOTIFY_ROWS_APPENDED, (int) m_nets.size() );
        GetView()->ProcessTableMessage( msg );
    }
}


void NET_GRID_TABLE::ShowAllNets()
{
    for( NET_GRID_ENTRY& net : m_nets )
    {
        net.visible = true;
        updateNetVisibility( net );
    }

    if( GetView() )
        GetView()->ForceRefresh();
}


void NET_GRID_TABLE::HideOtherNets( const NET_GRID_ENTRY& aNet )
{
    for( NET_GRID_ENTRY& net : m_nets )
    {
        net.visible = ( net.code == aNet.code );
        updateNetVisibility( net );
    }

    if( GetView() )
        GetView()->ForceRefresh();
}


void NET_GRID_TABLE::ApplyThemeColors( const wxColor& aBg, const wxColor& aFg )
{
    if( m_defaultAttr )
    {
        m_defaultAttr->SetBackgroundColour( aBg );
        m_defaultAttr->SetTextColour( aFg );
    }
    if( m_labelAttr )
    {
        m_labelAttr->SetBackgroundColour( aBg );
        m_labelAttr->SetTextColour( aFg );
    }
}


void NET_GRID_TABLE::updateNetVisibility( const NET_GRID_ENTRY& aNet )
{
    const TOOL_ACTION& action = aNet.visible ? PCB_ACTIONS::showNetInRatsnest
                                             : PCB_ACTIONS::hideNetInRatsnest;

    m_frame->GetToolManager()->RunAction( action, aNet.code );
}


void NET_GRID_TABLE::updateNetColor( const NET_GRID_ENTRY& aNet )
{
    KIGFX::RENDER_SETTINGS*     rs = m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings();
    KIGFX::PCB_RENDER_SETTINGS* renderSettings = static_cast<KIGFX::PCB_RENDER_SETTINGS*>( rs );

    std::map<int, KIGFX::COLOR4D>& netColors  = renderSettings->GetNetColorMap();

    if( aNet.color != COLOR4D::UNSPECIFIED )
        netColors[aNet.code] = aNet.color;
    else
        netColors.erase( aNet.code );

    m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();
}


/// Template for object appearance settings
const APPEARANCE_CONTROLS::APPEARANCE_SETTING APPEARANCE_CONTROLS::s_objectSettings[] = {

#define RR  APPEARANCE_CONTROLS::APPEARANCE_SETTING   // Render Row abbreviation to reduce source width

    // clang-format off

    //        text                           id                            tooltip                opacity slider   visibility checkbox
    RR( _HKI( "Tracks" ),               LAYER_TRACKS,             _HKI( "Show tracks" ),              true ),
    RR( _HKI( "Vias" ),                 LAYER_VIAS,               _HKI( "Show all vias" ),            true ),
    RR( _HKI( "Pads" ),                 LAYER_PADS,               _HKI( "Show all pads" ),            true ),
    RR( _HKI( "Zones" ),                LAYER_ZONES,              _HKI( "Show copper zones" ),        true ),
    RR( _HKI( "Filled Shapes" ),        LAYER_FILLED_SHAPES,      _HKI( "Opacity of filled shapes" ), true,             false ),
    RR( _HKI( "Images" ),               LAYER_DRAW_BITMAPS,       _HKI( "Show user images" ),         true ),
    RR(),
    RR( _HKI( "Footprints Front" ),     LAYER_FOOTPRINTS_FR,      _HKI( "Show footprints that are on board's front" ) ),
    RR( _HKI( "Footprints Back" ),      LAYER_FOOTPRINTS_BK,      _HKI( "Show footprints that are on board's back" ) ),
    RR( _HKI( "Values" ),               LAYER_FP_VALUES,          _HKI( "Show footprint values" ) ),
    RR( _HKI( "References" ),           LAYER_FP_REFERENCES,      _HKI( "Show footprint references" ) ),
    RR( _HKI( "Footprint Text" ),       LAYER_FP_TEXT,            _HKI( "Show all footprint text" ) ),
    RR(),
    RR(),
    RR( _HKI( "Ratsnest" ),             LAYER_RATSNEST,           _HKI( "Show unconnected nets as a ratsnest") ),
    RR( _HKI( "DRC Warnings" ),         LAYER_DRC_WARNING,        _HKI( "DRC violations with a Warning severity" ) ),
    RR( _HKI( "DRC Errors" ),           LAYER_DRC_ERROR,          _HKI( "DRC violations with an Error severity" ) ),
    RR( _HKI( "DRC Exclusions" ),       LAYER_DRC_EXCLUSION,      _HKI( "DRC violations which have been individually excluded" ) ),
    RR( _HKI( "Anchors" ),              LAYER_ANCHOR,             _HKI( "Show footprint and text origins as a cross" ) ),
    RR( _HKI( "Points" ),               LAYER_POINTS,             _HKI( "Show explicit snap points as crosses" ) ),
    RR( _HKI( "Locked Item Shadow" ),   LAYER_LOCKED_ITEM_SHADOW, _HKI( "Show a shadow on locked items" ) ),
    RR( _HKI( "Colliding Courtyards" ), LAYER_CONFLICTS_SHADOW,   _HKI( "Show colliding footprint courtyards" ) ),
    RR( _HKI( "Board Area Shadow" ),    LAYER_BOARD_OUTLINE_AREA, _HKI( "Show board area shadow" ) ),
    RR( _HKI( "Drawing Sheet" ),        LAYER_DRAWINGSHEET,       _HKI( "Show drawing sheet borders and title block" ) ),
    RR( _HKI( "Grid" ),                 LAYER_GRID,               _HKI( "Show the (x,y) grid dots" ) )
    // clang-format on
};

/// These GAL layers are shown in the Objects tab in the footprint editor
static std::set<int> s_allowedInFpEditor =
        {
            LAYER_TRACKS,
            LAYER_VIAS,
            LAYER_PADS,
            LAYER_ZONES,
            LAYER_FILLED_SHAPES,
            LAYER_FP_VALUES,
            LAYER_FP_REFERENCES,
            LAYER_FP_TEXT,
            LAYER_DRAW_BITMAPS,
            LAYER_GRID,
            LAYER_POINTS,
        };

// These are the built-in layer presets that cannot be deleted

LAYER_PRESET APPEARANCE_CONTROLS::presetNoLayers( _HKI( "No Layers" ), LSET(), false );

LAYER_PRESET APPEARANCE_CONTROLS::presetAllLayers( _HKI( "All Layers" ),
        LSET::AllLayersMask(), false );

LAYER_PRESET APPEARANCE_CONTROLS::presetAllCopper( _HKI( "All Copper Layers" ),
        LSET( LSET::AllCuMask() ).set( Edge_Cuts ), false );

LAYER_PRESET APPEARANCE_CONTROLS::presetInnerCopper( _HKI( "Inner Copper Layers" ),
        LSET( LSET::InternalCuMask() ).set( Edge_Cuts ), false );

LAYER_PRESET APPEARANCE_CONTROLS::presetFront( _HKI( "Front Layers" ),
        LSET( LSET::FrontMask() ).set( Edge_Cuts ), false );

LAYER_PRESET APPEARANCE_CONTROLS::presetFrontAssembly( _HKI( "Front Assembly View" ),
        LSET( LSET::FrontAssembly() ).set( Edge_Cuts ), GAL_SET::DefaultVisible(), F_SilkS, false );

LAYER_PRESET APPEARANCE_CONTROLS::presetBack( _HKI( "Back Layers" ),
        LSET( LSET::BackMask() ).set( Edge_Cuts ), true );

LAYER_PRESET APPEARANCE_CONTROLS::presetBackAssembly( _HKI( "Back Assembly View" ),
        LSET( LSET::BackAssembly() ).set( Edge_Cuts ), GAL_SET::DefaultVisible(), B_SilkS, true );

// this one is only used to store the object visibility settings  of the last used
// built-in layer preset
LAYER_PRESET APPEARANCE_CONTROLS::m_lastBuiltinPreset;


APPEARANCE_CONTROLS::APPEARANCE_CONTROLS( PCB_BASE_FRAME* aParent, wxWindow* aFocusOwner, bool aFpEditorMode ) :
        APPEARANCE_CONTROLS_BASE( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxTAB_TRAVERSAL, wxEmptyString,
                                  aFpEditorMode || !aParent->Kiway().GetEmbeddedHost() ),
        m_frame( aParent ),
        m_focusOwner( aFocusOwner ),
        m_board( nullptr ),
        m_isFpEditor( aFpEditorMode ),
        m_currentPreset( nullptr ),
        m_lastSelectedUserPreset( nullptr ),
        m_layerContextMenu( nullptr ),
        m_togglingNetclassRatsnestVisibility( false )
{
    // Correct the min size from wxformbuilder not using fromdip
    LIXTEEN_PERF_SCOPE setupPerf( "board.appearance_setup" );
    SetMinSize( FromDIP( GetMinSize() ) );

    // We pregenerate the visibility bundles to reuse to reduce gdi exhaustion on windows
    // We can get a crazy amount of nets and netclasses
    m_visibleBitmapBundle = KiBitmapBundle( BITMAPS::visibility );
    m_notVisibileBitmapBundle = KiBitmapBundle( BITMAPS::visibility_off );

    int screenHeight   = wxSystemSettings::GetMetric( wxSYS_SCREEN_Y );
    m_iconProvider     = new ROW_ICON_PROVIDER( KIUI::c_IndicatorSizeDIP, this );
    m_pointSize        = wxSystemSettings::GetFont( wxSYS_DEFAULT_GUI_FONT ).GetPointSize();
    const LIXTEEN_UI_PALETTE& uiPal = LixteenGetActiveUiPalette();
    m_layerPanelColour              = uiPal.surfaceBg;
    SetBorders( true, false, false, false );

    m_layersOuterSizer = new wxBoxSizer( wxVERTICAL );
    m_windowLayers->SetSizer( m_layersOuterSizer );
    m_windowLayers->SetScrollRate( 0, 5 );
    // A hidden workbench dock still needs layer IDs, colours and presets,
    // but no native row controls. Populate the expanded groups on reveal.
    if( !m_isFpEditor && m_frame->Kiway().GetEmbeddedHost() )
    {
        m_windowLayers->Bind( wxEVT_IDLE, [this]( wxIdleEvent& event )
        {
            event.Skip();
            if( !m_board || IsBeingDeleted() || !m_windowLayers->IsShownOnScreen() )
                return;

            bool added = false;
            for( const auto& group : m_layerCategoryGroups )
            {
                if( group.bodySizer->IsEmpty() && !group.layers.empty()
                    && IsLayerCategoryExpanded( group.category ) )
                {
                    populateLayerRows( group );
                    added = true;
                }
            }
            if( added )
            {
                syncColorsAndVisibility();
                OnLayerChanged();
                m_windowLayers->Layout();
                m_windowLayers->FitInside();
                m_windowLayers->Refresh( false );
            }
        } );
    }
    m_windowLayers->Bind( wxEVT_SET_FOCUS, &APPEARANCE_CONTROLS::OnSetFocus, this );
    m_windowLayers->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );

    for( wxWindow* clipWin : { static_cast<wxWindow*>( this ),
                               static_cast<wxWindow*>( m_panelLayers ),
                               static_cast<wxWindow*>( m_windowLayers ),
                               static_cast<wxWindow*>( m_panelObjects ),
                               static_cast<wxWindow*>( m_windowObjects ),
                               static_cast<wxWindow*>( m_panelNets ),
                               static_cast<wxWindow*>( m_netclassScrolledWindow ) } )
    {
        if( clipWin )
            clipWin->SetWindowStyleFlag( clipWin->GetWindowStyleFlag() | wxCLIP_CHILDREN );
    }

    m_objectsOuterSizer = new wxBoxSizer( wxVERTICAL );
    m_windowObjects->SetSizer( m_objectsOuterSizer );
    m_windowObjects->SetScrollRate( 0, 5 );
    m_windowObjects->Bind( wxEVT_SET_FOCUS, &APPEARANCE_CONTROLS::OnSetFocus, this );

    m_rowFont = wxSystemSettings::GetFont( wxSYS_DEFAULT_GUI_FONT );
    m_rowFont.SetPointSize( std::max( 10, m_rowFont.GetPointSize() + 1 ) );

    wxFont infoFont = KIUI::GetInfoFont( this );
    m_staticTextNets->SetFont( m_rowFont );
    m_staticTextNetClasses->SetFont( m_rowFont );
    m_panelLayers->SetFont( m_rowFont );
    m_windowLayers->SetFont( m_rowFont );
    m_panelObjects->SetFont( m_rowFont );
    m_windowObjects->SetFont( m_rowFont );
    m_panelObjects->SetBackgroundColour( m_layerPanelColour );
    m_windowObjects->SetBackgroundColour( m_layerPanelColour );
    m_netclassScrolledWindow->SetFont( m_rowFont );
    m_presetsLabel->SetFont( infoFont );
    m_viewportsLabel->SetFont( infoFont );

    m_cbLayerPresets->SetToolTip( wxString::Format( _( "Save and restore layer visibility combinations.\n"
                                                       "Use %s+Tab to activate selector.\n"
                                                       "Successive Tabs while holding %s down will "
                                                       "cycle through presets in the popup." ),
                                                    KeyNameFromKeyCode( PRESET_SWITCH_KEY ),
                                                    KeyNameFromKeyCode( PRESET_SWITCH_KEY ) ) );

    m_cbViewports->SetToolTip( wxString::Format( _( "Save and restore view location and zoom.\n"
                                                    "Use %s+Tab to activate selector.\n"
                                                    "Successive Tabs while holding %s down will "
                                                    "cycle through viewports in the popup." ),
                                                 KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ),
                                                 KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ) ) );

    setupPerf.Mark( "style" );
    createControls();
    setupPerf.Mark( "options" );

    m_btnNetInspector->SetBitmap( KiBitmapBundle( BITMAPS::list_nets_16 ) );
    m_btnNetInspector->SetPadding( 2 );

    m_btnConfigureNetClasses->SetBitmap( KiBitmapBundle( BITMAPS::options_generic_16 ) );
    m_btnConfigureNetClasses->SetPadding( 2 );
    m_btnConfigureNetClasses->SetToolTip( wxString::FromUTF8( "打开板卡设置中的完整网络类规则表" ) );

    // Add direct "+ 新建网络类" button right beside the Netclasses gear icon
    if( wxSizer* ncHdrSizer = m_btnConfigureNetClasses->GetContainingSizer() )
    {
        m_netclassCountPill = new wxStaticText( m_panelNetclasses, wxID_ANY, wxS( "0" ) );
        m_netclassCountPill->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD ) );
        m_netclassCountPill->SetForegroundColour( uiPal.textSecondary );
        ncHdrSizer->Insert( 1, m_netclassCountPill, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        m_btnAddNetClass = new BITMAP_BUTTON( m_panelNetclasses, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0 );
        m_btnAddNetClass->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
        m_btnAddNetClass->SetPadding( 2 );
        m_btnAddNetClass->SetToolTip( wxString::FromUTF8( "在当前页面直接新建网络类" ) );
        m_btnAddNetClass->Bind( wxEVT_BUTTON,
                [this]( wxCommandEvent& )
                {
                    promptCreateNewNetclass();
                    passOnFocus();
                } );
        ncHdrSizer->Insert( 2, m_btnAddNetClass, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4 );
    }

    setupCompactFooterPresetsUi();
    setupPerf.Mark( "presets" );
    if( !m_isFpEditor && !m_frame->Kiway().GetEmbeddedHost() )
        setupModernNetsUi();

    LixteenRegisterFloatingOverlayDismisser(
            this,
            []( void* aTag )
            {
                if( auto* self = static_cast<APPEARANCE_CONTROLS*>( aTag ) )
                    self->dismissNetAutocompletePopup();
            } );

    // Replace cramped edge-hugging Win32 wxNotebook tabs with a clean Sequoia segmented switcher
    {
        while( m_notebook->GetPageCount() > 0 )
            m_notebook->RemovePage( 0 );
        m_notebook->Hide();
        m_sizerOuter->Show( m_notebook, false );

        std::vector<wxString> tabLabels = {
            wxString::FromUTF8( "图层" ),
            wxString::FromUTF8( "对象" ),
        };
        if( !m_isFpEditor )
            tabLabels.push_back( wxString::FromUTF8( "网络" ) );

        m_tabBar = new AppearanceSegmentedTabBar(
                this, std::move( tabLabels ),
                [this]( int aIdx )
                {
                    selectTabInternal( aIdx );
                    passOnFocus();
                } );
        m_tabBar->SetName( wxS( "LixteenAppearanceTabs" ) );

        m_pagesHost = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                   wxBORDER_NONE | wxCLIP_CHILDREN );
        m_pagesHost->SetBackgroundColour( m_layerPanelColour );
        auto* pagesSz = new wxBoxSizer( wxVERTICAL );
        m_panelLayers->Reparent( m_pagesHost );
        m_panelObjects->Reparent( m_pagesHost );
        pagesSz->Add( m_panelLayers, 1, wxEXPAND );
        pagesSz->Add( m_panelObjects, 1, wxEXPAND );
        if( !m_isFpEditor )
        {
            m_panelNetsAndClasses->Reparent( m_pagesHost );
            pagesSz->Add( m_panelNetsAndClasses, 1, wxEXPAND );
        }
        else
        {
            m_panelNetsAndClasses->Hide();
        }
        m_pagesHost->SetSizer( pagesSz );

        m_sizerOuter->Insert( 0, m_tabBar, 0, wxEXPAND );
        m_sizerOuter->Insert( 1, m_pagesHost, 1, wxEXPAND );
        selectTabInternal( 0 );
    }

    m_txtNetFilter->SetHint( _( "Filter nets" ) );

    if( screenHeight <= 900 && m_pointSize >= FromDIP( KIUI::c_IndicatorSizeDIP ) )
        m_pointSize = m_pointSize * 8 / 10;

    wxFont font = m_rowFont;
    m_notebook->SetFont( font );

    auto setHighContrastMode =
            [&]( HIGH_CONTRAST_MODE aMode )
            {
                PCB_DISPLAY_OPTIONS opts   = m_frame->GetDisplayOptions();
                opts.m_ContrastModeDisplay = aMode;

                m_frame->SetDisplayOptions( opts );
                passOnFocus();
            };

    m_rbHighContrastNormal->Bind( wxEVT_RADIOBUTTON,
            [=]( wxCommandEvent& aEvent )
            {
                setHighContrastMode( HIGH_CONTRAST_MODE::NORMAL );
            } );

    m_rbHighContrastDim->Bind( wxEVT_RADIOBUTTON,
            [=]( wxCommandEvent& aEvent )
            {
                setHighContrastMode( HIGH_CONTRAST_MODE::DIMMED );
            } );

    m_rbHighContrastOff->Bind( wxEVT_RADIOBUTTON,
            [=]( wxCommandEvent& aEvent )
            {
                setHighContrastMode( HIGH_CONTRAST_MODE::HIDDEN );
            } );

    m_cbLayerPresets->Bind( wxEVT_CHOICE, &APPEARANCE_CONTROLS::onLayerPresetChanged, this );

    m_btnNetInspector->Bind( wxEVT_BUTTON,
            [&]( wxCommandEvent& aEvent )
            {
                m_frame->GetToolManager()->RunAction( PCB_ACTIONS::showNetInspector );
            } );

    m_btnConfigureNetClasses->Bind( wxEVT_BUTTON,
            [&]( wxCommandEvent& aEvent )
            {
                // This panel should only be visible in the PCB_EDIT_FRAME anyway
                if( PCB_EDIT_FRAME* editframe = dynamic_cast<PCB_EDIT_FRAME*>( m_frame ) )
                    editframe->ShowBoardSetupDialog( _( "Net Classes" ) );

                // Ensure netclass toggles repaint at full enabled vibrancy immediately after modal closes
                if( m_netclassScrolledWindow )
                {
                    m_netclassScrolledWindow->Refresh( false );
                    CallAfter( [this]()
                    {
                        if( !IsBeingDeleted() && m_netclassScrolledWindow )
                            m_netclassScrolledWindow->Refresh( false );
                    } );
                }
                passOnFocus();
            } );

    m_cbFlipBoard->SetValue( m_frame->GetDisplayOptions().m_FlipBoardView );
    m_cbFlipBoard->Bind( wxEVT_CHECKBOX,
            [&]( wxCommandEvent& aEvent )
            {
                m_frame->GetToolManager()->RunAction( PCB_ACTIONS::flipBoard );
                syncLayerPresetSelection();
            } );

    setupPerf.Mark( "pages" );
    if( m_netsGrid )
    {
        m_toggleGridRenderer = new GRID_BITMAP_TOGGLE_RENDERER( m_visibleBitmapBundle,
                                                                m_notVisibileBitmapBundle );

        m_netsGrid->RegisterDataType( wxT( "bool" ), m_toggleGridRenderer, new wxGridCellBoolEditor );

        m_netsGrid->RegisterDataType( wxT( "COLOR4D" ),
                                      new GRID_CELL_COLOR_RENDERER( m_frame, SWATCH_SMALL ),
                                      new GRID_CELL_COLOR_SELECTOR( m_frame, m_netsGrid ) );

        m_netsTable = new NET_GRID_TABLE( m_frame, m_panelNets->GetBackgroundColour() );
        m_netsGrid->SetTable( m_netsTable, true );
        m_netsGrid->SetColLabelSize( 0 );

        m_netsGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
        m_netsGrid->SetSelectionForeground( m_netsGrid->GetDefaultCellTextColour() );
        m_netsGrid->SetSelectionBackground( m_panelNets->GetBackgroundColour() );

        const int cellPadding      = 6;
#ifdef __WXMAC__
        const int rowHeightPadding = 5;
#else
        const int rowHeightPadding = 3;
#endif

        wxSize size = ConvertDialogToPixels( SWATCH_SIZE_SMALL_DU );
        m_netsGrid->SetColSize( NET_GRID_TABLE::COL_COLOR, size.x + cellPadding );

        size = FromDIP( wxSize( 18, 18 ) );
        m_netsGrid->SetColSize( NET_GRID_TABLE::COL_VISIBILITY, size.x + cellPadding );

        m_netsGrid->SetDefaultCellFont( m_rowFont );
        m_netsGrid->SetDefaultRowSize( m_rowFont.GetPixelSize().y + FromDIP( rowHeightPadding * 2 ) );

        m_netsGrid->GetGridWindow()->Bind( wxEVT_MOTION, &APPEARANCE_CONTROLS::OnNetGridMouseEvent, this );

        // To handle middle click on color swatches
        m_netsGrid->GetGridWindow()->Bind( wxEVT_MIDDLE_UP, &APPEARANCE_CONTROLS::OnNetGridMouseEvent, this );

        m_netsGrid->ShowScrollbars( wxSHOW_SB_NEVER, wxSHOW_SB_DEFAULT );
    }
    else
    {
        m_embeddedNetsTable = std::make_unique<NET_GRID_TABLE>( m_frame, m_panelNets->GetBackgroundColour() );
        m_netsTable = m_embeddedNetsTable.get();
    }

    m_netclassScrolledWindow->ShowScrollbars( wxSHOW_SB_NEVER, wxSHOW_SB_DEFAULT );

    if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
    {
        if( cfg->m_AuiPanels.appearance_expand_layer_display )
            m_paneLayerDisplayOptions->Expand();

        if( m_paneNetDisplayOptions && cfg->m_AuiPanels.appearance_expand_net_display )
            m_paneNetDisplayOptions->Expand();
    }

    loadDefaultLayerPresets();
    rebuildLayerPresetsWidget( true );
    if( m_isFpEditor || !m_frame->Kiway().GetEmbeddedHost() )
        rebuildObjects();
    OnBoardChanged();

    // Grid visibility is loaded and set to the GAL before we are constructed
    SetObjectVisible( LAYER_GRID, m_frame->IsGridVisible() );

    Bind( wxEVT_COMMAND_MENU_SELECTED, &APPEARANCE_CONTROLS::OnLayerContextMenu, this,
          ID_CHANGE_COLOR, ID_LAST_VALUE );

    m_frame->Bind( EDA_LANG_CHANGED, &APPEARANCE_CONTROLS::OnLanguageChanged, this );
}


APPEARANCE_CONTROLS::~APPEARANCE_CONTROLS()
{
    if( m_alive )
        m_alive->store( false );

    LixteenUnregisterFloatingOverlayDismisser( this );

    if( m_netAutocompletePopup )
    {
        m_netAutocompletePopup->HidePopup();
        m_netAutocompletePopup->Destroy();
        m_netAutocompletePopup = nullptr;
    }

    if( m_frame )
        m_frame->Unbind( EDA_LANG_CHANGED, &APPEARANCE_CONTROLS::OnLanguageChanged, this );

    delete m_layerContextMenu;
    delete m_iconProvider;
}


void APPEARANCE_CONTROLS::createControls()
{
    int      hotkey;
    wxString msg;
    wxFont   infoFont = KIUI::GetInfoFont( this );

    // Create layer display options
    m_paneLayerDisplayOptions = new WX_COLLAPSIBLE_PANE( m_panelLayers, wxID_ANY,
                                                         _( "Layer Display Options" ) );
    m_paneLayerDisplayOptions->Collapse();
    m_paneLayerDisplayOptions->SetBackgroundColour( m_layerPanelColour );

    wxWindow* layerDisplayPane = m_paneLayerDisplayOptions->GetPane();

    wxBoxSizer* layerDisplayOptionsSizer;
    layerDisplayOptionsSizer = new wxBoxSizer( wxVERTICAL );

    hotkey = PCB_ACTIONS::highContrastModeCycle.GetHotKey();

    if( hotkey )
        msg = wxString::Format( _( "Inactive layers (%s):" ), KeyNameFromKeyCode( hotkey ) );
    else
        msg = _( "Inactive layers:" );

    m_inactiveLayersLabel = new wxStaticText( layerDisplayPane, wxID_ANY, msg );
    m_inactiveLayersLabel->SetFont( infoFont );
    m_inactiveLayersLabel->Wrap( -1 );
    layerDisplayOptionsSizer->Add( m_inactiveLayersLabel, 0, wxEXPAND | wxBOTTOM, 2 );

    wxBoxSizer* contrastModeSizer;
    contrastModeSizer = new wxBoxSizer( wxHORIZONTAL );

    m_rbHighContrastNormal = new KI_MAC_RADIOBUTTON( layerDisplayPane, wxID_ANY, _( "Normal" ),
                                                        wxDefaultPosition, wxDefaultSize, wxRB_GROUP );
    m_rbHighContrastNormal->SetFont( infoFont );
    m_rbHighContrastNormal->SetValue( true );
    m_rbHighContrastNormal->SetToolTip( _( "Inactive layers will be shown in full color" ) );

    contrastModeSizer->Add( m_rbHighContrastNormal, 0, wxRIGHT, 5 );
    contrastModeSizer->AddStretchSpacer();

    m_rbHighContrastDim = new KI_MAC_RADIOBUTTON( layerDisplayPane, wxID_ANY, _( "Dim" ) );
    m_rbHighContrastDim->SetFont( infoFont );
    m_rbHighContrastDim->SetToolTip( _( "Inactive layers will be dimmed" ) );

    contrastModeSizer->Add( m_rbHighContrastDim, 0, wxRIGHT, 5 );
    contrastModeSizer->AddStretchSpacer();

    m_rbHighContrastOff = new KI_MAC_RADIOBUTTON( layerDisplayPane, wxID_ANY, _( "Hide" ) );
    m_rbHighContrastOff->SetFont( infoFont );
    m_rbHighContrastOff->SetToolTip( _( "Inactive layers will be hidden" ) );

    contrastModeSizer->Add( m_rbHighContrastOff, 0, 0, 5 );
    contrastModeSizer->AddStretchSpacer();

    layerDisplayOptionsSizer->Add( contrastModeSizer, 0, wxEXPAND, 5 );

    m_layerDisplaySeparator = new wxStaticLine( layerDisplayPane, wxID_ANY, wxDefaultPosition,
                                                wxDefaultSize, wxLI_HORIZONTAL );
    layerDisplayOptionsSizer->Add( m_layerDisplaySeparator, 0, wxEXPAND | wxTOP, 4 );

    m_cbFlipBoard = new KI_MAC_CHECKBOX( layerDisplayPane, wxID_ANY, _( "Flip board view" ) );
    m_cbFlipBoard->SetFont( infoFont );
    layerDisplayOptionsSizer->Add( m_cbFlipBoard, 0, wxTOP | wxBOTTOM, 3 );

    layerDisplayPane->SetSizer( layerDisplayOptionsSizer );
    layerDisplayPane->Layout();
    layerDisplayOptionsSizer->Fit( layerDisplayPane );

    m_panelLayersSizer->Add( m_paneLayerDisplayOptions, 0, wxEXPAND | wxTOP | wxLEFT | wxRIGHT, 5 );

    m_paneLayerDisplayOptions->Bind( WX_COLLAPSIBLE_PANE_CHANGED,
                                     [&]( wxCommandEvent& aEvent )
                                     {
                                         Freeze();
                                         m_panelLayers->Fit();
                                         m_sizerOuter->Layout();
                                         Thaw();
                                     } );

    if( m_isFpEditor || !m_frame->Kiway().GetEmbeddedHost() )
        createNetDisplayOptions();
}


void APPEARANCE_CONTROLS::createNetDisplayOptions()
{

    m_paneNetDisplayOptions = new WX_COLLAPSIBLE_PANE( m_panelNetsAndClasses, wxID_ANY,
                                                       _( "Net Display Options" ) );
    m_paneNetDisplayOptions->Collapse();
    m_paneNetDisplayOptions->SetBackgroundColour( m_layerPanelColour );

    wxWindow*   netDisplayPane         = m_paneNetDisplayOptions->GetPane();
    netDisplayPane->SetBackgroundColour( m_layerPanelColour );
    wxBoxSizer* netDisplayOptionsSizer = new wxBoxSizer( wxVERTICAL );

    // Keep legacy radio controls hidden & synced for full state compatibility
    m_rbNetColorAll = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "All" ), wxDefaultPosition,
                                              wxDefaultSize, wxRB_GROUP );
    m_rbNetColorRatsnest = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "Ratsnest" ) );
    m_rbNetColorOff      = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "None" ) );
    m_rbNetColorRatsnest->SetValue( true );
    m_rbNetColorAll->Hide();
    m_rbNetColorRatsnest->Hide();
    m_rbNetColorOff->Hide();

    m_rbRatsnestAllLayers = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "All" ),
                                                    wxDefaultPosition, wxDefaultSize, wxRB_GROUP );
    m_rbRatsnestVisLayers = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "Visible layers" ) );
    m_rbRatsnestNone      = new KI_MAC_RADIOBUTTON( netDisplayPane, wxID_ANY, _( "None" ) );
    m_rbRatsnestAllLayers->SetValue( true );
    m_rbRatsnestAllLayers->Hide();
    m_rbRatsnestVisLayers->Hide();
    m_rbRatsnestNone->Hide();

    //// Row 1: Net color mode
    auto* netColorRow = new wxBoxSizer( wxHORIZONTAL );
    m_txtNetDisplayTitle = new wxStaticText( netDisplayPane, wxID_ANY, wxString::FromUTF8( "网络颜色" ) );
    m_txtNetDisplayTitle->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    m_txtNetDisplayTitle->SetMinSize( FromDIP( wxSize( 52, -1 ) ) );
    m_txtNetDisplayTitle->SetToolTip( wxString::FromUTF8( "选择何时在画布上显示网络与网络类的自定义颜色" ) );

    m_segNetColorMode = new LixteenMiniSegmentedControl(
            netDisplayPane,
            { wxString::FromUTF8( "所有" ), wxString::FromUTF8( "飞线" ), wxString::FromUTF8( "无" ) },
            [this]( int aIdx ) { applyNetColorModeIndex( aIdx ); } );
    m_segNetColorMode->SetSelectedIndex( 1, false );
    m_segNetColorMode->SetToolTip( wxString::FromUTF8( "所有：全部铜皮与飞线均着色 · 飞线：仅飞线着色 · 无：不显示网络自定义色" ) );

    netColorRow->Add( m_txtNetDisplayTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    netColorRow->Add( m_segNetColorMode, 1, wxALIGN_CENTER_VERTICAL );
    netDisplayOptionsSizer->Add( netColorRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 5 ) );

    //// Row 2: Ratsnest display mode
    auto* ratsnestRow = new wxBoxSizer( wxHORIZONTAL );
    m_txtRatsnestVisibility = new wxStaticText( netDisplayPane, wxID_ANY, wxString::FromUTF8( "飞线显示" ) );
    m_txtRatsnestVisibility->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    m_txtRatsnestVisibility->SetMinSize( FromDIP( wxSize( 52, -1 ) ) );
    m_txtRatsnestVisibility->SetToolTip( wxString::FromUTF8( "控制飞线的显示范围" ) );

    m_segRatsnestMode = new LixteenMiniSegmentedControl(
            netDisplayPane,
            { wxString::FromUTF8( "所有" ), wxString::FromUTF8( "可见层" ), wxString::FromUTF8( "无" ) },
            [this]( int aIdx ) { applyRatsnestModeIndex( aIdx ); } );
    m_segRatsnestMode->SetSelectedIndex( 0, false );
    m_segRatsnestMode->SetToolTip( wxString::FromUTF8( "所有：显示全部飞线 · 可见层：仅显示可见层的飞线 · 无：隐藏全部飞线" ) );

    ratsnestRow->Add( m_txtRatsnestVisibility, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    ratsnestRow->Add( m_segRatsnestMode, 1, wxALIGN_CENTER_VERTICAL );
    netDisplayOptionsSizer->Add( ratsnestRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 4 ) );

    netDisplayPane->SetSizer( netDisplayOptionsSizer );
    netDisplayPane->Layout();
    netDisplayOptionsSizer->Fit( netDisplayPane );

    m_netsTabOuterSizer->Add( m_paneNetDisplayOptions, 0, wxEXPAND | wxTOP | wxLEFT | wxRIGHT, FromDIP( 6 ) );

    m_paneNetDisplayOptions->Bind( WX_COLLAPSIBLE_PANE_CHANGED,
                                   [&]( wxCommandEvent& aEvent )
                                   {
                                       Freeze();
                                       m_panelNetsAndClasses->Fit();
                                       m_sizerOuter->Layout();
                                       passOnFocus();
                                       Thaw();
                                   } );

    m_rbNetColorAll->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onNetColorMode, this );
    m_rbNetColorOff->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onNetColorMode, this );
    m_rbNetColorRatsnest->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onNetColorMode, this );

    m_rbRatsnestAllLayers->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onRatsnestMode, this );
    m_rbRatsnestVisLayers->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onRatsnestMode, this );
    m_rbRatsnestNone->Bind( wxEVT_RADIOBUTTON, &APPEARANCE_CONTROLS::onRatsnestMode, this );
}


wxSize APPEARANCE_CONTROLS::GetBestSize() const
{
    DPI_SCALING_COMMON dpi( nullptr, m_frame );
    wxSize      size( 220 * dpi.GetScaleFactor(), 480 * dpi.GetScaleFactor() );
    return size;
}


bool APPEARANCE_CONTROLS::IsLayerOptionsExpanded()
{
    return m_paneLayerDisplayOptions->IsExpanded();
}


bool APPEARANCE_CONTROLS::IsNetOptionsExpanded()
{
    if( m_paneNetDisplayOptions )
        return m_paneNetDisplayOptions->IsExpanded();

    const auto* cfg = m_frame->GetPcbNewSettings();
    return cfg && cfg->m_AuiPanels.appearance_expand_net_display;
}


void APPEARANCE_CONTROLS::OnNotebookPageChanged( wxNotebookEvent& aEvent )
{
    // Work around wxMac issue where the notebook pages are blank
#ifdef __WXMAC__
    int page = aEvent.GetSelection();

    if( page >= 0 )
        m_notebook->ChangeSelection( static_cast<unsigned>( page ) );
#endif

#ifndef __WXMSW__
    // Because wxWidgets is broken and will send click events to children of the collapsible
    // panes even if they are collapsed without this
    Freeze();
    m_panelLayers->Fit();
    m_panelNetsAndClasses->Fit();
    m_sizerOuter->Layout();
    Thaw();
#endif

    Bind( wxEVT_IDLE, &APPEARANCE_CONTROLS::idleFocusHandler, this );
}


void APPEARANCE_CONTROLS::idleFocusHandler( wxIdleEvent& aEvent )
{
    passOnFocus();
    Unbind( wxEVT_IDLE, &APPEARANCE_CONTROLS::idleFocusHandler, this );
}


void APPEARANCE_CONTROLS::OnSetFocus( wxFocusEvent& aEvent )
{
    if( ( m_netSearchCtrl && m_netSearchCtrl->HasFocus() )
        || ( m_netListView && m_netListView->HasFocus() ) )
    {
        aEvent.Skip();
        return;
    }

#ifdef __WXMSW__
    // In wxMSW, buttons won't process events unless they have focus, so we'll let it take the
    // focus and give it back to the parent in the button event handler.
    if( wxBitmapButton* btn = dynamic_cast<wxBitmapButton*>( aEvent.GetEventObject() ) )
    {
        wxCommandEvent evt( wxEVT_BUTTON );
        wxPostEvent( btn, evt );
    }
#endif

    passOnFocus();
    aEvent.Skip();
}


void APPEARANCE_CONTROLS::OnSize( wxSizeEvent& aEvent )
{
    aEvent.Skip();
}


void APPEARANCE_CONTROLS::OnNetGridClick( wxGridEvent& event )
{
    int row = event.GetRow();
    int col = event.GetCol();

    switch( col )
    {
    case NET_GRID_TABLE::COL_VISIBILITY:
        m_netsTable->SetValueAsBool( row, col, !m_netsTable->GetValueAsBool( row, col ) );
        m_netsGrid->ForceRefresh();
        break;

    default:
        break;
    }
}


void APPEARANCE_CONTROLS::OnNetGridDoubleClick( wxGridEvent& event )
{
    int row = event.GetRow();
    int col = event.GetCol();

    switch( col )
    {
    case NET_GRID_TABLE::COL_COLOR:
    {
        wxGridCellEditor* editor = m_netsGrid->GetCellEditor( row, col );

        if( editor )
        {
            editor->BeginEdit( row, col, m_netsGrid );
            editor->DecRef();
        }

        break;
    }

    default:
        break;
    }
}


void APPEARANCE_CONTROLS::OnNetGridRightClick( wxGridEvent& event )
{
    m_netsGrid->SelectRow( event.GetRow() );

    wxString netName = UnescapeString( m_netsGrid->GetCellValue( event.GetRow(),
                                                                 NET_GRID_TABLE::COL_LABEL ) );
    wxMenu menu;

    menu.Append( new wxMenuItem( &menu, ID_SET_NET_COLOR, _( "Set Net Color" ), wxEmptyString,
                                 wxITEM_NORMAL ) );
    menu.Append( new wxMenuItem( &menu, ID_CLEAR_NET_COLOR, _( "Clear Net Color" ), wxEmptyString,
                                 wxITEM_NORMAL ) );

    menu.AppendSeparator();

    menu.Append( new wxMenuItem( &menu, ID_HIGHLIGHT_NET,
                                 wxString::Format( _( "Highlight %s" ), netName ), wxEmptyString,
                                 wxITEM_NORMAL ) );
    menu.Append( new wxMenuItem( &menu, ID_SELECT_NET,
                                 wxString::Format( _( "Select Tracks and Vias in %s" ), netName ),
                                 wxEmptyString, wxITEM_NORMAL ) );
    menu.Append( new wxMenuItem( &menu, ID_DESELECT_NET,
                                 wxString::Format( _( "Unselect Tracks and Vias in %s" ), netName ),
                                 wxEmptyString, wxITEM_NORMAL ) );

    menu.AppendSeparator();

    menu.Append( new wxMenuItem( &menu, ID_SHOW_ALL_NETS, _( "Show All Nets" ), wxEmptyString,
                                 wxITEM_NORMAL ) );
    menu.Append( new wxMenuItem( &menu, ID_HIDE_OTHER_NETS, _( "Hide All Other Nets" ),
                                 wxEmptyString, wxITEM_NORMAL ) );

    menu.Bind( wxEVT_COMMAND_MENU_SELECTED, &APPEARANCE_CONTROLS::onNetContextMenu, this );

    PopupMenu( &menu );
}


void APPEARANCE_CONTROLS::OnNetGridMouseEvent( wxMouseEvent& aEvent )
{
    wxPoint pos = m_netsGrid->CalcUnscrolledPosition( aEvent.GetPosition() );
    wxGridCellCoords cell = m_netsGrid->XYToCell( pos );

    if( aEvent.Moving() || aEvent.Entering() )
    {
        aEvent.Skip();

        if( !cell )
        {
            m_netsGrid->GetGridWindow()->UnsetToolTip();
            return;
        }

        if( cell == m_hoveredCell )
            return;

        m_hoveredCell = cell;

        NET_GRID_ENTRY& net = m_netsTable->GetEntry( cell.GetRow() );

        wxString name = net.name;
        wxString showOrHide = net.visible ? _( "Click to hide ratsnest for %s" )
                                          : _( "Click to show ratsnest for %s" );
        wxString tip;

        if( cell.GetCol() == NET_GRID_TABLE::COL_VISIBILITY )
            tip.Printf( showOrHide, name );
        else if( cell.GetCol() == NET_GRID_TABLE::COL_COLOR )
            tip = wxString::FromUTF8( "网络自定义着色（灰白格 = 未着色/跟随默认）：双击或中键设置高亮色，右键清除" );

        m_netsGrid->GetGridWindow()->SetToolTip( tip );
    }
    else if( aEvent.Leaving() )
    {
        m_netsGrid->UnsetToolTip();
        aEvent.Skip();
    }
    else if( aEvent.Dragging() )
    {
        // not allowed
        CallAfter( [this]()
                   {
                       m_netsGrid->ClearSelection();
                   } );
    }
    else if( aEvent.ButtonUp( wxMOUSE_BTN_MIDDLE ) && !!cell )
    {
        int row = cell.GetRow();
        int col = cell.GetCol();

        if( col == NET_GRID_TABLE::COL_COLOR )
        {
            wxGridCellEditor* editor = m_netsGrid->GetCellEditor( row, col );

            if( editor )
            {
                editor->BeginEdit( row, col, m_netsGrid );
                editor->DecRef();
            }
        }

        aEvent.Skip();
    }
    else
    {
        aEvent.Skip();
    }
}


void APPEARANCE_CONTROLS::OnLanguageChanged( wxCommandEvent& aEvent )
{
    if( auto* tb = dynamic_cast<AppearanceSegmentedTabBar*>( m_tabBar ) )
    {
        std::vector<wxString> lbls = {
            wxString::FromUTF8( "图层" ),
            wxString::FromUTF8( "对象" ),
        };
        if( !m_isFpEditor )
            lbls.push_back( wxString::FromUTF8( "网络" ) );
        tb->SetLabels( std::move( lbls ) );
    }

    if( m_netsGrid )
        m_netsGrid->ClearSelection();

    Freeze();
    rebuildLayers();
    rebuildLayerPresetsWidget( false );
    rebuildViewportsWidget();
    if( !m_objectSettings.empty() )
        rebuildObjects();
    rebuildNets();

    syncColorsAndVisibility();
    syncObjectSettings();
    syncLayerPresetSelection();

    UpdateDisplayOptions();

    Thaw();
    Refresh();

    aEvent.Skip();
}

void APPEARANCE_CONTROLS::CommonSettingsChanged( int aFlags )
{
    if( aFlags & HOTKEYS_CHANGED )
        rebuildLayers();
}

void APPEARANCE_CONTROLS::OnBoardChanged()
{
    LIXTEEN_PERF_SCOPE perf( "board.appearance" );
    if( !m_frame->GetBoard() )
        return;

    if( m_netsGrid )
        m_netsGrid->ClearSelection();
    m_activeNetclassFilter.clear();
    if( m_netListView )
        m_netListView->ClearSelection();

    const bool initial = !m_board;
    m_board = m_frame->GetBoard();
    // A parked editor temporarily owns a projectless, unnamed board. Its
    // controls are not presented to the user. Keep the listener valid, but
    // wait for the destination model before rebuilding the native rows.
    if( !m_isFpEditor && m_frame->Kiway().GetEmbeddedHost()
        && m_board->GetFileName().empty() && ( initial || !m_board->GetProject() ) )
    {
        m_board->AddListener( this );
        return;
    }

    // The workbench already owns the switch transaction. wxMSW Freeze/Thaw
    // recursively visits hundreds of windows even when the rows are reused.
    const bool freeze = !m_frame->Kiway().GetEmbeddedHost() && IsShownOnScreen() && !IsFrozen();
    if( freeze )
        Freeze();
    // Row events capture the frame and layer ID, never the outgoing BOARD. Always
    // rebind listeners and refresh colours, visibility, presets and nets below.
    rebuildLayers( true );
    perf.Mark( "layers" );
    syncColorsAndVisibility();
    syncObjectSettings();
    perf.Mark( "visibility" );
    rebuildNets();
    perf.Mark( "nets" );
    rebuildLayerPresetsWidget( true );
    syncLayerPresetSelection();
    rebuildViewportsWidget();

    UpdateDisplayOptions();

    m_board->AddListener( this );
    if( freeze )
        Thaw();
    Refresh();
}


void APPEARANCE_CONTROLS::OnBoardNetSettingsChanged( BOARD& aBoard )
{
    handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnNetVisibilityChanged( int aNetCode, bool aVisibility )
{
    if( m_togglingNetclassRatsnestVisibility )
        return;

    int row = m_netsTable->GetRowByNetcode( aNetCode );

    if( row >= 0 )
    {
        m_netsTable->SetValueAsBool( row, NET_GRID_TABLE::COL_VISIBILITY, aVisibility );
        if( m_netsGrid )
            m_netsGrid->ForceRefresh();
    }

    if( m_netListView )
        m_netListView->UpdateNetVisibility( aNetCode, aVisibility );
}


bool APPEARANCE_CONTROLS::doesBoardItemNeedRebuild( BOARD_ITEM* aBoardItem )
{
    return aBoardItem->Type() == PCB_NETINFO_T;
}


bool APPEARANCE_CONTROLS::doesBoardItemNeedRebuild( std::vector<BOARD_ITEM*>& aBoardItems )
{
    bool rebuild = std::any_of( aBoardItems.begin(), aBoardItems.end(),
                                []( const BOARD_ITEM* a )
                                {
                                    return a->Type() == PCB_NETINFO_T;
                                } );

    return rebuild;
}


void APPEARANCE_CONTROLS::OnBoardItemAdded( BOARD& aBoard, BOARD_ITEM* aItem )
{
    if( doesBoardItemNeedRebuild( aItem ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardItemsAdded( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    if( doesBoardItemNeedRebuild( aItems ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardItemRemoved( BOARD& aBoard, BOARD_ITEM* aItem )
{
    if( doesBoardItemNeedRebuild( aItem ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardItemsRemoved( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    if( doesBoardItemNeedRebuild( aItems ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardItemChanged( BOARD& aBoard, BOARD_ITEM* aItem )
{
    if( doesBoardItemNeedRebuild( aItem ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardItemsChanged( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems )
{
    if( doesBoardItemNeedRebuild( aItems ) )
        handleBoardItemsChanged();
}


void APPEARANCE_CONTROLS::OnBoardCompositeUpdate( BOARD&                    aBoard,
                                                  std::vector<BOARD_ITEM*>& aAddedItems,
                                                  std::vector<BOARD_ITEM*>& aRemovedItems,
                                                  std::vector<BOARD_ITEM*>& aChangedItems )
{
    if( doesBoardItemNeedRebuild( aAddedItems ) || doesBoardItemNeedRebuild( aRemovedItems )
        || doesBoardItemNeedRebuild( aChangedItems ) )
    {
        handleBoardItemsChanged();
    }
}


void APPEARANCE_CONTROLS::handleBoardItemsChanged()
{
    if( !m_frame->GetBoard() )
        return;

    if( m_netsGrid )
        m_netsGrid->ClearSelection();
    if( !m_netListView && !m_netsGrid )
    {
        rebuildNets();
        return;
    }

    Freeze();
    rebuildNets();
    Thaw();
}


void APPEARANCE_CONTROLS::OnColorThemeChanged()
{
    if( !m_frame->GetBoard() )
        return;

    syncColorsAndVisibility();
    syncObjectSettings();
}


void APPEARANCE_CONTROLS::OnDarkModeToggle()
{
    const LIXTEEN_UI_PALETTE& uiPal = LixteenGetActiveUiPalette();
    m_layerPanelColour              = uiPal.surfaceBg;
    const wxColour rowFg            = uiPal.textPrimary;
    const wxColour disabledFg       = uiPal.textSecondary;

    if( m_tabBar )
        m_tabBar->Refresh( false );
    if( m_pagesHost )
        m_pagesHost->SetBackgroundColour( m_layerPanelColour );
    m_windowLayers->SetBackgroundColour( m_layerPanelColour );

    for( const LAYER_CATEGORY_GROUP& group : m_layerCategoryGroups )
    {
        if( group.headerPanel )
        {
            group.headerPanel->SetBackgroundColour( m_layerPanelColour );
            group.headerPanel->Refresh();
        }
        if( group.bodyPanel )
        {
            group.bodyPanel->SetBackgroundColour( m_layerPanelColour );
            group.bodyPanel->Refresh();
        }
    }

    for( const std::unique_ptr<APPEARANCE_SETTING>& setting : m_layerSettings )
    {
        if( setting->ctl_panel )
            setting->ctl_panel->SetBackgroundColour( m_layerPanelColour );
        if( setting->ctl_text )
        {
            const bool en = isLayerEnabled( ToLAYER_ID( setting->id ) );
            setting->ctl_text->SetForegroundColour( en ? rowFg : disabledFg );
        }
        if( setting->ctl_color )
            setting->ctl_color->OnDarkModeToggle();
        if( setting->ctl_visibility )
        {
            setting->ctl_visibility->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_visibility->Refresh();
        }
    }

    m_panelObjects->SetBackgroundColour( m_layerPanelColour );
    m_windowObjects->SetBackgroundColour( m_layerPanelColour );

    for( wxPanel* hdr : m_objectCategoryHeaders )
    {
        if( hdr )
        {
            hdr->SetBackgroundColour( m_layerPanelColour );
            hdr->Refresh();
        }
    }

    for( const std::unique_ptr<APPEARANCE_SETTING>& setting : m_objectSettings )
    {
        if( setting->ctl_panel )
        {
            setting->ctl_panel->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_panel->Refresh();
        }
        if( setting->ctl_text )
        {
            setting->ctl_text->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_text->SetForegroundColour( rowFg );
            setting->ctl_text->Refresh();
        }
        if( setting->ctl_color )
            setting->ctl_color->OnDarkModeToggle();
        if( setting->ctl_visibility )
        {
            setting->ctl_visibility->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_visibility->Refresh();
        }
        if( setting->ctl_opacity )
        {
            setting->ctl_opacity->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_opacity->Refresh();
        }
        if( setting->ctl_opacity_pct )
        {
            setting->ctl_opacity_pct->SetBackgroundColour( m_layerPanelColour );
            setting->ctl_opacity_pct->SetForegroundColour( rowFg );
            setting->ctl_opacity_pct->Refresh();
        }
    }

    applyOpacityActionsTheme( rowFg );

    if( m_netsTable )
        m_netsTable->ApplyThemeColors( m_layerPanelColour, rowFg );

    if( m_netsGrid )
    {
        m_netsGrid->SetDefaultCellBackgroundColour( m_layerPanelColour );
        m_netsGrid->SetDefaultCellTextColour( rowFg );
        m_netsGrid->SetSelectionForeground( rowFg );
        m_netsGrid->SetSelectionBackground( m_layerPanelColour );
        m_netsGrid->RegisterDataType( wxT( "COLOR4D" ),
                                      new GRID_CELL_COLOR_RENDERER( m_frame, SWATCH_SMALL ),
                                      new GRID_CELL_COLOR_SELECTOR( m_frame, m_netsGrid ) );
        m_netsGrid->ForceRefresh();
    }

    for( const std::pair<const wxString, APPEARANCE_SETTING*>& pair : m_netclassSettingsMap )
    {
        if( !pair.second )
            continue;
        const bool     activeFilter = ( !m_activeNetclassFilter.IsEmpty() && m_activeNetclassFilter == pair.first );
        const wxColour rowBg        = activeFilter ? uiPal.accentBlueSoftBg : m_layerPanelColour;
        if( pair.second->ctl_panel )
        {
            pair.second->ctl_panel->SetBackgroundColour( rowBg );
            pair.second->ctl_panel->Refresh( false );
        }
        if( pair.second->ctl_text )
            pair.second->ctl_text->SetForegroundColour( activeFilter ? uiPal.accentBlueSoftFg : rowFg );
        if( pair.second->ctl_count )
        {
            pair.second->ctl_count->SetForegroundColour( uiPal.textSecondary );
            pair.second->ctl_count->SetBackgroundColour( rowBg );
            pair.second->ctl_count->Refresh( false );
        }
        if( pair.second->ctl_color )
            pair.second->ctl_color->OnDarkModeToggle();
        if( pair.second->ctl_dot_swatch )
            pair.second->ctl_dot_swatch->SetSurfaceBg( rowBg );
        if( pair.second->ctl_visibility )
        {
            pair.second->ctl_visibility->SetBackgroundColour( rowBg );
            pair.second->ctl_visibility->Refresh();
        }
    }

    updateModernNetsTheme();

    syncLayerCategoryHeaders();
    OnLayerChanged();       // Update selected highlighting
}


void APPEARANCE_CONTROLS::OnLayerChanged()
{
    const bool layerDark = ( 0.299 * m_layerPanelColour.Red() + 0.587 * m_layerPanelColour.Green() + 0.114 * m_layerPanelColour.Blue() ) < 128.0;
    const wxColour activeRowBg = layerDark ? wxColour( 38, 46, 62 ) : wxColour( 235, 243, 255 );

    for( const std::unique_ptr<APPEARANCE_SETTING>& setting : m_layerSettings )
    {
        if( setting->ctl_panel )
            setting->ctl_panel->SetBackgroundColour( m_layerPanelColour );
        if( setting->ctl_visibility )
            setting->ctl_visibility->SetBackgroundColour( m_layerPanelColour );
        if( setting->ctl_indicator )
            setting->ctl_indicator->SetIndicatorState( ROW_ICON_PROVIDER::STATE::OFF );
    }

    PCB_LAYER_ID current = m_frame->GetActiveLayer();

    if( !m_layerSettingsMap.count( current ) )
    {
        if( !m_layerSettingsMap.count( F_Cu ) )
            return;
        current = F_Cu;
    }

    const LAYER_CATEGORY activeCat = IsCopperLayer( current ) ? LAYER_CATEGORY::COPPER
                                                              : ClassifyNonCuLayer( current );
    if( !IsLayerCategoryExpanded( activeCat ) )
        SetLayerCategoryExpanded( activeCat, true );

    APPEARANCE_SETTING* newSetting = m_layerSettingsMap[ current ];

    if( newSetting && newSetting->ctl_panel )
    {
        newSetting->ctl_panel->SetBackgroundColour( activeRowBg );
        if( newSetting->ctl_visibility )
            newSetting->ctl_visibility->SetBackgroundColour( activeRowBg );
    }
    if( newSetting && newSetting->ctl_indicator )
        newSetting->ctl_indicator->SetIndicatorState( ROW_ICON_PROVIDER::STATE::ON );

    Refresh();
}


void APPEARANCE_CONTROLS::SetLayerVisible( int aLayer, bool isVisible )
{
    LSET         visible = getVisibleLayers();
    PCB_LAYER_ID layer   = ToLAYER_ID( aLayer );

    if( visible.test( layer ) == isVisible )
        return;

    visible.set( layer, isVisible );
    setVisibleLayers( visible );

    m_frame->GetCanvas()->GetView()->SetLayerVisible( layer, isVisible );

    syncColorsAndVisibility();
}


void APPEARANCE_CONTROLS::SetObjectVisible( GAL_LAYER_ID aLayer, bool isVisible )
{
    if( m_objectSettingsMap.count( aLayer ) )
    {
        APPEARANCE_SETTING* setting = m_objectSettingsMap.at( aLayer );

        if( setting->can_control_visibility )
            setting->ctl_visibility->SetValue( isVisible );
    }

    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    board->SetElementVisibility( aLayer, isVisible );

    m_frame->Update3DView( true, m_frame->GetPcbNewSettings()->m_Display.m_Live3DRefresh );

    m_frame->GetCanvas()->GetView()->SetLayerVisible( aLayer, isVisible );
    m_frame->GetCanvas()->Refresh();
}


void APPEARANCE_CONTROLS::setVisibleLayers( const LSET& aLayers )
{
    KIGFX::VIEW* view = m_frame->GetCanvas()->GetView();

    if( m_isFpEditor )
    {
        for( PCB_LAYER_ID layer : LSET::AllLayersMask().Seq() )
            view->SetLayerVisible( layer, aLayers.Contains( layer ) );
    }
    else if( BOARD* board = m_frame->GetBoard() )
    {
        board->SetVisibleLayers( aLayers );

        // Note: KIGFX::REPAINT isn't enough for things that go from invisible to visible as
        // they won't be found in the view layer's itemset for repainting.
        view->UpdateAllItemsConditionally( KIGFX::ALL,
                [board]( KIGFX::VIEW_ITEM* aItem ) -> bool
                {
                    // Items rendered to composite layers (such as LAYER_PAD_TH) must be redrawn
                    // whether they're optionally flashed or not (as the layer being hidden/shown
                    // might be the last layer the item is visible on).
                    // Also refresh board outline shadow so turning all layers off leaves a clean blank canvas.
                    return dynamic_cast<PCB_VIA*>( aItem ) || dynamic_cast<PAD*>( aItem )
                           || ( aItem && aItem == board->BoardOutline() );
                } );

        m_frame->Update3DView( true, m_frame->GetPcbNewSettings()->m_Display.m_Live3DRefresh );
    }
}


bool APPEARANCE_CONTROLS::isLayerEnabled( PCB_LAYER_ID aLayer ) const
{
    // This used to be used for disabling some layers in the footprint editor, but
    // now all layers are enabled in the footprint editor.
    // But this function is the place to add logic if you do need to grey out a layer
    // from the appearance panel for some reason.
    return true;
}


void APPEARANCE_CONTROLS::setVisibleObjects( GAL_SET aLayers )
{
    KIGFX::VIEW* view = m_frame->GetCanvas()->GetView();

    if( m_isFpEditor )
    {
        for( size_t i = 0; i < GAL_LAYER_INDEX( LAYER_ZONE_START ); i++ )
            view->SetLayerVisible( GAL_LAYER_ID_START + GAL_LAYER_ID( i ), aLayers.test( i ) );
    }
    else
    {
        // Ratsnest visibility is controlled by the ratsnest option, and not by the preset
        if( m_frame->IsType( FRAME_PCB_EDITOR ) )
            aLayers.set( LAYER_RATSNEST, m_frame->GetPcbNewSettings()->m_Display.m_ShowGlobalRatsnest );

        BOARD* board = m_frame->GetBoard();

        if( !board )
            return;

        m_frame->SetGridVisibility( aLayers.test( LAYER_GRID - GAL_LAYER_ID_START ) );
        board->SetVisibleElements( aLayers );

        // Update VIEW layer visibility to stay in sync with board settings
        for( size_t i = 0; i < GAL_LAYER_INDEX( LAYER_ZONE_START ) && i < aLayers.size(); i++ )
        {
            // Warning: all GAL layers are not handled by the apparence panel (i.e. LAYER_SELECT_OVERLAY)
            // but only some, only set visiblity if the layer is handled by the APPEARANCE_CONTROLS
            GAL_LAYER_ID gal_ly = GAL_LAYER_ID( i ) + GAL_LAYER_ID_START;

            if( gal_ly == LAYER_RATSNEST )
                continue;

            for( const APPEARANCE_SETTING& s_setting : s_objectSettings )
            {
                // See if this gal layer is handled
                if( s_setting.id == gal_ly )
                {
                    view->SetLayerVisible( gal_ly, aLayers.test( i ) );
                    break;
                }
            }
        }

        m_frame->Update3DView( true, m_frame->GetPcbNewSettings()->m_Display.m_Live3DRefresh );
    }
}


LSET APPEARANCE_CONTROLS::getVisibleLayers()
{
    if( m_isFpEditor )
    {
        KIGFX::VIEW* view = m_frame->GetCanvas()->GetView();
        LSET set;

        for( PCB_LAYER_ID layer : LSET::AllLayersMask().Seq() )
            set.set( layer, view->IsLayerVisible( layer ) );

        return set;
    }
    else if( BOARD* board = m_frame->GetBoard() )
    {
        return board->GetVisibleLayers();
    }

    return LSET();
}


GAL_SET APPEARANCE_CONTROLS::getVisibleObjects()
{
    if( m_isFpEditor )
    {
        KIGFX::VIEW* view = m_frame->GetCanvas()->GetView();
        GAL_SET set;
        set.reset();

        for( size_t i = 0; i < set.size(); i++ )
            set.set( i, view->IsLayerVisible( GAL_LAYER_ID_START + GAL_LAYER_ID( i ) ) );

        return set;
    }
    else if( BOARD* board = m_frame->GetBoard() )
    {
        return board->GetVisibleElements();
    }

    return GAL_SET();
}


void APPEARANCE_CONTROLS::UpdateDisplayOptions()
{
    const PCB_DISPLAY_OPTIONS& options = m_frame->GetDisplayOptions();

    switch( options.m_ContrastModeDisplay )
    {
    case HIGH_CONTRAST_MODE::NORMAL: m_rbHighContrastNormal->SetValue( true ); break;
    case HIGH_CONTRAST_MODE::DIMMED: m_rbHighContrastDim->SetValue( true );    break;
    case HIGH_CONTRAST_MODE::HIDDEN: m_rbHighContrastOff->SetValue( true );    break;
    }

    switch( options.m_NetColorMode )
    {
    case NET_COLOR_MODE::ALL:
        if( m_rbNetColorAll )
            m_rbNetColorAll->SetValue( true );
        if( m_segNetColorMode )
            m_segNetColorMode->SetSelectedIndex( 0, false );
        break;
    case NET_COLOR_MODE::RATSNEST:
        if( m_rbNetColorRatsnest )
            m_rbNetColorRatsnest->SetValue( true );
        if( m_segNetColorMode )
            m_segNetColorMode->SetSelectedIndex( 1, false );
        break;
    case NET_COLOR_MODE::OFF:
        if( m_rbNetColorOff )
            m_rbNetColorOff->SetValue( true );
        if( m_segNetColorMode )
            m_segNetColorMode->SetSelectedIndex( 2, false );
        break;
    }

    m_cbFlipBoard->SetValue( m_frame->GetDisplayOptions().m_FlipBoardView );

    if( !m_isFpEditor )
    {
        if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
        {
            if( !cfg->m_Display.m_ShowGlobalRatsnest )
            {
                if( m_rbRatsnestNone )
                    m_rbRatsnestNone->SetValue( true );
                if( m_segRatsnestMode )
                    m_segRatsnestMode->SetSelectedIndex( 2, false );
            }
            else if( cfg->m_Display.m_RatsnestMode == RATSNEST_MODE::ALL )
            {
                if( m_rbRatsnestAllLayers )
                    m_rbRatsnestAllLayers->SetValue( true );
                if( m_segRatsnestMode )
                    m_segRatsnestMode->SetSelectedIndex( 0, false );
            }
            else
            {
                if( m_rbRatsnestVisLayers )
                    m_rbRatsnestVisLayers->SetValue( true );
                if( m_segRatsnestMode )
                    m_segRatsnestMode->SetSelectedIndex( 1, false );
            }

            if( auto it = m_objectSettingsMap.find( LAYER_RATSNEST ); it != m_objectSettingsMap.end() )
                it->second->ctl_visibility->SetValue( cfg->m_Display.m_ShowGlobalRatsnest );
        }
    }
}


std::vector<LAYER_PRESET> APPEARANCE_CONTROLS::GetUserLayerPresets() const
{
    std::vector<LAYER_PRESET> ret;

    for( const std::pair<const wxString, LAYER_PRESET>& pair : m_layerPresets )
    {
        if( !pair.second.readOnly )
            ret.emplace_back( pair.second );
    }

    return ret;
}


void APPEARANCE_CONTROLS::SetUserLayerPresets( std::vector<LAYER_PRESET>& aPresetList )
{
    // Reset to defaults
    loadDefaultLayerPresets();

    for( const LAYER_PRESET& preset : aPresetList )
    {
        if( m_layerPresets.count( preset.name ) )
            continue;

        m_layerPresets[preset.name] = preset;

        m_presetMRU.Add( preset.name );
    }

    rebuildLayerPresetsWidget( true );
}


void APPEARANCE_CONTROLS::loadDefaultLayerPresets()
{
    m_layerPresets.clear();

    // Load the read-only defaults
    for( const LAYER_PRESET& preset : { presetAllLayers,
                                        presetNoLayers,
                                        presetAllCopper,
                                        presetInnerCopper,
                                        presetFront,
                                        presetFrontAssembly,
                                        presetBack,
                                        presetBackAssembly } )
    {
        m_layerPresets[preset.name]          = preset;
        m_layerPresets[preset.name].readOnly = true;
    }
}


void APPEARANCE_CONTROLS::ApplyLayerPreset( const wxString& aPresetName )
{
    updateLayerPresetSelection( aPresetName );

    wxCommandEvent dummy;
    onLayerPresetChanged( dummy );
}


void APPEARANCE_CONTROLS::ApplyLayerPreset( const LAYER_PRESET& aPreset )
{
    if( m_layerPresets.count( aPreset.name ) )
        m_currentPreset = &m_layerPresets[aPreset.name];
    else
        m_currentPreset = nullptr;

    m_lastSelectedUserPreset = ( m_currentPreset && !m_currentPreset->readOnly ) ? m_currentPreset
                                                                                 : nullptr;

    updateLayerPresetSelection( aPreset.name );
    doApplyLayerPreset( aPreset );
}


std::vector<VIEWPORT> APPEARANCE_CONTROLS::GetUserViewports() const
{
    std::vector<VIEWPORT> ret;

    for( const std::pair<const wxString, VIEWPORT>& pair : m_viewports )
        ret.emplace_back( pair.second );

    return ret;
}


void APPEARANCE_CONTROLS::SetUserViewports( std::vector<VIEWPORT>& aViewportList )
{
    m_viewports.clear();

    for( const VIEWPORT& viewport : aViewportList )
    {
        if( m_viewports.count( viewport.name ) )
            continue;

        m_viewports[viewport.name] = viewport;

        m_viewportMRU.Add( viewport.name );
    }

    rebuildViewportsWidget();
}


void APPEARANCE_CONTROLS::ApplyViewport( const wxString& aViewportName )
{
    updateViewportSelection( aViewportName );

    wxCommandEvent dummy;
    onViewportChanged( dummy );
}


void APPEARANCE_CONTROLS::ApplyViewport( const VIEWPORT& aViewport )
{
    updateViewportSelection( aViewport.name );
    doApplyViewport( aViewport );
}


void APPEARANCE_CONTROLS::rebuildLayers( bool aReuseMatchingRows )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    LSET enabled = board->GetEnabledLayers();
    LSET visible = getVisibleLayers();

    FOOTPRINT_EDITOR_SETTINGS* cfg = m_isFpEditor ? GetAppSettings<FOOTPRINT_EDITOR_SETTINGS>( "fpedit" )
                                                  : nullptr;

#ifdef __WXMAC__
    wxSizerItem* m_windowLayersSizerItem = m_panelLayersSizer->GetItem( m_windowLayers );
    m_windowLayersSizerItem->SetFlag( m_windowLayersSizerItem->GetFlag() & ~wxTOP );
#endif

    // technical layers are shown in this order:
    // Because they are static, wxGetTranslation must be explicitly
    // called for tooltips.
    static const struct {
        PCB_LAYER_ID layerId;
        wxString     tooltip;
    } non_cu_seq[] = {
        { F_Adhes,          _HKI( "Adhesive on board's front" ) },
        { B_Adhes,          _HKI( "Adhesive on board's back" ) },
        { F_Paste,          _HKI( "Solder paste on board's front" ) },
        { B_Paste,          _HKI( "Solder paste on board's back" ) },
        { F_SilkS,          _HKI( "Silkscreen on board's front" ) },
        { B_SilkS,          _HKI( "Silkscreen on board's back" ) },
        { F_Mask,           _HKI( "Solder mask on board's front" ) },
        { B_Mask,           _HKI( "Solder mask on board's back" ) },
        { Dwgs_User,        _HKI( "Explanatory drawings" ) },
        { Cmts_User,        _HKI( "Explanatory comments" ) },
        { Eco1_User,        _HKI( "User defined meaning" ) },
        { Eco2_User,        _HKI( "User defined meaning" ) },
        { Edge_Cuts,        _HKI( "Board's perimeter definition" ) },
        { Margin,           _HKI( "Board's edge setback outline" ) },
        { F_CrtYd,          _HKI( "Footprint courtyards on board's front" ) },
        { B_CrtYd,          _HKI( "Footprint courtyards on board's back" ) },
        { F_Fab,            _HKI( "Footprint assembly on board's front" ) },
        { B_Fab,            _HKI( "Footprint assembly on board's back" ) },
        { User_1,           _HKI( "User defined layer 1" ) },
        { User_2,           _HKI( "User defined layer 2" ) },
        { User_3,           _HKI( "User defined layer 3" ) },
        { User_4,           _HKI( "User defined layer 4" ) },
        { User_5,           _HKI( "User defined layer 5" ) },
        { User_6,           _HKI( "User defined layer 6" ) },
        { User_7,           _HKI( "User defined layer 7" ) },
        { User_8,           _HKI( "User defined layer 8" ) },
        { User_9,           _HKI( "User defined layer 9" ) },
        { User_10,           _HKI( "User defined layer 10" ) },
        { User_11,           _HKI( "User defined layer 11" ) },
        { User_12,           _HKI( "User defined layer 12" ) },
        { User_13,           _HKI( "User defined layer 13" ) },
        { User_14,           _HKI( "User defined layer 14" ) },
        { User_15,           _HKI( "User defined layer 15" ) },
        { User_16,           _HKI( "User defined layer 16" ) },
        { User_17,           _HKI( "User defined layer 17" ) },
        { User_18,           _HKI( "User defined layer 18" ) },
        { User_19,           _HKI( "User defined layer 19" ) },
        { User_20,           _HKI( "User defined layer 20" ) },
        { User_21,           _HKI( "User defined layer 21" ) },
        { User_22,           _HKI( "User defined layer 22" ) },
        { User_23,           _HKI( "User defined layer 23" ) },
        { User_24,           _HKI( "User defined layer 24" ) },
        { User_25,           _HKI( "User defined layer 25" ) },
        { User_26,           _HKI( "User defined layer 26" ) },
        { User_27,           _HKI( "User defined layer 27" ) },
        { User_28,           _HKI( "User defined layer 28" ) },
        { User_29,           _HKI( "User defined layer 29" ) },
        { User_30,           _HKI( "User defined layer 30" ) },
        { User_31,           _HKI( "User defined layer 31" ) },
        { User_32,           _HKI( "User defined layer 32" ) },
        { User_33,           _HKI( "User defined layer 33" ) },
        { User_34,           _HKI( "User defined layer 34" ) },
        { User_35,           _HKI( "User defined layer 35" ) },
        { User_36,           _HKI( "User defined layer 36" ) },
        { User_37,           _HKI( "User defined layer 37" ) },
        { User_38,           _HKI( "User defined layer 38" ) },
        { User_39,           _HKI( "User defined layer 39" ) },
        { User_40,           _HKI( "User defined layer 40" ) },
        { User_41,           _HKI( "User defined layer 41" ) },
        { User_42,           _HKI( "User defined layer 42" ) },
        { User_43,           _HKI( "User defined layer 43" ) },
        { User_44,           _HKI( "User defined layer 44" ) },
        { User_45,           _HKI( "User defined layer 45" ) },
    };

    struct LayerBucketEntry
    {
        PCB_LAYER_ID layer;
        wxString     label;
        wxString     tooltip;
    };

    std::array<std::vector<LayerBucketEntry>, static_cast<size_t>( LAYER_CATEGORY::COUNT )> buckets;

    for( PCB_LAYER_ID layer : enabled.CuStack() )
    {
        wxString dsc;

        switch( layer )
        {
            case F_Cu: dsc = _( "Front copper layer" ); break;
            case B_Cu: dsc = _( "Back copper layer" );  break;
            default:   dsc = _( "Inner copper layer" ); break;
        }

        buckets[static_cast<size_t>( LAYER_CATEGORY::COPPER )].push_back(
                { layer, board->GetLayerName( layer ), dsc } );
    }

    for( const auto& entry : non_cu_seq )
    {
        PCB_LAYER_ID layer = entry.layerId;

        if( !enabled[layer] )
            continue;

        wxString layerLabel;
        if( m_isFpEditor )
        {
            wxString canonicalName = LSET::Name( static_cast<PCB_LAYER_ID>( layer ) );

            if( cfg->m_DesignSettings.m_UserLayerNames.contains( canonicalName.ToStdString() ) )
                layerLabel = cfg->m_DesignSettings.m_UserLayerNames[canonicalName.ToStdString()];
            else
                layerLabel = board->GetStandardLayerName( layer );
        }
        else
        {
            layerLabel = board->GetLayerName( layer );
        }

        const LAYER_CATEGORY cat = ClassifyNonCuLayer( layer );
        buckets[static_cast<size_t>( cat )].push_back(
                { layer, layerLabel, wxGetTranslation( entry.tooltip ) } );
    }

    // Recreating hundreds of native controls for each intermediate standby
    // board dominates small-project switches. Compare the displayed order and
    // text, not just layer count. Language and hotkey changes still force a rebuild.
    if( aReuseMatchingRows && !m_isFpEditor && !m_layerSettings.empty() )
    {
        size_t row = 0;
        bool matches = true;
        for( const auto& bucket : buckets )
        {
            for( const auto& item : bucket )
            {
                if( row >= m_layerSettings.size() || m_layerSettings[row]->id != item.layer
                    || m_layerSettings[row]->label != item.label
                    || m_layerSettings[row]->tooltip != item.tooltip )
                {
                    matches = false;
                    break;
                }
                ++row;
            }
            if( !matches )
                break;
        }
        if( matches && row == m_layerSettings.size() )
        {
            for( auto& setting : m_layerSettings )
                setting->visible = visible[setting->id];
            return;
        }
    }

    m_layerSettings.clear();
    m_layerSettingsMap.clear();
    m_layerCategoryGroups.clear();
    m_layersOuterSizer->Clear( true );

    auto onToggleCategoryExpand =
            [this]( LAYER_CATEGORY aCat )
            {
                SetLayerCategoryExpanded( aCat, !IsLayerCategoryExpanded( aCat ) );
                passOnFocus();
            };

    auto onToggleCategoryVisibility =
            [this]( LAYER_CATEGORY aCat, bool aShowAll )
            {
                LSET visibleLayers = getVisibleLayers();

                for( const LAYER_CATEGORY_GROUP& grp : m_layerCategoryGroups )
                {
                    if( grp.category != aCat )
                        continue;

                    for( PCB_LAYER_ID layer : grp.layers )
                    {
                        visibleLayers.set( layer, aShowAll );
                        m_frame->GetCanvas()->GetView()->SetLayerVisible( layer, aShowAll );
                    }
                    break;
                }

                setVisibleLayers( visibleLayers );
                syncLayerPresetSelection();
                syncColorsAndVisibility();
                m_frame->GetCanvas()->Refresh();
                passOnFocus();
            };

    for( size_t catIdx = 0; catIdx < buckets.size(); ++catIdx )
    {
        if( buckets[catIdx].empty() )
            continue;

        const LAYER_CATEGORY cat = static_cast<LAYER_CATEGORY>( catIdx );
        const bool expanded    = m_layerCategoryExpanded[catIdx];

        LAYER_CATEGORY_GROUP group;
        group.category    = cat;
        group.headerPanel = new AppearanceCategoryHeaderPanel(
                m_windowLayers, cat, LayerCategoryTitle( cat ), m_rowFont, m_layerPanelColour,
                expanded, onToggleCategoryExpand, onToggleCategoryVisibility );
        group.headerPanel->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );

        group.bodyPanel = new wxPanel( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxTAB_TRAVERSAL | wxCLIP_CHILDREN );
        group.bodyPanel->SetBackgroundColour( m_layerPanelColour );
        group.bodyPanel->SetFont( m_rowFont );
        group.bodySizer = new wxBoxSizer( wxVERTICAL );
        group.bodyPanel->SetSizer( group.bodySizer );
        group.bodyPanel->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );

        for( const LayerBucketEntry& item : buckets[catIdx] )
        {
            PCB_LAYER_ID layer = item.layer;
            group.layers.push_back( layer );

            auto setting      = std::make_unique<APPEARANCE_SETTING>();
            setting->label    = item.label;
            setting->id       = layer;
            setting->tooltip  = item.tooltip;
            setting->visible  = visible[layer];

            m_layerSettingsMap[layer] = setting.get();
            m_layerSettings.push_back( std::move( setting ) );
        }

        if( ( expanded && m_windowLayers->IsShownOnScreen() ) || m_isFpEditor
            || !m_frame->Kiway().GetEmbeddedHost() )
            populateLayerRows( group );

        m_layersOuterSizer->Add( group.headerPanel, 0, wxEXPAND | wxTOP,
                                 m_layerCategoryGroups.empty() ? 0 : FromDIP( 4 ) );
        m_layersOuterSizer->Add( group.bodyPanel, 0, wxEXPAND, 0 );
        group.bodyPanel->Show( expanded );

        m_layerCategoryGroups.push_back( std::move( group ) );
    }

    m_layersOuterSizer->AddSpacer( 10 );
    m_windowLayers->SetBackgroundColour( m_layerPanelColour );
    syncLayerCategoryHeaders();
    m_windowLayers->Layout();
    m_windowLayers->FitInside(); // Updates virtual size to fit subwindows, also auto-layouts.

    m_paneLayerDisplayOptions->SetLabel( _( "Layer Display Options" ) );

    int hotkey = PCB_ACTIONS::highContrastModeCycle.GetHotKey();
    wxString msg;

    if( hotkey )
        msg = wxString::Format( _( "Inactive layers (%s):" ), KeyNameFromKeyCode( hotkey ) );
    else
        msg = _( "Inactive layers:" );

    m_inactiveLayersLabel->SetLabel( msg );

    m_rbHighContrastNormal->SetLabel( _( "Normal" ) );
    m_rbHighContrastNormal->SetToolTip( _( "Inactive layers will be shown in full color" ) );

    m_rbHighContrastDim->SetLabel( _( "Dim" ) );
    m_rbHighContrastDim->SetToolTip( _( "Inactive layers will be dimmed" ) );

    m_rbHighContrastOff->SetLabel( _( "Hide" ) );
    m_rbHighContrastOff->SetToolTip( _( "Inactive layers will be hidden" ) );

    m_cbFlipBoard->SetLabel( _( "Flip board view" ) );
}


bool APPEARANCE_CONTROLS::IsLayerCategoryExpanded( LAYER_CATEGORY aCat ) const
{
    const size_t idx = static_cast<size_t>( aCat );
    if( idx >= m_layerCategoryExpanded.size() )
        return false;

    return m_layerCategoryExpanded[idx];
}


// Keep IDs and metadata for every layer even while its category is collapsed.
// Resolve the current board, visibility and theme at first expansion, since the
// editor may have switched projects since the group was created.
void APPEARANCE_CONTROLS::populateLayerRows( const LAYER_CATEGORY_GROUP& group )
{
    if( group.layers.empty() || !group.bodySizer->IsEmpty() )
        return;

    const LSET visible = getVisibleLayers();
    COLOR_SETTINGS* theme    = m_frame->GetColorSettings();
    COLOR4D         bgColor  = theme->GetColor( LAYER_PCB_BACKGROUND );
    bool            readOnly = theme->IsReadOnly();

    const LIXTEEN_UI_PALETTE& activeUiPal = LixteenGetActiveUiPalette();
    const wxColour            rowFg       = activeUiPal.textPrimary;
    const wxColour            disabledFg  = activeUiPal.textSecondary;

    const int rowVPad = FromDIP( 3 );

    for( PCB_LAYER_ID layer : group.layers )
    {
        APPEARANCE_SETTING* setting = m_layerSettingsMap.at( layer );
        setting->visible = visible[layer];
        wxPanel*    panel = new wxPanel( group.bodyPanel, layer, wxDefaultPosition, wxDefaultSize,
                                           wxTAB_TRAVERSAL | wxCLIP_CHILDREN );
        wxBoxSizer* sizer = new wxBoxSizer( wxHORIZONTAL );
        panel->SetSizer( sizer );
        panel->SetBackgroundColour( m_layerPanelColour );
        panel->SetFont( m_rowFont );

        INDICATOR_ICON* indicator = new INDICATOR_ICON( panel, *m_iconProvider,
                                                        ROW_ICON_PROVIDER::STATE::OFF, layer );

        COLOR_SWATCH* swatch = new COLOR_SWATCH( panel, COLOR4D::UNSPECIFIED, layer, bgColor,
                                                 theme->GetColor( layer ), SWATCH_SMALL );
        swatch->SetToolTip( _( "Double click or middle click for color change, right click for menu" ) );

        BITMAP_TOGGLE* btn_visible = new BITMAP_TOGGLE( panel, layer,
                                                        m_visibleBitmapBundle,
                                                        m_notVisibileBitmapBundle,
                                                        setting->visible );
        btn_visible->SetBackgroundColour( m_layerPanelColour );
        btn_visible->SetToolTip( _( "Show or hide this layer" ) );

        wxStaticText* label = new wxStaticText( panel, layer, setting->label );
        label->SetFont( m_rowFont );
        label->Wrap( -1 );
        label->SetToolTip( setting->tooltip );

        const bool layerEnabled = isLayerEnabled( layer );
        label->SetForegroundColour( layerEnabled ? rowFg : disabledFg );
        if( !layerEnabled )
        {
            label->Disable();
            swatch->SetToolTip( wxEmptyString );
        }

        sizer->AddSpacer( FromDIP( 2 ) );
        sizer->Add( indicator, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
        sizer->AddSpacer( FromDIP( 5 ) );
        sizer->Add( swatch, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
        sizer->AddSpacer( FromDIP( 6 ) );
        sizer->Add( btn_visible, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
        sizer->AddSpacer( FromDIP( 6 ) );
        sizer->Add( label, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );

        group.bodySizer->Add( panel, 0, wxEXPAND, 0 );

        setting->ctl_panel      = panel;
        setting->ctl_indicator  = indicator;
        setting->ctl_visibility = btn_visible;
        setting->ctl_color      = swatch;
        setting->ctl_text       = label;

        panel->Bind( wxEVT_LEFT_DOWN, &APPEARANCE_CONTROLS::onLayerLeftClick, this );
        indicator->Bind( wxEVT_LEFT_DOWN, &APPEARANCE_CONTROLS::onLayerLeftClick, this );
        swatch->Bind( wxEVT_LEFT_DOWN, &APPEARANCE_CONTROLS::onLayerLeftClick, this );
        label->Bind( wxEVT_LEFT_DOWN, &APPEARANCE_CONTROLS::onLayerLeftClick, this );

        btn_visible->Bind( TOGGLE_CHANGED,
                [this]( wxCommandEvent& aEvent )
                {
                    wxObject* btn     = aEvent.GetEventObject();
                    int       layerId = static_cast<wxWindow*>( btn )->GetId();

                    onLayerVisibilityToggled( static_cast<PCB_LAYER_ID>( layerId ) );
                } );

        swatch->Bind( COLOR_SWATCH_CHANGED, &APPEARANCE_CONTROLS::OnColorSwatchChanged, this );
        swatch->SetReadOnlyCallback( std::bind( &APPEARANCE_CONTROLS::onReadOnlySwatch, this ) );
        swatch->SetReadOnly( readOnly );

        panel->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );
        indicator->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );
        swatch->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );
        btn_visible->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );
        label->Bind( wxEVT_RIGHT_DOWN, &APPEARANCE_CONTROLS::rightClickHandler, this );
    }
}


void APPEARANCE_CONTROLS::SetLayerCategoryExpanded( LAYER_CATEGORY aCat, bool aExpanded )
{
    const size_t idx = static_cast<size_t>( aCat );
    if( idx >= m_layerCategoryExpanded.size() || m_layerCategoryExpanded[idx] == aExpanded )
        return;

    m_layerCategoryExpanded[idx] = aExpanded;

    for( const LAYER_CATEGORY_GROUP& group : m_layerCategoryGroups )
    {
        if( group.category == aCat && group.bodyPanel )
        {
            if( aExpanded && group.bodySizer->IsEmpty() )
            {
                populateLayerRows( group );
                syncColorsAndVisibility();
            }
            group.bodyPanel->Show( aExpanded );
        }
    }

    syncLayerCategoryHeaders();
    m_windowLayers->Layout();
    m_windowLayers->FitInside();
    m_windowLayers->Refresh( false );
}


void APPEARANCE_CONTROLS::syncLayerCategoryHeaders()
{
    LSET visible = getVisibleLayers();

    for( const LAYER_CATEGORY_GROUP& group : m_layerCategoryGroups )
    {
        if( !group.headerPanel )
            continue;

        int visCount = 0;
        for( PCB_LAYER_ID layer : group.layers )
        {
            if( visible[layer] )
                ++visCount;
        }

        const bool expanded = IsLayerCategoryExpanded( group.category );
        static_cast<AppearanceCategoryHeaderPanel*>( group.headerPanel )
                ->SetState( visCount, static_cast<int>( group.layers.size() ), expanded );
    }
}


void APPEARANCE_CONTROLS::rebuildLayerContextMenu()
{
    delete m_layerContextMenu;
    m_layerContextMenu = new wxMenu;

    KIUI::AddMenuItem( m_layerContextMenu, ID_SHOW_ALL_COPPER_LAYERS, _( "Show All Copper Layers" ),
                       KiBitmap( BITMAPS::show_all_copper_layers ) );
    KIUI::AddMenuItem( m_layerContextMenu, ID_HIDE_ALL_COPPER_LAYERS, _( "Hide All Copper Layers" ),
                       KiBitmap( BITMAPS::show_no_copper_layers ) );

    m_layerContextMenu->AppendSeparator();

    KIUI::AddMenuItem( m_layerContextMenu, ID_HIDE_ALL_BUT_ACTIVE, _( "Hide All Layers But Active" ),
                       KiBitmap( BITMAPS::select_w_layer ) );

    m_layerContextMenu->AppendSeparator();

    KIUI::AddMenuItem( m_layerContextMenu, ID_SHOW_ALL_NON_COPPER, _( "Show All Non Copper Layers" ),
                       KiBitmap( BITMAPS::show_no_copper_layers ) );

    KIUI::AddMenuItem( m_layerContextMenu, ID_HIDE_ALL_NON_COPPER, _( "Hide All Non Copper Layers" ),
                       KiBitmap( BITMAPS::show_all_copper_layers ) );

    m_layerContextMenu->AppendSeparator();

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_ALL_LAYERS, _( "Show All Layers" ),
                       KiBitmap( BITMAPS::show_all_layers ) );

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_NO_LAYERS, _( "Hide All Layers" ),
                       KiBitmap( BITMAPS::show_no_layers ) );

    m_layerContextMenu->AppendSeparator();

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_FRONT_ASSEMBLY, _( "Show Only Front Assembly Layers" ),
                       KiBitmap( BITMAPS::show_front_assembly_layers ) );

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_FRONT, _( "Show Only Front Layers" ),
                       KiBitmap( BITMAPS::show_all_front_layers ) );

    // Only show the internal layer option if internal layers are enabled
    if( m_frame->GetBoard() && m_frame->GetBoard()->GetCopperLayerCount() > 2 )
    {
        KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_INNER_COPPER, _( "Show Only Inner Layers" ),
                           KiBitmap( BITMAPS::show_all_copper_layers ) );
    }

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_BACK, _( "Show Only Back Layers" ),
                       KiBitmap( BITMAPS::show_all_back_layers ) );

    KIUI::AddMenuItem( m_layerContextMenu, ID_PRESET_BACK_ASSEMBLY, _( "Show Only Back Assembly Layers" ),
                       KiBitmap( BITMAPS::show_back_assembly_layers ) );
}


void APPEARANCE_CONTROLS::OnLayerContextMenu( wxCommandEvent& aEvent )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    LSET visible = getVisibleLayers();

    PCB_LAYER_ID current = m_frame->GetActiveLayer();

    // The new preset. We keep the visibility state of objects:
    LAYER_PRESET preset;
    preset.renderLayers = getVisibleObjects();
    preset.flipBoard = m_frame->GetDisplayOptions().m_FlipBoardView;

    switch( aEvent.GetId() )
    {
    case ID_PRESET_NO_LAYERS:
        preset.layers = presetNoLayers.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_PRESET_ALL_LAYERS:
        preset.layers = presetAllLayers.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_SHOW_ALL_COPPER_LAYERS:
        visible |= presetAllCopper.layers;
        setVisibleLayers( visible );
        break;

    case ID_HIDE_ALL_BUT_ACTIVE:
        preset.layers = presetNoLayers.layers | LSET( { current } );
        ApplyLayerPreset( preset );
        break;

    case ID_HIDE_ALL_COPPER_LAYERS:
        visible &= ~presetAllCopper.layers;

        if( !visible.test( current ) && visible.count() > 0 )
            m_frame->SetActiveLayer( *visible.Seq().begin() );

        setVisibleLayers( visible );
        break;

    case ID_HIDE_ALL_NON_COPPER:
        visible &= presetAllCopper.layers;

        if( !visible.test( current ) && visible.count() > 0 )
            m_frame->SetActiveLayer( *visible.Seq().begin() );

        setVisibleLayers( visible );
        break;

    case ID_SHOW_ALL_NON_COPPER:
        visible |= ~presetAllCopper.layers;

        setVisibleLayers( visible );
        break;

    case ID_PRESET_FRONT_ASSEMBLY:
        preset.layers = presetFrontAssembly.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_PRESET_FRONT:
        preset.layers = presetFront.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_PRESET_INNER_COPPER:
        preset.layers = presetInnerCopper.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_PRESET_BACK:
        preset.layers = presetBack.layers;
        ApplyLayerPreset( preset );
        return;

    case ID_PRESET_BACK_ASSEMBLY:
        preset.layers = presetBackAssembly.layers;
        ApplyLayerPreset( preset );
        return;
    }

    syncLayerPresetSelection();
    syncColorsAndVisibility();

    if( !m_isFpEditor )
        m_frame->GetCanvas()->SyncLayersVisibility( board );

    m_frame->GetCanvas()->Refresh();
}


int APPEARANCE_CONTROLS::GetTabIndex() const
{
    return m_activeTabIndex;
}


void APPEARANCE_CONTROLS::SetTabIndex( int aTab )
{
    selectTabInternal( aTab );
}


void APPEARANCE_CONTROLS::selectTabInternal( int aTab )
{
    const int maxTabs = m_isFpEditor ? 2 : 3;
    if( aTab < 0 || aTab >= maxTabs )
        return;

    m_activeTabIndex = aTab;
    // A net settings change while the tab was hidden still updated the table
    // used by the canvas. Materialize its native class controls on first use.
    if( aTab == 2 )
    {
        if( !m_paneNetDisplayOptions )
        {
            const bool expand = IsNetOptionsExpanded();
            createNetDisplayOptions();
            if( expand )
                m_paneNetDisplayOptions->Expand();
            UpdateDisplayOptions();
        }
        if( !m_netListView )
            setupModernNetsUi();
        if( m_netclassSettings.empty() )
            rebuildNets();
        else
            syncNetsListFromBoard();
    }

    // Create the native object rows only on first use, including a saved
    // Objects tab. Read current board/display state, never constructor defaults.
    if( aTab == 1 && m_objectSettings.empty() )
    {
        rebuildObjects();
        syncObjectSettings();
        SetObjectVisible( LAYER_GRID, m_frame->IsGridVisible() );
        UpdateDisplayOptions();
    }

    if( aTab != 2 )
        dismissNetAutocompletePopup();

    if( auto* tb = dynamic_cast<AppearanceSegmentedTabBar*>( m_tabBar ) )
        tb->SetSelectedIndex( aTab );

    if( m_panelLayers )
        m_panelLayers->Show( aTab == 0 );
    if( m_panelObjects )
        m_panelObjects->Show( aTab == 1 );
    if( m_panelNetsAndClasses )
        m_panelNetsAndClasses->Show( !m_isFpEditor && aTab == 2 );

    if( m_pagesHost )
    {
        m_pagesHost->Layout();
        m_pagesHost->Refresh( false );
    }
    Layout();

    if( !m_isFpEditor && aTab == 2 && m_netsTabSplitter && !m_netsSplitterInited )
    {
        const int h = m_netsTabSplitter->GetClientSize().y;
        if( h > FromDIP( 220 ) )
        {
            m_netsSplitterInited = true;
            m_netsTabSplitter->SetSashPosition( static_cast<int>( h * 0.56 ) );
        }
    }
}


void APPEARANCE_CONTROLS::syncColorsAndVisibility()
{
    COLOR_SETTINGS* theme    = m_frame->GetColorSettings();
    bool            readOnly = theme->IsReadOnly();
    LSET            visible  = getVisibleLayers();
    GAL_SET         objects  = getVisibleObjects();

    // Do not reintroduce recursive Freeze inside OnBoardChanged. This pass
    // only updates values and requests a single asynchronous layer repaint.
    const bool freeze = !m_frame->Kiway().GetEmbeddedHost() && IsShownOnScreen() && !IsFrozen();
    if( freeze )
        Freeze();

    for( std::unique_ptr<APPEARANCE_SETTING>& setting : m_layerSettings )
    {
        int layer = setting->id;

        if( setting->ctl_visibility )
            setting->ctl_visibility->SetValue( visible[layer] );

        if( setting->ctl_color )
        {
            const COLOR4D& color = theme->GetColor( layer );
            if( setting->ctl_color->GetSwatchColor() != color )
                setting->ctl_color->SetSwatchColor( color, false );
            setting->ctl_color->SetReadOnly( readOnly );
        }
    }

    for( std::unique_ptr<APPEARANCE_SETTING>& setting : m_objectSettings )
    {
        GAL_LAYER_ID layer = static_cast<GAL_LAYER_ID>( setting->id );

        if( setting->ctl_visibility )
            setting->ctl_visibility->SetValue( objects.Contains( layer ) );

        if( setting->ctl_color )
        {
            const COLOR4D& color = theme->GetColor( layer );
            if( setting->ctl_color->GetSwatchColor() != color )
                setting->ctl_color->SetSwatchColor( color, false );
            setting->ctl_color->SetReadOnly( readOnly );
        }
    }

    // Update indicators, group summary counts, and panel background colors
    syncLayerCategoryHeaders();
    OnLayerChanged();

    if( freeze )
        Thaw();

    m_windowLayers->Refresh( false );
}


void APPEARANCE_CONTROLS::onLayerLeftClick( wxMouseEvent& aEvent )
{
    wxWindow* eventSource = static_cast<wxWindow*>( aEvent.GetEventObject() );

    PCB_LAYER_ID layer = ToLAYER_ID( eventSource->GetId() );

    if( !isLayerEnabled( layer ) )
        return;

    m_frame->SetActiveLayer( layer );
    passOnFocus();
}


void APPEARANCE_CONTROLS::rightClickHandler( wxMouseEvent& aEvent )
{
    // Menu icons and the inner-layer command depend on the current board
    // and language. Build them only when a menu is actually requested.
    rebuildLayerContextMenu();
    PopupMenu( m_layerContextMenu );
    passOnFocus();
};


void APPEARANCE_CONTROLS::onLayerVisibilityToggled( PCB_LAYER_ID aLayer )
{
    LSET visibleLayers = getVisibleLayers();

    visibleLayers.set( aLayer, !visibleLayers.test( aLayer ) );
    setVisibleLayers( visibleLayers );
    m_frame->GetCanvas()->GetView()->SetLayerVisible( aLayer, visibleLayers.test( aLayer ) );

    syncLayerCategoryHeaders();
    syncLayerPresetSelection();
    m_frame->GetCanvas()->Refresh();
}


void APPEARANCE_CONTROLS::onObjectVisibilityChanged( GAL_LAYER_ID aLayer, bool isVisible, bool isFinal )
{
    // Special-case controls
    switch( aLayer )
    {
    case LAYER_RATSNEST:
    {
        // don't touch the layers. ratsnest is enabled on per-item basis.
        m_frame->GetCanvas()->GetView()->MarkTargetDirty( KIGFX::TARGET_NONCACHED );
        m_frame->GetCanvas()->GetView()->SetLayerVisible( aLayer, true );

        if( m_frame->IsType( FRAME_PCB_EDITOR ) )
        {
            m_frame->GetPcbNewSettings()->m_Display.m_ShowGlobalRatsnest = isVisible;

            if( m_frame->GetBoard() )
                m_frame->GetBoard()->SetElementVisibility( aLayer, isVisible );

            m_frame->OnDisplayOptionsChanged();
            m_frame->GetCanvas()->RedrawRatsnest();
        }

        break;
    }

    case LAYER_GRID:
        m_frame->SetGridVisibility( isVisible );
        m_frame->GetCanvas()->Refresh();
        syncLayerPresetSelection();
        break;

    case LAYER_FP_TEXT:
        // Because Footprint Text is a meta-control that also can disable values/references,
        // drag them along here so that the user is less likely to be confused.
        if( isFinal )
        {
            // Should only trigger when you actually click the Footprint Text button
            // Otherwise it goes into infinite recursive loop with the following case section
            onObjectVisibilityChanged( LAYER_FP_REFERENCES, isVisible, false );
            onObjectVisibilityChanged( LAYER_FP_VALUES, isVisible, false );
            if( !m_objectSettings.empty() )
            {
                m_objectSettingsMap.at( LAYER_FP_REFERENCES )->ctl_visibility->SetValue( isVisible );
                m_objectSettingsMap.at( LAYER_FP_VALUES )->ctl_visibility->SetValue( isVisible );
            }
        }
        break;

    case LAYER_FP_REFERENCES:
    case LAYER_FP_VALUES:
        // In case that user changes Footprint Value/References when the Footprint Text
        // meta-control is disabled, we should put it back on.
        if( isVisible )
        {
            onObjectVisibilityChanged( LAYER_FP_TEXT, isVisible, false );
            if( !m_objectSettings.empty() )
                m_objectSettingsMap.at( LAYER_FP_TEXT )->ctl_visibility->SetValue( isVisible );
        }
        break;

    default:
        break;
    }

    GAL_SET visible = getVisibleObjects();

    if( visible.Contains( aLayer ) != isVisible )
    {
        visible.set( aLayer, isVisible );
        setVisibleObjects( visible );
        m_frame->GetCanvas()->GetView()->SetLayerVisible( aLayer, isVisible );
        syncLayerPresetSelection();
    }

    if( isFinal )
    {
        m_frame->GetCanvas()->Refresh();
        passOnFocus();
    }
}


void APPEARANCE_CONTROLS::rebuildObjects()
{
    COLOR_SETTINGS* theme   = m_frame->GetColorSettings();
    COLOR4D         bgColor = theme->GetColor( LAYER_PCB_BACKGROUND );
    GAL_SET         visible = getVisibleObjects();
    int             swatchWidth = m_windowObjects->ConvertDialogToPixels( wxSize( 8, 0 ) ).x;
    int             labelWidth = 0;

    int btnWidth = FromDIP( 18 );

    const bool     layerDark = ( 0.299 * m_layerPanelColour.Red() + 0.587 * m_layerPanelColour.Green() + 0.114 * m_layerPanelColour.Blue() ) < 128.0;
    const wxColour rowFg     = layerDark ? wxColour( 242, 242, 247 ) : wxColour( 29, 29, 31 );
    const int      rowVPad   = FromDIP( 3 );

    m_objectSettings.clear();
    m_objectSettingsMap.clear();
    m_objectCategoryHeaders.clear();
    m_opacityActionPanel        = nullptr;
    m_btnSaveGlobalOpacity      = nullptr;
    m_btnResetGlobalOpacity     = nullptr;
    m_cbOverrideAllBoardOpacity = nullptr;
    m_opacityStatusLabel        = nullptr;
    m_objectsOuterSizer->Clear( true );
    m_windowObjects->SetBackgroundColour( m_layerPanelColour );
    m_panelObjects->SetBackgroundColour( m_layerPanelColour );
    m_objectsOuterSizer->AddSpacer( FromDIP( 4 ) );

    auto appendObject =
            [&]( const std::unique_ptr<APPEARANCE_SETTING>& aSetting )
            {
                wxPanel*    panel = new wxPanel( m_windowObjects, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                                   wxTAB_TRAVERSAL | wxCLIP_CHILDREN );
                wxBoxSizer* sizer = new wxBoxSizer( wxHORIZONTAL );
                panel->SetSizer( sizer );
                panel->SetBackgroundColour( m_layerPanelColour );
                panel->SetFont( m_rowFont );
                int         layer = aSetting->id;

                aSetting->visible = visible.Contains( ToGalLayer( layer ) );
                COLOR4D color     = theme->GetColor( layer );
                COLOR4D defColor  = theme->GetDefaultColor( layer );

                if( color != COLOR4D::UNSPECIFIED || defColor != COLOR4D::UNSPECIFIED )
                {
                    COLOR_SWATCH* swatch = new COLOR_SWATCH( panel, color, layer,
                                                             bgColor, defColor, SWATCH_SMALL );
                    swatch->SetToolTip( _( "Left double click or middle click for color change, "
                                           "right click for menu" ) );

                    sizer->Add( swatch, 0,  wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
                    aSetting->ctl_color = swatch;

                    swatch->Bind( COLOR_SWATCH_CHANGED, &APPEARANCE_CONTROLS::OnColorSwatchChanged, this );

                    swatch->SetReadOnlyCallback( std::bind( &APPEARANCE_CONTROLS::onReadOnlySwatch, this ) );
                }
                else
                {
                    sizer->AddSpacer( swatchWidth );
                }

                BITMAP_TOGGLE* btn_visible = nullptr;
                wxString tip;

                if( aSetting->can_control_visibility )
                {
                    btn_visible = new BITMAP_TOGGLE( panel, layer,
                                                     m_visibleBitmapBundle,
                                                     m_notVisibileBitmapBundle,
                                                     aSetting->visible );
                    btn_visible->SetBackgroundColour( m_layerPanelColour );

                    tip.Printf( _( "Show or hide %s" ), aSetting->label.Lower() );
                    btn_visible->SetToolTip( tip );

                    aSetting->ctl_visibility = btn_visible;

                    btn_visible->Bind( TOGGLE_CHANGED,
                            [&]( wxCommandEvent& aEvent )
                            {
                                int id = static_cast<wxWindow*>( aEvent.GetEventObject() )->GetId();
                                bool isVisible = aEvent.GetInt();
                                onObjectVisibilityChanged( ToGalLayer( id ), isVisible, true );
                            } );
                }

                sizer->AddSpacer( FromDIP( 6 ) );

                wxStaticText* label = new wxStaticText( panel, layer, aSetting->label );
                label->SetFont( m_rowFont );
                label->SetBackgroundColour( m_layerPanelColour );
                label->SetForegroundColour( rowFg );
                label->Wrap( -1 );
                label->SetToolTip( aSetting->tooltip );

                if( aSetting->can_control_opacity )
                {
                    label->SetMinSize( wxSize( labelWidth, -1 ) );
#ifdef __WXMAC__
                    if( btn_visible )
                        sizer->Add( btn_visible, 0, wxALIGN_CENTER_VERTICAL | wxBOTTOM, 10 );
                    else
                        sizer->AddSpacer( btnWidth );

                    sizer->AddSpacer( FromDIP( 6 ) );
                    sizer->Add( label, 0, wxALIGN_CENTER_VERTICAL | wxBOTTOM, 10 );
#else
                    if( btn_visible )
                        sizer->Add( btn_visible, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
                    else
                        sizer->AddSpacer( btnWidth );

                    sizer->AddSpacer( FromDIP( 6 ) );
                    sizer->Add( label, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
#endif

                    // Altium-style transparency slider: left 0% (solid) -> right 100% (transparent)
                    wxSlider* slider = new wxSlider( panel, wxID_ANY, 0, 0, 100,
                                                     wxDefaultPosition, wxDefaultSize, wxSL_HORIZONTAL );
                    slider->SetBackgroundColour( m_layerPanelColour );
#ifdef __WXMAC__
                    slider->SetMinSize( wxSize( FromDIP( 64 ), 16 ) );
#else
                    slider->SetMinSize( wxSize( FromDIP( 64 ), -1 ) );
#endif

                    sizer->Add( slider, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 4 ) );
                    aSetting->ctl_opacity = slider;

                    wxStaticText* pctLabel = new wxStaticText( panel, wxID_ANY, wxT( "0%" ),
                                                               wxDefaultPosition,
                                                               wxSize( FromDIP( 36 ), -1 ),
                                                               wxALIGN_RIGHT | wxST_NO_AUTORESIZE );
                    wxFont pctFont = m_rowFont;
                    pctFont.SetWeight( wxFONTWEIGHT_BOLD );
                    pctLabel->SetFont( pctFont );
                    pctLabel->SetBackgroundColour( m_layerPanelColour );
                    pctLabel->SetForegroundColour( rowFg );
                    pctLabel->SetMinSize( wxSize( FromDIP( 36 ), -1 ) );
                    pctLabel->SetCursor( wxCursor( wxCURSOR_HAND ) );
                    sizer->Add( pctLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 2 ) );
                    aSetting->ctl_opacity_pct = pctLabel;

                    pctLabel->Bind( wxEVT_ENTER_WINDOW, [pctLabel]( wxMouseEvent& aEvt )
                    {
                        pctLabel->SetForegroundColour( LixteenGetActiveUiPalette().accentBlue );
                        pctLabel->Refresh();
                        aEvt.Skip();
                    } );
                    pctLabel->Bind( wxEVT_LEAVE_WINDOW, [pctLabel]( wxMouseEvent& aEvt )
                    {
                        pctLabel->SetForegroundColour( LixteenGetActiveUiPalette().textPrimary );
                        pctLabel->Refresh();
                        aEvt.Skip();
                    } );
                    pctLabel->Bind( wxEVT_LEFT_UP, [this, layer]( wxMouseEvent& )
                    {
                        promptEditTransparencyPct( layer );
                    } );

                    slider->Bind( wxEVT_SCROLL_THUMBTRACK, [this, layer]( wxCommandEvent& aEvent )
                    {
                        wxSlider* ctrl     = static_cast<wxSlider*>( aEvent.GetEventObject() );
                        const int transPct = std::clamp( ctrl->GetValue(), 0, 100 );
                        onObjectOpacitySlider( layer, static_cast<float>( ( 100 - transPct ) / 100.0 ), false );
                    } );
                    slider->Bind( wxEVT_SCROLL_CHANGED, [this, layer]( wxCommandEvent& aEvent )
                    {
                        wxSlider* ctrl     = static_cast<wxSlider*>( aEvent.GetEventObject() );
                        const int transPct = std::clamp( ctrl->GetValue(), 0, 100 );
                        onObjectOpacitySlider( layer, static_cast<float>( ( 100 - transPct ) / 100.0 ), true );
                    } );
                    slider->Bind( wxEVT_SET_FOCUS, &APPEARANCE_CONTROLS::OnSetFocus, this );
                }
                else
                {
                    if( btn_visible )
                        sizer->Add( btn_visible, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
                    else
                        sizer->AddSpacer( btnWidth );

                    sizer->AddSpacer( FromDIP( 6 ) );
                    sizer->Add( label, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, rowVPad );
                }

                aSetting->ctl_panel = panel;
                aSetting->ctl_text  = label;
                m_objectsOuterSizer->Add( panel, 0, wxEXPAND | wxLEFT | wxRIGHT, 5 );
            };

    m_windowObjects->SetFont( m_rowFont );

    for( const APPEARANCE_SETTING& s_setting : s_objectSettings )
    {
        if( m_isFpEditor && !s_allowedInFpEditor.count( s_setting.id ) )
            continue;

        m_objectSettings.emplace_back( std::make_unique<APPEARANCE_SETTING>( s_setting ) );

        std::unique_ptr<APPEARANCE_SETTING>& setting = m_objectSettings.back();

        // Because s_render_rows is created static, we must explicitly call wxGetTranslation
        // for texts which are internationalized (tool tips and item names)
        setting->tooltip = wxGetTranslation( s_setting.tooltip );
        setting->label   = wxGetTranslation( s_setting.label );

        if( setting->can_control_opacity )
        {
            int width = m_windowObjects->GetTextExtent( setting->label ).x + 5;
            labelWidth = std::max( labelWidth, width );
        }

        if( !s_setting.spacer )
            m_objectSettingsMap[ToGalLayer( setting->id )] = setting.get();
    }

    static const wxString s_objectSectionTitles[3] = {
        wxString::FromUTF8( "铜箔与走线图元 · 透明度" ),
        wxString::FromUTF8( "器件封装与丝印文本" ),
        wxString::FromUTF8( "飞线、DRC 与画布辅助" )
    };

    int  sectionIndex         = 0;
    int  pendingSectionHeader = 0;
    bool prevWasSpacer        = false;
    bool builtOpacityActions  = false;

    for( const std::unique_ptr<APPEARANCE_SETTING>& setting : m_objectSettings )
    {
        if( setting->spacer )
        {
            if( !prevWasSpacer && sectionIndex == 0 && !m_isFpEditor && !builtOpacityActions )
            {
                builtOpacityActions = true;

                m_opacityActionPanel = new wxPanel( m_windowObjects, wxID_ANY, wxDefaultPosition,
                                                    wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN );
                m_opacityActionPanel->SetBackgroundColour( m_layerPanelColour );
                m_opacityActionPanel->SetFont( m_rowFont );

                wxBoxSizer* actOuter = new wxBoxSizer( wxVERTICAL );
                wxBoxSizer* btnRow   = new wxBoxSizer( wxHORIZONTAL );

                auto* btnSave = new OpacityMiniPillButton(
                        m_opacityActionPanel,
                        wxString::FromUTF8( "设为全局默认" ),
                        m_rowFont,
                        m_layerPanelColour,
                        true,
                        [this]() { saveCurrentOpacityAsGlobalDefault(); } );
                btnSave->SetToolTip( wxString::FromUTF8(
                        "将当前 6 项透明度保存为全局默认，新建和导入的 PCB 将自动应用" ) );

                auto* btnReset = new OpacityMiniPillButton(
                        m_opacityActionPanel,
                        wxString::FromUTF8( "恢复推荐" ),
                        m_rowFont,
                        m_layerPanelColour,
                        false,
                        [this]() { resetOpacityToRecommendedDefaults(); } );
                btnReset->SetToolTip( wxString::FromUTF8(
                        "恢复推荐默认值：走线/过孔/焊盘 5%，填充区/填充形状/图片 40%" ) );

                m_btnSaveGlobalOpacity  = btnSave;
                m_btnResetGlobalOpacity = btnReset;

                btnRow->Add( btnSave, 1, wxEXPAND );
                btnRow->AddSpacer( FromDIP( 6 ) );
                btnRow->Add( btnReset, 1, wxEXPAND );
                actOuter->Add( btnRow, 0, wxEXPAND | wxTOP, FromDIP( 4 ) );

                m_cbOverrideAllBoardOpacity = new wxCheckBox(
                        m_opacityActionPanel, wxID_ANY,
                        wxString::FromUTF8( "始终统一覆盖所有板子" ) );
                wxFont cbFont = m_rowFont;
                if( cbFont.GetPointSize() > 8 )
                    cbFont.SetPointSize( 8 );
                m_cbOverrideAllBoardOpacity->SetFont( cbFont );
                m_cbOverrideAllBoardOpacity->SetToolTip( wxString::FromUTF8(
                        "开启后，打开任意已有/导入板子都会统一应用全局默认透明度，且拖动滑块将同步更新全局默认" ) );

                const PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings();
                m_cbOverrideAllBoardOpacity->SetValue(
                        cfg && cfg->m_Display.m_OverrideAllBoardOpacity );

                m_cbOverrideAllBoardOpacity->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& aEvent )
                {
                    const bool       overrideAll = aEvent.IsChecked();
                    PCBNEW_SETTINGS* pcbCfg      = m_frame->GetPcbNewSettings();
                    if( pcbCfg )
                    {
                        pcbCfg->m_Display.m_OverrideAllBoardOpacity = overrideAll;
                        if( m_frame->GetSettingsManager() )
                            m_frame->GetSettingsManager()->Save( pcbCfg );

                        if( overrideAll )
                        {
                            PCB_DISPLAY_OPTIONS opts = m_frame->GetDisplayOptions();
                            opts.m_TrackOpacity       = std::clamp( pcbCfg->m_Display.m_DefaultTrackOpacity, 0.0, 1.0 );
                            opts.m_ViaOpacity         = std::clamp( pcbCfg->m_Display.m_DefaultViaOpacity, 0.0, 1.0 );
                            opts.m_PadOpacity         = std::clamp( pcbCfg->m_Display.m_DefaultPadOpacity, 0.0, 1.0 );
                            opts.m_ZoneOpacity        = std::clamp( pcbCfg->m_Display.m_DefaultZoneOpacity, 0.0, 1.0 );
                            opts.m_FilledShapeOpacity = std::clamp( pcbCfg->m_Display.m_DefaultFilledShapeOpacity, 0.0, 1.0 );
                            opts.m_ImageOpacity       = std::clamp( pcbCfg->m_Display.m_DefaultImageOpacity, 0.0, 1.0 );
                            m_frame->Prj().GetLocalSettings().m_HasCustomOpacity = false;
                            m_frame->SetDisplayOptions( opts );
                            syncObjectSettings();
                        }
                    }

                    if( m_opacityStatusLabel )
                    {
                        m_opacityStatusLabel->SetLabel(
                                overrideAll
                                        ? wxString::FromUTF8( "✓ 已开启全局统一覆盖并同步当前板" )
                                        : wxString::FromUTF8( "已关闭强制覆盖（新建/导入仍生效）" ) );
                        m_opacityStatusLabel->Show();
                        if( m_opacityActionPanel )
                            m_opacityActionPanel->Layout();
                        m_objectsOuterSizer->Layout();
                        m_windowObjects->FitInside();
                    }

                    passOnFocus();
                } );

                actOuter->Add( m_cbOverrideAllBoardOpacity, 0, wxEXPAND | wxTOP, FromDIP( 5 ) );

                m_opacityStatusLabel = new wxStaticText( m_opacityActionPanel, wxID_ANY, wxString(),
                                                         wxDefaultPosition, wxDefaultSize,
                                                         wxST_ELLIPSIZE_END );
                wxFont statusFont    = cbFont;
                m_opacityStatusLabel->SetFont( statusFont );
                m_opacityStatusLabel->Hide();
                actOuter->Add( m_opacityStatusLabel, 0, wxEXPAND | wxTOP, FromDIP( 3 ) );

                m_opacityActionPanel->SetSizer( actOuter );
                applyOpacityActionsTheme( rowFg );

                m_objectsOuterSizer->Add( m_opacityActionPanel, 0,
                                          wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
            }

            if( !prevWasSpacer && sectionIndex < 2 )
            {
                ++sectionIndex;
                pendingSectionHeader = sectionIndex;
            }
            prevWasSpacer = true;
            continue;
        }

        prevWasSpacer = false;

        if( pendingSectionHeader >= 0 )
        {
            const int titleIdx = std::min( pendingSectionHeader, 2 );
            auto*     hdr      = new AppearanceSectionHeaderPanel(
                    m_windowObjects, s_objectSectionTitles[titleIdx], m_rowFont,
                    m_layerPanelColour, !m_objectCategoryHeaders.empty() );
            m_objectsOuterSizer->Add( hdr, 0, wxEXPAND | wxLEFT | wxRIGHT, 4 );
            m_objectCategoryHeaders.push_back( hdr );
            pendingSectionHeader = -1;
        }

        appendObject( setting );
    }

    m_objectsOuterSizer->AddSpacer( FromDIP( 8 ) );
    m_objectsOuterSizer->Layout();
    m_windowObjects->FitInside();
}


void APPEARANCE_CONTROLS::syncObjectSettings()
{
    if( m_objectSettings.empty() )
        return;

    GAL_SET visible = getVisibleObjects();

    const PCB_DISPLAY_OPTIONS& opts = m_frame->GetDisplayOptions();

    for( std::unique_ptr<APPEARANCE_SETTING>& setting : m_objectSettings )
    {
        if( setting->spacer )
            continue;

        GAL_LAYER_ID layer = ToGalLayer( setting->id );

        if( setting->ctl_visibility )
            setting->ctl_visibility->SetValue( visible.Contains( layer ) );

        if( setting->ctl_color )
        {
            COLOR4D color = m_frame->GetColorSettings()->GetColor( setting->id );
            if( setting->ctl_color->GetSwatchColor() != color )
                setting->ctl_color->SetSwatchColor( color, false );
        }
    }

    wxASSERT( m_objectSettingsMap.count( LAYER_TRACKS )
              && m_objectSettingsMap.count( LAYER_VIAS )
              && m_objectSettingsMap.count( LAYER_PADS )
              && m_objectSettingsMap.count( LAYER_ZONES )
              && m_objectSettingsMap.count( LAYER_DRAW_BITMAPS )
              && m_objectSettingsMap.count( LAYER_FILLED_SHAPES ) );

    auto syncOpacityRow =
            [this]( GAL_LAYER_ID aLayer, double aOpacity )
            {
                auto it = m_objectSettingsMap.find( aLayer );
                if( it == m_objectSettingsMap.end() || !it->second )
                    return;

                const double clamped  = std::clamp( aOpacity, 0.0, 1.0 );
                const int    transPct = std::clamp(
                        static_cast<int>( std::lround( ( 1.0 - clamped ) * 100.0 ) ), 0, 100 );

                if( it->second->ctl_opacity )
                    it->second->ctl_opacity->SetValue( transPct );

                updateOpacityReadout( it->second, transPct );
            };

    syncOpacityRow( LAYER_TRACKS,        opts.m_TrackOpacity );
    syncOpacityRow( LAYER_VIAS,          opts.m_ViaOpacity );
    syncOpacityRow( LAYER_PADS,          opts.m_PadOpacity );
    syncOpacityRow( LAYER_ZONES,         opts.m_ZoneOpacity );
    syncOpacityRow( LAYER_DRAW_BITMAPS,  opts.m_ImageOpacity );
    syncOpacityRow( LAYER_FILLED_SHAPES, opts.m_FilledShapeOpacity );

    if( m_cbOverrideAllBoardOpacity )
    {
        const PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings();
        m_cbOverrideAllBoardOpacity->SetValue( cfg && cfg->m_Display.m_OverrideAllBoardOpacity );
    }
}


void APPEARANCE_CONTROLS::buildNetClassMenu( wxMenu& aMenu, bool isDefaultClass,
                                             const wxString& aName )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;

    if( !isDefaultClass)
    {
        aMenu.Append( new wxMenuItem( &aMenu, ID_MANAGE_NETCLASS_NETS,
                                      wxString::FromUTF8( "管理网络类成员..." ),
                                      wxEmptyString, wxITEM_NORMAL ) );
        aMenu.AppendSeparator();

        aMenu.Append( new wxMenuItem( &aMenu, ID_SET_NET_COLOR, _( "Set Netclass Color" ),
                                      wxEmptyString, wxITEM_NORMAL ) );

        wxMenuItem* schematicColor = new wxMenuItem( &aMenu, ID_USE_SCHEMATIC_NET_COLOR,
                                                     _( "Use Color from Schematic" ),
                                                     wxEmptyString, wxITEM_NORMAL );
        std::shared_ptr<NETCLASS> nc = netSettings->GetNetClassByName( aName );
        const KIGFX::COLOR4D      ncColor = nc->GetSchematicColor();
        aMenu.Append( schematicColor );

        if( ncColor == KIGFX::COLOR4D::UNSPECIFIED )
            schematicColor->Enable( false );

        aMenu.Append( new wxMenuItem( &aMenu, ID_CLEAR_NET_COLOR, _( "Clear Netclass Color" ),
                                      wxEmptyString, wxITEM_NORMAL ) );
        aMenu.AppendSeparator();
    }

    wxString name = UnescapeString( aName );

    aMenu.Append( new wxMenuItem( &aMenu, ID_HIGHLIGHT_NET,
                                  wxString::Format( _( "Highlight Nets in %s" ), name ),
                                  wxEmptyString, wxITEM_NORMAL ) );
    aMenu.Append( new wxMenuItem( &aMenu, ID_SELECT_NET,
                                  wxString::Format( _( "Select Tracks and Vias in %s" ), name ),
                                  wxEmptyString, wxITEM_NORMAL ) );
    aMenu.Append( new wxMenuItem( &aMenu, ID_DESELECT_NET,
                                  wxString::Format( _( "Unselect Tracks and Vias in %s" ), name ),
                                  wxEmptyString, wxITEM_NORMAL ) );

    aMenu.AppendSeparator();

    aMenu.Append( new wxMenuItem( &aMenu, ID_SHOW_ALL_NETS, _( "Show All Netclasses" ),
                                  wxEmptyString, wxITEM_NORMAL ) );
    aMenu.Append( new wxMenuItem( &aMenu, ID_HIDE_OTHER_NETS, _( "Hide All Other Netclasses" ),
                                  wxEmptyString, wxITEM_NORMAL ) );

    aMenu.Bind( wxEVT_COMMAND_MENU_SELECTED, &APPEARANCE_CONTROLS::onNetclassContextMenu, this );

}


void APPEARANCE_CONTROLS::rebuildNets()
{
    BOARD* board = m_frame->GetBoard();

    if( !board || !board->GetProject() )
        return;

    // Do not park controls referring to an outgoing project. Once this tab
    // has been used, continue rebuilding all its bindings on every change.
    if( !m_isFpEditor && m_frame->Kiway().GetEmbeddedHost() && m_activeTabIndex != 2
        && m_netclassSettings.empty() )
    {
        m_netsTable->Rebuild();
        syncNetsListFromBoard();
        return;
    }

    COLOR_SETTINGS* theme   = m_frame->GetColorSettings();
    COLOR4D         bgColor = theme->GetColor( LAYER_PCB_BACKGROUND );

    m_staticTextNets->SetLabel( wxString::FromUTF8( "网络" ) );
    m_staticTextNetClasses->SetLabel( wxString::FromUTF8( "网络类" ) );
    m_staticTextNets->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD ) );
    m_staticTextNetClasses->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD ) );

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;

    const std::set<wxString>& hiddenClasses = m_frame->Prj().GetLocalSettings().m_HiddenNetclasses;
    const LIXTEEN_UI_PALETTE& uiPal         = LixteenGetActiveUiPalette();

    // If active netclass filter points to a deleted netclass, reset it cleanly
    if( !m_activeNetclassFilter.IsEmpty() && m_activeNetclassFilter != NETCLASS::Default
        && !netSettings->HasNetclass( m_activeNetclassFilter ) )
    {
        m_activeNetclassFilter.clear();
    }

    m_netclassSettings.clear();
    m_netclassSettingsMap.clear();
    m_netclassIdMap.clear();
    m_netclassOuterSizer->Clear( true );

    std::map<wxString, int> classMemberCounts;
    for( NETINFO_ITEM* net : board->GetNetInfo() )
    {
        if( !net || net->GetNetCode() <= 0 || net->GetNetname().IsEmpty() )
            continue;
        if( const NETCLASS* eff = net->GetNetClass() )
        {
            const auto& constituents = eff->GetConstituentNetclasses();
            if( constituents.empty() )
            {
                ++classMemberCounts[eff->GetName()];
            }
            else
            {
                for( NETCLASS* c : constituents )
                {
                    if( c )
                        ++classMemberCounts[c->GetName()];
                }
            }
        }
    }

    auto appendNetclass =
            [&]( int aId, const std::shared_ptr<NETCLASS>& aClass, bool isDefaultClass = false )
            {
                wxString name = aClass->GetName();

                m_netclassSettings.emplace_back( std::make_unique<APPEARANCE_SETTING>() );
                APPEARANCE_SETTING* setting = m_netclassSettings.back().get();
                m_netclassSettingsMap[name] = setting;

                const bool     isFiltered = ( !m_activeNetclassFilter.IsEmpty() && m_activeNetclassFilter == name );
                const wxColour rowBg      = isFiltered ? uiPal.accentBlueSoftBg : m_layerPanelColour;
                const wxColour rowFg      = isFiltered ? uiPal.accentBlueSoftFg : uiPal.textPrimary;
                const wxColour metaFg     = uiPal.textSecondary;

                setting->ctl_panel = new wxPanel( m_netclassScrolledWindow, aId, wxDefaultPosition,
                                                  wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN );
                setting->ctl_panel->SetBackgroundColour( rowBg );
                wxBoxSizer* sizer = new wxBoxSizer( wxHORIZONTAL );
                setting->ctl_panel->SetSizer( sizer );

                COLOR4D color = netSettings->HasNetclass( name )
                                        ? netSettings->GetNetClassByName( name )->GetPcbColor()
                                        : COLOR4D::UNSPECIFIED;

                // Style A hollow-ring / solid-dot color swatch (zero checkerboard!)
                if( !isDefaultClass )
                {
                    setting->ctl_dot_swatch = new LixteenNetColorDotSwatch(
                            setting->ctl_panel, color, bgColor,
                            wxString::Format( wxString::FromUTF8( "网络类「%s」着色" ), name ),
                            [this, name]( const COLOR4D& aNewCol )
                            {
                                applyNetclassColorDirect( name, aNewCol );
                            } );
                    setting->ctl_dot_swatch->SetSurfaceBg( rowBg );
                    setting->ctl_dot_swatch->SetToolTip( wxString::FromUTF8(
                            "点击选择网络类高亮色（空心圆环 = 默认未着色，右键查看更多）" ) );
                }

                setting->ctl_visibility = new BITMAP_TOGGLE( setting->ctl_panel, aId,
                                                             m_visibleBitmapBundle,
                                                             m_notVisibileBitmapBundle,
                                                             !hiddenClasses.count( name ) );
                setting->ctl_visibility->SetBackgroundColour( rowBg );

                wxString tip;
                tip.Printf( _( "Show or hide ratsnest for nets in %s" ), name );
                setting->ctl_visibility->SetToolTip( tip );

                setting->ctl_text = new wxStaticText( setting->ctl_panel, aId, name );
                setting->ctl_text->SetFont( LixteenMakeRoleFont(
                        LIXTEEN_FONT_ROLE::BODY_SECONDARY,
                        isFiltered ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL ) );
                setting->ctl_text->Wrap( -1 );
                setting->ctl_text->SetForegroundColour( rowFg );
                setting->ctl_text->SetToolTip( isDefaultClass
                        ? wxString::FromUTF8( "默认网络类 · 单击筛选上方网络（再点取消）· 双击快速新建网络类" )
                        : wxString::FromUTF8( "单击筛选上方网络（再点取消）· 双击管理成员 · 右键查看更多操作" ) );

                const int memberCnt = classMemberCounts.count( name ) ? classMemberCounts.at( name ) : 0;
                auto* countLbl = new wxStaticText( setting->ctl_panel, aId,
                                                   wxString::Format( wxString::FromUTF8( "%d 网" ), memberCnt ) );
                setting->ctl_count = countLbl;
                countLbl->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL ) );
                countLbl->SetForegroundColour( metaFg );
                countLbl->SetToolTip( setting->ctl_text->GetToolTipText() );

                int flags = wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM;

                if( setting->ctl_dot_swatch )
                    sizer->Add( setting->ctl_dot_swatch, 0, flags | wxLEFT, FromDIP( 2 ) );
                else
                    sizer->AddSpacer( FromDIP( 20 ) );

                sizer->AddSpacer( FromDIP( 5 ) );
                sizer->Add( setting->ctl_visibility, 0, flags, FromDIP( 2 ) );
                sizer->AddSpacer( FromDIP( 5 ) );
                sizer->Add( setting->ctl_text, 1, flags, FromDIP( 2 ) );
                sizer->Add( countLbl, 0, flags | wxRIGHT, FromDIP( 6 ) );

                m_netclassOuterSizer->Add( setting->ctl_panel, 0, wxEXPAND, 0 );
                m_netclassOuterSizer->AddSpacer( FromDIP( 2 ) );

                setting->ctl_visibility->Bind( TOGGLE_CHANGED,
                                               &APPEARANCE_CONTROLS::onNetclassVisibilityChanged,
                                               this );

                // Single-click toggles quick filter on the Nets list above
                auto clickFilterHandler =
                        [this, name]( wxMouseEvent& aEvt )
                        {
                            m_activeNetclassFilter = ( m_activeNetclassFilter == name ) ? wxString() : name;
                            applyNetFilterAndMeta( false );
                            // Update row highlight styling without tearing down rows
                            const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
                            for( const auto& [ncName, s] : m_netclassSettingsMap )
                            {
                                if( !s )
                                    continue;
                                const bool     act = ( !m_activeNetclassFilter.IsEmpty() && m_activeNetclassFilter == ncName );
                                const wxColour bg  = act ? pal.accentBlueSoftBg : m_layerPanelColour;
                                if( s->ctl_panel )
                                {
                                    s->ctl_panel->SetBackgroundColour( bg );
                                    s->ctl_panel->Refresh( false );
                                }
                                if( s->ctl_text )
                                {
                                    s->ctl_text->SetForegroundColour( act ? pal.accentBlueSoftFg : pal.textPrimary );
                                    s->ctl_text->SetFont( LixteenMakeRoleFont(
                                            LIXTEEN_FONT_ROLE::BODY_SECONDARY,
                                            act ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL ) );
                                    s->ctl_text->Refresh( false );
                                }
                                if( s->ctl_count )
                                {
                                    s->ctl_count->SetBackgroundColour( bg );
                                    s->ctl_count->Refresh( false );
                                }
                                if( s->ctl_panel )
                                    s->ctl_panel->Layout();
                                if( s->ctl_dot_swatch )
                                    s->ctl_dot_swatch->SetSurfaceBg( bg );
                                if( s->ctl_visibility )
                                {
                                    s->ctl_visibility->SetBackgroundColour( bg );
                                    s->ctl_visibility->Refresh( false );
                                }
                            }
                            aEvt.Skip();
                        };
                setting->ctl_panel->Bind( wxEVT_LEFT_UP, clickFilterHandler );
                setting->ctl_text->Bind( wxEVT_LEFT_UP, clickFilterHandler );
                countLbl->Bind( wxEVT_LEFT_UP, clickFilterHandler );

                auto dclickHandler =
                        [this, name, isDefaultClass]( wxMouseEvent& )
                        {
                            if( isDefaultClass )
                                promptCreateNewNetclass();
                            else
                                promptManageNetclassMembers( name );
                            passOnFocus();
                        };
                setting->ctl_panel->Bind( wxEVT_LEFT_DCLICK, dclickHandler );
                setting->ctl_text->Bind( wxEVT_LEFT_DCLICK, dclickHandler );
                countLbl->Bind( wxEVT_LEFT_DCLICK, dclickHandler );

                auto menuHandler =
                        [this, name, isDefaultClass]( wxMouseEvent& )
                        {
                            wxMenu menu;
                            buildNetClassMenu( menu, isDefaultClass, name );

                            m_contextMenuNetclass = name;
                            LixteenPrepareWindowForPopupMenu( this );
                            PopupMenu( &menu );
                        };

                setting->ctl_panel->Bind( wxEVT_RIGHT_DOWN, menuHandler );
                setting->ctl_visibility->Bind( wxEVT_RIGHT_DOWN, menuHandler );
                if( setting->ctl_dot_swatch )
                    setting->ctl_dot_swatch->Bind( wxEVT_RIGHT_DOWN, menuHandler );
                setting->ctl_text->Bind( wxEVT_RIGHT_DOWN, menuHandler );
                countLbl->Bind( wxEVT_RIGHT_DOWN, menuHandler );
            };

    std::vector<wxString> names;

    for( const auto& [name, netclass] : netSettings->GetNetclasses() )
        names.emplace_back( name );

    std::sort( names.begin(), names.end() );

    int idx = wxID_HIGHEST;

    m_netclassIdMap[idx] = netSettings->GetDefaultNetclass()->GetName();
    appendNetclass( idx++, netSettings->GetDefaultNetclass(), true );

    for( const wxString& name : names )
    {
        m_netclassIdMap[idx] = name;
        appendNetclass( idx++, netSettings->GetNetclasses().at( name ) );
    }

    if( m_netclassCountPill )
        m_netclassCountPill->SetLabel( wxString::Format( wxS( "%zu" ), names.size() + 1 ) );

    if( m_paneNetDisplayOptions )
        m_paneNetDisplayOptions->SetLabel( wxString::FromUTF8( "网络显示选项" ) );
    if( m_txtNetDisplayTitle )
        m_txtNetDisplayTitle->SetLabel( wxString::FromUTF8( "网络颜色" ) );
    if( m_txtRatsnestVisibility )
        m_txtRatsnestVisibility->SetLabel( wxString::FromUTF8( "飞线显示" ) );

    m_netclassOuterSizer->Layout();
    m_netclassScrolledWindow->FitInside();

    m_netsTable->Rebuild();
    syncNetsListFromBoard();
    m_panelNets->GetSizer()->Layout();
    m_panelNetclasses->GetSizer()->Layout();
}


static void syncProjectChoices( wxChoice* aChoice,
                                const std::vector<std::pair<wxString, void*>>& aRows )
{
    bool same = aChoice->GetCount() == aRows.size();
    for( unsigned i = 0; same && i < aRows.size(); ++i )
        same = aChoice->GetString( i ) == aRows[i].first;

    if( !same )
    {
        aChoice->Clear();
        for( const auto& [name, data] : aRows )
            aChoice->Append( name, data );
    }
    else
    {
        for( unsigned i = 0; i < aRows.size(); ++i )
        {
            if( aChoice->GetClientData( i ) != aRows[i].second )
                aChoice->SetClientData( i, aRows[i].second );
        }
    }
}


void APPEARANCE_CONTROLS::rebuildLayerPresetsWidget( bool aReset )
{
    m_presetsLabel->SetLabel( wxString::Format( wxString::FromUTF8( "预设 (%s+Tab)" ),
                                                KeyNameFromKeyCode( PRESET_SWITCH_KEY ) ) );

    if( aReset )
        m_presetMRU.clear();

    // A restored project's map may have new addresses even with identical
    // captions. Rebind client data without tearing down native list items.
    std::vector<std::pair<wxString, void*>> rows;
    int default_idx = 0;
    std::vector<std::pair<wxString, void*>> userPresets;

    // m_layerPresets is alphabetical: m_presetMRU should also be alphabetical, but m_cbLayerPresets
    // is split into build-in and user sections.
    for( auto& [name, preset] : m_layerPresets )
    {
        const wxString translatedName = wxGetTranslation( name );
        void*          userData = static_cast<void*>( &preset );

        if( preset.readOnly )
        {
            if( name == presetAllLayers.name )
                default_idx = static_cast<int>( rows.size() );
            rows.emplace_back( translatedName, userData );
        }
        else
            userPresets.push_back( { name, userData } );

        if( aReset )
            m_presetMRU.push_back( translatedName );

    }

    if( !userPresets.empty() )
    {
        rows.emplace_back( wxT( "---" ), nullptr );
        rows.insert( rows.end(), userPresets.begin(), userPresets.end() );
    }

    rows.emplace_back( wxT( "---" ), nullptr );
    rows.emplace_back( _( "Save preset..." ), nullptr );
    rows.emplace_back( _( "Delete preset..." ), nullptr );
    syncProjectChoices( m_cbLayerPresets, rows );

    // At least the built-in presets should always be present
    wxASSERT( !m_layerPresets.empty() );

    if( aReset )
    {
        // Default preset: all layers
        m_cbLayerPresets->SetSelection( default_idx );
        m_currentPreset = &m_layerPresets[presetAllLayers.name];
    }
}


void APPEARANCE_CONTROLS::syncLayerPresetSelection()
{
    LSET    visibleLayers  = getVisibleLayers();
    GAL_SET visibleObjects = getVisibleObjects();
    bool    flipBoard = m_cbFlipBoard->GetValue();

    auto it = std::find_if( m_layerPresets.begin(), m_layerPresets.end(),
                            [&]( const std::pair<const wxString, LAYER_PRESET>& aPair )
                            {
                                return ( aPair.second.layers == visibleLayers
                                         && aPair.second.renderLayers == visibleObjects
                                         && aPair.second.flipBoard == flipBoard );
                            } );

    if( it != m_layerPresets.end() )
    {
        // Select the right m_cbLayersPresets item.
        // but these items are translated if they are predefined items.
        bool do_translate = it->second.readOnly;
        wxString text = do_translate ? wxGetTranslation( it->first ) : it->first;

        m_cbLayerPresets->SetStringSelection( text );
    }
    else
    {
        m_cbLayerPresets->SetSelection( m_cbLayerPresets->GetCount() - 3 ); // separator
    }

    m_currentPreset = static_cast<LAYER_PRESET*>( m_cbLayerPresets->GetClientData( m_cbLayerPresets->GetSelection() ) );
}


void APPEARANCE_CONTROLS::updateLayerPresetSelection( const wxString& aName )
{
    // look at m_layerPresets to know if aName is a read only preset, or a user preset.
    // Read only presets have translated names in UI, so we have to use
    // a translated name in UI selection.
    // But for a user preset name we should search for aName (not translated)
    wxString ui_label = aName;

    for( std::pair<const wxString, LAYER_PRESET>& pair : m_layerPresets )
    {
        if( pair.first != aName )
            continue;

        if( pair.second.readOnly == true )
            ui_label = wxGetTranslation( aName );

        break;
    }

    int idx = m_cbLayerPresets->FindString( ui_label );

    if( idx >= 0 && m_cbLayerPresets->GetSelection() != idx )
    {
        m_cbLayerPresets->SetSelection( idx );
        m_currentPreset = static_cast<LAYER_PRESET*>( m_cbLayerPresets->GetClientData( idx ) );
    }
    else if( idx < 0 )
    {
        m_cbLayerPresets->SetSelection( m_cbLayerPresets->GetCount() - 3 ); // separator
    }
}


void APPEARANCE_CONTROLS::onLayerPresetChanged( wxCommandEvent& aEvent )
{
    int count = m_cbLayerPresets->GetCount();
    int index = m_cbLayerPresets->GetSelection();

    auto resetSelection =
            [&]()
            {
                if( m_currentPreset )
                    m_cbLayerPresets->SetStringSelection( m_currentPreset->name );
                else
                    m_cbLayerPresets->SetSelection( m_cbLayerPresets->GetCount() - 3 );
            };

    if( index == count - 2 )
    {
        // Save current state to new preset
        wxString name;

        if( m_lastSelectedUserPreset )
            name = m_lastSelectedUserPreset->name;

        wxTextEntryDialog dlg( wxGetTopLevelParent( this ), _( "Layer preset name:" ),
                               _( "Save Layer Preset" ), name );

        if( dlg.ShowModal() != wxID_OK )
        {
            resetSelection();
            return;
        }

        name = dlg.GetValue();
        bool exists = m_layerPresets.count( name );

        if( !exists )
        {
            m_layerPresets[name] = LAYER_PRESET( name, getVisibleLayers(), getVisibleObjects(),
                                                 UNSELECTED_LAYER, m_cbFlipBoard->GetValue() );
        }

        LAYER_PRESET* preset = &m_layerPresets[name];

        if( !exists )
        {
            rebuildLayerPresetsWidget( false );
            index = m_cbLayerPresets->FindString( name );
        }
        else if( preset->readOnly )
        {
            wxMessageBox( _( "Default presets cannot be modified.\nPlease use a different name." ),
                          _( "Error" ), wxOK | wxICON_ERROR, wxGetTopLevelParent( this ) );
            resetSelection();
            return;
        }
        else
        {
            // Ask the user if they want to overwrite the existing preset
            if( !IsOK( wxGetTopLevelParent( this ), _( "Overwrite existing preset?" ) ) )
            {
                resetSelection();
                return;
            }

            preset->layers       = getVisibleLayers();
            preset->renderLayers = getVisibleObjects();
            preset->flipBoard    = m_cbFlipBoard->GetValue();

            index = m_cbLayerPresets->FindString( name );

            if( m_presetMRU.Index( name ) != wxNOT_FOUND )
                m_presetMRU.Remove( name );
        }

        m_currentPreset = preset;
        m_cbLayerPresets->SetSelection( index );
        m_presetMRU.Insert( name, 0 );

        return;
    }
    else if( index == count - 1 )
    {
        // Delete a preset
        wxArrayString headers;
        std::vector<wxArrayString> items;

        headers.Add( _( "Presets" ) );

        for( std::pair<const wxString, LAYER_PRESET>& pair : m_layerPresets )
        {
            if( !pair.second.readOnly )
            {
                wxArrayString item;
                item.Add( pair.first );
                items.emplace_back( item );
            }
        }

        EDA_LIST_DIALOG dlg( m_frame, _( "Delete Preset" ), headers, items );
        dlg.SetListLabel( _( "Select preset:" ) );

        if( dlg.ShowModal() == wxID_OK )
        {
            wxString presetName = dlg.GetTextSelection();
            int idx = m_cbLayerPresets->FindString( presetName );

            if( idx != wxNOT_FOUND )
            {
                m_layerPresets.erase( presetName );

                m_cbLayerPresets->Delete( idx );
                m_currentPreset = nullptr;
            }

            if( m_presetMRU.Index( presetName ) != wxNOT_FOUND )
                m_presetMRU.Remove( presetName );
        }

        resetSelection();
        return;
    }
    else if( m_cbLayerPresets->GetString( index ) == wxT( "---" ) )
    {
        // Separator: reject the selection
        resetSelection();
        return;
    }

    // Store the objects visibility settings if the preset is not a user preset,
    // to be reused when selecting a new built-in layer preset, even if a previous
    // user preset has changed the object visibility
    if( !m_currentPreset || m_currentPreset->readOnly )
    {
        m_lastBuiltinPreset.renderLayers = getVisibleObjects();
    }

    LAYER_PRESET* preset = static_cast<LAYER_PRESET*>( m_cbLayerPresets->GetClientData( index ) );
    m_currentPreset = preset;

    m_lastSelectedUserPreset = ( !preset || preset->readOnly ) ? nullptr : preset;

    if( preset )
    {
        // Change board layers visibility, but do not change objects visibility
        LAYER_PRESET curr_layers_choice = *preset;

        // For predefined presets that do not manage objects visibility, use
        // the objects visibility settings of the last used predefined preset.
        if( curr_layers_choice.readOnly )
            curr_layers_choice.renderLayers = m_lastBuiltinPreset.renderLayers;

        doApplyLayerPreset( curr_layers_choice );
    }

    if( !m_currentPreset->name.IsEmpty() )
    {
        const wxString translatedName = wxGetTranslation( m_currentPreset->name );

        if( m_presetMRU.Index( translatedName ) != wxNOT_FOUND )
            m_presetMRU.Remove( translatedName );

        m_presetMRU.Insert( translatedName, 0 );
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::doApplyLayerPreset( const LAYER_PRESET& aPreset )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    setVisibleLayers( aPreset.layers );
    setVisibleObjects( aPreset.renderLayers );

    // If the preset doesn't have an explicit active layer to restore, we can at least
    // force the active layer to be something in the preset's layer set
    PCB_LAYER_ID activeLayer = UNSELECTED_LAYER;

    if( aPreset.activeLayer != UNSELECTED_LAYER )
        activeLayer = aPreset.activeLayer;
    else if( aPreset.layers.any() && !aPreset.layers.test( m_frame->GetActiveLayer() ) )
        activeLayer = *aPreset.layers.Seq().begin();

    LSET boardLayers = board->GetLayerSet();

    if( activeLayer != UNSELECTED_LAYER && boardLayers.Contains( activeLayer ) )
        m_frame->SetActiveLayer( activeLayer );

    if( !m_isFpEditor )
        m_frame->GetCanvas()->SyncLayersVisibility( board );

    PCB_DISPLAY_OPTIONS options = m_frame->GetDisplayOptions();
    options.m_FlipBoardView = aPreset.flipBoard;
    m_frame->SetDisplayOptions( options, false );

    m_frame->GetCanvas()->Refresh();

    syncColorsAndVisibility();
    UpdateDisplayOptions();
}


void APPEARANCE_CONTROLS::rebuildViewportsWidget()
{
    m_viewportsLabel->SetLabel( wxString::Format( wxString::FromUTF8( "视角 (%s+Tab)" ),
                                                  KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ) ) );

    std::vector<std::pair<wxString, void*>> rows;

    for( std::pair<const wxString, VIEWPORT>& pair : m_viewports )
        rows.emplace_back( pair.first, &pair.second );

    rows.emplace_back( wxT( "---" ), nullptr );
    rows.emplace_back( _( "Save viewport..." ), nullptr );
    rows.emplace_back( _( "Delete viewport..." ), nullptr );
    syncProjectChoices( m_cbViewports, rows );

    m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );
    m_lastSelectedViewport = nullptr;
}


void APPEARANCE_CONTROLS::updateViewportSelection( const wxString& aName )
{
    int idx = m_cbViewports->FindString( aName );

    if( idx >= 0 && idx < (int)m_cbViewports->GetCount() - 3 /* separator */ )
    {
        m_cbViewports->SetSelection( idx );
        m_lastSelectedViewport = static_cast<VIEWPORT*>( m_cbViewports->GetClientData( idx ) );
    }
    else if( idx < 0 )
    {
        m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 ); // separator
        m_lastSelectedViewport = nullptr;
    }
}


void APPEARANCE_CONTROLS::onViewportChanged( wxCommandEvent& aEvent )
{
    int count = m_cbViewports->GetCount();
    int index = m_cbViewports->GetSelection();

    if( index >= 0 && index < count - 3 )
    {
        VIEWPORT* viewport = static_cast<VIEWPORT*>( m_cbViewports->GetClientData( index ) );

        wxCHECK( viewport, /* void */ );

        doApplyViewport( *viewport );

        if( !viewport->name.IsEmpty() )
        {
            if( m_viewportMRU.Index( viewport->name ) != wxNOT_FOUND )
                m_viewportMRU.Remove( viewport->name );

            m_viewportMRU.Insert( viewport->name, 0 );
        }
    }
    else if( index == count - 2 )
    {
        // Save current state to new preset
        wxString name;

        wxTextEntryDialog dlg( wxGetTopLevelParent( this ), _( "Viewport name:" ), _( "Save Viewport" ), name );

        if( dlg.ShowModal() != wxID_OK )
        {
            if( m_lastSelectedViewport )
                m_cbViewports->SetStringSelection( m_lastSelectedViewport->name );
            else
                m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );

            return;
        }

        name = dlg.GetValue();
        bool exists = m_viewports.count( name );

        if( !exists )
        {
            m_viewports[name] = VIEWPORT( name, m_frame->GetCanvas()->GetView()->GetViewport() );

            index = m_cbViewports->Insert( name, index-1, static_cast<void*>( &m_viewports[name] ) );
        }
        else
        {
            m_viewports[name].rect = m_frame->GetCanvas()->GetView()->GetViewport();
            index = m_cbViewports->FindString( name );

            if( m_viewportMRU.Index( name ) != wxNOT_FOUND )
                m_viewportMRU.Remove( name );
        }

        m_cbViewports->SetSelection( index );
        m_viewportMRU.Insert( name, 0 );

        return;
    }
    else if( index == count - 1 )
    {
        // Delete an existing viewport
        wxArrayString headers;
        std::vector<wxArrayString> items;

        headers.Add( _( "Viewports" ) );

        for( std::pair<const wxString, VIEWPORT>& pair : m_viewports )
        {
            wxArrayString item;
            item.Add( pair.first );
            items.emplace_back( item );
        }

        EDA_LIST_DIALOG dlg( m_frame, _( "Delete Viewport" ), headers, items );
        dlg.SetListLabel( _( "Select viewport:" ) );

        if( dlg.ShowModal() == wxID_OK )
        {
            wxString viewportName = dlg.GetTextSelection();
            int idx = m_cbViewports->FindString( viewportName );

            if( idx != wxNOT_FOUND )
            {
                m_viewports.erase( viewportName );
                m_cbViewports->Delete( idx );
            }

            if( m_viewportMRU.Index( viewportName ) != wxNOT_FOUND )
                m_viewportMRU.Remove( viewportName );
        }

        if( m_lastSelectedViewport )
            m_cbViewports->SetStringSelection( m_lastSelectedViewport->name );
        else
            m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );

        return;
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::doApplyViewport( const VIEWPORT& aViewport )
{
    m_frame->GetCanvas()->GetView()->SetViewport( aViewport.rect );
    m_frame->GetCanvas()->Refresh();
}


void APPEARANCE_CONTROLS::OnColorSwatchChanged( wxCommandEvent& aEvent )
{
    COLOR_SWATCH* swatch   = static_cast<COLOR_SWATCH*>( aEvent.GetEventObject() );
    COLOR4D       newColor = swatch->GetSwatchColor();
    int           layer    = swatch->GetId();

    COLOR_SETTINGS* cs = m_frame->GetColorSettings();

    cs->SetColor( layer, newColor );
    m_frame->GetSettingsManager()->SaveColorSettings( cs, "board" );

    m_frame->GetCanvas()->UpdateColors();

    KIGFX::VIEW* view = m_frame->GetCanvas()->GetView();
    view->UpdateLayerColor( layer );
    view->UpdateLayerColor( GetNetnameLayer( layer ) );

    if( IsCopperLayer( layer ) )
    {
        view->UpdateLayerColor( ZONE_LAYER_FOR( layer ) );
        view->UpdateLayerColor( VIA_COPPER_LAYER_FOR( layer ) );
        view->UpdateLayerColor( PAD_COPPER_LAYER_FOR( layer ) );
        view->UpdateLayerColor( CLEARANCE_LAYER_FOR( layer ) );
    }

    // Update the bitmap of the layer box
    if( m_frame->IsType( FRAME_PCB_EDITOR ) )
        static_cast<PCB_EDIT_FRAME*>( m_frame )->ReCreateLayerBox( false );

    m_frame->GetCanvas()->Refresh();

    if( layer == LAYER_PCB_BACKGROUND )
        m_frame->SetDrawBgColor( newColor );

    passOnFocus();
}


void APPEARANCE_CONTROLS::updateOpacityReadout( APPEARANCE_SETTING* aSetting, int aTransparencyPct )
{
    if( !aSetting )
        return;

    const int pct = std::clamp( aTransparencyPct, 0, 100 );

    if( aSetting->ctl_opacity_pct )
        aSetting->ctl_opacity_pct->SetLabel( wxString::Format( "%d%%", pct ) );

    const wxString tip = wxString::Format(
            wxString::FromUTF8(
                    "%s透明度 %d%%（不透明度 %d%%）\n左 0%% 实心 → 右 100%% 全透 · 点击百分比数字可精确输入" ),
            aSetting->label, pct, 100 - pct );

    if( aSetting->ctl_opacity )
        aSetting->ctl_opacity->SetToolTip( tip );
    if( aSetting->ctl_opacity_pct )
        aSetting->ctl_opacity_pct->SetToolTip( tip );
}


void APPEARANCE_CONTROLS::onObjectOpacitySlider( int aLayer, float aOpacity, bool aPersistGlobal )
{
    const double        clamped = std::clamp( static_cast<double>( aOpacity ), 0.0, 1.0 );
    PCB_DISPLAY_OPTIONS options = m_frame->GetDisplayOptions();

    switch( aLayer )
    {
    case static_cast<int>( LAYER_TRACKS ):        options.m_TrackOpacity       = clamped; break;
    case static_cast<int>( LAYER_VIAS ):          options.m_ViaOpacity         = clamped; break;
    case static_cast<int>( LAYER_PADS ):          options.m_PadOpacity         = clamped; break;
    case static_cast<int>( LAYER_ZONES ):         options.m_ZoneOpacity        = clamped; break;
    case static_cast<int>( LAYER_DRAW_BITMAPS ):  options.m_ImageOpacity       = clamped; break;
    case static_cast<int>( LAYER_FILLED_SHAPES ): options.m_FilledShapeOpacity = clamped; break;
    default: return;
    }

    m_frame->SetDisplayOptions( options );

    const int transPct = std::clamp(
            static_cast<int>( std::lround( ( 1.0 - clamped ) * 100.0 ) ), 0, 100 );
    if( auto it = m_objectSettingsMap.find( ToGalLayer( aLayer ) ); it != m_objectSettingsMap.end() )
        updateOpacityReadout( it->second, transPct );

    if( !m_isFpEditor )
    {
        PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings();
        if( cfg && cfg->m_Display.m_OverrideAllBoardOpacity )
        {
            switch( aLayer )
            {
            case static_cast<int>( LAYER_TRACKS ):        cfg->m_Display.m_DefaultTrackOpacity       = clamped; break;
            case static_cast<int>( LAYER_VIAS ):          cfg->m_Display.m_DefaultViaOpacity         = clamped; break;
            case static_cast<int>( LAYER_PADS ):          cfg->m_Display.m_DefaultPadOpacity         = clamped; break;
            case static_cast<int>( LAYER_ZONES ):         cfg->m_Display.m_DefaultZoneOpacity        = clamped; break;
            case static_cast<int>( LAYER_DRAW_BITMAPS ):  cfg->m_Display.m_DefaultImageOpacity       = clamped; break;
            case static_cast<int>( LAYER_FILLED_SHAPES ): cfg->m_Display.m_DefaultFilledShapeOpacity = clamped; break;
            default: break;
            }

            m_frame->Prj().GetLocalSettings().m_HasCustomOpacity = false;

            if( aPersistGlobal && m_frame->GetSettingsManager() )
                m_frame->GetSettingsManager()->Save( cfg );
        }
        else
        {
            m_frame->Prj().GetLocalSettings().m_HasCustomOpacity = true;
        }
    }

    if( aPersistGlobal )
        passOnFocus();
}


void APPEARANCE_CONTROLS::promptEditTransparencyPct( int aLayer )
{
    auto it = m_objectSettingsMap.find( ToGalLayer( aLayer ) );
    if( it == m_objectSettingsMap.end() || !it->second )
        return;

    APPEARANCE_SETTING* setting = it->second;
    const int           curPct  = setting->ctl_opacity ? setting->ctl_opacity->GetValue() : 0;

    wxTextEntryDialog dlg(
            this,
            wxString::Format(
                    wxString::FromUTF8( "请输入「%s」的透明度百分比（0 = 完全不透明，100 = 完全透明）：" ),
                    setting->label ),
            wxString::FromUTF8( "精确设置透明度" ),
            wxString::Format( "%d", curPct ) );
    LixteenApplyRecursiveDialogTheme( &dlg );

    if( dlg.ShowModal() != wxID_OK )
    {
        passOnFocus();
        return;
    }

    wxString raw = dlg.GetValue();
    raw.Trim( true ).Trim( false );
    raw.Replace( wxT( "%" ), wxString() );
    raw.Replace( wxString::FromUTF8( "％" ), wxString() );
    raw.Trim( true ).Trim( false );

    double val = 0.0;
    if( !raw.ToDouble( &val ) )
    {
        passOnFocus();
        return;
    }

    const int newPct = std::clamp( static_cast<int>( std::lround( val ) ), 0, 100 );
    if( setting->ctl_opacity )
        setting->ctl_opacity->SetValue( newPct );

    onObjectOpacitySlider( aLayer, static_cast<float>( ( 100 - newPct ) / 100.0 ), true );
}


void APPEARANCE_CONTROLS::saveCurrentOpacityAsGlobalDefault()
{
    PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings();
    if( !cfg )
        return;

    const PCB_DISPLAY_OPTIONS& opts = m_frame->GetDisplayOptions();

    cfg->m_Display.m_DefaultTrackOpacity       = std::clamp( opts.m_TrackOpacity, 0.0, 1.0 );
    cfg->m_Display.m_DefaultViaOpacity         = std::clamp( opts.m_ViaOpacity, 0.0, 1.0 );
    cfg->m_Display.m_DefaultPadOpacity         = std::clamp( opts.m_PadOpacity, 0.0, 1.0 );
    cfg->m_Display.m_DefaultZoneOpacity        = std::clamp( opts.m_ZoneOpacity, 0.0, 1.0 );
    cfg->m_Display.m_DefaultFilledShapeOpacity = std::clamp( opts.m_FilledShapeOpacity, 0.0, 1.0 );
    cfg->m_Display.m_DefaultImageOpacity       = std::clamp( opts.m_ImageOpacity, 0.0, 1.0 );

    if( m_frame->GetSettingsManager() )
        m_frame->GetSettingsManager()->Save( cfg );

    if( !m_isFpEditor )
        m_frame->Prj().GetLocalSettings().m_HasCustomOpacity = false;

    if( m_opacityStatusLabel )
    {
        m_opacityStatusLabel->SetLabel(
                wxString::FromUTF8( "✓ 已设为全局默认（新建/导入生效）" ) );
        m_opacityStatusLabel->Show();
        if( m_opacityActionPanel )
            m_opacityActionPanel->Layout();
        m_objectsOuterSizer->Layout();
        m_windowObjects->FitInside();
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::resetOpacityToRecommendedDefaults()
{
    constexpr double kRecTrack = 0.95; // 5% transparency
    constexpr double kRecVia   = 0.95; // 5% transparency
    constexpr double kRecPad   = 0.95; // 5% transparency
    constexpr double kRecZone  = 0.60; // 40% transparency
    constexpr double kRecShape = 0.60; // 40% transparency
    constexpr double kRecImage = 0.60; // 40% transparency

    PCB_DISPLAY_OPTIONS opts = m_frame->GetDisplayOptions();
    opts.m_TrackOpacity       = kRecTrack;
    opts.m_ViaOpacity         = kRecVia;
    opts.m_PadOpacity         = kRecPad;
    opts.m_ZoneOpacity        = kRecZone;
    opts.m_FilledShapeOpacity = kRecShape;
    opts.m_ImageOpacity       = kRecImage;
    m_frame->SetDisplayOptions( opts );

    if( !m_isFpEditor )
        m_frame->Prj().GetLocalSettings().m_HasCustomOpacity = false;

    bool             syncedGlobal = false;
    PCBNEW_SETTINGS* cfg          = m_frame->GetPcbNewSettings();
    if( cfg && cfg->m_Display.m_OverrideAllBoardOpacity )
    {
        cfg->m_Display.m_DefaultTrackOpacity       = kRecTrack;
        cfg->m_Display.m_DefaultViaOpacity         = kRecVia;
        cfg->m_Display.m_DefaultPadOpacity         = kRecPad;
        cfg->m_Display.m_DefaultZoneOpacity        = kRecZone;
        cfg->m_Display.m_DefaultFilledShapeOpacity = kRecShape;
        cfg->m_Display.m_DefaultImageOpacity       = kRecImage;
        if( m_frame->GetSettingsManager() )
            m_frame->GetSettingsManager()->Save( cfg );
        syncedGlobal = true;
    }

    syncObjectSettings();

    if( m_opacityStatusLabel )
    {
        m_opacityStatusLabel->SetLabel(
                syncedGlobal
                        ? wxString::FromUTF8( "✓ 已恢复推荐并同步全局默认" )
                        : wxString::FromUTF8( "✓ 已恢复推荐 (5/5/5/40/40/40%)" ) );
        m_opacityStatusLabel->Show();
        if( m_opacityActionPanel )
            m_opacityActionPanel->Layout();
        m_objectsOuterSizer->Layout();
        m_windowObjects->FitInside();
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::applyOpacityActionsTheme( const wxColour& aRowFg )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    if( m_opacityActionPanel )
    {
        m_opacityActionPanel->SetBackgroundColour( m_layerPanelColour );
        m_opacityActionPanel->Refresh();
    }
    if( auto* btn = dynamic_cast<OpacityMiniPillButton*>( m_btnSaveGlobalOpacity ) )
        btn->SetPanelBg( m_layerPanelColour );
    if( auto* btn = dynamic_cast<OpacityMiniPillButton*>( m_btnResetGlobalOpacity ) )
        btn->SetPanelBg( m_layerPanelColour );

    if( m_cbOverrideAllBoardOpacity )
    {
        m_cbOverrideAllBoardOpacity->SetBackgroundColour( m_layerPanelColour );
        m_cbOverrideAllBoardOpacity->SetForegroundColour( aRowFg );
        m_cbOverrideAllBoardOpacity->Refresh();
    }
    if( m_opacityStatusLabel )
    {
        m_opacityStatusLabel->SetBackgroundColour( m_layerPanelColour );
        m_opacityStatusLabel->SetForegroundColour( pal.accentGreen );
        m_opacityStatusLabel->Refresh();
    }
}


void APPEARANCE_CONTROLS::onNetContextMenu( wxCommandEvent& aEvent )
{
    if( !m_netsGrid || m_netsGrid->GetSelectedRows().size() != 1 )
        return;

    int row = m_netsGrid->GetSelectedRows()[0];
    NET_GRID_ENTRY& net = m_netsTable->GetEntry( row );

    m_netsGrid->ClearSelection();

    switch( aEvent.GetId() )
    {
    case ID_SET_NET_COLOR:
    {
        wxGridCellEditor* editor = m_netsGrid->GetCellEditor( row, NET_GRID_TABLE::COL_COLOR );

        if( editor )
        {
            editor->BeginEdit( row, NET_GRID_TABLE::COL_COLOR, m_netsGrid );
            editor->DecRef();
        }

        break;
    }

    case ID_CLEAR_NET_COLOR:
        m_netsGrid->SetCellValue( row, NET_GRID_TABLE::COL_COLOR, wxS( "rgba(0,0,0,0)" ) );
        break;

    case ID_HIGHLIGHT_NET:
        m_frame->GetToolManager()->RunAction( PCB_ACTIONS::highlightNet, net.code );
        m_frame->GetCanvas()->Refresh();
        break;

    case ID_SELECT_NET:
        m_frame->GetToolManager()->RunAction( PCB_ACTIONS::selectNet, net.code );
        m_frame->GetCanvas()->Refresh();
        break;

    case ID_DESELECT_NET:
        m_frame->GetToolManager()->RunAction( PCB_ACTIONS::deselectNet, net.code );
        m_frame->GetCanvas()->Refresh();
        break;

    case ID_SHOW_ALL_NETS:
        m_netsTable->ShowAllNets();
        break;

    case ID_HIDE_OTHER_NETS:
        m_netsTable->HideOtherNets( net );
        break;

    default:
        break;
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::onNetclassVisibilityChanged( wxCommandEvent& aEvent )
{
    wxString className = netclassNameFromEvent( aEvent );
    bool     show      = aEvent.GetInt();
    showNetclass( className, show );
    passOnFocus();
}


void APPEARANCE_CONTROLS::showNetclass( const wxString& aClassName, bool aShow )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    m_togglingNetclassRatsnestVisibility = true;

    for( NETINFO_ITEM* net : board->GetNetInfo() )
    {
        if( net->GetNetClass()->ContainsNetclassWithName( aClassName ) )
        {
            m_frame->GetToolManager()->RunAction( aShow ? PCB_ACTIONS::showNetInRatsnest
                                                        : PCB_ACTIONS::hideNetInRatsnest,
                                                  net->GetNetCode() );

            int row = m_netsTable->GetRowByNetcode( net->GetNetCode() );

            if( row >= 0 )
                m_netsTable->SetValueAsBool( row, NET_GRID_TABLE::COL_VISIBILITY, aShow );

            if( m_netListView )
                m_netListView->UpdateNetVisibility( net->GetNetCode(), aShow );
        }
    }

    PROJECT_LOCAL_SETTINGS& localSettings = m_frame->Prj().GetLocalSettings();

    if( !aShow )
        localSettings.m_HiddenNetclasses.insert( aClassName );
    else
        localSettings.m_HiddenNetclasses.erase( aClassName );

    if( m_netsGrid )
        m_netsGrid->ForceRefresh();
    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();
    m_togglingNetclassRatsnestVisibility = false;
}


void APPEARANCE_CONTROLS::onNetclassColorChanged( wxCommandEvent& aEvent )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    COLOR_SWATCH* swatch = static_cast<COLOR_SWATCH*>( aEvent.GetEventObject() );
    wxString      netclassName = netclassNameFromEvent( aEvent );

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    std::shared_ptr<NETCLASS>      nc = netSettings->GetNetClassByName( netclassName );

    nc->SetPcbColor( swatch->GetSwatchColor() );
    netSettings->RecomputeEffectiveNetclasses();

    m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();
}


wxString APPEARANCE_CONTROLS::netclassNameFromEvent( wxEvent& aEvent )
{
    COLOR_SWATCH* s = static_cast<COLOR_SWATCH*>( aEvent.GetEventObject() );
    int classId = s->GetId();

    wxASSERT( m_netclassIdMap.count( classId ) );
    return m_netclassIdMap.at( classId );
}


void APPEARANCE_CONTROLS::onNetColorMode( wxCommandEvent& aEvent )
{
    PCB_DISPLAY_OPTIONS options = m_frame->GetDisplayOptions();

    if( m_rbNetColorAll->GetValue() )
        options.m_NetColorMode = NET_COLOR_MODE::ALL;
    else if( m_rbNetColorRatsnest->GetValue() )
        options.m_NetColorMode = NET_COLOR_MODE::RATSNEST;
    else
        options.m_NetColorMode = NET_COLOR_MODE::OFF;

    m_frame->SetDisplayOptions( options );
    m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
    passOnFocus();
}


void APPEARANCE_CONTROLS::onRatsnestMode( wxCommandEvent& aEvent )
{
    if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
    {
        if( m_rbRatsnestAllLayers->GetValue() )
        {
            cfg->m_Display.m_ShowGlobalRatsnest = true;
            cfg->m_Display.m_RatsnestMode = RATSNEST_MODE::ALL;
        }
        else if( m_rbRatsnestVisLayers->GetValue() )
        {
            cfg->m_Display.m_ShowGlobalRatsnest = true;
            cfg->m_Display.m_RatsnestMode = RATSNEST_MODE::VISIBLE;
        }
        else
        {
            cfg->m_Display.m_ShowGlobalRatsnest = false;
        }
    }

    if( PCB_EDIT_FRAME* editframe = dynamic_cast<PCB_EDIT_FRAME*>( m_frame ) )
    {
        if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
            editframe->SetElementVisibility( LAYER_RATSNEST, cfg->m_Display.m_ShowGlobalRatsnest );

        editframe->OnDisplayOptionsChanged();
        if( editframe->GetCanvas() )
        {
            editframe->GetCanvas()->RedrawRatsnest();
            editframe->GetCanvas()->Refresh();
        }
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::onNetclassContextMenu( wxCommandEvent& aEvent )
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    KIGFX::VIEW*                   view = m_frame->GetCanvas()->GetView();
    KIGFX::PCB_RENDER_SETTINGS*    rs =
            static_cast<KIGFX::PCB_RENDER_SETTINGS*>( view->GetPainter()->GetSettings() );

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    APPEARANCE_SETTING*            setting = nullptr;

    auto it = m_netclassSettingsMap.find( m_contextMenuNetclass );

    if( it != m_netclassSettingsMap.end() )
        setting = it->second;

    auto runOnNetsOfClass =
            [&]( const wxString& netClassName, std::function<void( NETINFO_ITEM* )> aFunction )
            {
                for( NETINFO_ITEM* net : board->GetNetInfo() )
                {
                    if( net->GetNetClass()->ContainsNetclassWithName( netClassName ) )
                        aFunction( net );
                }
            };

    switch( aEvent.GetId() )
    {
        case ID_MANAGE_NETCLASS_NETS:
        {
            promptManageNetclassMembers( m_contextMenuNetclass );
            break;
        }

        case ID_SET_NET_COLOR:
        {
            if( setting && setting->ctl_dot_swatch )
            {
                setting->ctl_dot_swatch->OpenColorPickerPopup();
            }
            else if( setting && setting->ctl_color )
            {
                setting->ctl_color->GetNewSwatchColor();

                COLOR4D color = setting->ctl_color->GetSwatchColor();

                if( color != COLOR4D::UNSPECIFIED )
                {
                    netSettings->GetNetClassByName( m_contextMenuNetclass )->SetPcbColor( color );
                    netSettings->RecomputeEffectiveNetclasses();
                }

                view->UpdateAllLayersColor();
                syncNetsListFromBoard();
            }

            break;
        }

        case ID_CLEAR_NET_COLOR:
        {
            if( setting )
            {
                if( setting->ctl_dot_swatch )
                    setting->ctl_dot_swatch->SetSwatchColor( COLOR4D::UNSPECIFIED, false );
                if( setting->ctl_color )
                    setting->ctl_color->SetSwatchColor( COLOR4D( 0, 0, 0, 0 ), true );

                netSettings->GetNetClassByName( m_contextMenuNetclass )->SetPcbColor( COLOR4D::UNSPECIFIED );
                netSettings->RecomputeEffectiveNetclasses();

                view->UpdateAllLayersColor();
                syncNetsListFromBoard();
            }

            break;
        }

        case ID_USE_SCHEMATIC_NET_COLOR:
        {
            if( setting )
            {
                std::shared_ptr<NETCLASS> nc = netSettings->GetNetClassByName( m_contextMenuNetclass );
                const KIGFX::COLOR4D ncColor = nc->GetSchematicColor();

                if( setting->ctl_dot_swatch )
                    setting->ctl_dot_swatch->SetSwatchColor( ncColor, false );
                if( setting->ctl_color )
                    setting->ctl_color->SetSwatchColor( ncColor, true );

                netSettings->GetNetClassByName( m_contextMenuNetclass )->SetPcbColor( ncColor );
                netSettings->RecomputeEffectiveNetclasses();

                view->UpdateAllLayersColor();
                syncNetsListFromBoard();
            }

            break;
        }

        case ID_HIGHLIGHT_NET:
        {
            if( !m_contextMenuNetclass.IsEmpty() )
            {
                bool first = true;
                runOnNetsOfClass( m_contextMenuNetclass,
                        [&]( NETINFO_ITEM* aItem )
                        {
                            int code = aItem->GetNetCode();

                            if( first )
                            {
                                board->SetHighLightNet( code );
                                rs->SetHighlight( true, code );
                                first = false;
                            }
                            else
                            {
                                board->SetHighLightNet( code, true );
                                rs->SetHighlight( true, code, true );
                            }
                        } );

                view->UpdateAllLayersColor();
                board->HighLightON();
            }

            break;
        }

        case ID_SELECT_NET:
        case ID_DESELECT_NET:
        {
            if( !m_contextMenuNetclass.IsEmpty() )
            {
                TOOL_MANAGER* toolMgr = m_frame->GetToolManager();
                TOOL_ACTION&  action = aEvent.GetId() == ID_SELECT_NET ? PCB_ACTIONS::selectNet
                                                                       : PCB_ACTIONS::deselectNet;

                runOnNetsOfClass( m_contextMenuNetclass,
                        [&]( NETINFO_ITEM* aItem )
                        {
                            toolMgr->RunAction( action, aItem->GetNetCode() );
                        } );
            }
            break;
        }


        case ID_SHOW_ALL_NETS:
        {
            showNetclass( NETCLASS::Default );
            wxASSERT( m_netclassSettingsMap.count( NETCLASS::Default ) );
            m_netclassSettingsMap.at( NETCLASS::Default )->ctl_visibility->SetValue( true );

            for( const auto& [name, netclass] : netSettings->GetNetclasses() )
            {
                showNetclass( name );

                if( m_netclassSettingsMap.count( name ) )
                    m_netclassSettingsMap.at( name )->ctl_visibility->SetValue( true );
            }

            break;
        }

        case ID_HIDE_OTHER_NETS:
        {
            bool showDefault = m_contextMenuNetclass == NETCLASS::Default;
            showNetclass( NETCLASS::Default, showDefault );
            wxASSERT( m_netclassSettingsMap.count( NETCLASS::Default ) );
            m_netclassSettingsMap.at( NETCLASS::Default )->ctl_visibility->SetValue( showDefault );

            for( const auto& [name, netclass] : netSettings->GetNetclasses() )
            {
                bool show = ( name == m_contextMenuNetclass );

                showNetclass( name, show );

                if( m_netclassSettingsMap.count( name ) )
                    m_netclassSettingsMap.at( name )->ctl_visibility->SetValue( show );
            }

            break;
        }

        default:
            break;
    }

    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();

    m_contextMenuNetclass.clear();
}


void APPEARANCE_CONTROLS::passOnFocus()
{
    m_focusOwner->SetFocus();
}


void APPEARANCE_CONTROLS::onReadOnlySwatch()
{
    WX_INFOBAR* infobar = m_frame->GetInfoBar();

    wxHyperlinkCtrl* button = new wxHyperlinkCtrl( infobar, wxID_ANY, _( "Open Preferences" ), wxEmptyString );

    button->Bind( wxEVT_COMMAND_HYPERLINK, std::function<void( wxHyperlinkEvent& aEvent )>(
            [&]( wxHyperlinkEvent& aEvent )
            {
                 m_frame->ShowPreferences( wxEmptyString, wxEmptyString );
            } ) );

    infobar->RemoveAllButtons();
    infobar->AddButton( button );
    infobar->AddCloseButton();

    infobar->ShowMessageFor( _( "The current color theme is read-only.  Create a new theme in Preferences to "
                                "enable color editing." ),
                             10000, wxICON_INFORMATION );
}


void APPEARANCE_CONTROLS::RefreshCollapsiblePanes()
{
    m_paneLayerDisplayOptions->Refresh();
}


bool APPEARANCE_CONTROLS::IsTogglingNetclassRatsnestVisibility()
{
    return m_togglingNetclassRatsnestVisibility;
}


void APPEARANCE_CONTROLS::promptCreateNewNetclass( const std::vector<wxString>& aPreselectedNets )
{
    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board )
        return;

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    if( !netSettings )
        return;

    const bool   hasPreselected = !aPreselectedNets.empty();
    wxString     suggestedName;
    wxString     suggestedWildcard;
    if( hasPreselected )
        LixteenSuggestNetclassFromNames( aPreselectedNets, suggestedName, suggestedWildcard );

    const std::shared_ptr<NETCLASS> defNc = netSettings->GetDefaultNetclass();
    const double defWidthMm = defNc && defNc->HasTrackWidth() ? pcbIUScale.IUTomm( defNc->GetTrackWidth() ) : 0.25;
    const double defClearMm = defNc && defNc->HasClearance()  ? pcbIUScale.IUTomm( defNc->GetClearance() )  : 0.20;
    const double defViaDiaMm   = defNc && defNc->HasViaDiameter() ? pcbIUScale.IUTomm( defNc->GetViaDiameter() ) : 0.60;
    const double defViaDrillMm = defNc && defNc->HasViaDrill()    ? pcbIUScale.IUTomm( defNc->GetViaDrill() )    : 0.30;

    const wxString dlgTitle = hasPreselected
                                      ? wxString::Format(
                                                wxString::FromUTF8( "将已选 %zu 条网络新建为网络类" ),
                                                aPreselectedNets.size() )
                                      : wxString::FromUTF8( "新建网络类" );

    wxDialog dlg( m_frame, wxID_ANY, dlgTitle,
                  wxDefaultPosition, FromDIP( wxSize( 440, hasPreselected ? 430 : 330 ) ),
                  wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER );

    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* form = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
    form->AddGrowableCol( 1, 1 );

    auto addRow = [&]( const char* aLbl, wxWindow* aCtrl )
    {
        auto* st = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( aLbl ) );
        form->Add( st, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
        form->Add( aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );
    };

    auto* nameCtrl = new wxTextCtrl( &dlg, wxID_ANY, suggestedName );
    nameCtrl->SetHint( wxString::FromUTF8( "如 PL_DDR4_DQ / Power_5V / HighSpeed" ) );
    addRow( "网络类名称", nameCtrl );

    // Membership assignment mode (shown when creating from selected nets)
    int                          assignMode        = 0; // 0 = exact selected, 1 = wildcard rule
    LixteenMiniSegmentedControl* assignModeSeg     = nullptr;
    wxTextCtrl*                  wildcardCtrl      = nullptr;
    wxStaticText*                wildcardCountLbl  = nullptr;
    wxPanel*                     wildcardRowPanel  = nullptr;

    if( hasPreselected )
    {
        assignModeSeg = new LixteenMiniSegmentedControl(
                &dlg,
                { wxString::Format( wxString::FromUTF8( "精确加入 (%zu 网)" ), aPreselectedNets.size() ),
                  wxString::FromUTF8( "通配符自动归类" ) },
                nullptr );
        addRow( "成员归类方式", assignModeSeg );

        wildcardRowPanel = new wxPanel( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
        auto* wcSz = new wxBoxSizer( wxHORIZONTAL );
        wildcardCtrl = new wxTextCtrl( wildcardRowPanel, wxID_ANY, suggestedWildcard );
        wildcardCtrl->SetHint( wxString::FromUTF8( "例如 PL_DDR4_DQ* 或 13N37*" ) );
        wildcardCountLbl = new wxStaticText( wildcardRowPanel, wxID_ANY, wxEmptyString );
        wildcardCountLbl->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) );
        wcSz->Add( wildcardCtrl, 1, wxEXPAND | wxRIGHT, FromDIP( 6 ) );
        wcSz->Add( wildcardCountLbl, 0, wxALIGN_CENTER_VERTICAL );
        wildcardRowPanel->SetSizer( wcSz );

        auto* wcLabel = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "通配符规则" ) );
        form->Add( wcLabel, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
        form->Add( wildcardRowPanel, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );
        wcLabel->Hide();
        wildcardRowPanel->Hide();

        auto updateWildcardPreview = [board, wildcardCtrl, wildcardCountLbl, wildcardRowPanel]()
        {
            const wxString pat = wildcardCtrl->GetValue().Trim( true ).Trim( false );
            int            cnt = 0;
            if( !pat.IsEmpty() )
            {
                EDA_COMBINED_MATCHER matcher( pat, CTX_NETCLASS );
                for( NETINFO_ITEM* net : board->GetNetInfo() )
                {
                    if( net && net->GetNetCode() > 0 && !net->GetNetname().IsEmpty()
                        && !net->GetNetname().StartsWith( wxS( "unconnected-(" ) )
                        && matcher.Find( net->GetNetname() ) )
                    {
                        ++cnt;
                    }
                }
            }
            wildcardCountLbl->SetLabel( wxString::Format( wxString::FromUTF8( "匹配 %d 网" ), cnt ) );
            wildcardRowPanel->Layout();
        };
        updateWildcardPreview();
        wildcardCtrl->Bind( wxEVT_TEXT, [updateWildcardPreview]( wxCommandEvent& ) { updateWildcardPreview(); } );

        assignModeSeg->SetOnSelect(
                [&assignMode, wcLabel, wildcardRowPanel, &dlg, updateWildcardPreview]( int aIdx )
                {
                    assignMode = aIdx;
                    const bool isWild = ( aIdx == 1 );
                    wcLabel->Show( isWild );
                    wildcardRowPanel->Show( isWild );
                    if( isWild )
                        updateWildcardPreview();
                    dlg.Layout();
                } );

        // Compact preview of selected nets
        wxString previewStr;
        const size_t showN = std::min<size_t>( 4, aPreselectedNets.size() );
        for( size_t i = 0; i < showN; ++i )
        {
            if( i > 0 )
                previewStr += wxS( ", " );
            previewStr += aPreselectedNets[i];
        }
        if( aPreselectedNets.size() > showN )
            previewStr += wxString::Format( wxString::FromUTF8( " 等共 %zu 条网络" ), aPreselectedNets.size() );

        auto* previewLbl = new wxStaticText( &dlg, wxID_ANY, previewStr );
        previewLbl->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
        previewLbl->Wrap( FromDIP( 290 ) );
        addRow( "已选网络", previewLbl );
    }

    auto* widthCtrl = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( wxS( "%.3f" ), defWidthMm ) );
    addRow( "走线宽度 (mm)", widthCtrl );

    auto* clearCtrl = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( wxS( "%.3f" ), defClearMm ) );
    addRow( "安全间距 (mm)", clearCtrl );

    auto* viaRow = new wxBoxSizer( wxHORIZONTAL );
    auto* viaDiaCtrl   = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( wxS( "%.3f" ), defViaDiaMm ) );
    auto* viaDrillCtrl = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( wxS( "%.3f" ), defViaDrillMm ) );
    viaRow->Add( viaDiaCtrl, 1, wxEXPAND | wxRIGHT, FromDIP( 6 ) );
    viaRow->Add( new wxStaticText( &dlg, wxID_ANY, wxS( "/" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    viaRow->Add( viaDrillCtrl, 1, wxEXPAND );
    form->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "过孔外径/孔径 (mm)" ) ),
               0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    form->Add( viaRow, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );

    COLOR_SETTINGS* theme   = m_frame->GetColorSettings();
    const COLOR4D   bgColor = theme ? theme->GetColor( LAYER_PCB_BACKGROUND ) : COLOR4D::BLACK;
    auto* colorRow = new wxBoxSizer( wxHORIZONTAL );
    auto* colorDot = new LixteenNetColorDotSwatch(
            &dlg, COLOR4D::UNSPECIFIED, bgColor, wxString::FromUTF8( "网络类高亮颜色" ),
            []( const COLOR4D& ) {} );
    colorDot->SetToolTip( wxString::FromUTF8( "点击选择网络类预设高亮颜色（空心环 = 跟随默认）" ) );
    auto* colorHint = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "点击圆环选择预设高亮色（可选）" ) );
    colorHint->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    colorRow->Add( colorDot, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    colorRow->Add( colorHint, 1, wxALIGN_CENTER_VERTICAL );
    form->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "高亮颜色" ) ),
               0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    form->Add( colorRow, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );

    root->Add( form, 0, wxEXPAND | wxALL, FromDIP( 14 ) );

    auto* openMembersCb = new wxCheckBox( &dlg, wxID_ANY,
                                          wxString::FromUTF8( "创建后打开「管理网络类成员」微调窗口" ) );
    openMembersCb->SetValue( !hasPreselected );
    root->Add( openMembersCb, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 14 ) );

    auto* errLbl = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    errLbl->SetForegroundColour( wxColour( 220, 38, 38 ) );
    errLbl->Hide();
    root->Add( errLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    root->AddStretchSpacer( 1 );

    auto* btnRow   = new wxBoxSizer( wxHORIZONTAL );
    auto* cancelBn = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    auto* okBn     = new wxButton( &dlg, wxID_OK,
                                   hasPreselected ? wxString::FromUTF8( "创建并归类" )
                                                  : wxString::FromUTF8( "创建网络类" ) );
    okBn->SetDefault();
    btnRow->AddStretchSpacer( 1 );
    btnRow->Add( cancelBn, 0, wxRIGHT, FromDIP( 8 ) );
    btnRow->Add( okBn, 0 );
    root->Add( btnRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 14 ) );

    dlg.SetSizer( root );
    dlg.SetMinSize( FromDIP( wxSize( 410, hasPreselected ? 380 : 300 ) ) );
    dlg.Layout();
    dlg.CentreOnParent();
    LixteenApplyRecursiveDialogTheme( &dlg, true );
    if( colorDot )
        colorDot->SetSurfaceBg( dlg.GetBackgroundColour() );
    if( assignModeSeg )
        assignModeSeg->SetSurfaceBg( dlg.GetBackgroundColour() );
    nameCtrl->SetFocus();
    if( !suggestedName.IsEmpty() )
        nameCtrl->SelectAll();

    wxString createdName;
    okBn->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        const wxString trimmed = nameCtrl->GetValue().Trim( true ).Trim( false );
        if( trimmed.IsEmpty() )
        {
            errLbl->SetLabel( wxString::FromUTF8( "请输入网络类名称。" ) );
            errLbl->Show();
            dlg.Layout();
            nameCtrl->SetFocus();
            return;
        }
        if( trimmed.CmpNoCase( NETCLASS::Default ) == 0 || netSettings->HasNetclass( trimmed ) )
        {
            errLbl->SetLabel( wxString::FromUTF8( "该网络类名称已存在，请换一个名称。" ) );
            errLbl->Show();
            dlg.Layout();
            nameCtrl->SetFocus();
            return;
        }
        if( hasPreselected && assignMode == 1 && wildcardCtrl )
        {
            const wxString pat = wildcardCtrl->GetValue().Trim( true ).Trim( false );
            if( pat.IsEmpty() )
            {
                errLbl->SetLabel( wxString::FromUTF8( "请输入通配符匹配规则（例如 PL_DDR4_*）。" ) );
                errLbl->Show();
                dlg.Layout();
                wildcardCtrl->SetFocus();
                return;
            }
        }

        double wMm = defWidthMm, cMm = defClearMm, vdMm = defViaDiaMm, vrMm = defViaDrillMm;
        widthCtrl->GetValue().ToDouble( &wMm );
        clearCtrl->GetValue().ToDouble( &cMm );
        viaDiaCtrl->GetValue().ToDouble( &vdMm );
        viaDrillCtrl->GetValue().ToDouble( &vrMm );

        auto nc = std::make_shared<NETCLASS>( trimmed, false );
        if( wMm > 0.01 )  nc->SetTrackWidth( pcbIUScale.mmToIU( wMm ) );
        if( cMm >= 0.01 ) nc->SetClearance( pcbIUScale.mmToIU( cMm ) );
        if( vdMm > 0.05 ) nc->SetViaDiameter( pcbIUScale.mmToIU( vdMm ) );
        if( vrMm > 0.05 ) nc->SetViaDrill( pcbIUScale.mmToIU( std::min( vrMm, vdMm ) ) );
        const COLOR4D chosenCol = colorDot->GetSwatchColor();
        if( chosenCol != COLOR4D::UNSPECIFIED && chosenCol.a > 0.0 )
            nc->SetPcbColor( chosenCol );

        netSettings->SetNetclass( trimmed, nc );

        if( hasPreselected )
        {
            if( assignMode == 1 && wildcardCtrl )
            {
                const wxString pat = wildcardCtrl->GetValue().Trim( true ).Trim( false );
                if( !pat.IsEmpty() )
                    netSettings->SetNetclassPatternAssignment( pat, trimmed );
            }
            else
            {
                for( const wxString& netName : aPreselectedNets )
                {
                    if( !netName.IsEmpty() )
                        netSettings->SetNetclassPatternAssignment( netName, trimmed );
                }
            }
        }

        netSettings->ClearAllCaches();
        board->SynchronizeNetsAndNetClasses( false );
        m_frame->OnModify();
        createdName = trimmed;
        dlg.EndModal( wxID_OK );
    } );

    if( dlg.ShowModal() == wxID_OK && !createdName.IsEmpty() )
    {
        rebuildNets();
        if( m_frame->GetCanvas() )
        {
            if( m_frame->GetCanvas()->GetView() )
                m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
            m_frame->GetCanvas()->RedrawRatsnest();
            m_frame->GetCanvas()->Refresh();
        }
        if( openMembersCb->GetValue() )
        {
            promptManageNetclassMembers( createdName );
        }
    }
}


void APPEARANCE_CONTROLS::promptManageNetclassMembers( const wxString& aNetclassName )
{
    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board || aNetclassName.IsEmpty() || aNetclassName == NETCLASS::Default )
        return;

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    if( !netSettings || !netSettings->HasNetclass( aNetclassName ) )
        return;

    struct NetRowInfo
    {
        wxString name;
        wxString currentClasses;
        bool     checked         = false;
        bool     viaWildcardRule = false;
    };

    // Detect exact-name pattern assignments currently pointing to this netclass
    std::set<wxString> exactAssigned;
    for( const auto& [matcher, ncName] : netSettings->GetNetclassPatternAssignments() )
    {
        if( matcher && ncName == aNetclassName )
            exactAssigned.insert( matcher->GetPattern() );
    }

    std::vector<NetRowInfo> allNets;
    for( NETINFO_ITEM* net : board->GetNetInfo() )
    {
        if( !net || net->GetNetCode() <= 0 || net->GetNetname().IsEmpty() )
            continue;
        NetRowInfo info;
        info.name = net->GetNetname();
        const NETCLASS* eff = net->GetNetClass();
        const bool inClass = eff && eff->ContainsNetclassWithName( aNetclassName );
        info.checked         = inClass;
        info.viaWildcardRule = inClass && ( exactAssigned.count( info.name ) == 0 );
        info.currentClasses  = eff ? eff->GetHumanReadableName() : wxString( NETCLASS::Default );
        allNets.push_back( std::move( info ) );
    }
    std::sort( allNets.begin(), allNets.end(),
               []( const NetRowInfo& a, const NetRowInfo& b ) { return a.name.CmpNoCase( b.name ) < 0; } );

    wxDialog dlg( m_frame, wxID_ANY,
                  wxString::Format( wxString::FromUTF8( "管理网络类成员 · %s" ), aNetclassName ),
                  wxDefaultPosition, FromDIP( wxSize( 740, 520 ) ),
                  wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER );

    auto* root = new wxBoxSizer( wxVERTICAL );

    auto* summaryLbl = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    wxFont sumF = summaryLbl->GetFont();
    sumF.SetWeight( wxFONTWEIGHT_BOLD );
    summaryLbl->SetFont( sumF );
    root->Add( summaryLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    auto* columnsSizer = new wxBoxSizer( wxHORIZONTAL );

    // Left column: All available (unassigned to this netclass) nets
    auto* leftCol = new wxBoxSizer( wxVERTICAL );
    auto* leftHeaderLbl = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    wxFont colHdrFont = leftHeaderLbl->GetFont();
    colHdrFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    leftHeaderLbl->SetFont( colHdrFont );
    auto* leftSearchCtrl = new wxTextCtrl( &dlg, wxID_ANY, wxEmptyString );
    leftSearchCtrl->SetHint( wxString::FromUTF8( "搜索所有网络..." ) );
    auto* leftList = new wxListBox( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                    0, nullptr, wxLB_EXTENDED | wxLB_HSCROLL );
    leftCol->Add( leftHeaderLbl, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );
    leftCol->Add( leftSearchCtrl, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );
    leftCol->Add( leftList, 1, wxEXPAND );

    // Center shuttle action strip
    auto* midCol = new wxBoxSizer( wxVERTICAL );
    auto* btnAddSel = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "加入 →" ),
                                    wxDefaultPosition, FromDIP( wxSize( 96, 30 ) ) );
    auto* btnRemSel = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "← 移出" ),
                                    wxDefaultPosition, FromDIP( wxSize( 96, 30 ) ) );
    auto* btnAddAll = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "全部加入 »" ),
                                    wxDefaultPosition, FromDIP( wxSize( 96, 30 ) ) );
    auto* btnRemAll = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "« 全部移出" ),
                                    wxDefaultPosition, FromDIP( wxSize( 96, 30 ) ) );
    midCol->AddStretchSpacer( 1 );
    midCol->Add( btnAddSel, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );
    midCol->Add( btnRemSel, 0, wxEXPAND | wxBOTTOM, FromDIP( 16 ) );
    midCol->Add( btnAddAll, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );
    midCol->Add( btnRemAll, 0, wxEXPAND );
    midCol->AddStretchSpacer( 1 );

    // Right column: Already joined nets in this netclass
    auto* rightCol = new wxBoxSizer( wxVERTICAL );
    auto* rightHeaderLbl = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    rightHeaderLbl->SetFont( colHdrFont );
    auto* rightSearchCtrl = new wxTextCtrl( &dlg, wxID_ANY, wxEmptyString );
    rightSearchCtrl->SetHint( wxString::FromUTF8( "搜索已加入网络..." ) );
    auto* rightList = new wxListBox( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                     0, nullptr, wxLB_EXTENDED | wxLB_HSCROLL );
    rightCol->Add( rightHeaderLbl, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );
    rightCol->Add( rightSearchCtrl, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );
    rightCol->Add( rightList, 1, wxEXPAND );

    columnsSizer->Add( leftCol, 1, wxEXPAND );
    columnsSizer->Add( midCol, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );
    columnsSizer->Add( rightCol, 1, wxEXPAND );

    root->Add( columnsSizer, 1, wxEXPAND | wxALL, FromDIP( 12 ) );

    auto* btnRow   = new wxBoxSizer( wxHORIZONTAL );
    auto* cancelBn = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    auto* okBn     = new wxButton( &dlg, wxID_OK, wxString::FromUTF8( "保存成员变更" ) );
    okBn->SetDefault();
    btnRow->AddStretchSpacer( 1 );
    btnRow->Add( cancelBn, 0, wxRIGHT, FromDIP( 8 ) );
    btnRow->Add( okBn, 0 );
    root->Add( btnRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 12 ) );

    std::vector<size_t> leftVisible;
    std::vector<size_t> rightVisible;

    auto syncButtons = [&]()
    {
        wxArrayInt lSel, rSel;
        leftList->GetSelections( lSel );
        rightList->GetSelections( rSel );
        btnAddSel->Enable( !lSel.IsEmpty() );
        btnRemSel->Enable( !rSel.IsEmpty() );
        btnAddAll->Enable( !leftVisible.empty() );
        btnRemAll->Enable( !rightVisible.empty() );
    };

    auto rebuildLists = [&]()
    {
        const wxString lQuery = leftSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower();
        const wxString rQuery = rightSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower();

        leftVisible.clear();
        rightVisible.clear();

        wxArrayString lItems;
        wxArrayString rItems;
        int totalAvail = 0;
        int totalJoined = 0;

        for( size_t i = 0; i < allNets.size(); ++i )
        {
            const auto& n = allNets[i];
            if( n.checked )
            {
                ++totalJoined;
                if( !rQuery.IsEmpty() && n.name.Lower().Find( rQuery ) == wxNOT_FOUND )
                    continue;
                wxString txt = n.name;
                if( n.viaWildcardRule )
                    txt += wxString::FromUTF8( "   [通配规则]" );
                rItems.Add( txt );
                rightVisible.push_back( i );
            }
            else
            {
                ++totalAvail;
                if( !lQuery.IsEmpty() && n.name.Lower().Find( lQuery ) == wxNOT_FOUND )
                    continue;
                wxString txt = n.name;
                if( !n.currentClasses.IsEmpty() && n.currentClasses != NETCLASS::Default && n.currentClasses != aNetclassName )
                    txt += wxString::Format( wxString::FromUTF8( "   [%s]" ), n.currentClasses );
                lItems.Add( txt );
                leftVisible.push_back( i );
            }
        }

        leftList->Freeze();
        leftList->Set( lItems );
        leftList->Thaw();

        rightList->Freeze();
        rightList->Set( rItems );
        rightList->Thaw();

        summaryLbl->SetLabel( wxString::Format(
                wxString::FromUTF8( "网络类「%s」· 已加入 %d / 共 %zu 个网络" ),
                aNetclassName, totalJoined, allNets.size() ) );
        leftHeaderLbl->SetLabel( lQuery.IsEmpty()
                ? wxString::Format( wxString::FromUTF8( "所有未加入网络 (%d)" ), totalAvail )
                : wxString::Format( wxString::FromUTF8( "所有未加入网络 (%zu / %d)" ), leftVisible.size(), totalAvail ) );
        rightHeaderLbl->SetLabel( rQuery.IsEmpty()
                ? wxString::Format( wxString::FromUTF8( "已加入网络 (%d)" ), totalJoined )
                : wxString::Format( wxString::FromUTF8( "已加入网络 (%zu / %d)" ), rightVisible.size(), totalJoined ) );

        syncButtons();
    };

    auto moveSelectedLeftToRight = [&]()
    {
        wxArrayInt sel;
        leftList->GetSelections( sel );
        if( sel.IsEmpty() )
            return;
        for( size_t k = 0; k < sel.GetCount(); ++k )
        {
            const int pos = sel[k];
            if( pos >= 0 && static_cast<size_t>( pos ) < leftVisible.size() )
                allNets[leftVisible[static_cast<size_t>( pos )]].checked = true;
        }
        rebuildLists();
    };

    auto moveSelectedRightToLeft = [&]()
    {
        wxArrayInt sel;
        rightList->GetSelections( sel );
        if( sel.IsEmpty() )
            return;
        for( size_t k = 0; k < sel.GetCount(); ++k )
        {
            const int pos = sel[k];
            if( pos >= 0 && static_cast<size_t>( pos ) < rightVisible.size() )
            {
                auto& item = allNets[rightVisible[static_cast<size_t>( pos )]];
                if( !item.viaWildcardRule )
                    item.checked = false;
            }
        }
        rebuildLists();
    };

    leftSearchCtrl->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { rebuildLists(); } );
    rightSearchCtrl->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { rebuildLists(); } );
    leftList->Bind( wxEVT_LISTBOX, [&]( wxCommandEvent& ) { syncButtons(); } );
    rightList->Bind( wxEVT_LISTBOX, [&]( wxCommandEvent& ) { syncButtons(); } );
    leftList->Bind( wxEVT_LISTBOX_DCLICK, [&]( wxCommandEvent& ) { moveSelectedLeftToRight(); } );
    rightList->Bind( wxEVT_LISTBOX_DCLICK, [&]( wxCommandEvent& ) { moveSelectedRightToLeft(); } );

    btnAddSel->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& ) { moveSelectedLeftToRight(); } );
    btnRemSel->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& ) { moveSelectedRightToLeft(); } );
    btnAddAll->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        for( size_t idx : leftVisible )
            allNets[idx].checked = true;
        rebuildLists();
    } );
    btnRemAll->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        for( size_t idx : rightVisible )
        {
            if( !allNets[idx].viaWildcardRule )
                allNets[idx].checked = false;
        }
        rebuildLists();
    } );

    rebuildLists();

    dlg.SetSizer( root );
    dlg.SetMinSize( FromDIP( wxSize( 620, 440 ) ) );
    dlg.Layout();
    dlg.CentreOnParent();
    LixteenApplyRecursiveDialogTheme( &dlg, true );
    leftSearchCtrl->SetFocus();

    if( dlg.ShowModal() != wxID_OK )
        return;

    // Preserve all existing pattern assignments for other netclasses & wildcard rules;
    // update exact-name assignments for this netclass cleanly.
    std::set<wxString> boardNetNames;
    std::set<wxString> desiredMembers;
    for( const auto& n : allNets )
    {
        boardNetNames.insert( n.name );
        if( n.checked )
            desiredMembers.insert( n.name );
    }

    std::vector<std::pair<wxString, wxString>> keptPatterns;
    std::set<wxString> alreadyAssigned;
    for( const auto& [matcher, ncName] : netSettings->GetNetclassPatternAssignments() )
    {
        if( !matcher )
            continue;
        const wxString pat = matcher->GetPattern();
        if( ncName == aNetclassName && boardNetNames.count( pat ) > 0 )
        {
            // Exact net assignment for this netclass: keep only if still checked
            if( desiredMembers.count( pat ) > 0 )
            {
                keptPatterns.emplace_back( pat, ncName );
                alreadyAssigned.insert( pat );
            }
        }
        else
        {
            keptPatterns.emplace_back( pat, ncName );
        }
    }

    for( const auto& n : allNets )
    {
        if( n.checked && !n.viaWildcardRule && alreadyAssigned.count( n.name ) == 0 )
        {
            keptPatterns.emplace_back( n.name, aNetclassName );
        }
    }

    netSettings->ClearNetclassPatternAssignments();
    netSettings->ClearAllCaches();
    for( const auto& [pat, ncName] : keptPatterns )
    {
        netSettings->SetNetclassPatternAssignment( pat, ncName );
    }

    board->SynchronizeNetsAndNetClasses( false );
    m_frame->OnModify();
    rebuildNets();
    if( m_frame->GetCanvas() )
    {
        if( m_frame->GetCanvas()->GetView() )
            m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
        m_frame->GetCanvas()->RedrawRatsnest();
        m_frame->GetCanvas()->Refresh();
    }
}


// ============================================================================
// Modern Sequoia Nets & Netclasses Panel + Compact Bottom Breathing Footer
// ============================================================================

void APPEARANCE_CONTROLS::setupCompactFooterPresetsUi()
{
    if( !m_sizerOuter || !m_presetsLabel || !m_cbLayerPresets || !m_viewportsLabel || !m_cbViewports )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    // Detach the 4 footer widgets from wxFormBuilder's stacked bBottomMargin
    for( wxWindow* w : { static_cast<wxWindow*>( m_presetsLabel ),
                         static_cast<wxWindow*>( m_cbLayerPresets ),
                         static_cast<wxWindow*>( m_viewportsLabel ),
                         static_cast<wxWindow*>( m_cbViewports ) } )
    {
        if( wxSizer* sz = w->GetContainingSizer() )
            sz->Detach( w );
    }

    // Remove the old cramped bBottomMargin sizer (last item in m_sizerOuter at construction time)
    if( m_sizerOuter->GetItemCount() >= 2 )
        m_sizerOuter->Remove( static_cast<int>( m_sizerOuter->GetItemCount() - 1 ) );

    m_footerPresetsCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxBORDER_NONE | wxCLIP_CHILDREN );
    m_footerPresetsCard->SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_footerPresetsCard->SetBackgroundColour( pal.cardBg );
    m_footerPresetsCard->Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    m_footerPresetsCard->Bind( wxEVT_PAINT, [this, alive = m_alive]( wxPaintEvent& )
    {
        if( !alive || !alive->load() || !m_footerPresetsCard )
            return;
        wxAutoBufferedPaintDC     dc( m_footerPresetsCard );
        const wxSize              sz = m_footerPresetsCard->GetClientSize();
        const LIXTEEN_UI_PALETTE& p  = LixteenGetActiveUiPalette();
        dc.SetBrush( wxBrush( p.surfaceBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( p.cardBg ) );
            gc->SetPen( wxPen( p.hairline, 1.0 ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 1.0, sz.x - 1.0 ),
                                      std::max( 1.0, sz.y - 1.0 ), FromDIP( 8 ) );
        }
    } );

    m_presetsLabel->Reparent( m_footerPresetsCard );
    m_cbLayerPresets->Reparent( m_footerPresetsCard );
    m_viewportsLabel->Reparent( m_footerPresetsCard );
    m_cbViewports->Reparent( m_footerPresetsCard );

    const wxFont lblFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD );
    m_presetsLabel->SetFont( lblFont );
    m_viewportsLabel->SetFont( lblFont );
    m_presetsLabel->SetForegroundColour( pal.textSecondary );
    m_viewportsLabel->SetForegroundColour( pal.textSecondary );
    m_presetsLabel->SetBackgroundColour( pal.cardBg );
    m_viewportsLabel->SetBackgroundColour( pal.cardBg );

    m_cbLayerPresets->SetMinSize( wxSize( FromDIP( 60 ), FromDIP( 25 ) ) );
    m_cbViewports->SetMinSize( wxSize( FromDIP( 60 ), FromDIP( 25 ) ) );

    auto* col1 = new wxBoxSizer( wxVERTICAL );
    col1->Add( m_presetsLabel, 0, wxEXPAND | wxBOTTOM, FromDIP( 3 ) );
    col1->Add( m_cbLayerPresets, 0, wxEXPAND );

    auto* col2 = new wxBoxSizer( wxVERTICAL );
    col2->Add( m_viewportsLabel, 0, wxEXPAND | wxBOTTOM, FromDIP( 3 ) );
    col2->Add( m_cbViewports, 0, wxEXPAND );

    auto* grid = new wxGridSizer( 1, 2, 0, FromDIP( 6 ) );
    grid->Add( col1, 1, wxEXPAND );
    grid->Add( col2, 1, wxEXPAND );

    auto* cardOuter = new wxBoxSizer( wxVERTICAL );
    cardOuter->Add( grid, 0, wxEXPAND | wxALL, FromDIP( 7 ) );
    m_footerPresetsCard->SetSizer( cardOuter );

    // Add clean top separation and generous 12 DIP bottom screen-edge breathing room!
    m_sizerOuter->AddSpacer( FromDIP( 6 ) );
    m_sizerOuter->Add( m_footerPresetsCard, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );
    m_sizerOuter->AddSpacer( FromDIP( 12 ) );
}


void APPEARANCE_CONTROLS::setupModernNetsUi()
{
    if( !m_panelNets || !m_netsTabSplitter )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    // Cancel wxFormBuilder's hardcoded 300px idle sash lock and set balanced 56%/44% split
    m_netsTabSplitter->Disconnect(
            wxEVT_IDLE, wxIdleEventHandler( APPEARANCE_CONTROLS_BASE::m_netsTabSplitterOnIdle ),
            nullptr, this );
    m_netsTabSplitter->SetSashGravity( 0.56 );
    m_netsTabSplitter->SetMinimumPaneSize( FromDIP( 110 ) );
    m_netsTabSplitter->SetBackgroundColour( m_layerPanelColour );
    m_panelNets->SetBackgroundColour( m_layerPanelColour );
    m_panelNetclasses->SetBackgroundColour( m_layerPanelColour );
    m_netclassScrolledWindow->SetBackgroundColour( m_layerPanelColour );
    m_panelNetsAndClasses->SetBackgroundColour( m_layerPanelColour );

    m_netsTabSplitter->Bind( wxEVT_SIZE, [this, alive = m_alive]( wxSizeEvent& aEvt )
    {
        if( alive && alive->load() && !m_netsSplitterInited && m_netsTabSplitter )
        {
            const int h = m_netsTabSplitter->GetClientSize().y;
            if( h > FromDIP( 220 ) )
            {
                m_netsSplitterInited = true;
                m_netsTabSplitter->SetSashPosition( static_cast<int>( h * 0.56 ) );
            }
        }
        aEvt.Skip();
    } );

    wxSizer* netsRootSizer = m_panelNets->GetSizer();
    if( !netsRootSizer )
        return;

    // Enhance Nets header row with count pill & "仅着色" filter toggle
    if( wxSizer* hdrSizer = m_staticTextNets->GetContainingSizer() )
    {
        m_netCountPill = new wxStaticText( m_panelNets, wxID_ANY, wxS( "0" ) );
        m_netCountPill->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD ) );
        m_netCountPill->SetForegroundColour( pal.textSecondary );
        hdrSizer->Insert( 1, m_netCountPill, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        m_btnNetOnlyColored = new LixteenMiniActionButton(
                m_panelNets, wxString::FromUTF8( "仅着色" ), false,
                [this]()
                {
                    m_onlyColoredNets = !m_onlyColoredNets;
                    if( m_btnNetOnlyColored )
                        m_btnNetOnlyColored->SetToggled( m_onlyColoredNets );
                    applyNetFilterAndMeta( false );
                } );
        m_btnNetOnlyColored->SetSurfaceBg( m_layerPanelColour );
        m_btnNetOnlyColored->SetToolTip( wxString::FromUTF8( "切换：仅显示已分配自定义高亮色的网络" ) );
        hdrSizer->Insert( static_cast<int>( hdrSizer->GetItemCount() - 1 ), m_btnNetOnlyColored, 0,
                          wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    }

    // Hide legacy single-select checkerboard grid (keep owned by m_panelNets so base dtor stays valid)
    if( m_netsGrid )
    {
        netsRootSizer->Detach( m_netsGrid );
        m_netsGrid->Hide();
    }
    if( m_txtNetFilter )
        m_txtNetFilter->Hide();

    // 1. Sequoia rounded Search Bar + Autocomplete
    m_netSearchShell = new wxPanel( m_panelNets, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                    wxBORDER_NONE | wxCLIP_CHILDREN );
    m_netSearchShell->SetName( wxS( "LixteenSkipTheme" ) );
    m_netSearchShell->SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_netSearchShell->SetMinSize( wxSize( -1, FromDIP( 28 ) ) );
    m_netSearchShell->Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    m_netSearchShell->Bind( wxEVT_PAINT, [this, alive = m_alive]( wxPaintEvent& )
    {
        if( !alive || !alive->load() || !m_netSearchShell )
            return;
        wxAutoBufferedPaintDC     dc( m_netSearchShell );
        const wxSize              sz      = m_netSearchShell->GetClientSize();
        const LIXTEEN_UI_PALETTE& p       = LixteenGetActiveUiPalette();
        const bool                focused = m_netSearchCtrl && m_netSearchCtrl->HasFocus();

        dc.SetBrush( wxBrush( m_layerPanelColour ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( focused ? p.surfaceBg : p.inputBg ) );
            gc->SetPen( wxPen( focused ? p.accentBlue : p.hairline, focused ? 1.4 : 1.0 ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 1.0, sz.x - 1.0 ),
                                      std::max( 1.0, sz.y - 1.0 ), FromDIP( 7 ) );

            // Crisp magnifier glyph on the left
            const double cx = FromDIP( 11 );
            const double cy = sz.y * 0.5 - FromDIP( 1 );
            const double r  = FromDIP( 4 );
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( focused ? p.accentBlue : p.textSecondary, 1.4 ) );
            gc->DrawEllipse( cx - r, cy - r, r * 2.0, r * 2.0 );
            gc->StrokeLine( cx + r * 0.72, cy + r * 0.72, cx + r * 1.55, cy + r * 1.55 );
        }
    } );

    m_netSearchCtrl = new wxTextCtrl( m_netSearchShell, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                      wxDefaultSize, wxBORDER_NONE | wxTE_PROCESS_ENTER );
    m_netSearchCtrl->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    m_netSearchCtrl->SetBackgroundColour( pal.inputBg );
    m_netSearchCtrl->SetForegroundColour( pal.textPrimary );
    m_netSearchCtrl->SetHint( wxString::FromUTF8( "搜索网络 / 前缀 / 通配符 *" ) );

    m_btnNetSearchClear = new LixteenMiniActionButton(
            m_netSearchShell, wxString::FromUTF8( "×" ), false,
            [this, alive = m_alive]()
            {
                if( !alive || !alive->load() || !m_netSearchCtrl )
                    return;
                m_suppressNetSearchEvt = true;
                m_netSearchCtrl->ChangeValue( wxEmptyString );
                m_suppressNetSearchEvt = false;
                if( !m_activeNetclassFilter.IsEmpty() )
                {
                    m_activeNetclassFilter.clear();
                    const LIXTEEN_UI_PALETTE& p = LixteenGetActiveUiPalette();
                    for( const auto& [ncName, s] : m_netclassSettingsMap )
                    {
                        if( !s )
                            continue;
                        if( s->ctl_panel )
                        {
                            s->ctl_panel->SetBackgroundColour( m_layerPanelColour );
                            s->ctl_panel->Refresh( false );
                        }
                        if( s->ctl_text )
                        {
                            s->ctl_text->SetForegroundColour( p.textPrimary );
                            s->ctl_text->SetFont( LixteenMakeRoleFont(
                                    LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_NORMAL ) );
                            s->ctl_text->Refresh( false );
                        }
                        if( s->ctl_count )
                        {
                            s->ctl_count->SetBackgroundColour( m_layerPanelColour );
                            s->ctl_count->Refresh( false );
                        }
                        if( s->ctl_dot_swatch )
                            s->ctl_dot_swatch->SetSurfaceBg( m_layerPanelColour );
                        if( s->ctl_visibility )
                        {
                            s->ctl_visibility->SetBackgroundColour( m_layerPanelColour );
                            s->ctl_visibility->Refresh( false );
                        }
                    }
                }
                dismissNetAutocompletePopup();
                applyNetFilterAndMeta( false );
                m_suppressNetFocusPopup = true;
                m_netSearchCtrl->SetFocus();
                m_suppressNetFocusPopup = false;
            } );
    m_btnNetSearchClear->SetSurfaceBg( pal.inputBg );
    m_btnNetSearchClear->SetToolTip( wxString::FromUTF8( "清空搜索过滤" ) );
    m_btnNetSearchClear->Hide();

    auto* searchSz = new wxBoxSizer( wxHORIZONTAL );
    searchSz->AddSpacer( FromDIP( 22 ) );
    searchSz->Add( m_netSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP( 3 ) );
    searchSz->Add( m_btnNetSearchClear, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 3 ) );
    m_netSearchShell->SetSizer( searchSz );

    // Autocomplete floating popup
    m_netAutocompletePopup = new LixteenNetAutocompletePopup(
            this,
            [this]( const LixteenNetSuggestion& aSug )
            {
                if( !m_netSearchCtrl )
                    return;
                m_suppressNetSearchEvt = true;
                m_netSearchCtrl->ChangeValue( aSug.value );
                m_netSearchCtrl->SetInsertionPointEnd();
                m_suppressNetSearchEvt = false;
                applyNetFilterAndMeta( false );
                if( !aSug.isPrefixGroup && aSug.netCode > 0 && m_netListView )
                    m_netListView->SelectSingleNetCode( aSug.netCode, true );
            } );

    m_netSearchCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
    {
        if( m_suppressNetSearchEvt )
            return;
        applyNetFilterAndMeta( true );
    } );

    m_netSearchCtrl->Bind( wxEVT_SET_FOCUS, [this, alive = m_alive]( wxFocusEvent& aEvt )
    {
        if( !alive || !alive->load() || !m_netSearchCtrl )
        {
            aEvt.Skip();
            return;
        }
        const LIXTEEN_UI_PALETTE& p = LixteenGetActiveUiPalette();
        m_netSearchCtrl->SetBackgroundColour( p.surfaceBg );
        if( m_btnNetSearchClear )
            m_btnNetSearchClear->SetSurfaceBg( p.surfaceBg );
        if( m_netSearchShell )
            m_netSearchShell->Refresh( false );
        if( !m_suppressNetFocusPopup )
            applyNetFilterAndMeta( true );
        aEvt.Skip();
    } );

    m_netSearchCtrl->Bind( wxEVT_KILL_FOCUS, [this, alive = m_alive]( wxFocusEvent& aEvt )
    {
        if( !alive || !alive->load() || !m_netSearchCtrl )
        {
            aEvt.Skip();
            return;
        }
        const LIXTEEN_UI_PALETTE& p = LixteenGetActiveUiPalette();
        m_netSearchCtrl->SetBackgroundColour( p.inputBg );
        if( m_btnNetSearchClear )
            m_btnNetSearchClear->SetSurfaceBg( p.inputBg );
        if( m_netSearchShell )
            m_netSearchShell->Refresh( false );

        CallAfter( [this, alive]()
        {
            if( !alive || !alive->load() || IsBeingDeleted() || !m_netAutocompletePopup )
                return;
            if( m_netSearchCtrl && m_netSearchCtrl->HasFocus() )
                return;
            dismissNetAutocompletePopup();
        } );
        aEvt.Skip();
    } );

    m_netSearchCtrl->Bind( wxEVT_KEY_DOWN, [this]( wxKeyEvent& aEvt )
    {
        const int key = aEvt.GetKeyCode();
        if( m_netAutocompletePopup && m_netAutocompletePopup->IsPopupShown() )
        {
            if( key == WXK_DOWN )
            {
                m_netAutocompletePopup->MoveHighlight( 1 );
                return;
            }
            if( key == WXK_UP )
            {
                m_netAutocompletePopup->MoveHighlight( -1 );
                return;
            }
            if( key == WXK_TAB )
            {
                if( m_netAutocompletePopup->AcceptHighlighted() )
                    return;
            }
            if( key == WXK_RETURN || key == WXK_NUMPAD_ENTER )
            {
                if( m_netAutocompletePopup->AcceptHighlighted() )
                    return;
            }
            if( key == WXK_ESCAPE )
            {
                dismissNetAutocompletePopup();
                return;
            }
        }
        else if( key == WXK_ESCAPE )
        {
            if( !m_netSearchCtrl->GetValue().IsEmpty() )
            {
                m_suppressNetSearchEvt = true;
                m_netSearchCtrl->ChangeValue( wxEmptyString );
                m_suppressNetSearchEvt = false;
                applyNetFilterAndMeta( false );
            }
            else
            {
                passOnFocus();
            }
            return;
        }
        aEvt.Skip();
    } );

    // 2. Compact Filter Meta Strip ("匹配 12 条  [全选匹配 (12)]")
    m_netFilterMetaRow = new wxPanel( m_panelNets, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxBORDER_NONE | wxCLIP_CHILDREN );
    m_netFilterMetaRow->SetBackgroundColour( m_layerPanelColour );
    auto* metaSz = new wxBoxSizer( wxHORIZONTAL );
    m_netFilterMetaLabel = new wxStaticText( m_netFilterMetaRow, wxID_ANY, wxEmptyString );
    m_netFilterMetaLabel->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL ) );
    m_netFilterMetaLabel->SetForegroundColour( pal.textSecondary );

    m_btnSelectAllFiltered = new LixteenMiniActionButton(
            m_netFilterMetaRow, wxString::FromUTF8( "全选匹配" ), false,
            [this]()
            {
                if( m_netListView )
                    m_netListView->SelectAllFiltered();
            } );
    m_btnSelectAllFiltered->SetSurfaceBg( m_layerPanelColour );

    metaSz->Add( m_netFilterMetaLabel, 1, wxALIGN_CENTER_VERTICAL );
    metaSz->Add( m_btnSelectAllFiltered, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );
    m_netFilterMetaRow->SetSizer( metaSz );
    m_netFilterMetaRow->Hide();

    // 3. High-Performance Virtual Sequoia Net List (proportion = 1 -> ZERO dead void!)
    LixteenVirtualNetList::Callbacks cbs;
    cbs.onSelectionChanged = [this]() { syncNetSelectionBar(); };
    cbs.onToggleVisibility = [this, alive = m_alive]( int aNetCode, bool aVisible )
    {
        if( !alive || !alive->load() || !m_frame || !m_frame->GetToolManager() )
            return;
        const TOOL_ACTION& action = aVisible ? PCB_ACTIONS::showNetInRatsnest
                                             : PCB_ACTIONS::hideNetInRatsnest;
        m_frame->GetToolManager()->RunAction( action, aNetCode );
    };
    cbs.onClickColorDot = [this, alive = m_alive]( const std::vector<int>& aNetCodes, const wxPoint& aScreenPos )
    {
        if( !alive || !alive->load() || aNetCodes.empty() || !m_frame )
            return;

        COLOR4D curCol = COLOR4D::UNSPECIFIED;
        if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView()
            && m_frame->GetCanvas()->GetView()->GetPainter() )
        {
            auto* rs = static_cast<KIGFX::PCB_RENDER_SETTINGS*>(
                    m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings() );
            if( rs && rs->GetNetColorMap().count( aNetCodes[0] ) > 0 )
                curCol = rs->GetNetColorMap().at( aNetCodes[0] );
        }
        const COLOR4D  bgCol = m_frame->GetColorSettings()
                                       ? m_frame->GetColorSettings()->GetColor( LAYER_PCB_BACKGROUND )
                                       : COLOR4D::BLACK;
        const wxString title = aNetCodes.size() > 1
                                       ? wxString::Format( wxString::FromUTF8( "批量着色 (%zu 条网络)" ), aNetCodes.size() )
                                       : wxString::FromUTF8( "选择网络高亮色" );

        LixteenShowNetColorPopup( this, aScreenPos, title, curCol, bgCol,
                                  [this, alive, aNetCodes]( const COLOR4D& aPicked )
                                  {
                                      if( alive && alive->load() )
                                          applyBatchNetColor( aNetCodes, aPicked );
                                  } );
    };
    cbs.onRightClickColorDot = [this, alive = m_alive]( int aNetCode )
    {
        if( alive && alive->load() )
            applyBatchNetColor( { aNetCode }, COLOR4D::UNSPECIFIED );
    };
    cbs.onContextMenu = [this, alive = m_alive]( const wxPoint& aScreenPos )
    {
        if( alive && alive->load() )
            showNetsBatchContextMenu( aScreenPos );
    };
    cbs.onDoubleClickNet = [this, alive = m_alive]( int aNetCode )
    {
        if( !alive || !alive->load() || !m_frame || !m_frame->GetToolManager() )
            return;
        m_frame->GetToolManager()->RunAction( PCB_ACTIONS::highlightNet, aNetCode );
        if( m_frame->GetCanvas() )
            m_frame->GetCanvas()->Refresh();
        passOnFocus();
    };

    m_netListView = new LixteenVirtualNetList( m_panelNets, std::move( cbs ) );
    m_netListView->ApplyThemeColors( m_layerPanelColour );

    // 4. Inline Multi-Selection Batch Bar ("已选 N 网  [+ 建类] [设色] [×]")
    m_netSelActionBar = new wxPanel( m_panelNets, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                     wxBORDER_NONE | wxCLIP_CHILDREN );
    m_netSelActionBar->SetBackgroundColour( pal.accentBlueSoftBg );

    m_netSelCountLabel = new wxStaticText( m_netSelActionBar, wxID_ANY, wxEmptyString );
    m_netSelCountLabel->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_BOLD ) );
    m_netSelCountLabel->SetForegroundColour( pal.accentBlueSoftFg );

    m_btnBatchCreateClass = new LixteenMiniActionButton(
            m_netSelActionBar, wxString::FromUTF8( "+ 建类" ), true,
            [this]()
            {
                if( m_netListView )
                    promptCreateNewNetclass( m_netListView->GetSelectedNetNames() );
            } );
    m_btnBatchCreateClass->SetSurfaceBg( pal.accentBlueSoftBg );
    m_btnBatchCreateClass->SetToolTip( wxString::FromUTF8( "将当前选中的网络直接新建为网络类" ) );

    m_btnBatchColor = new LixteenMiniActionButton(
            m_netSelActionBar, wxString::FromUTF8( "设色" ), false,
            [this, alive = m_alive]()
            {
                if( !alive || !alive->load() || !m_frame || !m_netListView || !m_netListView->HasSelection() )
                    return;
                const auto    codes = m_netListView->GetSelectedNetCodes();
                const wxPoint scr   = m_btnBatchColor->ClientToScreen( wxPoint( 0, -FromDIP( 178 ) ) );
                const COLOR4D bgCol = m_frame->GetColorSettings()
                                              ? m_frame->GetColorSettings()->GetColor( LAYER_PCB_BACKGROUND )
                                              : COLOR4D::BLACK;
                LixteenShowNetColorPopup(
                        this, scr,
                        wxString::Format( wxString::FromUTF8( "批量着色 (%zu 条网络)" ), codes.size() ),
                        COLOR4D::UNSPECIFIED, bgCol,
                        [this, alive, codes]( const COLOR4D& aPicked )
                        {
                            if( alive && alive->load() )
                                applyBatchNetColor( codes, aPicked );
                        } );
            } );
    m_btnBatchColor->SetSurfaceBg( pal.accentBlueSoftBg );

    m_btnBatchClearSel = new LixteenMiniActionButton(
            m_netSelActionBar, wxString::FromUTF8( "×" ), false,
            [this]()
            {
                if( m_netListView )
                    m_netListView->ClearSelection();
            } );
    m_btnBatchClearSel->SetSurfaceBg( pal.accentBlueSoftBg );
    m_btnBatchClearSel->SetToolTip( wxString::FromUTF8( "取消多选" ) );

    auto* selBarSz = new wxBoxSizer( wxHORIZONTAL );
    selBarSz->Add( m_netSelCountLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );
    selBarSz->Add( m_btnBatchCreateClass, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    selBarSz->Add( m_btnBatchColor, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    selBarSz->Add( m_btnBatchClearSel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
    auto* selBarWrap = new wxBoxSizer( wxVERTICAL );
    selBarWrap->Add( selBarSz, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP( 4 ) );
    m_netSelActionBar->SetSizer( selBarWrap );
    m_netSelActionBar->Hide();

    netsRootSizer->Add( m_netSearchShell, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );
    netsRootSizer->Add( m_netFilterMetaRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );
    netsRootSizer->Add( m_netListView, 1, wxEXPAND | wxTOP | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 4 ) );
    netsRootSizer->Add( m_netSelActionBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 4 ) );
    m_panelNets->Layout();
}


void APPEARANCE_CONTROLS::syncNetsListFromBoard()
{
    if( !m_netListView || !m_frame )
        return;

    BOARD* board = m_frame->GetBoard();
    if( !board || !m_frame->GetCanvas() || !m_frame->GetCanvas()->GetView()
        || !m_frame->GetCanvas()->GetView()->GetPainter() )
    {
        m_netListView->SetItems( {} );
        applyNetFilterAndMeta( false );
        return;
    }

    auto* rs = static_cast<KIGFX::PCB_RENDER_SETTINGS*>(
            m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings() );
    if( !rs )
    {
        m_netListView->SetItems( {} );
        applyNetFilterAndMeta( false );
        return;
    }
    const std::set<int>&                 hiddenNets = rs->GetHiddenNets();
    const std::map<int, KIGFX::COLOR4D>& netColors  = rs->GetNetColorMap();
    const NETNAMES_MAP&                  nets       = board->GetNetInfo().NetsByName();

    std::vector<LixteenNetItem> items;
    items.reserve( nets.size() );

    for( const auto& [name, netItem] : nets )
    {
        if( !netItem )
            continue;
        const int netCode = netItem->GetNetCode();
        if( netCode <= 0 || name.IsEmpty() || name.StartsWith( wxT( "unconnected-(" ) ) )
            continue;

        LixteenNetItem entry;
        entry.code    = netCode;
        entry.name    = name;
        entry.visible = ( hiddenNets.count( netCode ) == 0 );
        entry.ownColor = netColors.count( netCode ) ? netColors.at( netCode ) : COLOR4D::UNSPECIFIED;

        if( const NETCLASS* eff = netItem->GetNetClass() )
        {
            entry.netclassName   = eff->GetHumanReadableName();
            entry.inheritedColor = eff->GetPcbColor();
            for( const NETCLASS* cn : eff->GetConstituentNetclasses() )
            {
                if( cn )
                    entry.constituentNetclasses.push_back( cn->GetName() );
            }
            if( entry.constituentNetclasses.empty() )
                entry.constituentNetclasses.push_back( NETCLASS::Default );
        }
        items.push_back( std::move( entry ) );
    }

    std::sort( items.begin(), items.end(),
               []( const LixteenNetItem& a, const LixteenNetItem& b )
               {
                   return a.name.CmpNoCase( b.name ) < 0;
               } );

    m_netListView->SetItems( std::move( items ) );
    applyNetFilterAndMeta( false );
    syncNetSelectionBar();
}


void APPEARANCE_CONTROLS::applyNetFilterAndMeta( bool aUpdateAutocomplete )
{
    if( !m_netListView )
        return;

    wxString query = m_netSearchCtrl ? m_netSearchCtrl->GetValue() : wxString();
    m_netListView->SetFilter( query, m_activeNetclassFilter, m_onlyColoredNets );

    const size_t totalCnt = m_netListView->GetTotalCount();
    const size_t visCnt   = m_netListView->GetFilteredCount();
    wxString     trimmedQ = query;
    trimmedQ.Trim( true ).Trim( false );
    const bool   hasQuery = !trimmedQ.IsEmpty();
    const bool   isFilter = hasQuery || !m_activeNetclassFilter.IsEmpty() || m_onlyColoredNets;

    if( m_netCountPill )
    {
        m_netCountPill->SetLabel( isFilter ? wxString::Format( wxS( "%zu / %zu" ), visCnt, totalCnt )
                                           : wxString::Format( wxS( "%zu" ), totalCnt ) );
    }

    if( m_btnNetSearchClear )
    {
        const bool showClear = hasQuery || !m_activeNetclassFilter.IsEmpty();
        if( m_btnNetSearchClear->IsShown() != showClear )
        {
            m_btnNetSearchClear->Show( showClear );
            if( m_netSearchShell )
                m_netSearchShell->Layout();
        }
    }

    if( m_netFilterMetaRow )
    {
        if( isFilter )
        {
            wxString scope;
            if( !m_activeNetclassFilter.IsEmpty() )
                scope += wxString::Format( wxString::FromUTF8( "类 %s · " ), m_activeNetclassFilter );
            if( m_onlyColoredNets )
                scope += wxString::FromUTF8( "已着色 · " );
            m_netFilterMetaLabel->SetLabel(
                    wxString::Format( wxString::FromUTF8( "%s匹配 %zu 条" ), scope, visCnt ) );
            m_btnSelectAllFiltered->SetLabelText(
                    wxString::Format( wxString::FromUTF8( "全选匹配 (%zu)" ), visCnt ) );
            m_btnSelectAllFiltered->Show( visCnt > 0 );
        }

        if( m_netFilterMetaRow->IsShown() != isFilter )
        {
            m_netFilterMetaRow->Show( isFilter );
            m_panelNets->Layout();
        }
        else if( isFilter )
        {
            m_netFilterMetaRow->Layout();
        }
    }

    if( aUpdateAutocomplete && m_netAutocompletePopup && m_netSearchShell && m_netSearchCtrl
        && m_netSearchCtrl->HasFocus() )
    {
        const auto suggestions = m_netListView->ComputeAutocompleteSuggestions( query );
        const wxRect anchorRect( m_netSearchShell->ClientToScreen( wxPoint( 0, 0 ) ),
                                 m_netSearchShell->GetSize() );
        m_netAutocompletePopup->UpdateSuggestions( suggestions, query, anchorRect );
    }
}


void APPEARANCE_CONTROLS::syncNetSelectionBar()
{
    if( !m_netSelActionBar || !m_netListView )
        return;

    const size_t cnt  = m_netListView->GetSelectedCount();
    const bool   show = ( cnt > 0 );

    if( show && m_netSelCountLabel )
        m_netSelCountLabel->SetLabel( wxString::Format( wxString::FromUTF8( "已选 %zu 网" ), cnt ) );

    if( m_netSelActionBar->IsShown() != show )
    {
        m_netSelActionBar->Show( show );
        if( m_panelNets )
            m_panelNets->Layout();
    }
    else if( show )
    {
        m_netSelActionBar->Layout();
    }
}


void APPEARANCE_CONTROLS::applyBatchNetColor( const std::vector<int>& aNetCodes, const COLOR4D& aColor )
{
    if( aNetCodes.empty() || !m_frame || !m_frame->GetCanvas() || !m_frame->GetCanvas()->GetView()
        || !m_frame->GetCanvas()->GetView()->GetPainter() )
        return;

    auto* rs = static_cast<KIGFX::PCB_RENDER_SETTINGS*>(
            m_frame->GetCanvas()->GetView()->GetPainter()->GetSettings() );
    if( !rs )
        return;
    auto& netColors = rs->GetNetColorMap();

    const bool hasCol = ( aColor != COLOR4D::UNSPECIFIED && aColor.a > 0.01 );
    for( int code : aNetCodes )
    {
        if( hasCol )
            netColors[code] = aColor;
        else
            netColors.erase( code );
    }

    if( m_netListView )
    {
        m_netListView->UpdateNetColorsBatch( aNetCodes, hasCol ? aColor : COLOR4D::UNSPECIFIED );
        if( m_onlyColoredNets )
            applyNetFilterAndMeta( false );
    }

    m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
    m_frame->GetCanvas()->RedrawRatsnest();
    m_frame->GetCanvas()->Refresh();
}


void APPEARANCE_CONTROLS::applyBatchNetVisibility( const std::vector<int>& aNetCodes,
                                                   bool                    aVisible,
                                                   bool                    aOnlyThese )
{
    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board || !m_frame->GetToolManager() )
        return;

    std::vector<std::pair<int, bool>> batchUpdates;
    const bool                        prevGuard = m_togglingNetclassRatsnestVisibility;
    m_togglingNetclassRatsnestVisibility        = true;

    if( aOnlyThese )
    {
        std::set<int> keep( aNetCodes.begin(), aNetCodes.end() );
        batchUpdates.reserve( board->GetNetCount() );
        for( NETINFO_ITEM* net : board->GetNetInfo() )
        {
            if( !net || net->GetNetCode() <= 0 )
                continue;
            const bool vis = keep.count( net->GetNetCode() ) > 0;
            m_frame->GetToolManager()->RunAction(
                    vis ? PCB_ACTIONS::showNetInRatsnest : PCB_ACTIONS::hideNetInRatsnest,
                    net->GetNetCode() );
            batchUpdates.emplace_back( net->GetNetCode(), vis );
        }
    }
    else
    {
        const TOOL_ACTION& action = aVisible ? PCB_ACTIONS::showNetInRatsnest
                                             : PCB_ACTIONS::hideNetInRatsnest;
        batchUpdates.reserve( aNetCodes.size() );
        for( int code : aNetCodes )
        {
            m_frame->GetToolManager()->RunAction( action, code );
            batchUpdates.emplace_back( code, aVisible );
        }
    }

    m_togglingNetclassRatsnestVisibility = prevGuard;

    if( m_netListView )
        m_netListView->UpdateNetVisibilitiesBatch( batchUpdates );

    if( m_frame->GetCanvas() )
    {
        m_frame->GetCanvas()->RedrawRatsnest();
        m_frame->GetCanvas()->Refresh();
    }
}


void APPEARANCE_CONTROLS::assignNetsToExistingNetclass( const std::vector<wxString>& aNetNames,
                                                        const wxString&              aNetclassName )
{
    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board || aNetNames.empty() || aNetclassName.IsEmpty() )
        return;

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    if( !netSettings || !netSettings->HasNetclass( aNetclassName ) )
        return;

    for( const wxString& n : aNetNames )
    {
        if( !n.IsEmpty() )
            netSettings->SetNetclassPatternAssignment( n, aNetclassName );
    }

    netSettings->ClearAllCaches();
    board->SynchronizeNetsAndNetClasses( false );
    m_frame->OnModify();
    rebuildNets();

    if( m_frame->GetCanvas() )
    {
        if( m_frame->GetCanvas()->GetView() )
            m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
        m_frame->GetCanvas()->RedrawRatsnest();
        m_frame->GetCanvas()->Refresh();
    }
}


void APPEARANCE_CONTROLS::showNetsBatchContextMenu( const wxPoint& aScreenPos )
{
    if( !m_netListView || !m_netListView->HasSelection() )
        return;

    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board )
        return;

    const std::vector<int>      selCodes = m_netListView->GetSelectedNetCodes();
    const std::vector<wxString> selNames = m_netListView->GetSelectedNetNames();
    if( selCodes.empty() )
        return;

    const size_t   cnt        = selCodes.size();
    const wxString prefixHint = LixteenSuggestPrefixForNet( selNames[0] );

    wxMenu menu;
    menu.Append( ID_CREATE_NETCLASS_FROM_SEL,
                 wxString::Format( wxString::FromUTF8( "＋ 将已选 %zu 条网络新建为网络类..." ), cnt ) );

    // Submenu: join existing custom netclass
    std::vector<wxString> existingClasses;
    if( auto& netSettings = board->GetDesignSettings().m_NetSettings )
    {
        for( const auto& [ncName, _] : netSettings->GetNetclasses() )
            existingClasses.push_back( ncName );
        std::sort( existingClasses.begin(), existingClasses.end() );
    }

    if( !existingClasses.empty() )
    {
        auto* joinSub = new wxMenu();
        for( size_t i = 0; i < existingClasses.size(); ++i )
        {
            joinSub->Append( ID_JOIN_NETCLASS_BASE + static_cast<int>( i ), existingClasses[i] );
        }
        menu.AppendSubMenu( joinSub, wxString::FromUTF8( "归入已有网络类" ) );
    }

    menu.AppendSeparator();
    menu.Append( ID_SET_NET_COLOR,
                 cnt > 1 ? wxString::Format( wxString::FromUTF8( "批量设置高亮颜色 (%zu 网)..." ), cnt )
                         : wxString::FromUTF8( "设置高亮颜色..." ) );
    menu.Append( ID_CLEAR_NET_COLOR, wxString::FromUTF8( "清除自定义颜色" ) );

    menu.AppendSeparator();
    menu.Append( ID_SELECT_SAME_PREFIX_NETS,
                 wxString::Format( wxString::FromUTF8( "选中同前缀网络 (%s)" ), prefixHint ) );
    menu.Append( ID_SHOW_SELECTED_NETS, wxString::FromUTF8( "显示已选飞线" ) );
    menu.Append( ID_HIDE_SELECTED_NETS, wxString::FromUTF8( "隐藏已选飞线" ) );
    menu.Append( ID_ONLY_SHOW_SELECTED_NETS, wxString::FromUTF8( "仅显示已选飞线" ) );
    menu.Append( ID_SHOW_ALL_NETS, wxString::FromUTF8( "显示全部网络飞线" ) );

    menu.AppendSeparator();
    menu.Append( ID_HIGHLIGHT_NET,
                 cnt > 1 ? wxString::Format( wxString::FromUTF8( "在 PCB 画布高亮已选 %zu 条网络" ), cnt )
                         : wxString::Format( wxString::FromUTF8( "在 PCB 画布高亮 %s" ), selNames[0] ) );
    menu.Append( ID_SELECT_NET, wxString::FromUTF8( "在 PCB 选中所选网络的走线与过孔" ) );
    menu.Append( ID_DESELECT_NET, wxString::FromUTF8( "在 PCB 取消选中所选网络" ) );

    menu.Bind( wxEVT_COMMAND_MENU_SELECTED,
               [this, selCodes, selNames, existingClasses, prefixHint, aScreenPos]( wxCommandEvent& aEvt )
               {
                   const int id = aEvt.GetId();

                   if( id >= ID_JOIN_NETCLASS_BASE
                       && id < ID_JOIN_NETCLASS_BASE + static_cast<int>( existingClasses.size() ) )
                   {
                       assignNetsToExistingNetclass(
                               selNames, existingClasses[static_cast<size_t>( id - ID_JOIN_NETCLASS_BASE )] );
                       passOnFocus();
                       return;
                   }

                   switch( id )
                   {
                   case ID_CREATE_NETCLASS_FROM_SEL:
                       promptCreateNewNetclass( selNames );
                       break;

                   case ID_SET_NET_COLOR:
                   {
                       const COLOR4D bgCol = m_frame->GetColorSettings()
                                                     ? m_frame->GetColorSettings()->GetColor( LAYER_PCB_BACKGROUND )
                                                     : COLOR4D::BLACK;
                       const wxString title = selCodes.size() > 1
                                                      ? wxString::Format(
                                                                wxString::FromUTF8( "批量着色 (%zu 条网络)" ),
                                                                selCodes.size() )
                                                      : wxString::FromUTF8( "选择网络高亮色" );
                       auto alive = m_alive;
                       LixteenShowNetColorPopup( this, aScreenPos, title, COLOR4D::UNSPECIFIED, bgCol,
                                                 [this, alive, selCodes]( const COLOR4D& aPicked )
                                                 {
                                                     if( alive && alive->load() )
                                                         applyBatchNetColor( selCodes, aPicked );
                                                 } );
                       return;
                   }

                   case ID_CLEAR_NET_COLOR:
                       applyBatchNetColor( selCodes, COLOR4D::UNSPECIFIED );
                       break;

                   case ID_SELECT_SAME_PREFIX_NETS:
                       if( m_netListView )
                           m_netListView->SelectByWildcard( prefixHint );
                       return;

                   case ID_SHOW_SELECTED_NETS:
                       applyBatchNetVisibility( selCodes, true, false );
                       break;

                   case ID_HIDE_SELECTED_NETS:
                       applyBatchNetVisibility( selCodes, false, false );
                       break;

                   case ID_ONLY_SHOW_SELECTED_NETS:
                       applyBatchNetVisibility( selCodes, true, true );
                       break;

                   case ID_SHOW_ALL_NETS:
                   {
                       const bool prevGuard                 = m_togglingNetclassRatsnestVisibility;
                       m_togglingNetclassRatsnestVisibility = true;
                       if( m_netsTable )
                           m_netsTable->ShowAllNets();
                       m_togglingNetclassRatsnestVisibility = prevGuard;
                       if( m_netListView )
                           m_netListView->SetAllVisibility( true );
                       if( m_frame->GetCanvas() )
                       {
                           m_frame->GetCanvas()->RedrawRatsnest();
                           m_frame->GetCanvas()->Refresh();
                       }
                       break;
                   }

                   case ID_HIGHLIGHT_NET:
                   {
                       BOARD* b = m_frame->GetBoard();
                       if( b && m_frame->GetCanvas() && m_frame->GetCanvas()->GetView()
                           && m_frame->GetCanvas()->GetView()->GetPainter() )
                       {
                           auto* view = m_frame->GetCanvas()->GetView();
                           auto* rs   = static_cast<KIGFX::PCB_RENDER_SETTINGS*>(
                                   view->GetPainter()->GetSettings() );
                           if( !rs )
                               break;
                           bool first = true;
                           for( int code : selCodes )
                           {
                               if( first )
                               {
                                   b->SetHighLightNet( code );
                                   rs->SetHighlight( true, code );
                                   first = false;
                               }
                               else
                               {
                                   b->SetHighLightNet( code, true );
                                   rs->SetHighlight( true, code, true );
                               }
                           }
                           view->UpdateAllLayersColor();
                           b->HighLightON();
                           m_frame->GetCanvas()->Refresh();
                       }
                       break;
                   }

                   case ID_SELECT_NET:
                   case ID_DESELECT_NET:
                   {
                       if( m_frame->GetToolManager() )
                       {
                           const TOOL_ACTION& act = ( id == ID_SELECT_NET ) ? PCB_ACTIONS::selectNet
                                                                            : PCB_ACTIONS::deselectNet;
                           for( int code : selCodes )
                               m_frame->GetToolManager()->RunAction( act, code );
                       }
                       if( m_frame->GetCanvas() )
                           m_frame->GetCanvas()->Refresh();
                       break;
                   }

                   default:
                       break;
                   }

                   passOnFocus();
               } );

    LixteenPrepareWindowForPopupMenu( this );
    PopupMenu( &menu );
}


void APPEARANCE_CONTROLS::applyNetclassColorDirect( const wxString& aNetclassName, const COLOR4D& aColor )
{
    BOARD* board = m_frame ? m_frame->GetBoard() : nullptr;
    if( !board || aNetclassName.IsEmpty() )
        return;

    std::shared_ptr<NET_SETTINGS>& netSettings = board->GetDesignSettings().m_NetSettings;
    if( !netSettings || !netSettings->HasNetclass( aNetclassName ) )
        return;

    netSettings->GetNetClassByName( aNetclassName )->SetPcbColor( aColor );
    netSettings->RecomputeEffectiveNetclasses();

    if( m_frame->GetCanvas() )
    {
        if( m_frame->GetCanvas()->GetView() )
            m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
        m_frame->GetCanvas()->RedrawRatsnest();
        m_frame->GetCanvas()->Refresh();
    }

    syncNetsListFromBoard();
    passOnFocus();
}


void APPEARANCE_CONTROLS::applyNetColorModeIndex( int aIdx )
{
    PCB_DISPLAY_OPTIONS options = m_frame->GetDisplayOptions();

    if( aIdx == 0 )
    {
        options.m_NetColorMode = NET_COLOR_MODE::ALL;
        if( m_rbNetColorAll )
            m_rbNetColorAll->SetValue( true );
    }
    else if( aIdx == 1 )
    {
        options.m_NetColorMode = NET_COLOR_MODE::RATSNEST;
        if( m_rbNetColorRatsnest )
            m_rbNetColorRatsnest->SetValue( true );
    }
    else
    {
        options.m_NetColorMode = NET_COLOR_MODE::OFF;
        if( m_rbNetColorOff )
            m_rbNetColorOff->SetValue( true );
    }

    m_frame->SetDisplayOptions( options );
    if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
        m_frame->GetCanvas()->GetView()->UpdateAllLayersColor();
    passOnFocus();
}


void APPEARANCE_CONTROLS::applyRatsnestModeIndex( int aIdx )
{
    if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
    {
        if( aIdx == 0 )
        {
            cfg->m_Display.m_ShowGlobalRatsnest = true;
            cfg->m_Display.m_RatsnestMode       = RATSNEST_MODE::ALL;
            if( m_rbRatsnestAllLayers )
                m_rbRatsnestAllLayers->SetValue( true );
        }
        else if( aIdx == 1 )
        {
            cfg->m_Display.m_ShowGlobalRatsnest = true;
            cfg->m_Display.m_RatsnestMode       = RATSNEST_MODE::VISIBLE;
            if( m_rbRatsnestVisLayers )
                m_rbRatsnestVisLayers->SetValue( true );
        }
        else
        {
            cfg->m_Display.m_ShowGlobalRatsnest = false;
            if( m_rbRatsnestNone )
                m_rbRatsnestNone->SetValue( true );
        }
    }

    if( PCB_EDIT_FRAME* editframe = dynamic_cast<PCB_EDIT_FRAME*>( m_frame ) )
    {
        if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
            editframe->SetElementVisibility( LAYER_RATSNEST, cfg->m_Display.m_ShowGlobalRatsnest );

        editframe->OnDisplayOptionsChanged();
        if( editframe->GetCanvas() )
        {
            editframe->GetCanvas()->RedrawRatsnest();
            editframe->GetCanvas()->Refresh();
        }
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS::dismissNetAutocompletePopup()
{
    if( m_netAutocompletePopup )
        m_netAutocompletePopup->HidePopup();
}


void APPEARANCE_CONTROLS::updateModernNetsTheme()
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    if( m_panelNetsAndClasses )
        m_panelNetsAndClasses->SetBackgroundColour( m_layerPanelColour );
    if( m_netsTabSplitter )
        m_netsTabSplitter->SetBackgroundColour( m_layerPanelColour );
    if( m_panelNets )
        m_panelNets->SetBackgroundColour( m_layerPanelColour );
    if( m_panelNetclasses )
        m_panelNetclasses->SetBackgroundColour( m_layerPanelColour );
    if( m_netclassScrolledWindow )
        m_netclassScrolledWindow->SetBackgroundColour( m_layerPanelColour );

    if( m_staticTextNets )
        m_staticTextNets->SetForegroundColour( pal.textPrimary );
    if( m_staticTextNetClasses )
        m_staticTextNetClasses->SetForegroundColour( pal.textPrimary );
    if( m_netCountPill )
        m_netCountPill->SetForegroundColour( pal.textSecondary );
    if( m_netclassCountPill )
        m_netclassCountPill->SetForegroundColour( pal.textSecondary );
    if( m_btnNetOnlyColored )
        m_btnNetOnlyColored->SetSurfaceBg( m_layerPanelColour );

    if( m_netSearchCtrl )
    {
        const wxColour sbg = m_netSearchCtrl->HasFocus() ? pal.surfaceBg : pal.inputBg;
        m_netSearchCtrl->SetBackgroundColour( sbg );
        m_netSearchCtrl->SetForegroundColour( pal.textPrimary );
        if( m_btnNetSearchClear )
            m_btnNetSearchClear->SetSurfaceBg( sbg );
    }
    if( m_netSearchShell )
        m_netSearchShell->Refresh( false );

    if( m_netFilterMetaRow )
        m_netFilterMetaRow->SetBackgroundColour( m_layerPanelColour );
    if( m_netFilterMetaLabel )
        m_netFilterMetaLabel->SetForegroundColour( pal.textSecondary );
    if( m_btnSelectAllFiltered )
        m_btnSelectAllFiltered->SetSurfaceBg( m_layerPanelColour );

    if( m_netListView )
        m_netListView->ApplyThemeColors( m_layerPanelColour );

    if( m_netSelActionBar )
        m_netSelActionBar->SetBackgroundColour( pal.accentBlueSoftBg );
    if( m_netSelCountLabel )
        m_netSelCountLabel->SetForegroundColour( pal.accentBlueSoftFg );
    if( m_btnBatchCreateClass )
        m_btnBatchCreateClass->SetSurfaceBg( pal.accentBlueSoftBg );
    if( m_btnBatchColor )
        m_btnBatchColor->SetSurfaceBg( pal.accentBlueSoftBg );
    if( m_btnBatchClearSel )
        m_btnBatchClearSel->SetSurfaceBg( pal.accentBlueSoftBg );

    if( m_paneNetDisplayOptions )
    {
        m_paneNetDisplayOptions->SetBackgroundColour( m_layerPanelColour );
        if( wxWindow* pane = m_paneNetDisplayOptions->GetPane() )
            pane->SetBackgroundColour( m_layerPanelColour );
    }
    if( m_txtNetDisplayTitle )
        m_txtNetDisplayTitle->SetForegroundColour( pal.textSecondary );
    if( m_txtRatsnestVisibility )
        m_txtRatsnestVisibility->SetForegroundColour( pal.textSecondary );
    if( m_segNetColorMode )
        m_segNetColorMode->SetSurfaceBg( m_layerPanelColour );
    if( m_segRatsnestMode )
        m_segRatsnestMode->SetSurfaceBg( m_layerPanelColour );

    if( m_footerPresetsCard )
    {
        m_footerPresetsCard->SetBackgroundColour( pal.cardBg );
        m_footerPresetsCard->Refresh( false );
    }
    if( m_presetsLabel )
    {
        m_presetsLabel->SetForegroundColour( pal.textSecondary );
        m_presetsLabel->SetBackgroundColour( pal.cardBg );
    }
    if( m_viewportsLabel )
    {
        m_viewportsLabel->SetForegroundColour( pal.textSecondary );
        m_viewportsLabel->SetBackgroundColour( pal.cardBg );
    }
}
