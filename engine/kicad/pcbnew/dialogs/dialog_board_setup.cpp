/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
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

#include <lixteen/pcb/drc_draft_files.h>
#include <eda_pattern_match.h>
#include <drc/drc_rule_parser.h>
#include <wx/file.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dataview.h>
#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/hyperlink.h>
#include <wx/listbox.h>
#include <wx/listctrl.h>
#include <wx/checklst.h>
#include <wx/menu.h>
#include <wx/notebook.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/stc/stc.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/textfile.h>
#include <wx/treectrl.h>

#include <pcb_edit_frame.h>
#include <panel_setup_layers.h>
#include <panel_setup_defaults.h>
#include <panel_setup_constraints.h>
#include <panel_setup_class_clearance.h>
#include <panel_setup_tracks_and_vias.h>
#include <panel_setup_mask_and_paste.h>
#include <panel_setup_zone_hatch_offsets.h>
#include <../board_stackup_manager/panel_board_stackup.h>
#include <../board_stackup_manager/panel_board_finish.h>
#include <confirm.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen_theme_bridge.h>
#include <lixteen/pcb/drc_rule_studio.h>
#include <lixteen/pcb/xsignals_store.h>
#include <board_design_settings.h>
#include <widgets/wx_infobar.h>
#include <widgets/wx_grid.h>
#include <widgets/wx_html_report_box.h>
#include <widgets/wx_panel.h>
#include <widgets/ui_common.h>
#include <kiface_base.h>
#include <drc/drc_item.h>
#include <drc/drc_engine.h>
#include <dialog_import_settings.h>
#include <pcb_io/pcb_io.h>
#include <pcb_io/pcb_io_mgr.h>
#include <panel_embedded_files.h>
#include <dialogs/panel_setup_severities.h>
#include <dialogs/panel_setup_rules.h>
#include <dialogs/panel_setup_teardrops.h>
#include <dialogs/panel_setup_tuning_patterns.h>
#include <dialogs/panel_setup_netclasses.h>
#include <dialogs/panel_assign_component_classes.h>
#include <dialogs/panel_setup_tuning_profiles.h>
#include <panel_text_variables.h>
#include <project.h>
#include <project/project_file.h>
#include <project/net_settings.h>
#include <settings/settings_manager.h>
#include <settings/common_settings.h>
#include <pgm_base.h>
#include <paths.h>
#include <base_units.h>
#include <json_common.h>
#include <netclass.h>
#include <widgets/resettable_panel.h>
#include <widgets/wx_progress_reporters.h>
#include <wildcards_and_files_ext.h>

#include "dialog_board_setup.h"

#include <advanced_config.h>
#include <footprint.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif

#define RESOLVE_PAGE( T, pageIndex ) static_cast<T*>( m_treebook->ResolvePage( pageIndex ) )

namespace
{
struct RulesThemePalette
{
    bool     dark = true;
    wxColour dlgBg;
    wxColour headerBg;
    wxColour sidebarBg;
    wxColour cardBg;
    wxColour inputBg;
    wxColour hoverBg;
    wxColour capsuleBg;
    wxColour capsuleBorder;
    wxColour accent;
    wxColour accentSoftBg;
    wxColour accentSoftFg;
    wxColour textPrimary;
    wxColour textSecondary;
    wxColour hairline;
};

static bool IsAppDarkTheme()
{
    return PgmOrNull() && Pgm().GetCommonSettings()
           && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );
}

static RulesThemePalette GetRulesPalette( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& base = LixteenGetActiveUiPalette();
    RulesThemePalette         p;
    p.dark          = base.dark;
    p.dlgBg         = base.chromeBg;
    p.headerBg      = base.subBarBg;
    p.sidebarBg     = base.chromeBg;
    p.cardBg        = base.cardBg;
    p.inputBg       = base.inputBg;
    p.hoverBg       = base.btnHoverBg;
    p.capsuleBg     = base.btnCapsuleBg;
    p.capsuleBorder = base.btnCapsuleBorder;
    p.accent        = base.accentBlue;
    p.accentSoftBg  = base.accentBlueSoftBg;
    p.accentSoftFg  = base.accentBlueSoftFg;
    p.textPrimary   = base.textPrimary;
    p.textSecondary = base.textSecondary;
    p.hairline      = base.hairline;
    return p;
}

static void ApplyMswControlTheme( wxWindow* /*aWin*/, bool /*aDark*/ )
{
    // Covered once at page root by LixteenSyncMswControlSubtree( aPage ) to avoid O(N*depth) walks.
}

struct BuiltInDfmPresetSpec
{
    const char* name;
    const char* shortSummary;
    double      clearanceMm;
    double      trackMinMm;
    double      minConnMm;
    double      viaMinDiaMm;
    double      viaMinDrillMm;
    double      viaAnnularMm;
    double      uviaDiaMm;
    double      uviaDrillMm;
    double      holeClearMm;
    double      holeToHoleMm;
    double      edgeClearMm;
    double      silkClearMm;
    double      silkHeightMm;
    double      silkThickMm;
    double      ncTrackMm;
    double      ncViaDiaMm;
    double      ncViaDrillMm;
};

static const BuiltInDfmPresetSpec kBuiltInPresets[4] = {
    {
        "嘉立创 2层常规 (5/5mil)",
        "5/5 mil · 过孔 0.50/0.30 mm",
        0.127, 0.127, 0.127,
        0.50, 0.30, 0.10,
        0.35, 0.15,
        0.254, 0.254, 0.30,
        0.15, 0.80, 0.15,
        0.25, 0.60, 0.30
    },
    {
        "嘉立创 4层标准 (4/4mil)",
        "4/4 mil · 过孔 0.40/0.20 mm",
        0.1016, 0.1016, 0.1016,
        0.40, 0.20, 0.10,
        0.30, 0.12,
        0.22, 0.25, 0.25,
        0.15, 0.80, 0.15,
        0.20, 0.45, 0.20
    },
    {
        "嘉立创 高密盘中孔 (3.5/3.5mil)",
        "3.5/3.5 mil · 过孔 0.35/0.15 mm",
        0.09, 0.09, 0.09,
        0.35, 0.15, 0.10,
        0.25, 0.10,
        0.20, 0.20, 0.20,
        0.12, 0.75, 0.12,
        0.15, 0.40, 0.20
    },
    {
        "通用宽松打样 (8/8mil)",
        "8/8 mil · 过孔 0.80/0.40 mm",
        0.20, 0.20, 0.20,
        0.80, 0.40, 0.20,
        0.50, 0.25,
        0.30, 0.35, 0.40,
        0.20, 1.00, 0.18,
        0.30, 0.80, 0.40
    }
};

static std::filesystem::path GetRulePresetsDir()
{
    std::filesystem::path base( PATHS::GetUserSettingsPath().wc_str() );
    return base / "rule_presets";
}

static void DrawCategoryVectorIcon( wxGraphicsContext& aGc, size_t aCatIdx, double aX, double aY,
                                    double aSize, const wxColour& aColor )
{
    const LIXTEEN_UI_PALETTE& uiPal = LixteenGetActiveUiPalette();
    const wxColour catAccents[5]    = {
        uiPal.accentBlue,
        uiPal.accentViolet,
        uiPal.accentTeal,
        uiPal.accentAmber,
        uiPal.accentGreen
    };
    const wxColour acc = catAccents[aCatIdx % 5];
    const wxColour softFill( acc.Red(), acc.Green(), acc.Blue(), uiPal.dark ? 54 : 40 );

    aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( aColor, 1.35 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
    aGc.SetBrush( *wxTRANSPARENT_BRUSH );

    const double cx = aX + aSize * 0.5;
    const double cy = aY + aSize * 0.5;
    const double r  = aSize * 0.38;

    switch( aCatIdx )
    {
    case 0: // 核心电气与间距: 间距标尺+走线圆点
        aGc.StrokeLine( aX + 2.2, aY + 3.2, aX + aSize - 2.2, aY + 3.2 );
        aGc.StrokeLine( aX + 2.2, aY + aSize - 3.2, aX + aSize - 2.2, aY + aSize - 3.2 );
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( acc, 1.4 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( cx, aY + 3.2, cx, aY + aSize - 3.2 );
        aGc.SetBrush( aGc.CreateBrush( wxBrush( softFill ) ) );
        aGc.DrawEllipse( cx - 2.3, cy - 2.3, 4.6, 4.6 );
        break;
    case 1: // 高级自定义规则: 芯片规则框
        aGc.SetBrush( aGc.CreateBrush( wxBrush( softFill ) ) );
        aGc.DrawRoundedRectangle( aX + 2.2, aY + 2.2, aSize - 4.4, aSize - 4.4, 3.0 );
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( acc, 1.4 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( aX + 4.8, aY + aSize * 0.38, cx + 0.5, aY + aSize * 0.38 );
        aGc.StrokeLine( aX + 4.8, aY + aSize * 0.65, aX + aSize - 4.8, aY + aSize * 0.65 );
        break;
    case 2: // 高速与铜皮连接: 蛇形等长波纹
    {
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( acc, 1.45 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
        wxGraphicsPath path = aGc.CreatePath();
        path.MoveToPoint( aX + 1.8, cy );
        path.AddLineToPoint( aX + aSize * 0.34, cy );
        path.AddLineToPoint( aX + aSize * 0.34, cy - 3.8 );
        path.AddLineToPoint( aX + aSize * 0.66, cy - 3.8 );
        path.AddLineToPoint( aX + aSize * 0.66, cy + 3.8 );
        path.AddLineToPoint( aX + aSize - 1.8, cy + 3.8 );
        aGc.StrokePath( path );
        break;
    }
    case 3: // 叠层与制造工艺: 三层堆叠
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( uiPal.accentBlue, 1.45 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( aX + 2.2, aY + 3.8, aX + aSize - 2.2, aY + 3.8 );
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( uiPal.accentTeal, 1.45 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( aX + 2.2, cy, aX + aSize - 2.2, cy );
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( acc, 1.45 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( aX + 2.2, aY + aSize - 3.8, aX + aSize - 2.2, aY + aSize - 3.8 );
        break;
    default: // 丝印图形与数据: 文本框 / 文档图标
        aGc.SetBrush( aGc.CreateBrush( wxBrush( softFill ) ) );
        aGc.DrawRoundedRectangle( aX + 2.8, aY + 2.0, aSize - 5.6, aSize - 4.0, 2.2 );
        aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( acc, 1.35 ).Cap( wxCAP_ROUND ) ) );
        aGc.StrokeLine( aX + 5.0, aY + 5.4, aX + aSize - 5.0, aY + 5.4 );
        aGc.StrokeLine( aX + 5.0, aY + 8.8, cx + 1.5, aY + 8.8 );
        (void)r;
        break;
    }
}
} // namespace


class DIALOG_BOARD_SETUP::SIDEBAR_CANVAS : public wxScrolledWindow
{
public:
    struct DisplayRow
    {
        bool        isCategoryHeader = false;
        size_t      categoryIndex    = 0;
        wxString    title;
        wxString    key;
        size_t      treebookIndex    = 0;
        wxRect      rect;
    };

    SIDEBAR_CANVAS( wxWindow* aParent, DIALOG_BOARD_SETUP* aOwner ) :
            wxScrolledWindow( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                              wxVSCROLL | wxBORDER_NONE ),
            m_owner( aOwner ),
            m_hoverIndex( -1 )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetScrollRate( 0, FromDIP( 16 ) );

        Bind( wxEVT_PAINT, &SIDEBAR_CANVAS::onPaint, this );
        Bind( wxEVT_SIZE, &SIDEBAR_CANVAS::onSize, this );
        Bind( wxEVT_DPI_CHANGED, [this]( wxDPIChangedEvent& aEvt )
        {
            SetScrollRate( 0, FromDIP( 16 ) );
            RebuildRows();
            Refresh();
            aEvt.Skip();
        } );
        Bind( wxEVT_MOTION, &SIDEBAR_CANVAS::onMouseMove, this );
        Bind( wxEVT_LEAVE_WINDOW, &SIDEBAR_CANVAS::onMouseLeave, this );
        Bind( wxEVT_LEFT_DOWN, &SIDEBAR_CANVAS::onLeftDown, this );
    }

    void SetFilterQuery( const wxString& aQuery )
    {
        m_query = aQuery;
        m_query.Trim( true ).Trim( false );
        RebuildRows();
        Refresh();
    }

    void SyncActivePage( size_t aTreebookIdx )
    {
        m_activeTreebookIdx = aTreebookIdx;
        ensureActiveVisible();
        Refresh();
    }

    void RebuildRows()
    {
        m_rows.clear();
        m_leafCount = 0;

        const wxString qLower = m_query.Lower();
        const auto&    metas  = m_owner->GetRulePageMetas();

        size_t lastAddedCat = static_cast<size_t>( -1 );
        int    y            = FromDIP( 6 );
        const int width     = std::max( FromDIP( LixteenScaleUiDip( 228 ) ), GetClientSize().x );

        wxClientDC measDc( this );
        measDc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
        const int catTextH = measDc.GetTextExtent( wxS( "设计规则" ) ).y;
        measDc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_PRIMARY ) );
        const int itemTextH = measDc.GetTextExtent( wxS( "焊盘与高速走线连接" ) ).y;

        const int headerH = std::max( FromDIP( LixteenScaleUiDip( 28 ) ), catTextH + FromDIP( 10 ) );
        const int itemH   = std::max( FromDIP( LixteenScaleUiDip( 34 ) ), itemTextH + FromDIP( 12 ) );

        for( const auto& m : metas )
        {
            bool match = qLower.IsEmpty();

            if( !match )
            {
                wxString haystack = m.categoryTitle + wxT( " " ) + m.title + wxT( " " )
                                    + m.subtitle + wxT( " " ) + m.keywords;

                for( const wxString& a : m.aliases )
                    haystack += wxT( " " ) + a;

                if( haystack.Lower().Find( qLower ) != wxNOT_FOUND )
                    match = true;
            }

            if( !match )
                continue;

            if( m.categoryIndex != lastAddedCat )
            {
                if( lastAddedCat != static_cast<size_t>( -1 ) )
                    y += FromDIP( 6 );

                DisplayRow hdr;
                hdr.isCategoryHeader = true;
                hdr.categoryIndex    = m.categoryIndex;
                hdr.title            = m.categoryTitle;
                hdr.rect             = wxRect( 0, y, width, headerH );
                m_rows.push_back( hdr );
                y += headerH;
                lastAddedCat = m.categoryIndex;
            }

            DisplayRow item;
            item.isCategoryHeader = false;
            item.categoryIndex    = m.categoryIndex;
            item.title            = m.title;
            item.key              = m.key;
            item.treebookIndex    = m.treebookIndex;
            item.rect             = wxRect( FromDIP( 8 ), y, width - FromDIP( 16 ), itemH );
            m_rows.push_back( item );
            y += itemH + FromDIP( 2 );
            ++m_leafCount;
        }

        SetVirtualSize( width, y + FromDIP( 10 ) );
    }

    size_t GetVisibleLeafCount() const { return m_leafCount; }

private:
    void ensureActiveVisible()
    {
        for( const DisplayRow& r : m_rows )
        {
            if( !r.isCategoryHeader && r.treebookIndex == m_activeTreebookIdx )
            {
                int viewX = 0, viewY = 0;
                GetViewStart( &viewX, &viewY );
                int ppuX = 1, ppuY = 1;
                GetScrollPixelsPerUnit( &ppuX, &ppuY );
                int topPx    = viewY * ppuY;
                int clientH  = GetClientSize().y;

                if( r.rect.y < topPx )
                    Scroll( viewX, std::max( 0, r.rect.y / std::max( 1, ppuY ) ) );
                else if( r.rect.GetBottom() > topPx + clientH && clientH > 0 )
                    Scroll( viewX, std::max( 0, ( r.rect.GetBottom() - clientH + FromDIP( 8 ) ) / std::max( 1, ppuY ) ) );

                break;
            }
        }
    }

    void onSize( wxSizeEvent& aEvent )
    {
        const int curW = GetClientSize().x;
        if( curW != m_lastRebuiltW || m_rows.empty() )
        {
            m_lastRebuiltW = curW;
            RebuildRows();
        }
        Refresh( false );
        aEvent.Skip();
    }
    int m_lastRebuiltW = -1;

    void onMouseMove( wxMouseEvent& aEvent )
    {
        wxPoint pt = CalcUnscrolledPosition( aEvent.GetPosition() );
        int     hit = -1;

        for( int i = 0; i < static_cast<int>( m_rows.size() ); ++i )
        {
            if( !m_rows[i].isCategoryHeader && m_rows[i].rect.Contains( pt ) )
            {
                hit = i;
                break;
            }
        }

        if( hit != m_hoverIndex )
        {
            m_hoverIndex = hit;
            SetCursor( hit >= 0 ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
            Refresh();
        }
    }

    void onMouseLeave( wxMouseEvent& aEvent )
    {
        if( m_hoverIndex != -1 )
        {
            m_hoverIndex = -1;
            SetCursor( wxNullCursor );
            Refresh();
        }

        aEvent.Skip();
    }

    void onLeftDown( wxMouseEvent& aEvent )
    {
        wxPoint pt = CalcUnscrolledPosition( aEvent.GetPosition() );

        for( const DisplayRow& r : m_rows )
        {
            if( !r.isCategoryHeader && r.rect.Contains( pt ) )
            {
                m_owner->NotifySidebarItemClicked( r.treebookIndex );
                return;
            }
        }
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        DoPrepareDC( dc );

        const RulesThemePalette pal = GetRulesPalette( IsAppDarkTheme() );
        const wxSize            cs  = GetClientSize();
        const wxSize            vs  = GetVirtualSize();
        const int               w   = std::max( cs.x, vs.x );
        const int               h   = std::max( cs.y, vs.y );

        dc.SetBackground( wxBrush( pal.sidebarBg ) );
        dc.Clear();
        dc.SetBrush( wxBrush( pal.sidebarBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, w, h );

        const wxFont catFont = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
        const wxFont itemFont = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_NORMAL ) );
        const wxFont itemBoldFont = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD ) );

        if( m_rows.empty() )
        {
            dc.SetFont( itemFont );
            dc.SetBackgroundMode( wxTRANSPARENT );
            dc.SetTextForeground( pal.textSecondary );
            const wxString emptyMsg = _( "无匹配规则项" );
            const wxSize   ext      = dc.GetTextExtent( emptyMsg );
            dc.DrawText( emptyMsg, std::max( FromDIP( 12 ), ( cs.x - ext.x ) / 2 ), FromDIP( 28 ) );
            return;
        }

        struct SidebarTextRun
        {
            wxString text;
            wxFont   font;
            wxColour col;
            int      x    = 0;
            int      y    = 0;
            int      maxW = 0;
        };
        std::vector<SidebarTextRun> textRuns;

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;

            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            const double radius = static_cast<double>( FromDIP( 8 ) );
            const double iconSz = static_cast<double>( FromDIP( std::clamp( LixteenScaleUiDip( 14 ), 13, 18 ) ) );

            for( int i = 0; i < static_cast<int>( m_rows.size() ); ++i )
            {
                const DisplayRow& r = m_rows[i];

                if( r.isCategoryHeader )
                {
                    const double iconX = static_cast<double>( FromDIP( 12 ) );
                    const double iconY = r.rect.y + ( r.rect.height - iconSz ) * 0.5;
                    DrawCategoryVectorIcon( *gc, r.categoryIndex, iconX, iconY, iconSz, pal.textSecondary );

                    dc.SetFont( catFont );
                    const int th = dc.GetTextExtent( r.title ).y;
                    const int tx = FromDIP( 12 ) + static_cast<int>( std::lround( iconSz ) ) + FromDIP( 7 );
                    textRuns.push_back( { r.title, catFont, pal.textSecondary, tx,
                                          r.rect.y + ( r.rect.height - th ) / 2,
                                          std::max( 20, cs.x - tx - FromDIP( 10 ) ) } );
                    continue;
                }

                const bool   isSelected = ( r.treebookIndex == m_activeTreebookIdx );
                const bool   isHovered  = ( i == m_hoverIndex );
                const wxRect pillRect( FromDIP( 8 ), r.rect.y + FromDIP( 1 ),
                                       std::max( 40, cs.x - FromDIP( 16 ) ), r.rect.height - FromDIP( 2 ) );

                if( isSelected )
                {
                    // Calm Apple Sequoia soft blue active pill + crisp 3px left accent indicator bar
                    gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentSoftBg ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( pillRect.x, pillRect.y, pillRect.width, pillRect.height, radius );

                    const double barW = std::max( 2.5, static_cast<double>( FromDIP( 3 ) ) );
                    const double barInsetY = static_cast<double>( FromDIP( 6 ) );
                    gc->SetBrush( gc->CreateBrush( wxBrush( pal.accent ) ) );
                    gc->DrawRoundedRectangle( pillRect.x, pillRect.y + barInsetY, barW,
                                              std::max( 6.0, pillRect.height - barInsetY * 2.0 ), barW * 0.5 );
                }
                else if( isHovered )
                {
                    gc->SetBrush( gc->CreateBrush( wxBrush( pal.hoverBg ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( pillRect.x, pillRect.y, pillRect.width, pillRect.height, radius );
                }

                const wxColour fg   = isSelected ? pal.accentSoftFg : pal.textPrimary;
                const wxFont&  fUse = isSelected ? itemBoldFont : itemFont;
                dc.SetFont( fUse );
                const int th = dc.GetTextExtent( r.title ).y;
                const int tx = pillRect.x + FromDIP( 14 );
                textRuns.push_back( { r.title, fUse, fg, tx,
                                      pillRect.y + ( pillRect.height - th ) / 2,
                                      std::max( 20, pillRect.width - FromDIP( 22 ) ) } );
            }
        }

        // Crisp native ClearType text pass (outside wxGraphicsContext lifetime!)
        dc.SetBackgroundMode( wxTRANSPARENT );
        for( const auto& run : textRuns )
        {
            dc.SetFont( run.font );
            dc.SetTextForeground( run.col );
            const wxString clipped = wxControl::Ellipsize( run.text, dc, wxELLIPSIZE_END, run.maxW );
            dc.DrawText( clipped, run.x, run.y );
        }
    }

    DIALOG_BOARD_SETUP*     m_owner;
    std::vector<DisplayRow> m_rows;
    wxString                m_query;
    size_t                  m_activeTreebookIdx = 1;
    size_t                  m_leafCount         = 0;
    int                     m_hoverIndex        = -1;
};


// Keep staged output private until every page has validated successfully.
// BOARD_DESIGN_SETTINGS::operator= copies parameters, not the live DRC engine.
struct DRC_SETUP_TRANSACTION
{
    lixteen::pcb::DrcDraftFiles files;
    BOARD_DESIGN_SETTINGS& live;
    BOARD_DESIGN_SETTINGS before{ nullptr, "" };
    std::shared_ptr<NET_SETTINGS> nets;
    std::map<wxString, std::shared_ptr<NETCLASS>> classes;
    std::vector<std::pair<wxString, wxString>> assignments;
    std::function<void()> restoreDefault;
    bool dirty = false;
    bool committed = false;

    explicit DRC_SETUP_TRANSACTION( PCB_EDIT_FRAME& frame ) :
            live( frame.GetBoard()->GetDesignSettings() )
    {
        before = live;
        if( frame.Prj().IsNullProject() )
            return;
        const auto project = frame.Prj().GetProjectFullName();
        files.Track( frame.GetDesignRulesPath().ToStdWstring() );
        files.Track( lixteen::pcb::ProjectImpedanceConfigPath( project.ToStdWstring() ) );
        files.Track( lixteen::pcb::XSignalsPathForBoardOrProject( project.ToStdWstring() ) );
        files.Track( lixteen::pcb::XSignalsPathForBoardOrProject(
                frame.GetBoard()->GetFileName().ToStdWstring() ) );
        nets = frame.Prj().GetProjectFile().NetSettings();
        if( !nets )
            return;
        classes = nets->GetNetclasses();
        // A default class may be serialized as implicit. Deserialize rejects
        // implicit classes, so restore the edited fields on the original instance.
        const auto nc = nets->GetDefaultNetclass();
        restoreDefault = [nc,
                oldClearance = nc->GetClearanceOpt(),
                oldTrackWidth = nc->GetTrackWidthOpt(),
                oldViaDiameter = nc->GetViaDiameterOpt(),
                oldViaDrill = nc->GetViaDrillOpt(),
                olduViaDiameter = nc->GetuViaDiameterOpt(),
                olduViaDrill = nc->GetuViaDrillOpt(),
                oldDiffPairWidth = nc->GetDiffPairWidthOpt(),
                oldDiffPairGap = nc->GetDiffPairGapOpt(),
                oldDiffPairViaGap = nc->GetDiffPairViaGapOpt(),
                oldWireWidth = nc->GetWireWidthOpt(),
                oldBusWidth = nc->GetBusWidthOpt(),
                oldLineStyle = nc->GetLineStyleOpt(),
                oldPcbColor = nc->GetPcbColor( true ),
                oldSchematicColor = nc->GetSchematicColor( true ),
                oldTuningProfile = nc->GetTuningProfile()]()
        {
            nc->SetClearance( oldClearance );
            nc->SetTrackWidth( oldTrackWidth );
            nc->SetViaDiameter( oldViaDiameter );
            nc->SetViaDrill( oldViaDrill );
            nc->SetuViaDiameter( olduViaDiameter );
            nc->SetuViaDrill( olduViaDrill );
            nc->SetDiffPairWidth( oldDiffPairWidth );
            nc->SetDiffPairGap( oldDiffPairGap );
            nc->SetDiffPairViaGap( oldDiffPairViaGap );
            nc->SetWireWidth( oldWireWidth );
            nc->SetBusWidth( oldBusWidth );
            nc->SetLineStyle( oldLineStyle );
            nc->SetPcbColor( oldPcbColor );
            nc->SetSchematicColor( oldSchematicColor );
            nc->SetTuningProfile( oldTuningProfile );
        };
        for( const auto& [matcher, name] : nets->GetNetclassPatternAssignments() )
            assignments.emplace_back( matcher->GetPattern(), name );
    }

    ~DRC_SETUP_TRANSACTION()
    {
        if( committed || !dirty )
            return;
        live = before;
        if( nets )
        {
            restoreDefault();
            nets->SetNetclasses( classes );
            nets->ClearNetclassPatternAssignments();
            for( const auto& [pattern, name] : assignments )
                nets->SetNetclassPatternAssignment( pattern, name );
            nets->ClearAllCaches();
        }
    }
};


#include "vialeap_board_rules.inc"

DIALOG_BOARD_SETUP::DIALOG_BOARD_SETUP( PCB_EDIT_FRAME* aFrame, wxWindow* aParentWindow ) :
        PAGED_DIALOG( aParentWindow ? aParentWindow : aFrame,
                      _( "PCB 设计规则与板级设置" ),
                      false,
                      false,
                      _( "从其他 PCB 导入规则..." ),
                      wxSize( 1180, 780 ) ),
        m_frame( aFrame ),
        m_layers( nullptr ),
        m_boardFinish( nullptr ),
        m_physicalStackup( nullptr ),
        m_zoneHatchOffsets( nullptr ),
        m_tuningProfiles( nullptr ),
        m_netClasses( nullptr ),
        m_constraints( nullptr ),
        m_classClearance( nullptr ),
        m_tracksAndVias( nullptr ),
        m_teardrops( nullptr ),
        m_customRules( nullptr ),
        m_severities( nullptr ),
        m_currentPage( 0 ),
        m_layersPage( 0 ),
        m_physicalStackupPage( 0 ),
        m_boardFinishPage( 0 ),
        m_defaultsPage( 0 ),
        m_formattingPage( 0 ),
        m_maskAndPastePage( 0 ),
        m_zoneHatchOffsetsPage( 0 ),
        m_constraintsPage( 0 ),
        m_classClearancePage( 0 ),
        m_tracksAndViasPage( 0 ),
        m_teardropsPage( 0 ),
        m_tuningPatternsPage( 0 ),
        m_netclassesPage( 0 ),
        m_componentClassesPage( 0 ),
        m_customRulesPage( 0 ),
        m_severitiesPage( 0 ),
        m_embeddedFilesPage( 0 ),
        m_tuningProfilesPage( 0 ),
        m_headerPanel( nullptr ),
        m_headerCatText( nullptr ),
        m_headerTitleText( nullptr ),
        m_headerDescText( nullptr ),
        m_summaryBadgePanel( nullptr ),
        m_summaryBadgeText( nullptr ),
        m_presetStripPanel( nullptr ),
        m_dfmPresetChoice( nullptr ),
        m_applyPresetBtn( nullptr ),
        m_presetSummaryText( nullptr ),
        m_unitToggleBtn( nullptr ),
        m_presetMenuBtn( nullptr ),
        m_savePresetBtn( nullptr ),
        m_loadPresetBtn( nullptr ),
        m_sidebarPane( nullptr ),
        m_sidebarSearch( nullptr ),
        m_sidebarCanvas( nullptr ),
        m_sidebarDivider( nullptr )
{
    if( m_frame && m_frame->GetBoard() )
        m_ruleDraft = std::make_unique<DRC_SETUP_TRANSACTION>( *m_frame );
    SetName( wxS( "LixteenCustomStyledDialog" ) );
    SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL ) );
    SetWindowStyleFlag( GetWindowStyleFlag() | wxCLIP_CHILDREN );
    if( WX_PANEL* tp = getTreebookPanel() )
        tp->SetWindowStyleFlag( tp->GetWindowStyleFlag() | wxCLIP_CHILDREN );
    if( m_treebook )
        m_treebook->SetWindowStyleFlag( m_treebook->GetWindowStyleFlag() | wxCLIP_CHILDREN );
    SetEvtHandlerEnabled( false );
    m_hash_key = "Board Setup_v2";

    /*
     * 5 个清晰分类域：
     *   0. DRC 规则与阻抗检查
     *   1. 高级条件与报错级别
     *   2. 焊盘与高速走线连接
     *   3. 层叠管理与制板工艺   （m_layersPage 必须先于 m_physicalStackupPage）
     *   4. 丝印标注与导入数据
     */

    // =========================================================================
    // 0. 规则设置
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "规则设置" ) );

    m_constraintsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_constraints = new PANEL_SETUP_CONSTRAINTS( aParent, m_frame );
                m_constraints->SetOnConstraintsChangedCallback( [this]()
                {
                    refreshSummaryBadges();
                    syncDfmPresetSelectionFromSettings();
                } );
                return m_constraints;
            },
            _( "安全间距与铺铜连接" ) );
    registerPageMeta( m_constraintsPage, 0, wxS( "constraints" ), _( "规则设置" ),
                      _( "安全间距与铺铜连接" ),
                      _( "对象间距矩阵、热焊盘/全连接铺铜、最小线宽与过孔" ),
                      wxS( "clearance track via drill hole silk edge copper polygon thermal direct constraints impedance drc tolerance 间距 矩阵 铺铜 热焊盘 全连接 线宽 过孔 钻孔 丝印 阻抗 误差" ),
                      { _( "Constraints" ), wxS( "Constraints" ), wxS( "constraints" ) } );

    m_classClearancePage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_classClearance = new PANEL_SETUP_CLASS_CLEARANCE( aParent, m_frame );
                m_classClearance->SetOnMatrixSyncedCallback( [this]()
                {
                    if( m_customRules )
                        m_customRules->SyncManagedBlocksFromDisk();
                } );
                return m_classClearance;
            },
            _( "类间间距与安规爬电" ) );
    registerPageMeta( m_classClearancePage, 0, wxS( "class_clearance" ), _( "规则设置" ),
                      _( "类间间距与安规爬电" ),
                      _( "网络类 × 网络类 电气间隙/爬电矩阵、IEC 62368 电压速填与截面图解" ),
                      wxS( "class clearance creepage matrix hv 220v 400v iec safety isolation 类间 间距 爬电 安规 高压 矩阵" ),
                      { _( "Class Clearance" ), wxS( "Class Clearance" ), wxS( "class_clearance" ), wxS( "creepage" ) } );

    m_netclassesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD* board = m_frame->GetBoard();
                m_netClasses = new PANEL_SETUP_NETCLASSES( aParent, m_frame,
                                                           m_frame->Prj().GetProjectFile().NetSettings(),
                                                           board->GetNetClassAssignmentCandidates(),
                                                           false );
                return m_netClasses;
            },
            _( "网络类与阻抗控制" ) );
    registerPageMeta( m_netclassesPage, 0, wxS( "netclasses" ), _( "规则设置" ),
                      _( "网络类与阻抗控制" ),
                      _( "全板网络实时约束总览、网络分类、差分对与目标阻抗计算" ),
                      wxS( "netclass net class diff pair usb power impedance 电源 差分 网络类 全板网络 目标阻抗 线宽 计算" ),
                      { _( "Net Classes" ), wxS( "Net Classes" ), wxS( "netclasses" ) } );

    m_tracksAndViasPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_tracksAndVias = new PANEL_SETUP_TRACKS_AND_VIAS( aParent, m_frame );
                return m_tracksAndVias;
            },
            _( "线宽、过孔与盲埋孔" ) );
    registerPageMeta( m_tracksAndViasPage, 0, wxS( "tracks_vias" ), _( "规则设置" ),
                      _( "线宽、过孔与盲埋孔" ),
                      _( "盲埋孔/HDI 微孔快捷配置、板卡提取与常用布线线宽预设" ),
                      wxS( "pre-defined sizes track width via drill blind buried microvia hdi diff pair 线宽 过孔 盲埋孔 微孔 差分对 预设" ),
                      { _( "Pre-defined Sizes" ), wxS( "Pre-defined Sizes" ), wxS( "tracks_vias" ) } );

    m_componentClassesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_ASSIGN_COMPONENT_CLASSES(
                        aParent, m_frame, m_frame->Prj().GetProjectFile().ComponentClassSettings(),
                        this );
            },
            _( "器件与图纸分组" ) );
    registerPageMeta( m_componentClassesPage, 0, wxS( "component_classes" ), _( "规则设置" ),
                      _( "器件与图纸分组" ),
                      _( "按原理图图纸或 PCB 器件浏览一键创建元件类规则" ),
                      wxS( "component class sheet bga footprint 器件类 图纸 封装 归属 分组" ),
                      { _( "Component Classes" ), wxS( "Component Classes" ), wxS( "component_classes" ) } );

    // =========================================================================
    // 1. 高级规则与检查级别
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "高级与检查级别" ) );

    m_customRulesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_customRules = new PANEL_SETUP_RULES( aParent, m_frame );
                return m_customRules;
            },
            _( "规则树与优先级" ) );
    registerPageMeta( m_customRulesPage, 1, wxS( "custom_rules" ), _( "高级与检查级别" ),
                      _( "规则树与优先级" ),
                      _( "可视化规则优先级列表、无代码条件向导、「哪条规则生效？」冲突试算与规则源码双视图" ),
                      wxS( "custom rules dru priority conflict query builder clearance creepage insidearea bga 自定义 规则树 优先级 冲突 试算 区域 爬电 规则" ),
                      { _( "Custom Rules" ), wxS( "Custom Rules" ), _( "Rules" ), wxS( "Rules" ),
                        _( "Design Rule Editor" ), wxS( "custom_rules" ), wxS( "rule_tree" ) } );

    m_severitiesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD* board = m_frame->GetBoard();
                m_severities = new PANEL_SETUP_SEVERITIES( aParent, DRC_ITEM::GetItemsWithSeverities(),
                                                           board->GetDesignSettings().m_DRCSeverities );
                return m_severities;
            },
            _( "DRC 检查级别" ) );
    registerPageMeta( m_severitiesPage, 1, wxS( "severities" ), _( "高级与检查级别" ),
                      _( "DRC 检查级别" ),
                      _( "配置 DRC 检查为错误、警告或忽略" ),
                      wxS( "violation severity drc error warning ignore 违规 严重程度 报错 错误 警告 忽略 检查" ),
                      { _( "Violation Severity" ), wxS( "Violation Severity" ), wxS( "severities" ) } );

    // =========================================================================
    // 2. 焊盘与高速走线连接
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "焊盘与高速走线连接" ) );

    m_teardropsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_teardrops = new PANEL_SETUP_TEARDROPS( aParent, m_frame );
                return m_teardrops;
            },
            _( "泪滴与焊盘补强" ) );
    registerPageMeta( m_teardropsPage, 2, wxS( "teardrops" ), _( "焊盘与高速走线连接" ),
                      _( "泪滴与焊盘补强" ),
                      _( "配置走线进入焊盘和过孔处的平滑泪滴尺寸，提升机械强度与制板良率" ),
                      wxS( "teardrops pad via fillet 泪滴 焊盘 过孔 弧边" ),
                      { _( "Teardrops" ), wxS( "Teardrops" ), wxS( "teardrops" ) } );

    m_tuningPatternsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
                return new PANEL_SETUP_TUNING_PATTERNS( aParent, m_frame,
                                                        bds.m_SingleTrackMeanderSettings,
                                                        bds.m_DiffPairMeanderSettings,
                                                        bds.m_SkewMeanderSettings );
            },
            _( "等长蛇形绕线参数" ) );
    registerPageMeta( m_tuningPatternsPage, 2, wxS( "tuning_patterns" ), _( "焊盘与高速走线连接" ),
                      _( "等长蛇形绕线参数" ),
                      _( "配置高速信号单端、差分等长绕线的波幅高度、线距与转角方式" ),
                      wxS( "length tuning meander skew 等长 绕线 蛇形 差分 振幅" ),
                      { _( "Length-tuning Patterns" ), wxS( "Length-tuning Patterns" ),
                        wxS( "tuning_patterns" ) } );

    m_tuningProfilesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD* board = m_frame->GetBoard();
                m_tuningProfiles = new PANEL_SETUP_TUNING_PROFILES(
                        aParent, m_frame, board,
                        m_frame->Prj().GetProjectFile().TuningProfileParameters() );
                return m_tuningProfiles;
            },
            _( "等长组与 xSignal" ) );
    registerPageMeta( m_tuningProfilesPage, 2, wxS( "tuning_profiles" ), _( "焊盘与高速走线连接" ),
                      _( "等长组与 xSignal" ),
                      _( "端到端 Pin-to-Pin xSignal (支持跨串联阻容与过孔 Z 轴) 及实时等长组管理" ),
                      wxS( "xsignal match group length tuning profile delay propagation time 等长 跨串阻 时序 延迟 阻抗 高速" ),
                      { _( "Tuning Profiles" ), wxS( "Tuning Profiles" ), wxS( "tuning_profiles" ) } );

    m_zoneHatchOffsetsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
                m_zoneHatchOffsets = new PANEL_SETUP_ZONE_HATCH_OFFSETS( aParent, m_frame, bds );
                return m_zoneHatchOffsets;
            },
            _( "网格铜皮偏移" ) );
    registerPageMeta( m_zoneHatchOffsetsPage, 2, wxS( "zone_hatch" ), _( "焊盘与高速走线连接" ),
                      _( "网格铜皮偏移" ),
                      _( "设置各铜层网格状覆铜的交叉网格错位参数" ),
                      wxS( "zone hatch offset grid 网格 铺铜 铜皮 偏移" ),
                      { _( "Zone Hatch Offsets" ), wxS( "Zone Hatch Offsets" ), wxS( "zone_hatch" ) } );

    // =========================================================================
    // 3. 层叠管理与制板工艺 (NOTE: m_layersPage MUST precede m_physicalStackupPage)
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "层叠管理与制板工艺" ) );

    m_layersPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_layers = new PANEL_SETUP_LAYERS( aParent, m_frame );
                if( m_physicalStackup )
                {
                    m_physicalStackup->SetLayersPanel( m_layers );
                    m_layers->SyncCopperLayers( m_physicalStackup->GetCopperLayerCount() );
                }
                return m_layers;
            },
            _( "铜层与功能层" ) );
    registerPageMeta( m_layersPage, 3, wxS( "layers" ), _( "层叠管理与制板工艺" ),
                      _( "铜层与功能层" ),
                      _( "启用铜层、丝印层与结构层" ),
                      wxS( "board editor layers copper count user layer 板层 铜层 数量 层名" ),
                      { _( "Board Editor Layers" ), wxS( "Board Editor Layers" ), wxS( "layers" ) } );

    m_physicalStackupPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                // Do NOT eagerly force-construct m_layersPage (~220 HWNDs) and m_boardFinishPage (~60 HWNDs)
                // when opening Stackup! Wire them lazily on demand if already visited or on copper-count commit.
                m_physicalStackup = new PANEL_SETUP_BOARD_STACKUP( aParent, m_frame, m_layers, m_boardFinish );
                m_physicalStackup->SetOnStackupChangedCallback( [this]()
                {
                    if( m_layers )
                        m_layers->SyncCopperLayers( m_physicalStackup->GetCopperLayerCount() );
                    syncLiveStackupSnapshot();
                    if( m_netClasses )
                    {
                        m_netClasses->ApplyThemeColors( IsAppDarkTheme() );
                        m_netClasses->RefreshFromLiveStackupAndRecalc( m_physicalStackup->IsAutoRecalcBoundNetsEnabled() );
                    }
                    if( m_tracksAndVias )
                    {
                        m_tracksAndVias->RefreshFromLiveStackup();
                    }
                    refreshSummaryBadges();
                } );
                return m_physicalStackup;
            },
            _( "层叠设置" ) );
    registerPageMeta( m_physicalStackupPage, 3, wxS( "stackup" ), _( "层叠管理与制板工艺" ),
                      _( "层叠设置" ),
                      _( "选择层数、板厚与嘉立创标准叠构" ),
                      wxS( "physical stackup dielectric thickness fr4 jlcpcb 物理叠层 层叠 板厚 介质 铜厚 阻抗 嘉立创" ),
                      { _( "Physical Stackup" ), wxS( "Physical Stackup" ), wxS( "stackup" ) } );

    m_maskAndPastePage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_SETUP_MASK_AND_PASTE( aParent, m_frame );
            },
            _( "阻焊开窗与钢网" ) );
    registerPageMeta( m_maskAndPastePage, 3, wxS( "mask_paste" ), _( "层叠管理与制板工艺" ),
                      _( "阻焊开窗与钢网" ),
                      _( "设置绿油阻焊开窗外扩、最小阻焊桥与 SMT 锡膏钢网缩进比例" ),
                      wxS( "solder mask paste bridge tent via 阻焊 开窗 阻焊桥 绿油 盖油 钢网 锡膏" ),
                      { _( "Solder Mask/Paste" ), wxS( "Solder Mask/Paste" ), wxS( "mask_paste" ) } );

    m_boardFinishPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_boardFinish = new PANEL_SETUP_BOARD_FINISH( aParent, m_frame );
                if( m_physicalStackup )
                    m_physicalStackup->SetFinishPanel( m_boardFinish );
                return m_boardFinish;
            },
            _( "表面沉金/喷锡工艺" ) );
    registerPageMeta( m_boardFinishPage, 3, wxS( "board_finish" ), _( "层叠管理与制板工艺" ),
                      _( "表面沉金/喷锡工艺" ),
                      _( "设置焊盘表面处理工艺（沉金 ENIG / 喷锡 HASL / OSP）、金手指斜边与塞孔要求" ),
                      wxS( "board finish enig hasl surface fab 表面处理 沉金 喷锡 制板 塞孔" ),
                      { _( "Board Finish" ), wxS( "Board Finish" ), wxS( "board_finish" ) } );

    // =========================================================================
    // 4. 丝印标注与导入数据
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "丝印标注与导入数据" ) );

    m_defaultsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_SETUP_DEFAULTS( aParent, m_frame );
            },
            _( "丝印与图形默认尺寸" ) );
    registerPageMeta( m_defaultsPage, 4, wxS( "defaults" ), _( "丝印标注与导入数据" ),
                      _( "丝印与图形默认尺寸" ),
                      _( "设置新建文字、位号与非电气图形线框在各层类别的默认字高与线宽" ),
                      wxS( "defaults text graphics silk font line width 默认 字体 图形 丝印" ),
                      { _( "Defaults" ), wxS( "Defaults" ), wxS( "defaults" ) } );

    m_formattingPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_SETUP_FORMATTING( aParent, m_frame );
            },
            _( "尺寸标注格式" ) );
    registerPageMeta( m_formattingPage, 4, wxS( "formatting" ), _( "丝印标注与导入数据" ),
                      _( "尺寸标注格式" ),
                      _( "设置板内工程尺寸标注的小数精度、单位后缀、箭头与文字对齐形式" ),
                      wxS( "formatting dimension precision units 尺寸 标注 精度 格式" ),
                      { _( "Formatting" ), wxS( "Formatting" ), wxS( "formatting" ) } );

    size_t textVarsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_TEXT_VARIABLES( aParent, &Prj() );
            },
            _( "工程文本变量" ) );
    registerPageMeta( textVarsPage, 4, wxS( "text_vars" ), _( "丝印标注与导入数据" ),
                      _( "工程文本变量" ),
                      _( "管理全工程复用的全局动态文本变量，可在图框、丝印和自定义规则中引用" ),
                      wxS( "text variables macro 文本 变量 宏" ),
                      { _( "Text Variables" ), wxS( "Text Variables" ), wxS( "text_vars" ) } );

    m_embeddedFilesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                BOARD* board = m_frame->GetBoard();
                std::vector<const EMBEDDED_FILES*> inheritedFiles;

                for( FOOTPRINT* fp : board->Footprints() )
                    inheritedFiles.push_back( fp->GetEmbeddedFiles() );

                return new PANEL_EMBEDDED_FILES( aParent, board, NO_MARGINS, inheritedFiles );
            },
            _( "内嵌资源文件" ) );
    registerPageMeta( m_embeddedFilesPage, 4, wxS( "embedded_files" ), _( "丝印标注与导入数据" ),
                      _( "内嵌资源文件" ),
                      _( "查看并管理随 PCB 工程一起保存的字体与 3D/文档内嵌附件资源" ),
                      wxS( "embedded files font attachment 内嵌 文件 资源" ),
                      { _( "Embedded Files" ), wxS( "Embedded Files" ), wxS( "embedded_files" ) } );

    for( size_t i = 0; i < m_treebook->GetPageCount(); ++i )
        m_treebook->ExpandNode( i );

    buildMacRulesShell();
    applyShellTheme();
    syncLiveStackupSnapshot();

    if( m_frame )
        m_frame->Bind( EDA_EVT_UNITS_CHANGED, &DIALOG_BOARD_SETUP::onUnitsChanged, this );

    SetEvtHandlerEnabled( true );

    finishDialogSettings();
    SetMinSize( FromDIP( wxSize( 980, 620 ) ) );

    if( Prj().IsReadOnly() )
    {
        m_infoBar->ShowMessage( _( "Project is missing or read-only. Some settings will not be editable." ),
                                wxICON_WARNING );
    }
}


DIALOG_BOARD_SETUP::~DIALOG_BOARD_SETUP()
{
    if( m_frame )
        m_frame->Unbind( EDA_EVT_UNITS_CHANGED, &DIALOG_BOARD_SETUP::onUnitsChanged, this );
    LixteenSetLiveDialogStackup( nullptr );
}


void DIALOG_BOARD_SETUP::buildMacRulesShell()
{
    wxSizer*   mainSizer     = GetSizer();
    WX_PANEL*  treebookPanel = getTreebookPanel();
    wxBoxSizer* treeSizer    = getTreebookSizer();

    if( !mainSizer || !treebookPanel || !treeSizer )
        return;

    // 1. Hide legacy Win32 SysTreeView32 inside m_treebook cleanly without dead padding
    if( wxTreeCtrl* tc = m_treebook->GetTreeCtrl() )
    {
        tc->Hide();
        tc->SetMinSize( wxSize( 0, 0 ) );
        tc->SetMaxSize( wxSize( 0, 0 ) );

        if( wxSizer* cs = m_treebook->GetControlSizer() )
            cs->Show( tc, false );
    }

    m_treebook->SetInternalBorder( 0 );
    m_treebook->SetControlMargin( 0 );

    // 2. Top macOS Rule Header + DFM Preset Strip (inserted right under m_infoBar)
    m_headerPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                 wxBORDER_NONE | wxCLIP_CHILDREN );
    wxBoxSizer* hdrOuter = new wxBoxSizer( wxVERTICAL );
    m_headerPanel->SetSizer( hdrOuter );

    // Upper row: Category breadcrumb + Title/Description on left, Core Spec Pill on right
    wxBoxSizer* topRow = new wxBoxSizer( wxHORIZONTAL );

    wxBoxSizer* titleCol = new wxBoxSizer( wxVERTICAL );
    m_headerCatText = new wxStaticText( m_headerPanel, wxID_ANY, _( "规则设置" ) );
    LixteenSetWindowFontRole( m_headerCatText, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD );
    titleCol->Add( m_headerCatText, 0, wxBOTTOM, FromDIP( 2 ) );

    wxBoxSizer* titleDescRow = new wxBoxSizer( wxHORIZONTAL );
    m_headerTitleText = new wxStaticText( m_headerPanel, wxID_ANY, _( "DRC 规则与间距" ) );
    LixteenSetWindowFontRole( m_headerTitleText, LIXTEEN_FONT_ROLE::DIALOG_TITLE, wxFONTWEIGHT_BOLD );
    titleDescRow->Add( m_headerTitleText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_headerDescText = new wxStaticText( m_headerPanel, wxID_ANY,
                                         _( "最小间距、线宽、过孔及阻抗容差" ) );
    LixteenSetWindowFontRole( m_headerDescText, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    titleDescRow->Add( m_headerDescText, 1, wxALIGN_CENTER_VERTICAL );
    titleCol->Add( titleDescRow, 0, wxEXPAND );

    topRow->Add( titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_summaryBadgePanel = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE );
    m_summaryBadgePanel->SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_summaryBadgePanel->SetName( wxS( "LixteenSkipTheme" ) );
    m_summaryBadgeText = new wxStaticText( m_summaryBadgePanel, wxID_ANY, wxEmptyString );
    LixteenSetWindowFontRole( m_summaryBadgeText, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD );
    m_summaryBadgeText->Hide();
    m_summaryBadgePanel->Bind( wxEVT_PAINT, [this]( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( m_summaryBadgePanel );
        const LIXTEEN_UI_PALETTE& uiPal = LixteenGetActiveUiPalette();
        const wxSize              sz    = m_summaryBadgePanel->GetClientSize();
        dc.SetBackground( wxBrush( uiPal.subBarBg ) );
        dc.Clear();

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                const double   rad = std::max( 4.0, sz.y * 0.45 );
                const wxColour bdr( uiPal.accentBlue.Red(), uiPal.accentBlue.Green(),
                                    uiPal.accentBlue.Blue(), uiPal.dark ? 90 : 54 );
                gc->SetBrush( gc->CreateBrush( wxBrush( uiPal.accentBlueSoftBg ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( bdr, 1.0 ) ) );
                gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                          std::max( 2.0, sz.y - 1.0 ), rad );
            }
        }

        if( m_summaryBadgeText )
        {
            const wxString txt = m_summaryBadgeText->GetLabel();
            if( !txt.IsEmpty() )
            {
                const wxFont f = LixteenScaleFontForMemoryDC(
                    m_summaryBadgePanel, dc,
                    LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) );
                dc.SetFont( f );
                dc.SetBackgroundMode( wxTRANSPARENT );
                dc.SetTextForeground( uiPal.accentBlueSoftFg );
                const wxSize ext = dc.GetTextExtent( txt );
                dc.DrawText( txt, ( sz.x - ext.x ) / 2, ( sz.y - ext.y ) / 2 );
            }
        }
    } );
    topRow->Add( m_summaryBadgePanel, 0, wxALIGN_CENTER_VERTICAL );

    hdrOuter->Add( topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    // Lower row: Sleek Guided DFM Preset Bar + Save/Load Rule Pack Dropdown (Pixel-Aligned Sequoia Height)
    const int ctrlH = FromDIP( std::clamp( LixteenScaleUiDip( 30 ), 26, 44 ) );

    m_presetStripPanel = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxBORDER_NONE | wxCLIP_CHILDREN );
    wxBoxSizer* presetRow = new wxBoxSizer( wxHORIZONTAL );

    wxStaticText* presetLabel = new wxStaticText( m_presetStripPanel, wxID_ANY, _( "制板工艺向导" ) );
    LixteenSetWindowFontRole( presetLabel, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    presetRow->Add( presetLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    wxArrayString dfmChoices;
    for( int i = 0; i < 4; ++i )
        dfmChoices.Add( wxString::FromUTF8( kBuiltInPresets[i].name ) );
    dfmChoices.Add( _( "自定义应用 (自由编辑 / 自定义预设)" ) );

    auto measureBtnWidth = [this]( wxWindow* aWin, const wxString& aLabel, int aMinDip ) -> int
    {
        int w = aWin ? aWin->GetTextExtent( aLabel ).x : 0;
        return std::max( FromDIP( LixteenScaleUiDip( aMinDip ) ), w + FromDIP( 26 ) );
    };

    m_dfmPresetChoice = new wxChoice( m_presetStripPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, dfmChoices );
    LixteenSetWindowFontRole( m_dfmPresetChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    int maxChoiceTextW = 0;
    for( const wxString& s : dfmChoices )
        maxChoiceTextW = std::max( maxChoiceTextW, m_dfmPresetChoice->GetTextExtent( s ).x );
    const int dfmChoiceW = std::max( FromDIP( LixteenScaleUiDip( 256 ) ), maxChoiceTextW + FromDIP( 44 ) );
    m_dfmPresetChoice->SetMinSize( wxSize( dfmChoiceW, ctrlH ) );
    m_dfmPresetChoice->SetSelection( detectMatchingBuiltInPresetIndex() );
    m_dfmPresetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updatePresetSummaryText(); } );
    presetRow->Add( m_dfmPresetChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_applyPresetBtn = new wxButton( m_presetStripPanel, wxID_ANY, _( "一键应用" ),
                                     wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_applyPresetBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    const int applyW = measureBtnWidth( m_applyPresetBtn, _( "一键应用" ), 88 );
    m_applyPresetBtn->SetMinSize( wxSize( applyW, ctrlH ) );
    m_applyPresetBtn->SetToolTip( _( "将所选制板厂安全间距/最小线宽/过孔底线快速应用到当前规则" ) );
    m_applyPresetBtn->Bind( wxEVT_BUTTON, &DIALOG_BOARD_SETUP::onBuiltInPresetClicked, this );
    presetRow->Add( m_applyPresetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_presetSummaryText = new wxStaticText( m_presetStripPanel, wxID_ANY, wxEmptyString,
                                            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    LixteenSetWindowFontRole( m_presetSummaryText, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_presetSummaryText->SetName( wxS( "LixteenMacMuted" ) );
    presetRow->Add( m_presetSummaryText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    const bool isImpInit = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
    m_unitToggleBtn = new wxButton( m_presetStripPanel, wxID_ANY,
                                    isImpInit ? _( "单位: mil" ) : _( "单位: mm" ),
                                    wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_unitToggleBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    const int unitW = std::max( measureBtnWidth( m_unitToggleBtn, _( "单位: mil" ), 92 ),
                                measureBtnWidth( m_unitToggleBtn, _( "单位: mm" ), 92 ) );
    m_unitToggleBtn->SetMinSize( wxSize( unitW, ctrlH ) );
    m_unitToggleBtn->SetToolTip( _( "一键统一切换当前规则、层叠、网络类与板卡编辑器的 mm / mil 单位" ) );
    m_unitToggleBtn->Bind( wxEVT_BUTTON, &DIALOG_BOARD_SETUP::onUnitToggleClicked, this );
    presetRow->Add( m_unitToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_presetMenuBtn = new wxButton( m_presetStripPanel, wxID_ANY, _( "导入/导出 ▾" ),
                                    wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_presetMenuBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    const int menuW = measureBtnWidth( m_presetMenuBtn, _( "导入/导出 ▾" ), 104 );
    m_presetMenuBtn->SetMinSize( wxSize( menuW, ctrlH ) );
    m_presetMenuBtn->SetToolTip( _( "导出整套规则为 JSON 模板，或从本地 JSON 规则文件加载" ) );
    m_presetMenuBtn->Bind( wxEVT_BUTTON, &DIALOG_BOARD_SETUP::onPresetMenuClicked, this );
    presetRow->Add( m_presetMenuBtn, 0, wxALIGN_CENTER_VERTICAL );

    m_presetStripPanel->SetSizer( presetRow );
    hdrOuter->Add( m_presetStripPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );
    updatePresetSummaryText();

    // Bottom hairline inside header
    wxPanel* headerRule = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ),
                                       wxBORDER_NONE );
    headerRule->SetName( wxS( "LixteenHairline" ) );
    hdrOuter->Add( headerRule, 0, wxEXPAND );

    mainSizer->Insert( 1, m_headerPanel, 0, wxEXPAND, 0 );

    // 3. Reorganize treebookPanel into [ Left macOS Sidebar | 1px Divider | Right m_treebook ]
    treeSizer->Detach( m_treebook );
    treeSizer->SetOrientation( wxHORIZONTAL );

    const int sidebarW = FromDIP( std::clamp( LixteenScaleUiDip( 248 ), 224, 320 ) );
    m_sidebarPane = new wxPanel( treebookPanel, wxID_ANY, wxDefaultPosition,
                                 wxSize( sidebarW, -1 ), wxBORDER_NONE | wxCLIP_CHILDREN );
    m_sidebarPane->SetMinSize( wxSize( sidebarW, -1 ) );
    wxBoxSizer* sideSizer = new wxBoxSizer( wxVERTICAL );

    m_sidebarSearch = new wxTextCtrl( m_sidebarPane, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                      wxSize( -1, ctrlH ), wxTE_PROCESS_ENTER );
    LixteenSetWindowFontRole( m_sidebarSearch, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_sidebarSearch->SetMinSize( wxSize( -1, ctrlH ) );
    m_sidebarSearch->SetHint( _( "搜索规则分类或关键词..." ) );
    m_sidebarSearch->Bind( wxEVT_TEXT, &DIALOG_BOARD_SETUP::onSidebarSearchChanged, this );
    sideSizer->Add( m_sidebarSearch, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    m_sidebarCanvas = new SIDEBAR_CANVAS( m_sidebarPane, this );
    sideSizer->Add( m_sidebarCanvas, 1, wxEXPAND );
    m_sidebarPane->SetSizer( sideSizer );

    m_sidebarDivider = new wxPanel( treebookPanel, wxID_ANY, wxDefaultPosition, wxSize( 1, -1 ), wxBORDER_NONE );
    m_sidebarDivider->SetName( wxS( "LixteenHairline" ) );

    treeSizer->Add( m_sidebarPane, 0, wxEXPAND );
    treeSizer->Add( m_sidebarDivider, 0, wxEXPAND );
    treeSizer->Add( m_treebook, 1, wxEXPAND | wxALL, FromDIP( 6 ) );

    // Polish button text & Apple pill dimensions in footer
    auto sizeFooterBtn = []( wxWindow* aBtn, int aMinW )
    {
        if( !aBtn )
            return;
        const int tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
        aBtn->SetMinSize( wxSize( std::max( aBtn->FromDIP( aMinW ), tw + aBtn->FromDIP( 26 ) ),
                                  aBtn->FromDIP( 32 ) ) );
    };

    if( wxWindow* okBtn = FindWindowById( wxID_OK, this ) )
    {
        okBtn->SetLabel( _( "应用并保存规则" ) );
        sizeFooterBtn( okBtn, 134 );
    }
    if( wxWindow* cancelBtn = FindWindowById( wxID_CANCEL, this ) )
    {
        cancelBtn->SetLabel( _( "取消" ) );
        sizeFooterBtn( cancelBtn, 80 );
    }
    sizeFooterBtn( m_auxiliaryButton, 150 );
    sizeFooterBtn( m_resetButton, 96 );

    m_sidebarCanvas->RebuildRows();
    refreshSummaryBadges();
}


void DIALOG_BOARD_SETUP::registerPageMeta( size_t aTreebookIdx, size_t aCategoryIdx, const wxString& aKey,
                                           const wxString& aCategoryTitle, const wxString& aTitle,
                                           const wxString& aSubtitle, const wxString& aKeywords,
                                           std::vector<wxString> aAliases )
{
    RULE_PAGE_META meta;
    meta.treebookIndex = aTreebookIdx;
    meta.categoryIndex = aCategoryIdx;
    meta.key           = aKey;
    meta.categoryTitle = aCategoryTitle;
    meta.title         = aTitle;
    meta.subtitle      = aSubtitle;
    meta.keywords      = aKeywords;
    meta.aliases       = std::move( aAliases );
    m_pageMetas.push_back( std::move( meta ) );
}


bool DIALOG_BOARD_SETUP::isGroupHeaderPage( size_t aTreebookIdx ) const
{
    return std::find( m_groupHeaderPages.begin(), m_groupHeaderPages.end(), aTreebookIdx )
           != m_groupHeaderPages.end();
}


int DIALOG_BOARD_SETUP::resolvePageAliasIndex( const wxString& aPageOrAlias ) const
{
    if( aPageOrAlias.IsEmpty() )
        return static_cast<int>( m_constraintsPage );

    for( const auto& m : m_pageMetas )
    {
        if( m.key.IsSameAs( aPageOrAlias, false ) || m.title.IsSameAs( aPageOrAlias, false ) )
            return static_cast<int>( m.treebookIndex );

        for( const wxString& alias : m.aliases )
        {
            if( alias.IsSameAs( aPageOrAlias, false ) )
                return static_cast<int>( m.treebookIndex );
        }
    }

    return wxNOT_FOUND;
}


void DIALOG_BOARD_SETUP::SetInitialPage( const wxString& aPage, const wxString& aParentPage )
{
    m_requestedInitialPage = aPage;
    int idx = resolvePageAliasIndex( aPage );

    if( idx != wxNOT_FOUND )
        PAGED_DIALOG::SetInitialPage( m_treebook->GetPageText( static_cast<size_t>( idx ) ), wxEmptyString );
    else
        PAGED_DIALOG::SetInitialPage( aPage, aParentPage );
}


bool DIALOG_BOARD_SETUP::TransferDataToWindow()
{
    if( m_ruleDraft && !m_ruleDraft->files.Ready() )
        return false;
    // Apply shell theme BEFORE PAGED_DIALOG::TransferDataToWindow() so m_themedPageModes
    // is NOT cleared after onPageChanged() already themed the initial page (eliminating a
    // full second 365-control theme pass on 14-layer stackup open!).
    applyShellTheme();

    // If nothing explicit was requested or last saved page was an empty group header, land on Constraints
    if( m_requestedInitialPage.IsEmpty() )
        PAGED_DIALOG::SetInitialPage( m_treebook->GetPageText( m_constraintsPage ), wxEmptyString );

    if( !PAGED_DIALOG::TransferDataToWindow() )
        return false;

    int sel = m_treebook->GetSelection();

    if( sel == wxNOT_FOUND || isGroupHeaderPage( static_cast<size_t>( sel ) ) )
    {
        m_treebook->SetSelection( m_constraintsPage );
        sel = static_cast<int>( m_constraintsPage );
    }

    if( sel != wxNOT_FOUND )
    {
        wxWindow* page = m_treebook->ResolvePage( static_cast<size_t>( sel ) );
        applyThemeToResolvedPage( page );
        syncHeaderAndSidebar( static_cast<size_t>( sel ) );
        m_currentPage = static_cast<size_t>( sel );
    }

    syncLiveStackupSnapshot();
    syncDfmPresetSelectionFromSettings();
    refreshSummaryBadges();
    updatePresetSummaryText();
    SetMinSize( FromDIP( wxSize( 980, 620 ) ) );
    Layout();
    return true;
}


bool DIALOG_BOARD_SETUP::TransferDataFromWindow()
{
    if( m_physicalStackup && !m_layers && m_frame && m_frame->GetBoard() )
    {
        const int newCu = m_physicalStackup->GetCopperLayerCount();
        if( newCu != m_frame->GetBoard()->GetCopperLayerCount() )
        {
            m_layers = RESOLVE_PAGE( PANEL_SETUP_LAYERS, m_layersPage );
            if( m_layers )
                m_layers->SyncCopperLayers( newCu );
        }
    }

    if( m_ruleDraft )
    {
        if( !m_ruleDraft->files.Ready() )
            return false;
        m_ruleDraft->dirty = true;
    }
    if( !PAGED_DIALOG::TransferDataFromWindow() )
        return false;

    if( m_ruleDraft )
    {
        if( !m_frame->Prj().IsNullProject() )
        {
            const auto file = lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() );
            std::ifstream input( file, std::ios::binary );
            if( input )
            {
                std::string text{ std::istreambuf_iterator<char>( input ), std::istreambuf_iterator<char>() };
                try
                {
                    std::vector<std::shared_ptr<DRC_RULE>> rules;
                    DRC_RULES_PARSER parser( wxString::FromUTF8( text ), _( "DRC rules" ) );
                    parser.Parse( rules, nullptr );
                }
                catch( const PARSE_ERROR& )
                {
                    return false;
                }
            }
        }
        if( !m_ruleDraft->files.Commit() )
            return false;
        m_ruleDraft->committed = true;
    }

    // Unconditionally synchronize netclasses & reload DRC_ENGINE from .kicad_dru on Accept
    // even when PANEL_SETUP_RULES was never visited (e.g. rules written by PANEL_SETUP_CLASS_CLEARANCE
    // or PANEL_SETUP_TUNING_PROFILES), so live PNS shove routing enforces new clearances immediately!
    if( m_frame && m_frame->GetBoard() )
    {
        BOARD*                 board = m_frame->GetBoard();
        BOARD_DESIGN_SETTINGS& bds   = board->GetDesignSettings();

        if( !m_frame->Prj().IsNullProject() )
        {
            if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
                ns->ClearAllCaches();
        }

        board->SynchronizeNetsAndNetClasses( false );

        if( bds.m_DRCEngine && !m_frame->Prj().IsNullProject() )
        {
            const wxString druPath = m_frame->GetDesignRulesPath();
            if( !druPath.IsEmpty() )
            {
                bds.m_DRCEngine->SetBoard( board );
                bds.m_DRCEngine->SetDesignSettings( &bds );
                try
                {
                    bds.m_DRCEngine->InitEngine( wxFileName( druPath ) );
                }
                catch( const PARSE_ERROR& )
                {
                }
                bds.m_DRCEngine->ClearClearanceCache();
                bds.m_DRCEngine->InitializeClearanceCache();
            }
        }
    }

    return true;
}


void DIALOG_BOARD_SETUP::syncHeaderAndSidebar( size_t aTreebookIdx )
{
    for( const auto& m : m_pageMetas )
    {
        if( m.treebookIndex == aTreebookIdx )
        {
            if( m_headerCatText )
                m_headerCatText->SetLabel( m.categoryTitle );
            if( m_headerTitleText )
                m_headerTitleText->SetLabel( m.title );
            if( m_headerDescText )
                m_headerDescText->SetLabel( m.subtitle );

            if( m_headerPanel )
                m_headerPanel->Layout();

            if( m_sidebarCanvas )
                m_sidebarCanvas->SyncActivePage( aTreebookIdx );

            return;
        }
    }
}


void DIALOG_BOARD_SETUP::refreshSummaryBadges()
{
    if( !m_summaryBadgeText || !m_frame || !m_frame->GetBoard() )
        return;

    const BOARD*                 board = m_frame->GetBoard();
    const BOARD_DESIGN_SETTINGS& bds   = board->GetDesignSettings();

    int layers = board->GetCopperLayerCount();
    if( m_currentPage == m_layersPage && m_layers )
    {
        layers = static_cast<int>( ( m_layers->GetUILayerMask() & LSET::AllCuMask() ).count() );
    }
    else if( m_physicalStackup )
    {
        layers = m_physicalStackup->GetCopperLayerCount();
    }
    else if( m_layers )
    {
        const int uiCount = static_cast<int>( ( m_layers->GetUILayerMask() & LSET::AllCuMask() ).count() );
        if( uiCount > 0 )
            layers = uiCount;
    }

    double minClearMm  = pcbIUScale.IUTomm( bds.m_MinClearance );
    double minTrackMm  = pcbIUScale.IUTomm( bds.m_TrackMinWidth );
    double minViaDiaMm = pcbIUScale.IUTomm( bds.m_ViasMinSize );
    double minViaDrMm  = pcbIUScale.IUTomm( bds.m_MinThroughDrill );

    if( m_constraints )
        (void)m_constraints->GetLiveSummaryConstraintsMm( minClearMm, minTrackMm, minViaDiaMm, minViaDrMm );

    const bool isImperial = EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );

    if( isImperial )
    {
        constexpr double kMmPerMil = 0.0254;
        m_summaryBadgeText->SetLabel( wxString::Format(
                _( "%d层板  |  间距 %.1f mil  |  线宽 %.1f mil  |  过孔 %.1f/%.1f mil" ),
                layers, minClearMm / kMmPerMil, minTrackMm / kMmPerMil,
                minViaDiaMm / kMmPerMil, minViaDrMm / kMmPerMil ) );
    }
    else
    {
        m_summaryBadgeText->SetLabel( wxString::Format(
                _( "%d层板  |  间距 %.3f mm  |  线宽 %.3f mm  |  过孔 %.2f/%.2f mm" ),
                layers, minClearMm, minTrackMm, minViaDiaMm, minViaDrMm ) );
    }

    if( m_summaryBadgePanel && m_summaryBadgeText )
    {
        wxClientDC dc( m_summaryBadgePanel );
        dc.SetFont( m_summaryBadgeText->GetFont() );
        const wxSize ext = dc.GetTextExtent( m_summaryBadgeText->GetLabel() );
        const wxSize pillSz( std::max( FromDIP( 160 ), ext.x + FromDIP( 20 ) ),
                             std::max( FromDIP( 26 ), ext.y + FromDIP( 10 ) ) );
        m_summaryBadgePanel->SetMinSize( pillSz );
        m_summaryBadgePanel->Refresh( false );
    }

    if( m_headerPanel )
        m_headerPanel->Layout();
}


void DIALOG_BOARD_SETUP::applyShellTheme()
{
    m_themedPageModes.clear();
    const bool              dark = IsAppDarkTheme();
    const RulesThemePalette pal  = GetRulesPalette( dark );

    SetBackgroundColour( pal.dlgBg );
    SetForegroundColour( pal.textPrimary );

    if( m_headerPanel )
    {
        m_headerPanel->SetBackgroundColour( pal.headerBg );
        m_headerPanel->SetForegroundColour( pal.textPrimary );
    }

    if( m_headerCatText )
        m_headerCatText->SetForegroundColour( pal.accentSoftFg );
    if( m_headerTitleText )
        m_headerTitleText->SetForegroundColour( pal.textPrimary );
    if( m_headerDescText )
        m_headerDescText->SetForegroundColour( pal.textSecondary );

    if( m_summaryBadgePanel )
        m_summaryBadgePanel->Refresh( false );

    if( m_presetStripPanel )
    {
        m_presetStripPanel->SetBackgroundColour( pal.headerBg );
        for( wxWindow* ch : m_presetStripPanel->GetChildren() )
        {
            if( wxStaticText* st = dynamic_cast<wxStaticText*>( ch ) )
            {
                const bool isMuted = ( st->GetName() == wxS( "LixteenMacMuted" ) );
                st->SetForegroundColour( isMuted ? pal.textSecondary : pal.textPrimary );
            }
        }
    }

    auto styleBtn = [&pal, dark]( wxButton* aBtn )
    {
        if( !aBtn )
            return;
        aBtn->SetBackgroundColour( pal.capsuleBg );
        aBtn->SetForegroundColour( pal.textPrimary );
        ApplyMswControlTheme( aBtn, dark );
    };

    for( wxButton* b : { m_applyPresetBtn, m_unitToggleBtn, m_presetMenuBtn, m_savePresetBtn, m_loadPresetBtn, m_auxiliaryButton, m_resetButton } )
        styleBtn( b );

    if( m_dfmPresetChoice )
    {
        m_dfmPresetChoice->SetBackgroundColour( pal.inputBg );
        m_dfmPresetChoice->SetForegroundColour( pal.textPrimary );
        ApplyMswControlTheme( m_dfmPresetChoice, dark );
    }

    if( wxWindow* cancelBtn = FindWindowById( wxID_CANCEL, this ) )
    {
        cancelBtn->SetBackgroundColour( pal.capsuleBg );
        cancelBtn->SetForegroundColour( pal.textPrimary );
        ApplyMswControlTheme( cancelBtn, dark );
    }
    if( wxWindow* okBtn = FindWindowById( wxID_OK, this ) )
    {
        okBtn->SetBackgroundColour( pal.accent );
        okBtn->SetForegroundColour( *wxWHITE );
        ApplyMswControlTheme( okBtn, dark );
    }

    if( m_sidebarPane )
    {
        m_sidebarPane->SetBackgroundColour( pal.sidebarBg );
        m_sidebarPane->SetForegroundColour( pal.textPrimary );
    }

    if( m_sidebarSearch )
    {
        m_sidebarSearch->SetBackgroundColour( pal.inputBg );
        m_sidebarSearch->SetForegroundColour( pal.textPrimary );
        ApplyMswControlTheme( m_sidebarSearch, dark );
    }

    if( m_sidebarDivider )
        m_sidebarDivider->SetBackgroundColour( pal.hairline );

    for( wxWindow* ch : m_headerPanel ? m_headerPanel->GetChildren() : wxWindowList() )
    {
        if( ch->GetName() == wxS( "LixteenHairline" ) )
            ch->SetBackgroundColour( pal.hairline );
    }

    if( WX_PANEL* tp = getTreebookPanel() )
        tp->SetBackgroundColour( pal.dlgBg );

    if( m_treebook )
        m_treebook->SetBackgroundColour( pal.dlgBg );

    if( m_sidebarCanvas )
    {
        m_sidebarCanvas->SetBackgroundColour( pal.sidebarBg );
        m_sidebarCanvas->Refresh();
    }
}


void DIALOG_BOARD_SETUP::applyThemeToResolvedPage( wxWindow* aPage )
{
    if( !aPage )
        return;

    const int curModeKey = static_cast<int>( LixteenGetActiveThemeMode() ) + 1;
    if( auto it = m_themedPageModes.find( aPage ); it != m_themedPageModes.end() && it->second == curModeKey )
        return;
    m_themedPageModes[aPage] = curModeKey;

    const bool              dark = IsAppDarkTheme();
    const RulesThemePalette pal  = GetRulesPalette( dark );

    if( auto* constraints = dynamic_cast<PANEL_SETUP_CONSTRAINTS*>( aPage ) )
    {
        constraints->ApplyThemeColors( dark );
        return;
    }

    if( auto* cc = dynamic_cast<PANEL_SETUP_CLASS_CLEARANCE*>( aPage ) )
    {
        cc->ApplyThemeColors( dark );
        return;
    }

    if( auto* rules = dynamic_cast<PANEL_SETUP_RULES*>( aPage ) )
    {
        rules->ApplyEditorTheme( dark );
        return;
    }

    if( auto* sev = dynamic_cast<PANEL_SETUP_SEVERITIES*>( aPage ) )
    {
        sev->ApplyThemeColors( dark );
        return;
    }

    if( auto* nc = dynamic_cast<PANEL_SETUP_NETCLASSES*>( aPage ) )
    {
        nc->ApplyThemeColors( dark );
        return;
    }

    if( auto* tv = dynamic_cast<PANEL_SETUP_TRACKS_AND_VIAS*>( aPage ) )
    {
        tv->ApplyThemeColors( dark );
        return;
    }

    if( auto* su = dynamic_cast<PANEL_SETUP_BOARD_STACKUP*>( aPage ) )
    {
        su->ApplyThemeColors( dark );
        return;
    }

    if( auto* tp = dynamic_cast<PANEL_SETUP_TUNING_PROFILES*>( aPage ) )
    {
        tp->ApplyThemeColors( dark );
        return;
    }

    if( auto* mp = dynamic_cast<PANEL_SETUP_MASK_AND_PASTE*>( aPage ) )
        mp->ApplyThemeColors( dark );

    if( auto* compCls = dynamic_cast<PANEL_ASSIGN_COMPONENT_CLASSES*>( aPage ) )
    {
        compCls->ApplyThemeColors( dark );
        return;
    }

    std::function<void( wxWindow*, const wxColour& )> walk =
            [&]( wxWindow* aWin, const wxColour& aContainerBg )
            {
                if( !aWin )
                    return;

                const wxString name = aWin->GetName();

                // Preserve explicit color-picker swatches and stackup physical material strips
                if( name == wxS( "LixteenSkipTheme" ) || name.Find( wxS( "Swatch" ) ) != wxNOT_FOUND )
                    return;

                wxColour nextBg = aContainerBg;

                if( name == wxS( "LixteenHairline" ) )
                {
                    aWin->SetBackgroundColour( pal.hairline );
                    return;
                }
                else if( name == wxS( "LixteenMacCard" ) )
                {
                    nextBg = pal.cardBg;
                    aWin->SetBackgroundColour( nextBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                }
                else if( dynamic_cast<wxTextCtrl*>( aWin ) || dynamic_cast<wxComboBox*>( aWin )
                         || dynamic_cast<wxSpinCtrl*>( aWin ) || dynamic_cast<wxSpinCtrlDouble*>( aWin ) )
                {
                    aWin->SetBackgroundColour( pal.inputBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( aWin, dark );
                    return;
                }
                else if( dynamic_cast<wxChoice*>( aWin ) )
                {
                    aWin->SetBackgroundColour( pal.inputBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( aWin, dark );
                    return;
                }
                else if( dynamic_cast<KI_MAC_CHECKBOX*>( aWin ) || dynamic_cast<KI_MAC_RADIOBUTTON*>( aWin ) )
                {
                    aWin->SetBackgroundColour( aContainerBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                    return;
                }
                else if( wxCheckBox* cb = dynamic_cast<wxCheckBox*>( aWin ) )
                {
                    cb->SetBackgroundColour( aContainerBg );
                    cb->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( cb, dark );
                    return;
                }
                else if( wxRadioButton* rb = dynamic_cast<wxRadioButton*>( aWin ) )
                {
                    rb->SetBackgroundColour( aContainerBg );
                    rb->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( rb, dark );
                    return;
                }
                else if( wxButton* btn = dynamic_cast<wxButton*>( aWin ) )
                {
                    if( name == wxS( "LixteenPrimaryBtn" ) )
                    {
                        btn->SetBackgroundColour( pal.accent );
                        btn->SetForegroundColour( *wxWHITE );
                    }
                    else
                    {
                        btn->SetBackgroundColour( pal.capsuleBg );
                        btn->SetForegroundColour( pal.textPrimary );
                    }
                    ApplyMswControlTheme( btn, dark );
                    return;
                }
                else if( wxStaticText* st = dynamic_cast<wxStaticText*>( aWin ) )
                {
                    const bool isMuted = ( name == wxS( "LixteenMacMuted" ) );
                    st->SetBackgroundColour( aContainerBg );
                    st->SetForegroundColour( isMuted ? pal.textSecondary : pal.textPrimary );
                    return;
                }
                else if( wxGrid* grid = dynamic_cast<wxGrid*>( aWin ) )
                {
                    grid->SetBackgroundColour( pal.cardBg );
                    grid->SetDefaultCellBackgroundColour( pal.cardBg );
                    grid->SetDefaultCellTextColour( pal.textPrimary );
                    grid->SetGridLineColour( pal.hairline );
                    grid->SetLabelBackgroundColour( pal.headerBg );
                    grid->SetLabelTextColour( pal.textPrimary );
                    grid->SetSelectionBackground( pal.accentSoftBg );
                    grid->SetSelectionForeground( pal.textPrimary );
                    if( grid->GetGridWindow() )
                        grid->GetGridWindow()->SetBackgroundColour( pal.cardBg );
                    if( grid->GetGridColLabelWindow() )
                        grid->GetGridColLabelWindow()->SetBackgroundColour( pal.headerBg );
                    if( grid->GetGridRowLabelWindow() )
                        grid->GetGridRowLabelWindow()->SetBackgroundColour( pal.headerBg );
                    ApplyMswControlTheme( grid, dark );
                    return;
                }
                else if( WX_HTML_REPORT_BOX* rpt = dynamic_cast<WX_HTML_REPORT_BOX*>( aWin ) )
                {
                    rpt->SetBackgroundColour( pal.cardBg );
                    rpt->SetForegroundColour( pal.textPrimary );
                    rpt->Flush();
                    ApplyMswControlTheme( rpt, dark );
                    return;
                }
                else if( HTML_WINDOW* htmlWin = dynamic_cast<HTML_WINDOW*>( aWin ) )
                {
                    htmlWin->SetBackgroundColour( pal.cardBg );
                    htmlWin->SetForegroundColour( pal.textPrimary );
                    htmlWin->ThemeChanged();
                    ApplyMswControlTheme( htmlWin, dark );
                    return;
                }
                else if( wxHyperlinkCtrl* hl = dynamic_cast<wxHyperlinkCtrl*>( aWin ) )
                {
                    hl->SetBackgroundColour( aContainerBg );
                    hl->SetNormalColour( pal.accent );
                    hl->SetHoverColour( pal.accentSoftFg );
                    hl->SetVisitedColour( pal.accent );
                    return;
                }
                else if( wxDataViewCtrl* dvc = dynamic_cast<wxDataViewCtrl*>( aWin ) )
                {
                    dvc->SetBackgroundColour( pal.cardBg );
                    dvc->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( dvc, dark );
                    return;
                }
                else if( dynamic_cast<wxListCtrl*>( aWin ) || dynamic_cast<wxListBox*>( aWin )
                         || dynamic_cast<wxCheckListBox*>( aWin ) )
                {
                    aWin->SetBackgroundColour( pal.cardBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( aWin, dark );
                    return;
                }
                else if( wxStaticBox* sb = dynamic_cast<wxStaticBox*>( aWin ) )
                {
                    sb->SetBackgroundColour( aContainerBg );
                    sb->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( sb, dark );
                    nextBg = aContainerBg;
                }
                else if( wxNotebook* nb = dynamic_cast<wxNotebook*>( aWin ) )
                {
                    nb->SetBackgroundColour( pal.dlgBg );
                    nb->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( nb, dark );
                    nextBg = pal.dlgBg;
                }
                else if( dynamic_cast<wxStyledTextCtrl*>( aWin ) )
                {
                    return; // handled by PANEL_SETUP_RULES::ApplyEditorTheme
                }
                else if( dynamic_cast<wxScrolledWindow*>( aWin ) || dynamic_cast<wxPanel*>( aWin ) )
                {
                    if( aWin == aPage || dynamic_cast<wxScrolledWindow*>( aWin ) )
                        nextBg = pal.dlgBg;

                    aWin->SetBackgroundColour( nextBg );
                    aWin->SetForegroundColour( pal.textPrimary );
                    ApplyMswControlTheme( aWin, dark );
                }

                for( wxWindow* child : aWin->GetChildren() )
                    walk( child, nextBg );
            };

    walk( aPage, pal.dlgBg );
    LixteenSyncMswControlSubtree( aPage );
    aPage->Refresh();
}


void DIALOG_BOARD_SETUP::onPageChanging( wxBookCtrlEvent& aEvent )
{
    // PAGED_DIALOG normally transfers each page on leaving it. Board panels write
    // directly to the live board, so defer the transfer until OK, including for keyboard navigation.
    const int oldPage = aEvent.GetOldSelection();
    if( oldPage != wxNOT_FOUND )
    {
        wxWindow* page = m_treebook->GetPage( oldPage );
        if( page && !page->Validate() )
            aEvent.Veto();
    }
}


void DIALOG_BOARD_SETUP::onPageChanged( wxBookCtrlEvent& aEvent )
{
    PAGED_DIALOG::onPageChanged( aEvent );

    size_t page = static_cast<size_t>( aEvent.GetSelection() );

    if( m_physicalStackupPage > 0 )     // Don't run this during initialization
    {
        // Strictly lazy resolution: NEVER eagerly instantiate unrelated heavy sibling pages
        // (e.g., 2,600-net NetClasses or 2,400-footprint TuningProfiles) just because user
        // opened Physical Stackup on a 14..32-layer board! Only sync already-created pages.
        if( m_currentPage == m_physicalStackupPage && m_physicalStackup )
        {
            const int cuCount = m_physicalStackup->GetCopperLayerCount();
            if( m_layers )
                m_layers->SyncCopperLayers( cuCount );
            syncLiveStackupSnapshot();
            if( m_tuningProfiles && page != m_tuningProfilesPage )
                m_tuningProfiles->SyncCopperLayers( cuCount );
        }
        else if( m_currentPage == m_layersPage && m_layers && m_physicalStackup )
        {
            m_physicalStackup->OnLayersOptionsChanged( m_layers->GetUILayerMask() );
            syncLiveStackupSnapshot();
        }

        if( page == m_physicalStackupPage )
        {
            m_physicalStackup = RESOLVE_PAGE( PANEL_SETUP_BOARD_STACKUP, m_physicalStackupPage );
            if( m_currentPage == m_layersPage && m_layers && m_layers->IsInitialized() && m_physicalStackup )
                m_physicalStackup->OnLayersOptionsChanged( m_layers->GetUILayerMask() );
        }
        else if( page == m_netclassesPage || ( m_currentPage == m_tuningProfilesPage && m_netClasses ) )
        {
            if( page == m_netclassesPage )
                m_netClasses = RESOLVE_PAGE( PANEL_SETUP_NETCLASSES, m_netclassesPage );

            if( m_netClasses && m_tuningProfiles )
                m_netClasses->UpdateDelayProfileNames( m_tuningProfiles->GetDelayProfileNames() );

            if( page == m_netclassesPage && m_netClasses )
                m_netClasses->RefreshFromLiveStackupAndRecalc( false );
        }
        else if( page == m_tracksAndViasPage )
        {
            if( auto* tv = RESOLVE_PAGE( PANEL_SETUP_TRACKS_AND_VIAS, m_tracksAndViasPage ) )
            {
                m_tracksAndVias = tv;
                tv->RefreshFromLiveStackup();
            }
        }
        else if( page == m_tuningProfilesPage )
        {
            m_tuningProfiles = RESOLVE_PAGE( PANEL_SETUP_TUNING_PROFILES, m_tuningProfilesPage );
            if( m_tuningProfiles )
            {
                const int cuCount = m_physicalStackup
                                        ? m_physicalStackup->GetCopperLayerCount()
                                        : ( m_frame && m_frame->GetBoard() ? m_frame->GetBoard()->GetCopperLayerCount() : 2 );
                m_tuningProfiles->SyncCopperLayers( cuCount );
            }
        }
        else if( page == m_zoneHatchOffsetsPage )
        {
            m_zoneHatchOffsets = RESOLVE_PAGE( PANEL_SETUP_ZONE_HATCH_OFFSETS, m_zoneHatchOffsetsPage );
            if( m_zoneHatchOffsets )
            {
                const int cuCount = m_physicalStackup
                                        ? m_physicalStackup->GetCopperLayerCount()
                                        : ( m_frame && m_frame->GetBoard() ? m_frame->GetBoard()->GetCopperLayerCount() : 2 );
                m_zoneHatchOffsets->SyncCopperLayers( cuCount );
            }
        }

        if( page == m_classClearancePage )
        {
            if( PANEL_SETUP_CLASS_CLEARANCE* ccPanel = RESOLVE_PAGE( PANEL_SETUP_CLASS_CLEARANCE, m_classClearancePage ) )
                ccPanel->RefreshClassesFromBoard();
        }

        if( page == m_customRulesPage )
        {
            if( PANEL_SETUP_RULES* rulesPanel = RESOLVE_PAGE( PANEL_SETUP_RULES, m_customRulesPage ) )
            {
                rulesPanel->RefreshBoardContextChoices();
                rulesPanel->SyncManagedBlocksFromDisk();
            }
        }

        wxWindow* resolved = m_treebook->ResolvePage( page );
        applyThemeToResolvedPage( resolved );

        if( Prj().IsReadOnly() && resolved )
            KIUI::Disable( m_treebook->GetPage( page ) );
    }

    syncHeaderAndSidebar( page );
    refreshSummaryBadges();
    m_currentPage = page;
}


void DIALOG_BOARD_SETUP::NotifySidebarItemClicked( size_t aTreebookIdx )
{
    if( aTreebookIdx >= m_treebook->GetPageCount() || isGroupHeaderPage( aTreebookIdx ) )
        return;

    int cur = m_treebook->GetSelection();

    if( cur == static_cast<int>( aTreebookIdx ) )
        return;

    if( cur != wxNOT_FOUND )
    {
        if( wxWindow* page = m_treebook->GetPage( static_cast<size_t>( cur ) ) )
        {
            // Only validate on tab switch — NEVER call TransferDataFromWindow() before OK,
            // otherwise switching tabs commits in-progress edits to disk/board and breaks Cancel!
            if( !page->Validate() )
                return;
        }
    }

    m_treebook->SetSelection( aTreebookIdx );
}


void DIALOG_BOARD_SETUP::onSidebarSearchChanged( wxCommandEvent& )
{
    if( m_sidebarCanvas && m_sidebarSearch )
        m_sidebarCanvas->SetFilterQuery( m_sidebarSearch->GetValue() );
}


size_t DIALOG_BOARD_SETUP::GetRuleCategoryCount() const
{
    return m_groupHeaderPages.size();
}


size_t DIALOG_BOARD_SETUP::GetRuleLeafPageCount() const
{
    return m_pageMetas.size();
}


bool DIALOG_BOARD_SETUP::SelectRulePageByKey( const wxString& aKey )
{
    int idx = resolvePageAliasIndex( aKey );

    if( idx == wxNOT_FOUND )
        return false;

    NotifySidebarItemClicked( static_cast<size_t>( idx ) );
    return m_treebook->GetSelection() == idx;
}


wxString DIALOG_BOARD_SETUP::GetActiveRulePageKey() const
{
    int sel = m_treebook ? m_treebook->GetSelection() : wxNOT_FOUND;

    if( sel == wxNOT_FOUND )
        return wxEmptyString;

    for( const auto& m : m_pageMetas )
    {
        if( m.treebookIndex == static_cast<size_t>( sel ) )
            return m.key;
    }

    return wxEmptyString;
}


void DIALOG_BOARD_SETUP::FilterSidebar( const wxString& aQuery )
{
    if( m_sidebarSearch )
        m_sidebarSearch->ChangeValue( aQuery );

    if( m_sidebarCanvas )
        m_sidebarCanvas->SetFilterQuery( aQuery );
}


size_t DIALOG_BOARD_SETUP::GetVisibleSidebarItemCount() const
{
    return m_sidebarCanvas ? m_sidebarCanvas->GetVisibleLeafCount() : 0;
}


bool DIALOG_BOARD_SETUP::HasVisibleLegacyTreeCtrl() const
{
    wxTreeCtrl* tc = m_treebook ? m_treebook->GetTreeCtrl() : nullptr;
    return tc && tc->IsShown();
}


wxString DIALOG_BOARD_SETUP::GetSummaryBadgeText() const
{
    return m_summaryBadgeText ? m_summaryBadgeText->GetLabel() : wxString();
}


int DIALOG_BOARD_SETUP::GetDfmPresetSelection() const
{
    return m_dfmPresetChoice ? m_dfmPresetChoice->GetSelection() : wxNOT_FOUND;
}


bool DIALOG_BOARD_SETUP::CheckVisibleButtonsNoClipping( wxString* aClippedInfo ) const
{
    bool ok = true;
    std::function<void( const wxWindow* )> walk = [&]( const wxWindow* aWin )
    {
        if( !aWin || !aWin->IsShown() )
            return;

        if( const wxButton* btn = dynamic_cast<const wxButton*>( aWin ) )
        {
            const wxString lbl = btn->GetLabel().Trim( true ).Trim( false );
            if( !lbl.IsEmpty() )
            {
                const int textW = btn->GetTextExtent( lbl ).x;
                const int btnW  = btn->GetSize().x;
                // PaintAppleButton draws inside [6, w-6], so >= textW + 12 ensures zero ellipsis
                if( btnW > 0 && btnW < textW + btn->FromDIP( 12 ) )
                {
                    ok = false;
                    if( aClippedInfo && aClippedInfo->IsEmpty() )
                    {
                        *aClippedInfo = wxString::Format( wxS( "'%s' w=%d need=%d" ),
                                                          lbl, btnW, textW + btn->FromDIP( 12 ) );
                    }
                }
            }
            return;
        }

        for( const wxWindow* ch : aWin->GetChildren() )
            walk( ch );
    };

    walk( this );
    return ok;
}


bool DIALOG_BOARD_SETUP::ApplyBuiltInDfmPreset( int aPresetIdx )
{
    if( !m_frame || !m_frame->GetBoard() )
        return false;

    if( aPresetIdx == 4 )
    {
        if( m_dfmPresetChoice && m_dfmPresetChoice->GetSelection() != 4 )
            m_dfmPresetChoice->SetSelection( 4 );
        updatePresetSummaryText();
        if( m_infoBar )
        {
            m_infoBar->ShowMessageFor(
                    _( "已切换为「自定义应用」模式：可直接自由修改下方各项 DRC 参数，或通过右侧「导入/导出」保存/载入个人规则模板。" ),
                    6000, wxICON_INFORMATION );
        }
        return true;
    }

    if( aPresetIdx < 0 || aPresetIdx >= 4 )
        return false;

    if( m_ruleDraft )
        m_ruleDraft->dirty = true;
    const BuiltInDfmPresetSpec& spec = kBuiltInPresets[aPresetIdx];
    BOARD_DESIGN_SETTINGS&      bds  = m_frame->GetBoard()->GetDesignSettings();

    bds.m_MinClearance        = pcbIUScale.mmToIU( spec.clearanceMm );
    bds.m_TrackMinWidth       = pcbIUScale.mmToIU( spec.trackMinMm );
    bds.m_MinConn             = pcbIUScale.mmToIU( spec.minConnMm );
    bds.m_ViasMinSize         = pcbIUScale.mmToIU( spec.viaMinDiaMm );
    bds.m_MinThroughDrill     = pcbIUScale.mmToIU( spec.viaMinDrillMm );
    bds.m_ViasMinAnnularWidth = pcbIUScale.mmToIU( spec.viaAnnularMm );
    bds.m_MicroViasMinSize    = pcbIUScale.mmToIU( spec.uviaDiaMm );
    bds.m_MicroViasMinDrill   = pcbIUScale.mmToIU( spec.uviaDrillMm );
    bds.m_HoleClearance       = pcbIUScale.mmToIU( spec.holeClearMm );
    bds.m_HoleToHoleMin       = pcbIUScale.mmToIU( spec.holeToHoleMm );
    bds.m_CopperEdgeClearance = pcbIUScale.mmToIU( spec.edgeClearMm );
    bds.m_SilkClearance       = pcbIUScale.mmToIU( spec.silkClearMm );
    bds.m_MinSilkTextHeight   = pcbIUScale.mmToIU( spec.silkHeightMm );
    bds.m_MinSilkTextThickness = pcbIUScale.mmToIU( spec.silkThickMm );

    // Update Default NetClass safely so new routing starts at viable specs
    if( !m_frame->Prj().IsNullProject() )
    {
        if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            if( std::shared_ptr<NETCLASS> defNc = ns->GetDefaultNetclass() )
            {
                defNc->SetClearance( pcbIUScale.mmToIU( spec.clearanceMm ) );
                defNc->SetTrackWidth( pcbIUScale.mmToIU( spec.ncTrackMm ) );
                defNc->SetViaDiameter( pcbIUScale.mmToIU( spec.ncViaDiaMm ) );
                defNc->SetViaDrill( pcbIUScale.mmToIU( spec.ncViaDrillMm ) );
                ns->ClearAllCaches();
            }
        }
    }

    // Ensure common predefined track widths and via sizes exist for interactive routing
    auto ensureTrack = [&]( double aMm )
    {
        const int iu = pcbIUScale.mmToIU( aMm );
        if( std::find( bds.m_TrackWidthList.begin(), bds.m_TrackWidthList.end(), iu ) == bds.m_TrackWidthList.end() )
            bds.m_TrackWidthList.push_back( iu );
    };
    auto ensureVia = [&]( double aDiaMm, double aDrillMm )
    {
        VIA_DIMENSION vd( pcbIUScale.mmToIU( aDiaMm ), pcbIUScale.mmToIU( aDrillMm ) );
        if( std::find( bds.m_ViasDimensionsList.begin(), bds.m_ViasDimensionsList.end(), vd )
            == bds.m_ViasDimensionsList.end() )
        {
            bds.m_ViasDimensionsList.push_back( vd );
        }
    };

    if( bds.m_TrackWidthList.empty() )
        bds.m_TrackWidthList.push_back( 0 );
    ensureTrack( spec.trackMinMm );
    ensureTrack( spec.ncTrackMm );
    ensureTrack( 0.50 );
    ensureTrack( 0.80 );

    if( bds.m_ViasDimensionsList.empty() )
        bds.m_ViasDimensionsList.emplace_back( 0, 0 );
    ensureVia( spec.viaMinDiaMm, spec.viaMinDrillMm );
    ensureVia( spec.ncViaDiaMm, spec.ncViaDrillMm );
    ensureVia( 0.80, 0.40 );

    if( m_constraints )
    {
        static_cast<wxWindow*>( m_constraints )->TransferDataToWindow();
        m_constraints->UpdateDualUnitHints();
    }
    if( m_netClasses )
        static_cast<wxWindow*>( m_netClasses )->TransferDataToWindow();
    if( m_tracksAndVias )
        static_cast<wxWindow*>( m_tracksAndVias )->TransferDataToWindow();

    refreshSummaryBadges();
    if( m_dfmPresetChoice && m_dfmPresetChoice->GetSelection() != aPresetIdx )
        m_dfmPresetChoice->SetSelection( aPresetIdx );
    updatePresetSummaryText();

    if( m_infoBar )
    {
        m_infoBar->ShowMessageFor(
                wxString::Format( _( "已应用预设工艺「%s」（%s）。点击「应用并保存规则」即可生效。" ),
                                  wxString::FromUTF8( spec.name ),
                                  wxString::FromUTF8( spec.shortSummary ) ),
                6000, wxICON_INFORMATION );
    }

    return true;
}


bool DIALOG_BOARD_SETUP::SaveRulePresetToJson( const wxString& aPath, const wxString& aPresetName )
{
    if( aPath.IsEmpty() || !m_frame || !m_frame->GetBoard() )
        return false;

    // Export is a read operation. A page transfer can write rules, modify
    // net assignments or rebuild live board caches even if the user cancels.
    BOARD_DESIGN_SETTINGS bds( nullptr, "" );
    bds = m_frame->GetBoard()->GetDesignSettings();
    if( m_constraints )
        m_constraints->ReadLiveConstraints( bds );
    nlohmann::json               root;
    root["schema"] = "lixteen_pcb_rules_v1";
    root["name"]   = std::string( aPresetName.ToUTF8() );

    auto& jc = root["constraints"];
    jc["min_clearance_mm"]        = pcbIUScale.IUTomm( bds.m_MinClearance );
    jc["track_min_width_mm"]      = pcbIUScale.IUTomm( bds.m_TrackMinWidth );
    jc["min_conn_mm"]             = pcbIUScale.IUTomm( bds.m_MinConn );
    jc["via_min_annulus_mm"]      = pcbIUScale.IUTomm( bds.m_ViasMinAnnularWidth );
    jc["via_min_size_mm"]         = pcbIUScale.IUTomm( bds.m_ViasMinSize );
    jc["min_through_drill_mm"]    = pcbIUScale.IUTomm( bds.m_MinThroughDrill );
    jc["uvia_min_size_mm"]        = pcbIUScale.IUTomm( bds.m_MicroViasMinSize );
    jc["uvia_min_drill_mm"]       = pcbIUScale.IUTomm( bds.m_MicroViasMinDrill );
    jc["hole_clearance_mm"]       = pcbIUScale.IUTomm( bds.m_HoleClearance );
    jc["hole_to_hole_min_mm"]     = pcbIUScale.IUTomm( bds.m_HoleToHoleMin );
    jc["copper_edge_clearance_mm"] = pcbIUScale.IUTomm( bds.m_CopperEdgeClearance );
    jc["min_groove_width_mm"]     = pcbIUScale.IUTomm( bds.m_MinGrooveWidth );
    jc["silk_clearance_mm"]       = pcbIUScale.IUTomm( bds.m_SilkClearance );
    jc["min_silk_text_height_mm"] = pcbIUScale.IUTomm( bds.m_MinSilkTextHeight );
    jc["min_silk_text_thick_mm"]  = pcbIUScale.IUTomm( bds.m_MinSilkTextThickness );
    jc["max_error_mm"]            = pcbIUScale.IUTomm( bds.m_MaxError );
    jc["min_resolved_spokes"]     = bds.m_MinResolvedSpokes;
    jc["zone_keep_external_fillets"] = bds.m_ZoneKeepExternalFillets;
    jc["use_height_for_length_calcs"] = bds.m_UseHeightForLengthCalcs;

    auto& jm = root["mask_and_paste"];
    jm["solder_mask_expansion_mm"] = pcbIUScale.IUTomm( bds.m_SolderMaskExpansion );
    jm["solder_mask_min_width_mm"] = pcbIUScale.IUTomm( bds.m_SolderMaskMinWidth );
    jm["solder_mask_to_copper_mm"] = pcbIUScale.IUTomm( bds.m_SolderMaskToCopperClearance );
    jm["solder_paste_margin_mm"]   = pcbIUScale.IUTomm( bds.m_SolderPasteMargin );
    jm["solder_paste_ratio"]       = bds.m_SolderPasteMarginRatio;
    jm["allow_mask_bridges"]       = bds.m_AllowSoldermaskBridgesInFPs;
    jm["tent_vias_front"]          = bds.m_TentViasFront;
    jm["tent_vias_back"]           = bds.m_TentViasBack;

    nlohmann::json jTracks = nlohmann::json::array();
    for( size_t i = 1; i < bds.m_TrackWidthList.size(); ++i )
        jTracks.push_back( pcbIUScale.IUTomm( bds.m_TrackWidthList[i] ) );
    root["predefined_sizes"]["track_widths_mm"] = jTracks;

    nlohmann::json jVias = nlohmann::json::array();
    for( size_t i = 1; i < bds.m_ViasDimensionsList.size(); ++i )
    {
        jVias.push_back( { { "diameter_mm", pcbIUScale.IUTomm( bds.m_ViasDimensionsList[i].m_Diameter ) },
                           { "drill_mm", pcbIUScale.IUTomm( bds.m_ViasDimensionsList[i].m_Drill ) } } );
    }
    root["predefined_sizes"]["vias"] = jVias;

    nlohmann::json jDiffs = nlohmann::json::array();
    for( size_t i = 1; i < bds.m_DiffPairDimensionsList.size(); ++i )
    {
        jDiffs.push_back( { { "width_mm", pcbIUScale.IUTomm( bds.m_DiffPairDimensionsList[i].m_Width ) },
                            { "gap_mm", pcbIUScale.IUTomm( bds.m_DiffPairDimensionsList[i].m_Gap ) },
                            { "via_gap_mm", pcbIUScale.IUTomm( bds.m_DiffPairDimensionsList[i].m_ViaGap ) } } );
    }
    root["predefined_sizes"]["diff_pairs"] = jDiffs;

    if( !m_frame->Prj().IsNullProject() )
    {
        if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            auto serializeNc = []( const std::shared_ptr<NETCLASS>& aNc ) -> nlohmann::json
            {
                nlohmann::json obj;
                obj["name"] = std::string( aNc->GetName().ToUTF8() );
                if( aNc->HasClearance() )
                    obj["clearance_mm"] = pcbIUScale.IUTomm( aNc->GetClearance() );
                if( aNc->HasTrackWidth() )
                    obj["track_width_mm"] = pcbIUScale.IUTomm( aNc->GetTrackWidth() );
                if( aNc->HasViaDiameter() )
                    obj["via_dia_mm"] = pcbIUScale.IUTomm( aNc->GetViaDiameter() );
                if( aNc->HasViaDrill() )
                    obj["via_drill_mm"] = pcbIUScale.IUTomm( aNc->GetViaDrill() );
                if( aNc->HasuViaDiameter() )
                    obj["uvia_dia_mm"] = pcbIUScale.IUTomm( aNc->GetuViaDiameter() );
                if( aNc->HasuViaDrill() )
                    obj["uvia_drill_mm"] = pcbIUScale.IUTomm( aNc->GetuViaDrill() );
                if( aNc->HasDiffPairWidth() )
                    obj["diff_pair_width_mm"] = pcbIUScale.IUTomm( aNc->GetDiffPairWidth() );
                if( aNc->HasDiffPairGap() )
                    obj["diff_pair_gap_mm"] = pcbIUScale.IUTomm( aNc->GetDiffPairGap() );
                return obj;
            };

            if( auto defNc = ns->GetDefaultNetclass() )
                root["netclasses"]["default"] = serializeNc( defNc );

            nlohmann::json jNcs = nlohmann::json::array();
            for( const auto& [name, nc] : ns->GetNetclasses() )
            {
                if( nc && !nc->IsDefault() )
                    jNcs.push_back( serializeNc( nc ) );
            }
            root["netclasses"]["custom"] = jNcs;
        }
    }

    wxString customRulesText;
    if( m_customRules )
    {
        customRulesText = m_customRules->GetRulesText();
    }
    else if( !m_frame->Prj().IsNullProject() )
    {
        wxFileName druFn( wxString( lixteen::pcb::DrcDraftPath(
                m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() ) );
        if( druFn.FileExists() )
        {
            wxTextFile tf( druFn.GetFullPath() );
            if( tf.Open() )
            {
                for( wxString s = tf.GetFirstLine(); !tf.Eof(); s = tf.GetNextLine() )
                    customRulesText << s << wxT( "\n" );
            }
        }
    }
    root["custom_rules_text"] = std::string( customRulesText.ToUTF8() );

    // P2-2 Unified JSON Rule Pack: structured Class×Class Clearance/Creepage matrix & xSignal groups
    {
        lixteen::pcb::ClassClearanceMatrixConfig matCfg;
        if( lixteen::pcb::ParseClassMatrixFromDru( std::string( customRulesText.ToUTF8() ), matCfg ) )
        {
            nlohmann::json jMat = nlohmann::json::object();
            jMat["class_names"]         = matCfg.class_names;
            jMat["clearance_mm"]        = matCfg.clearance_mm;
            jMat["creepage_mm"]         = matCfg.creepage_mm;
            jMat["creepage_outer_only"] = matCfg.creepage_outer_only;
            root["class_clearance_matrix"] = jMat;
        }
    }

    if( !m_frame->Prj().IsNullProject() )
    {
        std::filesystem::path xsPath;
        if( m_frame->GetBoard() && !m_frame->GetBoard()->GetFileName().IsEmpty() )
        {
            xsPath = lixteen::pcb::XSignalsPathForBoardOrProject(
                    std::filesystem::path( m_frame->GetBoard()->GetFileName().wc_str() ) );
        }
        std::error_code ec;
        xsPath = lixteen::pcb::DrcDraftPath( xsPath );
        if( xsPath.empty() || !std::filesystem::exists( xsPath, ec ) )
        {
            xsPath = lixteen::pcb::XSignalsPathForBoardOrProject(
                    std::filesystem::path( m_frame->Prj().GetProjectFullName().wc_str() ) );
        }
        std::ifstream xifs( lixteen::pcb::DrcDraftPath( xsPath ), std::ios::binary );
        if( xifs.is_open() )
        {
            try
            {
                nlohmann::json jXs;
                xifs >> jXs;
                root["xsignal_groups"] = jXs;
            }
            catch( ... )
            {
            }
        }
    }

    nlohmann::json jSev = nlohmann::json::object();
    for( const auto& [code, sev] : bds.m_DRCSeverities )
        jSev[std::to_string( code )] = static_cast<int>( sev );
    root["severities"] = jSev;

    if( !m_frame->Prj().IsNullProject() )
    {
        lixteen::pcb::ProjectImpedanceConfig impCfg;
        const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_frame->Prj().GetProjectFullName() );
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, impCfg );
        root["impedance_drc"] = {
            { "drc_check_enabled", impCfg.drc_check_enabled },
            { "auto_calc_on_import_and_eco", impCfg.auto_calc_on_import_and_eco },
            { "drc_tolerance_pct", impCfg.drc_tolerance_pct },
            { "drc_severity", impCfg.drc_severity }
        };
    }

    try
    {
        std::filesystem::path outPath( aPath.wc_str() );
        std::error_code       ec;
        if( outPath.has_parent_path() )
            std::filesystem::create_directories( outPath.parent_path(), ec );

        const auto content = root.dump( 2 ) + "\n";
        wxTempFile file( aPath );
        return file.IsOpened() && file.Write( content.data(), content.size() ) && file.Commit();
    }
    catch( ... )
    {
        return false;
    }
}


bool DIALOG_BOARD_SETUP::LoadRulePresetFromJson( const wxString& aPath )
{
    if( aPath.IsEmpty() || !m_frame || !m_frame->GetBoard() )
        return false;

    nlohmann::json root;
    try
    {
        std::filesystem::path inPath( aPath.wc_str() );
        std::ifstream         ifs( inPath, std::ios::binary );
        if( !ifs.is_open() )
            return false;

        ifs >> root;
    }
    catch( ... )
    {
        return false;
    }

    if( !root.is_object() || root.value( "schema", "" ) != "lixteen_pcb_rules_v1" )
        return false;

    BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();

    if( m_ruleDraft )
    {
        if( !m_ruleDraft->files.Ready() )
            return false;
        m_ruleDraft->dirty = true;
    }

    if( root.contains( "constraints" ) && root["constraints"].is_object() )
    {
        const auto& jc = root["constraints"];
        auto readMm = [&]( const char* key, int& target )
        {
            if( jc.contains( key ) && jc[key].is_number() )
                target = pcbIUScale.mmToIU( jc[key].get<double>() );
        };

        readMm( "min_clearance_mm", bds.m_MinClearance );
        readMm( "track_min_width_mm", bds.m_TrackMinWidth );
        readMm( "min_conn_mm", bds.m_MinConn );
        readMm( "via_min_annulus_mm", bds.m_ViasMinAnnularWidth );
        readMm( "via_min_size_mm", bds.m_ViasMinSize );
        readMm( "min_through_drill_mm", bds.m_MinThroughDrill );
        readMm( "uvia_min_size_mm", bds.m_MicroViasMinSize );
        readMm( "uvia_min_drill_mm", bds.m_MicroViasMinDrill );
        readMm( "hole_clearance_mm", bds.m_HoleClearance );
        readMm( "hole_to_hole_min_mm", bds.m_HoleToHoleMin );
        readMm( "copper_edge_clearance_mm", bds.m_CopperEdgeClearance );
        readMm( "min_groove_width_mm", bds.m_MinGrooveWidth );
        readMm( "silk_clearance_mm", bds.m_SilkClearance );
        readMm( "min_silk_text_height_mm", bds.m_MinSilkTextHeight );
        readMm( "min_silk_text_thick_mm", bds.m_MinSilkTextThickness );
        readMm( "max_error_mm", bds.m_MaxError );

        if( jc.contains( "min_resolved_spokes" ) && jc["min_resolved_spokes"].is_number_integer() )
            bds.m_MinResolvedSpokes = jc["min_resolved_spokes"].get<int>();
        if( jc.contains( "zone_keep_external_fillets" ) && jc["zone_keep_external_fillets"].is_boolean() )
            bds.m_ZoneKeepExternalFillets = jc["zone_keep_external_fillets"].get<bool>();
        if( jc.contains( "use_height_for_length_calcs" ) && jc["use_height_for_length_calcs"].is_boolean() )
            bds.m_UseHeightForLengthCalcs = jc["use_height_for_length_calcs"].get<bool>();
    }

    if( root.contains( "mask_and_paste" ) && root["mask_and_paste"].is_object() )
    {
        const auto& jm = root["mask_and_paste"];
        auto readMm = [&]( const char* key, int& target )
        {
            if( jm.contains( key ) && jm[key].is_number() )
                target = pcbIUScale.mmToIU( jm[key].get<double>() );
        };
        readMm( "solder_mask_expansion_mm", bds.m_SolderMaskExpansion );
        readMm( "solder_mask_min_width_mm", bds.m_SolderMaskMinWidth );
        readMm( "solder_mask_to_copper_mm", bds.m_SolderMaskToCopperClearance );
        readMm( "solder_paste_margin_mm", bds.m_SolderPasteMargin );
        if( jm.contains( "solder_paste_ratio" ) && jm["solder_paste_ratio"].is_number() )
            bds.m_SolderPasteMarginRatio = jm["solder_paste_ratio"].get<double>();
        if( jm.contains( "allow_mask_bridges" ) && jm["allow_mask_bridges"].is_boolean() )
            bds.m_AllowSoldermaskBridgesInFPs = jm["allow_mask_bridges"].get<bool>();
        if( jm.contains( "tent_vias_front" ) && jm["tent_vias_front"].is_boolean() )
            bds.m_TentViasFront = jm["tent_vias_front"].get<bool>();
        if( jm.contains( "tent_vias_back" ) && jm["tent_vias_back"].is_boolean() )
            bds.m_TentViasBack = jm["tent_vias_back"].get<bool>();
    }

    if( root.contains( "predefined_sizes" ) && root["predefined_sizes"].is_object() )
    {
        const auto& jp = root["predefined_sizes"];
        if( jp.contains( "track_widths_mm" ) && jp["track_widths_mm"].is_array() )
        {
            bds.m_TrackWidthList.clear();
            bds.m_TrackWidthList.push_back( 0 );
            for( const auto& v : jp["track_widths_mm"] )
            {
                if( v.is_number() )
                    bds.m_TrackWidthList.push_back( pcbIUScale.mmToIU( v.get<double>() ) );
            }
        }
        if( jp.contains( "vias" ) && jp["vias"].is_array() )
        {
            bds.m_ViasDimensionsList.clear();
            bds.m_ViasDimensionsList.emplace_back( 0, 0 );
            for( const auto& v : jp["vias"] )
            {
                if( v.is_object() )
                {
                    bds.m_ViasDimensionsList.emplace_back(
                            pcbIUScale.mmToIU( v.value( "diameter_mm", 0.6 ) ),
                            pcbIUScale.mmToIU( v.value( "drill_mm", 0.3 ) ) );
                }
            }
        }
        if( jp.contains( "diff_pairs" ) && jp["diff_pairs"].is_array() )
        {
            bds.m_DiffPairDimensionsList.clear();
            bds.m_DiffPairDimensionsList.emplace_back( 0, 0, 0 );
            for( const auto& v : jp["diff_pairs"] )
            {
                if( v.is_object() )
                {
                    bds.m_DiffPairDimensionsList.emplace_back(
                            pcbIUScale.mmToIU( v.value( "width_mm", 0.15 ) ),
                            pcbIUScale.mmToIU( v.value( "gap_mm", 0.15 ) ),
                            pcbIUScale.mmToIU( v.value( "via_gap_mm", 0.20 ) ) );
                }
            }
        }
    }

    if( root.contains( "netclasses" ) && root["netclasses"].is_object() && !m_frame->Prj().IsNullProject() )
    {
        if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            auto applyNc = []( const nlohmann::json& j, const std::shared_ptr<NETCLASS>& nc )
            {
                if( j.contains( "clearance_mm" ) && j["clearance_mm"].is_number() )
                    nc->SetClearance( pcbIUScale.mmToIU( j["clearance_mm"].get<double>() ) );
                if( j.contains( "track_width_mm" ) && j["track_width_mm"].is_number() )
                    nc->SetTrackWidth( pcbIUScale.mmToIU( j["track_width_mm"].get<double>() ) );
                if( j.contains( "via_dia_mm" ) && j["via_dia_mm"].is_number() )
                    nc->SetViaDiameter( pcbIUScale.mmToIU( j["via_dia_mm"].get<double>() ) );
                if( j.contains( "via_drill_mm" ) && j["via_drill_mm"].is_number() )
                    nc->SetViaDrill( pcbIUScale.mmToIU( j["via_drill_mm"].get<double>() ) );
                if( j.contains( "uvia_dia_mm" ) && j["uvia_dia_mm"].is_number() )
                    nc->SetuViaDiameter( pcbIUScale.mmToIU( j["uvia_dia_mm"].get<double>() ) );
                if( j.contains( "uvia_drill_mm" ) && j["uvia_drill_mm"].is_number() )
                    nc->SetuViaDrill( pcbIUScale.mmToIU( j["uvia_drill_mm"].get<double>() ) );
                if( j.contains( "diff_pair_width_mm" ) && j["diff_pair_width_mm"].is_number() )
                    nc->SetDiffPairWidth( pcbIUScale.mmToIU( j["diff_pair_width_mm"].get<double>() ) );
                if( j.contains( "diff_pair_gap_mm" ) && j["diff_pair_gap_mm"].is_number() )
                    nc->SetDiffPairGap( pcbIUScale.mmToIU( j["diff_pair_gap_mm"].get<double>() ) );
            };

            const auto& jnc = root["netclasses"];
            if( jnc.contains( "default" ) && jnc["default"].is_object() && ns->GetDefaultNetclass() )
                applyNc( jnc["default"], ns->GetDefaultNetclass() );

            if( jnc.contains( "custom" ) && jnc["custom"].is_array() )
            {
                ns->ClearNetclasses();
                int priority = 0;
                for( const auto& item : jnc["custom"] )
                {
                    if( !item.is_object() )
                        continue;
                    const wxString name = wxString::FromUTF8( item.value( "name", "" ) );
                    if( name.IsEmpty() || name == NETCLASS::Default )
                        continue;
                    auto nc = std::make_shared<NETCLASS>( name, false );
                    nc->SetPriority( priority++ );
                    applyNc( item, nc );
                    ns->SetNetclass( name, nc );
                }
            }
            ns->ClearAllCaches();
        }
    }

    wxString restoredRulesText;
    if( root.contains( "custom_rules_text" ) && root["custom_rules_text"].is_string() )
        restoredRulesText = wxString::FromUTF8( root["custom_rules_text"].get<std::string>() );

    if( root.contains( "class_clearance_matrix" ) && root["class_clearance_matrix"].is_object() )
    {
        const auto& jMat = root["class_clearance_matrix"];
        if( restoredRulesText.Find( wxString::FromUTF8( lixteen::pcb::kClassMatrixBeginMarker ) ) == wxNOT_FOUND )
        {
            try
            {
                lixteen::pcb::ClassClearanceMatrixConfig matCfg;
                matCfg.class_names         = jMat.value( "class_names", std::vector<std::string>{} );
                matCfg.clearance_mm        = jMat.value( "clearance_mm", std::vector<std::vector<double>>{} );
                matCfg.creepage_mm         = jMat.value( "creepage_mm", std::vector<std::vector<double>>{} );
                matCfg.creepage_outer_only = jMat.value( "creepage_outer_only", true );
                const std::string blk = lixteen::pcb::BuildClassMatrixDruBlock( matCfg );
                std::string       baseTxt = restoredRulesText.IsEmpty()
                                                    ? std::string( "(version 1)\n" )
                                                    : std::string( restoredRulesText.ToUTF8() );
                baseTxt = lixteen::pcb::UpsertManagedDruBlock(
                        baseTxt, lixteen::pcb::kClassMatrixBeginMarker, lixteen::pcb::kClassMatrixEndMarker, blk );
                restoredRulesText = wxString::FromUTF8( baseTxt );
            }
            catch( ... )
            {
            }
        }
    }

    if( !restoredRulesText.IsEmpty() )
    {
        if( PANEL_SETUP_RULES* rp = RESOLVE_PAGE( PANEL_SETUP_RULES, m_customRulesPage ) )
            rp->SetRulesText( restoredRulesText, true );
    }

    if( root.contains( "xsignal_groups" ) && !m_frame->Prj().IsNullProject() )
    {
        try
        {
            const wxString anchorPath = ( m_frame->GetBoard() && !m_frame->GetBoard()->GetFileName().IsEmpty() )
                                        ? m_frame->GetBoard()->GetFileName()
                                        : m_frame->Prj().GetProjectFullName();
            const std::filesystem::path xsPath = lixteen::pcb::XSignalsPathForBoardOrProject(
                    std::filesystem::path( anchorPath.wc_str() ) );
            const std::string payload =
                    root["xsignal_groups"].dump( 2, ' ', false, nlohmann::json::error_handler_t::replace ) + "\n";
            wxTempFile file( wxString( lixteen::pcb::DrcDraftPath( xsPath ).wstring() ) );
            if( !file.IsOpened() || !file.Write( payload.data(), payload.size() ) || !file.Commit() )
                return false;
        }
        catch( ... )
        {
            return false;
        }
    }

    if( root.contains( "severities" ) && root["severities"].is_object() )
    {
        for( const auto& [k, v] : root["severities"].items() )
        {
            if( v.is_number_integer() )
            {
                try
                {
                    int code = std::stoi( k );
                    bds.m_DRCSeverities[code] = static_cast<SEVERITY>( v.get<int>() );
                }
                catch( ... )
                {
                }
            }
        }
    }

    if( root.contains( "impedance_drc" ) && root["impedance_drc"].is_object()
        && !m_frame->Prj().IsNullProject() )
    {
        const auto&                          ji      = root["impedance_drc"];
        const std::filesystem::path          cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_frame->Prj().GetProjectFullName() );
        lixteen::pcb::ProjectImpedanceConfig impCfg;
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, impCfg );

        if( ji.contains( "drc_check_enabled" ) && ji["drc_check_enabled"].is_boolean() )
            impCfg.drc_check_enabled = ji["drc_check_enabled"].get<bool>();
        if( ji.contains( "auto_calc_on_import_and_eco" ) && ji["auto_calc_on_import_and_eco"].is_boolean() )
            impCfg.auto_calc_on_import_and_eco = ji["auto_calc_on_import_and_eco"].get<bool>();
        if( ji.contains( "drc_tolerance_pct" ) && ji["drc_tolerance_pct"].is_number() )
            impCfg.drc_tolerance_pct = std::clamp( ji["drc_tolerance_pct"].get<double>(), 1.0, 50.0 );
        if( ji.contains( "drc_severity" ) && ji["drc_severity"].is_string() )
            impCfg.drc_severity = ( ji["drc_severity"].get<std::string>() == "warning" ) ? "warning" : "error";

        if( !lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, impCfg ) )
            return false;
    }

    if( m_constraints )
    {
        static_cast<wxWindow*>( m_constraints )->TransferDataToWindow();
        m_constraints->UpdateDualUnitHints();
    }
    if( m_netClasses )
        static_cast<wxWindow*>( m_netClasses )->TransferDataToWindow();
    if( m_tracksAndVias )
        static_cast<wxWindow*>( m_tracksAndVias )->TransferDataToWindow();
    if( m_severities )
        static_cast<wxWindow*>( m_severities )->TransferDataToWindow();
    if( m_classClearance )
        static_cast<wxWindow*>( m_classClearance )->TransferDataToWindow();
    if( m_tuningProfiles )
        static_cast<wxWindow*>( m_tuningProfiles )->TransferDataToWindow();

    syncDfmPresetSelectionFromSettings();
    refreshSummaryBadges();

    if( m_infoBar )
    {
        m_infoBar->ShowMessageFor(
                wxString::Format( _( "已加载规则预设「%s」。" ),
                                  wxString::FromUTF8( root.value( "name", "自定义预设" ) ) ),
                5000, wxICON_INFORMATION );
    }

    return true;
}


void DIALOG_BOARD_SETUP::onSavePresetClicked( wxCommandEvent& )
{
    std::filesystem::path dir = GetRulePresetsDir();
    std::error_code       ec;
    std::filesystem::create_directories( dir, ec );

    wxFileDialog dlg( this, _( "保存 PCB 设计规则预设" ),
                      wxString( dir.c_str() ),
                      wxS( "my_pcb_rules.json" ),
                      wxS( "Lixteen PCB Rule Preset (*.json)|*.json" ),
                      wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

    if( dlg.ShowModal() != wxID_OK )
        return;

    wxFileName fn( dlg.GetPath() );
    if( !SaveRulePresetToJson( dlg.GetPath(), fn.GetName() ) )
        DisplayErrorMessage( this, _( "无法保存规则预设文件。" ) );
}


void DIALOG_BOARD_SETUP::onLoadPresetClicked( wxCommandEvent& )
{
    std::filesystem::path dir = GetRulePresetsDir();
    std::error_code       ec;
    std::filesystem::create_directories( dir, ec );

    wxFileDialog dlg( this, _( "加载 PCB 设计规则预设" ),
                      wxString( dir.c_str() ),
                      wxEmptyString,
                      wxS( "Lixteen PCB Rule Preset (*.json)|*.json" ),
                      wxFD_OPEN | wxFD_FILE_MUST_EXIST );

    if( dlg.ShowModal() != wxID_OK )
        return;

    if( !LoadRulePresetFromJson( dlg.GetPath() ) )
        DisplayErrorMessage( this, _( "无法解析所选规则预设文件，请检查格式是否有效。" ) );
}


void DIALOG_BOARD_SETUP::onBuiltInPresetClicked( wxCommandEvent& aEvent )
{
    (void)aEvent;
    if( m_dfmPresetChoice && m_dfmPresetChoice->GetSelection() != wxNOT_FOUND )
        ApplyBuiltInDfmPreset( m_dfmPresetChoice->GetSelection() );
}


void DIALOG_BOARD_SETUP::onUnitToggleClicked( wxCommandEvent& )
{
    if( !m_frame )
        return;

    const bool isImp = EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
    m_frame->ChangeUserUnits( isImp ? EDA_UNITS::MM : EDA_UNITS::MILS );
}


void DIALOG_BOARD_SETUP::onUnitsChanged( wxCommandEvent& aEvent )
{
    const bool isImp = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
    if( m_unitToggleBtn )
        m_unitToggleBtn->SetLabel( isImp ? _( "单位: mil" ) : _( "单位: mm" ) );
    refreshSummaryBadges();
    updatePresetSummaryText();
    aEvent.Skip();
}


void DIALOG_BOARD_SETUP::onPresetMenuClicked( wxCommandEvent& )
{
    wxMenu menu;
    const int idSave = wxNewId();
    const int idLoad = wxNewId();
    menu.Append( idSave, _( "导出当前全部规则为 JSON 模板..." ) );
    menu.Append( idLoad, _( "从 JSON 文件导入并覆盖规则..." ) );
    menu.Bind( wxEVT_MENU, [this, idSave, idLoad]( wxCommandEvent& e )
    {
        if( e.GetId() == idSave )
            onSavePresetClicked( e );
        else if( e.GetId() == idLoad )
            onLoadPresetClicked( e );
    } );
    LixteenPrepareWindowForPopupMenu( this );
    if( m_presetMenuBtn )
        m_presetMenuBtn->PopupMenu( &menu, 0, m_presetMenuBtn->GetSize().y );
    else
        PopupMenu( &menu );
}


int DIALOG_BOARD_SETUP::detectMatchingBuiltInPresetIndex() const
{
    if( !m_frame || !m_frame->GetBoard() )
        return 4;

    BOARD_DESIGN_SETTINGS bds( nullptr, "" );
    bds = m_frame->GetBoard()->GetDesignSettings();
    if( m_constraints )
        m_constraints->ReadLiveConstraints( bds );
    const int copperLayers = m_frame->GetBoard()->GetCopperLayerCount();
    const auto ns = m_frame->Prj().IsNullProject() ? nullptr : m_frame->Prj().GetProjectFile().NetSettings();
    const auto nc = ns ? ns->GetDefaultNetclass() : nullptr;
    if( !nc )
        return 4;
    for( int i = 0; i < 4; ++i )
    {
        if( ( i == 0 && copperLayers != 2 ) || ( i == 1 && copperLayers != 4 ) )
            continue;
        const auto& spec = kBuiltInPresets[i];
        if( bds.m_MinClearance == pcbIUScale.mmToIU( spec.clearanceMm )
            && bds.m_TrackMinWidth == pcbIUScale.mmToIU( spec.trackMinMm )
            && bds.m_MinConn == pcbIUScale.mmToIU( spec.minConnMm )
            && bds.m_ViasMinSize == pcbIUScale.mmToIU( spec.viaMinDiaMm )
            && bds.m_MinThroughDrill == pcbIUScale.mmToIU( spec.viaMinDrillMm )
            && bds.m_ViasMinAnnularWidth == pcbIUScale.mmToIU( spec.viaAnnularMm )
            && bds.m_MicroViasMinSize == pcbIUScale.mmToIU( spec.uviaDiaMm )
            && bds.m_MicroViasMinDrill == pcbIUScale.mmToIU( spec.uviaDrillMm )
            && bds.m_HoleClearance == pcbIUScale.mmToIU( spec.holeClearMm )
            && bds.m_HoleToHoleMin == pcbIUScale.mmToIU( spec.holeToHoleMm )
            && bds.m_CopperEdgeClearance == pcbIUScale.mmToIU( spec.edgeClearMm )
            && bds.m_SilkClearance == pcbIUScale.mmToIU( spec.silkClearMm )
            && bds.m_MinSilkTextHeight == pcbIUScale.mmToIU( spec.silkHeightMm )
            && bds.m_MinSilkTextThickness == pcbIUScale.mmToIU( spec.silkThickMm )
            && nc->GetClearance() == pcbIUScale.mmToIU( spec.clearanceMm )
            && nc->GetTrackWidth() == pcbIUScale.mmToIU( spec.ncTrackMm )
            && nc->GetViaDiameter() == pcbIUScale.mmToIU( spec.ncViaDiaMm )
            && nc->GetViaDrill() == pcbIUScale.mmToIU( spec.ncViaDrillMm ) )
            return i;
    }

    return 4;
}


void DIALOG_BOARD_SETUP::syncDfmPresetSelectionFromSettings()
{
    if( !m_dfmPresetChoice )
        return;

    const int matched = detectMatchingBuiltInPresetIndex();
    if( m_dfmPresetChoice->GetSelection() != matched )
        m_dfmPresetChoice->SetSelection( matched );
    updatePresetSummaryText();
}


void DIALOG_BOARD_SETUP::updatePresetSummaryText()
{
    if( !m_presetSummaryText || !m_dfmPresetChoice )
        return;
    const int  sel   = m_dfmPresetChoice->GetSelection();
    const bool isImp = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );

    if( sel == 4 )
    {
        if( m_frame && m_frame->GetBoard() )
        {
            const BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
            if( isImp )
            {
                constexpr double kMmPerMil = 0.0254;
                m_presetSummaryText->SetLabel( wxString::Format(
                        _( "当前自定义：线宽/间距 %.2f/%.2f mil · 过孔 %.2f/%.2f mil" ),
                        pcbIUScale.IUTomm( bds.m_TrackMinWidth ) / kMmPerMil,
                        pcbIUScale.IUTomm( bds.m_MinClearance ) / kMmPerMil,
                        pcbIUScale.IUTomm( bds.m_ViasMinSize ) / kMmPerMil,
                        pcbIUScale.IUTomm( bds.m_MinThroughDrill ) / kMmPerMil ) );
            }
            else
            {
                m_presetSummaryText->SetLabel( wxString::Format(
                        _( "当前自定义：线宽/间距 %.3f/%.3f mm · 过孔 %.2f/%.2f mm" ),
                        pcbIUScale.IUTomm( bds.m_TrackMinWidth ),
                        pcbIUScale.IUTomm( bds.m_MinClearance ),
                        pcbIUScale.IUTomm( bds.m_ViasMinSize ),
                        pcbIUScale.IUTomm( bds.m_MinThroughDrill ) ) );
            }
        }
        else
        {
            m_presetSummaryText->SetLabel( _( "自由编辑下方参数，或从右侧导入自定义规则模板" ) );
        }
        if( m_presetStripPanel )
            m_presetStripPanel->Layout();
        return;
    }

    const int   idx   = std::clamp( sel, 0, 3 );
    const auto& p     = kBuiltInPresets[idx];

    if( isImp )
    {
        constexpr double kMmPerMil = 0.0254;
        m_presetSummaryText->SetLabel( wxString::Format(
                _( "线宽/间距 %.1f/%.1f mil · 过孔 %.1f/%.1f mil" ),
                p.trackMinMm / kMmPerMil, p.clearanceMm / kMmPerMil,
                p.viaMinDiaMm / kMmPerMil, p.viaMinDrillMm / kMmPerMil ) );
    }
    else
    {
        m_presetSummaryText->SetLabel( wxString::Format(
                _( "线宽/间距 %.3f/%.3f mm · 过孔 %.2f/%.2f mm" ),
                p.trackMinMm, p.clearanceMm, p.viaMinDiaMm, p.viaMinDrillMm ) );
    }
    if( m_presetStripPanel )
        m_presetStripPanel->Layout();
}


void DIALOG_BOARD_SETUP::syncLiveStackupSnapshot()
{
    if( m_physicalStackup )
    {
        const auto snap = m_physicalStackup->BuildCurrentStackupSnapshot();
        LixteenSetLiveDialogStackup( &snap );
    }
    else if( m_frame && m_frame->GetBoard() )
    {
        const auto snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( m_frame->GetBoard() );
        LixteenSetLiveDialogStackup( &snap );
    }
}


void DIALOG_BOARD_SETUP::onAuxiliaryAction( wxCommandEvent& aEvent )
{
    DIALOG_IMPORT_SETTINGS importDlg( this, m_frame );

    if( importDlg.ShowModal() == wxID_CANCEL )
        return;

    wxFileName boardFn( importDlg.GetFilePath() );
    wxFileName projectFn( boardFn );

    projectFn.SetExt( FILEEXT::ProjectFileExtension );

    if( !m_frame->GetSettingsManager()->LoadProject( projectFn.GetFullPath(), false ) )
    {
        wxString msg = wxString::Format( _( "Error importing settings from board:\n"
                                            "Associated project file %s could not be loaded" ),
                                         projectFn.GetFullPath() );
        DisplayErrorMessage( this, msg );

        return;
    }

    m_layers = RESOLVE_PAGE( PANEL_SETUP_LAYERS, m_layersPage );
    m_physicalStackup = RESOLVE_PAGE( PANEL_SETUP_BOARD_STACKUP, m_physicalStackupPage );
    m_boardFinish = RESOLVE_PAGE( PANEL_SETUP_BOARD_FINISH, m_boardFinishPage );

    bool okToProceed = true;

    PROJECT* otherPrj = m_frame->GetSettingsManager()->GetProject( projectFn.GetFullPath() );

    IO_RELEASER<PCB_IO> pi( PCB_IO_MGR::FindPlugin( PCB_IO_MGR::KICAD_SEXP ) );
    BOARD*              otherBoard = nullptr;

    try
    {
        WX_PROGRESS_REPORTER progressReporter( this, _( "Load PCB" ), 1, PR_CAN_ABORT );

        pi->SetProgressReporter( &progressReporter );

        otherBoard = pi->LoadBoard( boardFn.GetFullPath(), nullptr );

        if( importDlg.m_LayersOpt->GetValue() )
        {
            BOARD* loadedBoard = m_frame->GetBoard();
            okToProceed = m_layers->CheckCopperLayerCount( loadedBoard, otherBoard );
        }
    }
    catch( const IO_ERROR& ioe )
    {
        try
        {
            if( ioe.Problem() != wxT( "CANCEL" ) )
            {
                wxString msg = wxString::Format( _( "Error loading board file:\n%s" ), boardFn.GetFullPath() );
                DisplayErrorMessage( this, msg, ioe.What() );
            }

            if( otherPrj != &m_frame->Prj() )
                m_frame->GetSettingsManager()->UnloadProject( otherPrj, false );
        }
        catch(...)
        {
        }

        return;
    }

    if( okToProceed )
    {
        otherBoard->SetProject( otherPrj );

        if( importDlg.m_LayersOpt->GetValue() )
        {
            m_physicalStackup->ImportSettingsFrom( otherBoard );
            m_layers->ImportSettingsFrom( otherBoard );
            m_boardFinish->ImportSettingsFrom( otherBoard );
        }

        if( importDlg.m_TextAndGraphicsOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_DEFAULTS, m_defaultsPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_FormattingOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_FORMATTING, m_formattingPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_ConstraintsOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_CONSTRAINTS, m_constraintsPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_NetclassesOpt->GetValue() )
        {
            PROJECT_FILE& otherProjectFile = otherPrj->GetProjectFile();

            RESOLVE_PAGE( PANEL_SETUP_NETCLASSES,
                          m_netclassesPage )->ImportSettingsFrom( otherProjectFile.m_NetSettings );
        }

        if( importDlg.m_ComponentClassesOpt->GetValue() )
        {
            PROJECT_FILE& otherProjectFile = otherPrj->GetProjectFile();

            RESOLVE_PAGE( PANEL_ASSIGN_COMPONENT_CLASSES,
                          m_componentClassesPage )->ImportSettingsFrom( otherProjectFile.m_ComponentClassSettings );
        }

        if( importDlg.m_TracksAndViasOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_TRACKS_AND_VIAS, m_tracksAndViasPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_TeardropsOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_TEARDROPS, m_teardropsPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_TuningPatternsOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_TUNING_PATTERNS, m_tuningPatternsPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_MaskAndPasteOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_MASK_AND_PASTE, m_maskAndPastePage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_ZoneHatchingOffsetsOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_ZONE_HATCH_OFFSETS, m_zoneHatchOffsetsPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_CustomRulesOpt->GetValue() )
            RESOLVE_PAGE( PANEL_SETUP_RULES, m_customRulesPage )->ImportSettingsFrom( otherBoard );

        if( importDlg.m_SeveritiesOpt->GetValue() )
        {
            BOARD_DESIGN_SETTINGS& otherSettings = otherBoard->GetDesignSettings();

            RESOLVE_PAGE( PANEL_SETUP_SEVERITIES,
                          m_severitiesPage )->ImportSettingsFrom( otherSettings.m_DRCSeverities );
        }

        if( importDlg.m_TuningProfilesOpt->GetValue() )
        {
            PROJECT_FILE& otherProjectFile = otherPrj->GetProjectFile();

            RESOLVE_PAGE( PANEL_SETUP_TUNING_PROFILES,
                          m_tuningProfilesPage )->ImportSettingsFrom( otherProjectFile.TuningProfileParameters() );
        }

        if( otherPrj != &m_frame->Prj() )
            otherBoard->ClearProject();
    }

    if( otherPrj != &m_frame->Prj() )
        m_frame->GetSettingsManager()->UnloadProject( otherPrj, false );

    delete otherBoard;

    if( wxWindow* cur = m_treebook->ResolvePage( m_currentPage ) )
        applyThemeToResolvedPage( cur );

    refreshSummaryBadges();
}
