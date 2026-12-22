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

#include <algorithm>
#include <vector>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/treectrl.h>

#include <confirm.h>
#include <lixteen_theme_bridge.h>
#include <sch_edit_frame.h>
#include <schematic.h>
#include <kiface_base.h>
#include <dialog_sch_import_settings.h>
#include <dialogs/panel_setup_netclasses.h>
#include <dialogs/panel_setup_severities.h>
#include <dialogs/panel_setup_buses.h>
#include <panel_eeschema_annotation_options.h>
#include <panel_setup_formatting.h>
#include <panel_setup_pinmap.h>
#include <erc/erc_item.h>
#include <erc/erc_settings.h>
#include <panel_text_variables.h>
#include <panel_bom_presets.h>
#include <panel_embedded_files.h>
#include <pgm_base.h>
#include <project/project_file.h>
#include <project/net_settings.h>
#include <sch_io/sch_io.h>
#include <settings/common_settings.h>
#include <settings/settings_manager.h>
#include <widgets/ui_common.h>
#include <widgets/wx_grid.h>
#include <widgets/wx_html_report_box.h>
#include <widgets/wx_infobar.h>
#include <widgets/wx_panel.h>
#include <widgets/wx_progress_reporters.h>
#include "dialog_schematic_setup.h"
#include "panel_template_fieldnames.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif

namespace
{
struct SchThemePalette
{
    bool     dark = true;
    wxColour dlgBg;
    wxColour headerBg;
    wxColour sidebarBg;
    wxColour cardBg;
    wxColour inputBg;
    wxColour hoverBg;
    wxColour capsuleBg;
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

static SchThemePalette GetSchPalette( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& base = LixteenGetActiveUiPalette();
    SchThemePalette           p;
    p.dark          = base.dark;
    p.dlgBg         = base.chromeBg;
    p.headerBg      = base.subBarBg;
    p.sidebarBg     = base.chromeBg;
    p.cardBg        = base.cardBg;
    p.inputBg       = base.inputBg;
    p.hoverBg       = base.btnHoverBg;
    p.capsuleBg     = base.btnCapsuleBg;
    p.accent        = base.accentBlue;
    p.accentSoftBg  = base.accentBlueSoftBg;
    p.accentSoftFg  = base.accentBlueSoftFg;
    p.textPrimary   = base.textPrimary;
    p.textSecondary = base.textSecondary;
    p.hairline      = base.hairline;
    return p;
}

static void ApplyMswControlTheme( wxWindow* /*aCtrl*/, bool /*aDark*/ )
{
    // Covered once at page root by LixteenSyncMswControlSubtree( aPage ) to avoid O(N*depth) walks.
}

struct ErcPresetSpec
{
    const char* name;
    const char* desc;
};

static const ErcPresetSpec kErcPresets[4] = {
    { "标准硬件审查 (推荐)", "智能电源驱动免 PWR_FLAG、单端全局标号提醒、芯片间串口反接检测、忽略十字交点" },
    { "严格量产 ERC (零隐患)", "未连接引脚、未驱动电源与标号不一致全部升格为错误，仍保持十字交点忽略" },
    { "外部工程导入兼容", "忽略库符号差异/栅格微偏/封装过滤，智能电源穿透磁珠/保险丝/0Ω，严查短路与断线" },
    { "原理图草图初期", "仅保留短路与电源冲突错误，暂缓未连接与栅格偏移警告干扰" }
};

class ErcGuideDiagramPanel : public wxPanel
{
public:
    explicit ErcGuideDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 340 ), FromDIP( 86 ) ) );
        Bind( wxEVT_PAINT, &ErcGuideDiagramPanel::onPaint, this );
    }

    void SetFlags( bool aAutoPower, bool aPassThru, bool aUartCheck )
    {
        m_autoPower = aAutoPower;
        m_passThru  = aPassThru;
        m_uartCheck = aUartCheck;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        const double W = sz.x;
        const double H = sz.y;
        const double pad = FromDIP( 6 );
        const double gap = FromDIP( 8 );
        const double cardW = std::max( 100.0, ( W - pad * 2.0 - gap * 2.0 ) / 3.0 );
        const double cardH = std::max( 68.0, H - pad * 2.0 );

        const wxColour canvasBg = pal.dark ? wxColour( 26, 31, 40 ) : wxColour( 245, 248, 252 );
        const wxColour okCol    = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 );
        const wxColour errCol   = pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 220, 38, 38 );
        const wxColour warCol   = pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 217, 119, 6 );

        wxFont boldF = GetFont();
        boldF.SetPointSize( std::max( 8, boldF.GetPointSize() - 1 ) );
        boldF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        double tw = 0, th = 0;

        // Card 1: Smart Power Drive + Ferrite Bead Pass-through
        {
            const double x = pad;
            const double y = pad;
            gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( m_autoPower ? okCol : pal.hairline, 1.2 ) ) );
            gc->DrawRoundedRectangle( x, y, cardW, cardH, FromDIP( 7 ) );

            gc->SetFont( boldF, m_autoPower ? okCol : pal.textSecondary );
            gc->DrawText( m_autoPower ? _( "✓ 智能电源驱动与穿透" ) : _( "○ 严格电源驱动模式" ),
                          x + FromDIP( 8 ), y + FromDIP( 6 ) );

            const double my  = y + cardH * 0.58;
            const double sx  = x + FromDIP( 12 );
            const double ex  = x + cardW - FromDIP( 12 );
            const double fbW = FromDIP( 40 );
            const double fbH = FromDIP( 17 );
            const double fbX = ( sx + ex - fbW ) * 0.5;

            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.8 ) ) );
            gc->StrokeLine( sx, my, fbX, my );
            gc->StrokeLine( fbX + fbW, my, ex, my );

            // Mini FB box in center (clean solid fill, wire terminates at box edges)
            gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( m_passThru ? okCol : pal.textSecondary, 1.4 ) ) );
            gc->DrawRoundedRectangle( fbX, my - fbH * 0.5, fbW, fbH, FromDIP( 4 ) );
            gc->SetFont( smallF, m_passThru ? okCol : pal.textSecondary );
            gc->GetTextExtent( wxS( "FB/F" ), &tw, &th );
            gc->DrawText( wxS( "FB/F" ), fbX + ( fbW - tw ) * 0.5, my - th * 0.5 );

            gc->SetFont( smallF, pal.textPrimary );
            gc->DrawText( wxS( "+5V" ), sx, my - FromDIP( 17 ) );
            gc->DrawText( wxS( "VDD" ), ex - FromDIP( 26 ), my - FromDIP( 17 ) );
            gc->SetFont( smallF, pal.textSecondary );
            gc->DrawText( _( "免反复插 PWR_FLAG" ), x + FromDIP( 8 ), y + cardH - FromDIP( 17 ) );
        }

        // Card 2: IC-Only UART TX/RX Reversal Check (Excludes Connectors)
        {
            const double x = pad + cardW + gap;
            const double y = pad;
            gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( m_uartCheck ? pal.accentBlue : pal.hairline, 1.2 ) ) );
            gc->DrawRoundedRectangle( x, y, cardW, cardH, FromDIP( 7 ) );

            gc->SetFont( boldF, m_uartCheck ? pal.accentBlue : pal.textSecondary );
            gc->DrawText( m_uartCheck ? _( "✓ 芯片间串口反接检测" ) : _( "○ 串口反接检测已关闭" ),
                          x + FromDIP( 8 ), y + FromDIP( 6 ) );

            const double r1Y = y + FromDIP( 30 );
            const double r2Y = y + FromDIP( 50 );
            gc->SetFont( smallF, okCol );
            gc->DrawText( _( "✓ U1.TX → U2.RX（交叉正常）" ), x + FromDIP( 8 ), r1Y );
            gc->SetFont( smallF, errCol );
            gc->DrawText( _( "× U1.TX ↔ U2.TX（报警 · 排针除外）" ), x + FromDIP( 8 ), r2Y );
        }

        // Card 3: Diff-Pair Same-Format + Single Global Label + 4-Way OK
        {
            const double x = pad + ( cardW + gap ) * 2.0;
            const double y = pad;
            gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.2 ) ) );
            gc->DrawRoundedRectangle( x, y, cardW, cardH, FromDIP( 7 ) );

            gc->SetFont( boldF, pal.textPrimary );
            gc->DrawText( _( "实用防错策略（默认生效）" ), x + FromDIP( 8 ), y + FromDIP( 6 ) );

            gc->SetFont( smallF, warCol );
            gc->DrawText( _( "! 单端全局标号：默认警告防拼错" ), x + FromDIP( 8 ), y + FromDIP( 30 ) );
            gc->SetFont( smallF, okCol );
            gc->DrawText( _( "✓ 同格式 P/N 差分对 · 十字交点忽略" ), x + FromDIP( 8 ), y + FromDIP( 50 ) );
        }
    }

    bool m_autoPower = true;
    bool m_passThru  = true;
    bool m_uartCheck = true;
};

class ErcSeveritiesWrapperPanel : public wxPanel
{
public:
    ErcSeveritiesWrapperPanel( wxWindow* aParent, PANEL_SETUP_SEVERITIES* aSev,
                               std::function<void()> aSyncFromUi,
                               std::function<void()> aSyncToUi ) :
            wxPanel( aParent, wxID_ANY ),
            m_sev( aSev ),
            m_syncFromUi( std::move( aSyncFromUi ) ),
            m_syncToUi( std::move( aSyncToUi ) )
    {
    }

    void SetDelegates( PANEL_SETUP_SEVERITIES* aSev,
                       std::function<void()> aSyncFromUi,
                       std::function<void()> aSyncToUi )
    {
        m_sev        = aSev;
        m_syncFromUi = std::move( aSyncFromUi );
        m_syncToUi   = std::move( aSyncToUi );
    }

    bool TransferDataToWindow() override
    {
        if( m_syncToUi )
            m_syncToUi();
        return m_sev ? static_cast<wxWindow*>( m_sev )->TransferDataToWindow() : true;
    }

    bool TransferDataFromWindow() override
    {
        if( m_syncFromUi )
            m_syncFromUi();
        return m_sev ? static_cast<wxWindow*>( m_sev )->TransferDataFromWindow() : true;
    }

private:
    PANEL_SETUP_SEVERITIES* m_sev = nullptr;
    std::function<void()>   m_syncFromUi;
    std::function<void()>   m_syncToUi;
};

static void DrawSchCategoryIcon( wxGraphicsContext& aGc, size_t aCatIdx,
                                 double aX, double aY, double aSz, const wxColour& aCol )
{
    const double u = aSz / 16.0;
    aGc.SetPen( aGc.CreatePen( wxGraphicsPenInfo( aCol, 1.45 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
    aGc.SetBrush( *wxTRANSPARENT_BRUSH );

    if( aCatIdx == 0 )
    {
        aGc.DrawRoundedRectangle( aX + 2.5 * u, aY + 2.0 * u, 11.0 * u, 12.0 * u, 2.0 * u );
        aGc.StrokeLine( aX + 5.0 * u, aY + 6.0 * u, aX + 11.0 * u, aY + 6.0 * u );
        aGc.StrokeLine( aX + 5.0 * u, aY + 9.5 * u, aX + 9.0 * u, aY + 9.5 * u );
    }
    else if( aCatIdx == 1 )
    {
        aGc.DrawEllipse( aX + 2.0 * u, aY + 2.0 * u, 12.0 * u, 12.0 * u );
        aGc.StrokeLine( aX + 5.2 * u, aY + 8.2 * u, aX + 7.4 * u, aY + 10.5 * u );
        aGc.StrokeLine( aX + 7.4 * u, aY + 10.5 * u, aX + 11.2 * u, aY + 5.6 * u );
    }
    else if( aCatIdx == 2 )
    {
        aGc.StrokeLine( aX + 2.0 * u, aY + 5.5 * u, aX + 14.0 * u, aY + 5.5 * u );
        aGc.StrokeLine( aX + 2.0 * u, aY + 10.5 * u, aX + 14.0 * u, aY + 10.5 * u );
        aGc.SetBrush( aGc.CreateBrush( wxBrush( aCol ) ) );
        aGc.DrawEllipse( aX + 4.5 * u, aY + 4.0 * u, 3.0 * u, 3.0 * u );
        aGc.DrawEllipse( aX + 8.5 * u, aY + 9.0 * u, 3.0 * u, 3.0 * u );
    }
    else
    {
        aGc.DrawRoundedRectangle( aX + 2.5 * u, aY + 3.0 * u, 11.0 * u, 10.0 * u, 1.8 * u );
        aGc.StrokeLine( aX + 2.5 * u, aY + 6.2 * u, aX + 13.5 * u, aY + 6.2 * u );
    }
}
} // namespace


class DIALOG_SCHEMATIC_SETUP::SIDEBAR_CANVAS : public wxScrolledWindow
{
public:
    struct DisplayRow
    {
        bool     isCategoryHeader = false;
        size_t   categoryIndex    = 0;
        size_t   treebookIndex    = 0;
        wxString title;
        wxRect   rect;
    };

    SIDEBAR_CANVAS( wxWindow* aParent, DIALOG_SCHEMATIC_SETUP* aOwner ) :
            wxScrolledWindow( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                              wxVSCROLL | wxBORDER_NONE ),
            m_owner( aOwner )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetScrollRate( 0, FromDIP( 16 ) );

        Bind( wxEVT_PAINT, &SIDEBAR_CANVAS::onPaint, this );
        Bind( wxEVT_MOTION, &SIDEBAR_CANVAS::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, &SIDEBAR_CANVAS::onLeave, this );
        Bind( wxEVT_LEFT_DOWN, &SIDEBAR_CANVAS::onLeftDown, this );
        Bind( wxEVT_SIZE, &SIDEBAR_CANVAS::onSize, this );
        Bind( wxEVT_DPI_CHANGED, [this]( wxDPIChangedEvent& aEvt )
        {
            SetScrollRate( 0, FromDIP( 16 ) );
            RebuildRows();
            aEvt.Skip();
        } );
    }

    void SetFilterQuery( const wxString& aQuery )
    {
        m_filterQuery = aQuery.Lower().Trim( true ).Trim( false );
        RebuildRows();
    }

    void SyncActivePage( size_t aTreebookIdx )
    {
        m_activeTreebookIdx = aTreebookIdx;

        for( const DisplayRow& r : m_rows )
        {
            if( !r.isCategoryHeader && r.treebookIndex == aTreebookIdx )
            {
                int vy = 0;
                GetViewStart( nullptr, &vy );
                int ppuY = 1;
                GetScrollPixelsPerUnit( nullptr, &ppuY );
                int topY    = vy * ppuY;
                int clientH = GetClientSize().y;

                if( r.rect.y < topY )
                    Scroll( 0, r.rect.y / std::max( 1, ppuY ) );
                else if( r.rect.GetBottom() > topY + clientH && clientH > 0 )
                    Scroll( 0, ( r.rect.GetBottom() - clientH + FromDIP( 8 ) ) / std::max( 1, ppuY ) );

                break;
            }
        }

        Refresh();
    }

    size_t GetVisibleLeafCount() const
    {
        size_t count = 0;
        for( const DisplayRow& r : m_rows )
        {
            if( !r.isCategoryHeader )
                ++count;
        }
        return count;
    }

    void RebuildRows()
    {
        m_rows.clear();
        m_hoveredRow = -1;

        const auto& metas = m_owner->GetSetupPageMetas();
        const int   w     = std::max( GetClientSize().x, FromDIP( LixteenScaleUiDip( 224 ) ) );
        int         y     = FromDIP( 6 );

        wxClientDC measDc( this );
        measDc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
        const int catTextH = measDc.GetTextExtent( wxS( "电气规则" ) ).y;
        measDc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_PRIMARY ) );
        const int itemTextH = measDc.GetTextExtent( wxS( "图纸样式与线宽" ) ).y;

        const int headerH = std::max( FromDIP( LixteenScaleUiDip( 28 ) ), catTextH + FromDIP( 10 ) );
        const int itemH   = std::max( FromDIP( LixteenScaleUiDip( 34 ) ), itemTextH + FromDIP( 12 ) );

        for( size_t cat = 0; cat < 4; ++cat )
        {
            std::vector<const SCH_PAGE_META*> matched;

            for( const SCH_PAGE_META& meta : metas )
            {
                if( meta.categoryIndex != cat )
                    continue;

                if( !m_filterQuery.IsEmpty() )
                {
                    wxString hay = ( meta.categoryTitle + wxS( " " ) + meta.title + wxS( " " )
                                     + meta.subtitle + wxS( " " ) + meta.keywords ).Lower();
                    if( hay.Find( m_filterQuery ) == wxNOT_FOUND )
                        continue;
                }

                matched.push_back( &meta );
            }

            if( matched.empty() )
                continue;

            DisplayRow hdr;
            hdr.isCategoryHeader = true;
            hdr.categoryIndex    = cat;
            hdr.title            = matched[0]->categoryTitle;
            hdr.rect             = wxRect( 0, y, w, headerH );
            m_rows.push_back( hdr );
            y += headerH + FromDIP( 1 );

            for( const SCH_PAGE_META* meta : matched )
            {
                DisplayRow item;
                item.isCategoryHeader = false;
                item.categoryIndex    = cat;
                item.treebookIndex    = meta->treebookIndex;
                item.title            = meta->title;
                item.rect             = wxRect( FromDIP( 8 ), y, w - FromDIP( 16 ), itemH );
                m_rows.push_back( item );
                y += itemH + FromDIP( 2 );
            }

            y += FromDIP( 6 );
        }

        SetVirtualSize( w, y + FromDIP( 8 ) );
        Refresh();
    }

private:
    void onSize( wxSizeEvent& aEvt )
    {
        const int curW = GetClientSize().x;
        if( curW != m_lastRebuiltW || m_rows.empty() )
        {
            m_lastRebuiltW = curW;
            RebuildRows();
        }
        else
        {
            Refresh( false );
        }
        aEvt.Skip();
    }
    int m_lastRebuiltW = -1;

    int hitTestRow( const wxPoint& aPos ) const
    {
        int ux = 0, uy = 0;
        CalcUnscrolledPosition( aPos.x, aPos.y, &ux, &uy );

        for( size_t i = 0; i < m_rows.size(); ++i )
        {
            const DisplayRow& r = m_rows[i];
            if( !r.isCategoryHeader && r.rect.Contains( ux, uy ) )
                return static_cast<int>( i );
        }

        return -1;
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        int hit = hitTestRow( aEvt.GetPosition() );
        if( hit != m_hoveredRow )
        {
            m_hoveredRow = hit;
            SetCursor( hit >= 0 ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
            Refresh();
        }
        aEvt.Skip();
    }

    void onLeave( wxMouseEvent& )
    {
        if( m_hoveredRow != -1 )
        {
            m_hoveredRow = -1;
            SetCursor( wxNullCursor );
            Refresh();
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        int hit = hitTestRow( aEvt.GetPosition() );
        if( hit >= 0 && hit < static_cast<int>( m_rows.size() ) )
            m_owner->NotifySidebarItemClicked( m_rows[hit].treebookIndex );
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        DoPrepareDC( dc );

        const SchThemePalette pal = GetSchPalette( IsAppDarkTheme() );
        const wxSize          cs  = GetClientSize();
        const wxSize          vs  = GetVirtualSize();
        const int             w   = std::max( cs.x, vs.x );
        const int             h   = std::max( cs.y, vs.y );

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
            const wxString emptyMsg = _( "无匹配原理图设置项" );
            const wxSize   ext      = dc.GetTextExtent( emptyMsg );
            dc.DrawText( emptyMsg, std::max( FromDIP( 12 ), ( cs.x - ext.x ) / 2 ), FromDIP( 28 ) );
            return;
        }

        struct SchSidebarTextRun
        {
            wxString text;
            wxFont   font;
            wxColour col;
            int      x    = 0;
            int      y    = 0;
            int      maxW = 0;
        };
        std::vector<SchSidebarTextRun> textRuns;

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
                    DrawSchCategoryIcon( *gc, r.categoryIndex, iconX, iconY, iconSz, pal.textSecondary );

                    dc.SetFont( catFont );
                    const int th = dc.GetTextExtent( r.title ).y;
                    const int tx = FromDIP( 12 ) + static_cast<int>( std::lround( iconSz ) ) + FromDIP( 7 );
                    textRuns.push_back( { r.title, catFont, pal.textSecondary, tx,
                                          r.rect.y + ( r.rect.height - th ) / 2,
                                          std::max( 20, cs.x - tx - FromDIP( 10 ) ) } );
                    continue;
                }

                const bool   isSelected = ( r.treebookIndex == m_activeTreebookIdx );
                const bool   isHovered  = ( i == m_hoveredRow );
                const wxRect pillRect( FromDIP( 8 ), r.rect.y + FromDIP( 1 ),
                                       std::max( 40, cs.x - FromDIP( 16 ) ), r.rect.height - FromDIP( 2 ) );

                if( isSelected )
                {
                    gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentSoftBg ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( pillRect.x, pillRect.y, pillRect.width, pillRect.height, radius );

                    const double barW      = std::max( 2.5, static_cast<double>( FromDIP( 3 ) ) );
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

        dc.SetBackgroundMode( wxTRANSPARENT );
        for( const auto& run : textRuns )
        {
            dc.SetFont( run.font );
            dc.SetTextForeground( run.col );
            const wxString clipped = wxControl::Ellipsize( run.text, dc, wxELLIPSIZE_END, run.maxW );
            dc.DrawText( clipped, run.x, run.y );
        }
    }

    DIALOG_SCHEMATIC_SETUP* m_owner = nullptr;
    std::vector<DisplayRow> m_rows;
    wxString                m_filterQuery;
    size_t                  m_activeTreebookIdx = 1;
    int                     m_hoveredRow        = -1;
};


DIALOG_SCHEMATIC_SETUP::DIALOG_SCHEMATIC_SETUP( SCH_EDIT_FRAME* aFrame ) :
        PAGED_DIALOG( aFrame, _( "原理图工程与电气规则设置" ), true, false,
                      _( "从其他工程导入设置..." ), wxSize( 1120, 720 ) ),
        m_frame( aFrame )
{
    SetName( wxS( "LixteenCustomStyledDialog" ) );
    SetEvtHandlerEnabled( false );

    m_pinToPinError = ERC_ITEM::Create( ERCE_PIN_TO_PIN_WARNING );

    // =========================================================================
    // 0. 图纸样式与位号字段
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "图纸与编号" ) );

    m_formattingPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_SETUP_FORMATTING( aParent, m_frame );
            }, _( "Formatting" ) );
    registerPageMeta( m_formattingPage, 0, wxS( "formatting" ), _( "图纸与编号" ),
                      _( "图纸与线宽样式" ),
                      _( "默认连线宽、栅格与字号样式" ),
                      wxS( "formatting grid line width pin label ratio 图纸 线宽 标号 栅格" ),
                      { _( "Formatting" ), wxS( "Formatting" ), wxS( "formatting" ) } );

    m_annotationPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_EESCHEMA_ANNOTATION_OPTIONS( aParent, m_frame );
            }, _( "Annotation" ) );
    registerPageMeta( m_annotationPage, 0, wxS( "annotation" ), _( "图纸与编号" ),
                      _( "位号编号规则" ),
                      _( "多页原理图起始位号与递增规则" ),
                      wxS( "annotation reference designator numbering 位号 编号 规则" ),
                      { _( "Annotation" ), wxS( "Annotation" ), wxS( "annotation" ) } );

    m_fieldNameTemplatesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                SCHEMATIC_SETTINGS& settings = m_frame->Schematic().Settings();
                return new PANEL_TEMPLATE_FIELDNAMES( aParent, &settings.m_TemplateFieldNames );
            }, _( "Field Name Templates" ) );
    registerPageMeta( m_fieldNameTemplatesPage, 0, wxS( "field_templates" ), _( "图纸样式与位号字段" ),
                      _( "器件默认字段模板" ),
                      _( "管理新建或放置原理图符号时自动附带的 BOM/采购属性字段名称" ),
                      wxS( "field name templates supplier mpn lcsc 字段 模板 属性" ),
                      { _( "Field Name Templates" ), wxS( "Field Name Templates" ), wxS( "field_templates" ) } );

    m_bomPresetsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                SCHEMATIC_SETTINGS& settings = m_frame->Schematic().Settings();
                return new PANEL_BOM_PRESETS( aParent, settings );
            }, _( "BOM Presets" ) );
    registerPageMeta( m_bomPresetsPage, 0, wxS( "bom_presets" ), _( "图纸样式与位号字段" ),
                      _( "物料清单 (BOM) 导出预设" ),
                      _( "定义导出 BOM 表的分组列字段、排序字段与过滤格式方案" ),
                      wxS( "bom presets export csv group 物料清单 预设 导出" ),
                      { _( "BOM Presets" ), wxS( "BOM Presets" ), wxS( "bom_presets" ) } );

    // =========================================================================
    // 1. 电气规则与连通检查
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "ERC 检查规则" ) );

    m_severitiesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                ERC_SETTINGS& ercSettings = m_frame->Schematic().ErcSettings();

                auto* wrap = new ErcSeveritiesWrapperPanel(
                        aParent, nullptr, nullptr, nullptr );
                auto* sevPanel = new PANEL_SETUP_SEVERITIES(
                        wrap, ERC_ITEM::GetItemsWithSeverities(),
                        ercSettings.m_ERCSeverities, m_pinToPinError.get() );
                m_severitiesPanel = sevPanel;

                // Recreate wrapper with proper delegate hooks cleanly via child container
                wxBoxSizer* rootV = new wxBoxSizer( wxVERTICAL );

                // Top Smart ERC Options + Visual Guide Card
                wxPanel* smartCard = new wxPanel( wrap, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
                smartCard->SetName( wxS( "LixteenMacCard" ) );
                wxBoxSizer* scV = new wxBoxSizer( wxVERTICAL );

                auto* guide = new ErcGuideDiagramPanel( smartCard );
                guide->SetFlags( ercSettings.m_AutoDrivePowerPorts,
                                 ercSettings.m_PassThruPowerPassives,
                                 ercSettings.m_CheckUartIcReversal );
                m_ercGuideCanvas = guide;
                scV->Add( guide, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

                wxBoxSizer* chkRow = new wxBoxSizer( wxHORIZONTAL );
                m_cbAutoPowerDrive = new wxCheckBox( smartCard, wxID_ANY, _( "智能电源端口自动驱动 (免插 PWR_FLAG)" ) );
                m_cbAutoPowerDrive->SetValue( ercSettings.m_AutoDrivePowerPorts );
                m_cbPassThruPassives = new wxCheckBox( smartCard, wxID_ANY, _( "电源驱动穿透磁珠/保险丝/电感/0Ω" ) );
                m_cbPassThruPassives->SetValue( ercSettings.m_PassThruPowerPassives );
                m_cbUartIcReversal = new wxCheckBox( smartCard, wxID_ANY, _( "芯片间串口反接检测 (排除连接器)" ) );
                m_cbUartIcReversal->SetValue( ercSettings.m_CheckUartIcReversal );

                wxFont smallF = m_cbAutoPowerDrive->GetFont();
                smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );
                m_cbAutoPowerDrive->SetFont( smallF );
                m_cbPassThruPassives->SetFont( smallF );
                m_cbUartIcReversal->SetFont( smallF );

                chkRow->Add( m_cbAutoPowerDrive, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
                chkRow->Add( m_cbPassThruPassives, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
                chkRow->Add( m_cbUartIcReversal, 0, wxALIGN_CENTER_VERTICAL );
                scV->Add( chkRow, 0, wxEXPAND | wxALL, FromDIP( 8 ) );
                smartCard->SetSizer( scV );

                auto onSmartFlagChanged = [this, guide]( wxCommandEvent& )
                {
                    if( !m_frame )
                        return;
                    ERC_SETTINGS& erc = m_frame->Schematic().ErcSettings();
                    if( m_cbAutoPowerDrive )
                        erc.m_AutoDrivePowerPorts = m_cbAutoPowerDrive->GetValue();
                    if( m_cbPassThruPassives )
                        erc.m_PassThruPowerPassives = m_cbPassThruPassives->GetValue();
                    if( m_cbUartIcReversal )
                        erc.m_CheckUartIcReversal = m_cbUartIcReversal->GetValue();
                    guide->SetFlags( erc.m_AutoDrivePowerPorts, erc.m_PassThruPowerPassives,
                                     erc.m_CheckUartIcReversal );
                    SetModified();
                };
                m_cbAutoPowerDrive->Bind( wxEVT_CHECKBOX, onSmartFlagChanged );
                m_cbPassThruPassives->Bind( wxEVT_CHECKBOX, onSmartFlagChanged );
                m_cbUartIcReversal->Bind( wxEVT_CHECKBOX, onSmartFlagChanged );

                rootV->Add( smartCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );
                rootV->Add( sevPanel, 1, wxEXPAND );
                wrap->SetSizer( rootV );

                wrap->SetDelegates(
                        sevPanel,
                        [this]()
                        {
                            if( !m_frame )
                                return;
                            ERC_SETTINGS& erc = m_frame->Schematic().ErcSettings();
                            if( m_cbAutoPowerDrive )
                                erc.m_AutoDrivePowerPorts = m_cbAutoPowerDrive->GetValue();
                            if( m_cbPassThruPassives )
                                erc.m_PassThruPowerPassives = m_cbPassThruPassives->GetValue();
                            if( m_cbUartIcReversal )
                                erc.m_CheckUartIcReversal = m_cbUartIcReversal->GetValue();
                        },
                        [this, guide]()
                        {
                            if( !m_frame )
                                return;
                            const ERC_SETTINGS& erc = m_frame->Schematic().ErcSettings();
                            if( m_cbAutoPowerDrive )
                                m_cbAutoPowerDrive->SetValue( erc.m_AutoDrivePowerPorts );
                            if( m_cbPassThruPassives )
                                m_cbPassThruPassives->SetValue( erc.m_PassThruPowerPassives );
                            if( m_cbUartIcReversal )
                                m_cbUartIcReversal->SetValue( erc.m_CheckUartIcReversal );
                            if( guide )
                                guide->SetFlags( erc.m_AutoDrivePowerPorts, erc.m_PassThruPowerPassives,
                                                 erc.m_CheckUartIcReversal );
                        } );
                return wrap;
            }, _( "Violation Severity" ) );
    registerPageMeta( m_severitiesPage, 1, wxS( "severities" ), _( "ERC 检查规则" ),
                      _( "ERC 检查级别与智能引擎" ),
                      _( "智能电源驱动、芯片间串口反接检测、未连线/悬空脚与重号报错级别" ),
                      wxS( "erc violation severity error warning power pin uart pwr_flag 违规 级别 错误 警告 电源 冲突 串口 反接" ),
                      { _( "Violation Severity" ), wxS( "Violation Severity" ), wxS( "severities" ) } );

    m_pinMapPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                m_pinMapPanel = new PANEL_SETUP_PINMAP( aParent, m_frame );
                return m_pinMapPanel;
            }, _( "Pin Conflicts Map" ) );
    registerPageMeta( m_pinMapPage, 1, wxS( "pin_map" ), _( "ERC 检查规则" ),
                      _( "引脚冲突矩阵与电路图解" ),
                      _( "输入/输出/电源引脚互连检查矩阵、交互十字准星与实时电路图解" ),
                      wxS( "pin conflicts map matrix input output power 引脚 冲突 矩阵 电源 图解" ),
                      { _( "Pin Conflicts Map" ), wxS( "Pin Conflicts Map" ), wxS( "pin_map" ) } );

    // =========================================================================
    // 2. 网络分类与目标阻抗
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "网络对与变量" ) );

    m_netclassesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                SCHEMATIC& schematic = m_frame->Schematic();
                return new PANEL_SETUP_NETCLASSES( aParent, m_frame,
                                                   m_frame->Prj().GetProjectFile().NetSettings(),
                                                   schematic.GetNetClassAssignmentCandidates(), true );
            }, _( "Net Classes" ) );
    registerPageMeta( m_netclassesPage, 2, wxS( "netclasses" ), _( "网络对与变量" ),
                      _( "网络对与目标阻抗" ),
                      _( "配置网络类颜色、线型与目标阻抗" ),
                      wxS( "netclass net class wire color bus impedance 网络类 线型 配色 正则 目标阻抗 差分" ),
                      { _( "Net Classes" ), wxS( "Net Classes" ), wxS( "netclasses" ) } );

    m_busesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_SETUP_BUSES( aParent, m_frame );
            }, _( "Bus Alias Definitions" ) );
    registerPageMeta( m_busesPage, 2, wxS( "buses" ), _( "网络分类与目标阻抗" ),
                      _( "总线简写分组" ),
                      _( "定义常用信号总线的简写名称，方便多页原理图整组展开连接" ),
                      wxS( "bus alias definitions group signal 总线 别名 成员" ),
                      { _( "Bus Alias Definitions" ), wxS( "Bus Alias Definitions" ), wxS( "buses" ) } );

    m_textVarsPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_TEXT_VARIABLES( aParent, &Prj() );
            }, _( "Text Variables" ) );
    registerPageMeta( m_textVarsPage, 2, wxS( "text_vars" ), _( "网络分类与目标阻抗" ),
                      _( "工程全局文本变量" ),
                      _( "定义供原理图标题栏、文本标签及字段引用的 `${VAR}` 全局工程变量" ),
                      wxS( "text variables project revision version 变量 版本" ),
                      { _( "Text Variables" ), wxS( "Text Variables" ), wxS( "text_vars" ) } );

    // =========================================================================
    // 3. 图纸内嵌资源
    // =========================================================================
    m_groupHeaderPages.push_back( m_treebook->GetPageCount() );
    m_treebook->AddPage( new wxPanel( GetTreebook() ), _( "图纸内嵌资源" ) );

    m_embeddedFilesPage = m_treebook->GetPageCount();
    m_treebook->AddLazySubPage(
            [this]( wxWindow* aParent ) -> wxWindow*
            {
                return new PANEL_EMBEDDED_FILES( aParent, &m_frame->Schematic(), NO_MARGINS );
            }, _( "Embedded Files" ) );
    registerPageMeta( m_embeddedFilesPage, 3, wxS( "embedded_files" ), _( "图纸内嵌资源" ),
                      _( "内嵌字体与附件资源" ),
                      _( "管理直接嵌入保存于 `.kicad_sch` 工程文件中的字体与外部附件" ),
                      wxS( "embedded files fonts attachments 内嵌 字体 附件" ),
                      { _( "Embedded Files" ), wxS( "Embedded Files" ), wxS( "embedded_files" ) } );

    SetEvtHandlerEnabled( true );

    finishDialogSettings();
    buildMacSchematicShell();
    applyShellTheme();

    if( Prj().IsReadOnly() )
    {
        m_infoBar->ShowMessage( _( "工程只读或缺失，当前设置仅支持浏览，无法保存。" ),
                                wxICON_WARNING );
    }
}


void DIALOG_SCHEMATIC_SETUP::buildMacSchematicShell()
{
    wxSizer*    mainSizer     = GetSizer();
    WX_PANEL*   treebookPanel = getTreebookPanel();
    wxBoxSizer* treeSizer     = getTreebookSizer();

    if( !mainSizer || !treebookPanel || !treeSizer )
        return;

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

    m_headerPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* hdrOuter = new wxBoxSizer( wxVERTICAL );
    m_headerPanel->SetSizer( hdrOuter );

    wxBoxSizer* topRow   = new wxBoxSizer( wxHORIZONTAL );
    wxBoxSizer* titleCol = new wxBoxSizer( wxVERTICAL );

    m_headerCatText = new wxStaticText( m_headerPanel, wxID_ANY, _( "图纸与编号" ) );
    LixteenSetWindowFontRole( m_headerCatText, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD );
    titleCol->Add( m_headerCatText, 0, wxBOTTOM, FromDIP( 2 ) );

    wxBoxSizer* titleDescRow = new wxBoxSizer( wxHORIZONTAL );
    m_headerTitleText = new wxStaticText( m_headerPanel, wxID_ANY, _( "图纸样式、栅格与线宽规范" ) );
    LixteenSetWindowFontRole( m_headerTitleText, LIXTEEN_FONT_ROLE::DIALOG_TITLE, wxFONTWEIGHT_BOLD );
    titleDescRow->Add( m_headerTitleText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_headerDescText = new wxStaticText( m_headerPanel, wxID_ANY,
                                         _( "配置原理图默认连线宽度、引脚符号尺寸、网络标号字体大小与虚线样式" ) );
    LixteenSetWindowFontRole( m_headerDescText, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    titleDescRow->Add( m_headerDescText, 1, wxALIGN_CENTER_VERTICAL );
    titleCol->Add( titleDescRow, 0, wxEXPAND );

    topRow->Add( titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_summaryBadgePanel = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxBORDER_NONE );
    wxBoxSizer* badgeSizer = new wxBoxSizer( wxHORIZONTAL );
    m_summaryBadgeText = new wxStaticText( m_summaryBadgePanel, wxID_ANY, wxEmptyString );
    LixteenSetWindowFontRole( m_summaryBadgeText, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD );
    badgeSizer->Add( m_summaryBadgeText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM,
                     FromDIP( 6 ) );
    m_summaryBadgePanel->SetSizer( badgeSizer );
    topRow->Add( m_summaryBadgePanel, 0, wxALIGN_CENTER_VERTICAL );

    hdrOuter->Add( topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    // Sleek Guided ERC preset bar (Pixel-aligned Sequoia Height)
    const int ctrlH = FromDIP( std::clamp( LixteenScaleUiDip( 30 ), 26, 44 ) );

    m_presetStripPanel = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* presetRow = new wxBoxSizer( wxHORIZONTAL );

    wxStaticText* presetLabel = new wxStaticText( m_presetStripPanel, wxID_ANY, _( "电气检查预设" ) );
    LixteenSetWindowFontRole( presetLabel, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    presetRow->Add( presetLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    wxArrayString ercChoices;
    for( int i = 0; i < 4; ++i )
        ercChoices.Add( wxString::FromUTF8( kErcPresets[i].name ) );

    m_ercPresetChoice = new wxChoice( m_presetStripPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, ercChoices );
    LixteenSetWindowFontRole( m_ercPresetChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    int maxErcW = 0;
    for( const wxString& s : ercChoices )
        maxErcW = std::max( maxErcW, m_ercPresetChoice->GetTextExtent( s ).x );
    m_ercPresetChoice->SetMinSize( wxSize( std::max( FromDIP( LixteenScaleUiDip( 220 ) ), maxErcW + FromDIP( 44 ) ), ctrlH ) );
    m_ercPresetChoice->SetSelection( 0 );
    m_ercPresetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_ercPresetDescText && m_ercPresetChoice )
        {
            const int idx = std::clamp( m_ercPresetChoice->GetSelection(), 0, 3 );
            m_ercPresetDescText->SetLabel( wxString::FromUTF8( kErcPresets[idx].desc ) );
            if( m_presetStripPanel )
                m_presetStripPanel->Layout();
        }
    } );
    presetRow->Add( m_ercPresetChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_applyErcPresetBtn = new wxButton( m_presetStripPanel, wxID_ANY, _( "一键应用" ),
                                        wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_applyErcPresetBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    const int applyErcW = std::max( FromDIP( LixteenScaleUiDip( 88 ) ),
                                    m_applyErcPresetBtn->GetTextExtent( _( "一键应用" ) ).x + FromDIP( 26 ) );
    m_applyErcPresetBtn->SetMinSize( wxSize( applyErcW, ctrlH ) );
    m_applyErcPresetBtn->SetToolTip( _( "一键应用所选 ERC 检查策略" ) );
    m_applyErcPresetBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        if( m_ercPresetChoice )
            ApplyBuiltInErcPreset( std::clamp( m_ercPresetChoice->GetSelection(), 0, 3 ) );
    } );
    presetRow->Add( m_applyErcPresetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_ercPresetDescText = new wxStaticText( m_presetStripPanel, wxID_ANY,
                                            wxString::FromUTF8( kErcPresets[0].desc ),
                                            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    LixteenSetWindowFontRole( m_ercPresetDescText, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_ercPresetDescText->SetName( wxS( "LixteenMacMuted" ) );
    presetRow->Add( m_ercPresetDescText, 1, wxALIGN_CENTER_VERTICAL );

    m_presetStripPanel->SetSizer( presetRow );
    hdrOuter->Add( m_presetStripPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );

    wxPanel* headerRule = new wxPanel( m_headerPanel, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ),
                                       wxBORDER_NONE );
    headerRule->SetName( wxS( "LixteenHairline" ) );
    hdrOuter->Add( headerRule, 0, wxEXPAND );

    mainSizer->Insert( 1, m_headerPanel, 0, wxEXPAND, 0 );

    treeSizer->Detach( m_treebook );
    treeSizer->SetOrientation( wxHORIZONTAL );

    const int sidebarW = FromDIP( std::clamp( LixteenScaleUiDip( 244 ), 224, 320 ) );
    m_sidebarPane = new wxPanel( treebookPanel, wxID_ANY, wxDefaultPosition,
                                 wxSize( sidebarW, -1 ), wxBORDER_NONE );
    m_sidebarPane->SetMinSize( wxSize( sidebarW, -1 ) );
    wxBoxSizer* sideSizer = new wxBoxSizer( wxVERTICAL );

    m_sidebarSearch = new wxTextCtrl( m_sidebarPane, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                      wxSize( -1, ctrlH ), wxTE_PROCESS_ENTER );
    LixteenSetWindowFontRole( m_sidebarSearch, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_sidebarSearch->SetMinSize( wxSize( -1, ctrlH ) );
    m_sidebarSearch->SetHint( _( "搜索原理图设置或关键词..." ) );
    m_sidebarSearch->Bind( wxEVT_TEXT, &DIALOG_SCHEMATIC_SETUP::onSidebarSearchChanged, this );
    sideSizer->Add( m_sidebarSearch, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    m_sidebarCanvas = new SIDEBAR_CANVAS( m_sidebarPane, this );
    sideSizer->Add( m_sidebarCanvas, 1, wxEXPAND );
    m_sidebarPane->SetSizer( sideSizer );

    m_sidebarDivider = new wxPanel( treebookPanel, wxID_ANY, wxDefaultPosition, wxSize( 1, -1 ), wxBORDER_NONE );
    m_sidebarDivider->SetName( wxS( "LixteenHairline" ) );

    treeSizer->Add( m_sidebarPane, 0, wxEXPAND );
    treeSizer->Add( m_sidebarDivider, 0, wxEXPAND );
    treeSizer->Add( m_treebook, 1, wxEXPAND | wxALL, FromDIP( 6 ) );

    if( wxWindow* okBtn = FindWindowById( wxID_OK, this ) )
        okBtn->SetLabel( _( "应用并保存原理图设置" ) );
    if( wxWindow* cancelBtn = FindWindowById( wxID_CANCEL, this ) )
        cancelBtn->SetLabel( _( "取消" ) );

    m_sidebarCanvas->RebuildRows();
    refreshSummaryBadge();
}


void DIALOG_SCHEMATIC_SETUP::registerPageMeta( size_t aTreebookIdx, size_t aCategoryIdx, const wxString& aKey,
                                               const wxString& aCategoryTitle, const wxString& aTitle,
                                               const wxString& aSubtitle, const wxString& aKeywords,
                                               std::vector<wxString> aAliases )
{
    SCH_PAGE_META meta;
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


bool DIALOG_SCHEMATIC_SETUP::isGroupHeaderPage( size_t aTreebookIdx ) const
{
    return std::find( m_groupHeaderPages.begin(), m_groupHeaderPages.end(), aTreebookIdx )
           != m_groupHeaderPages.end();
}


int DIALOG_SCHEMATIC_SETUP::resolvePageAliasIndex( const wxString& aPageOrAlias ) const
{
    if( aPageOrAlias.IsEmpty() )
        return static_cast<int>( m_formattingPage );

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


void DIALOG_SCHEMATIC_SETUP::SetInitialPage( const wxString& aPage, const wxString& aParentPage )
{
    m_requestedInitialPage = aPage;
    int idx = resolvePageAliasIndex( aPage );

    if( idx != wxNOT_FOUND )
        PAGED_DIALOG::SetInitialPage( m_treebook->GetPageText( static_cast<size_t>( idx ) ), wxEmptyString );
    else
        PAGED_DIALOG::SetInitialPage( aPage, aParentPage );
}


bool DIALOG_SCHEMATIC_SETUP::TransferDataToWindow()
{
    if( m_requestedInitialPage.IsEmpty() )
        PAGED_DIALOG::SetInitialPage( m_treebook->GetPageText( m_formattingPage ), wxEmptyString );

    if( !PAGED_DIALOG::TransferDataToWindow() )
        return false;

    int sel = m_treebook->GetSelection();

    if( sel == wxNOT_FOUND || isGroupHeaderPage( static_cast<size_t>( sel ) ) )
    {
        m_treebook->SetSelection( m_formattingPage );
        sel = static_cast<int>( m_formattingPage );
    }

    applyShellTheme();

    if( sel != wxNOT_FOUND )
    {
        wxWindow* page = m_treebook->ResolvePage( static_cast<size_t>( sel ) );
        applyThemeToResolvedPage( page );
        syncHeaderAndSidebar( static_cast<size_t>( sel ) );
        m_currentPage = static_cast<size_t>( sel );
    }

    refreshSummaryBadge();
    Layout();
    return true;
}


void DIALOG_SCHEMATIC_SETUP::syncHeaderAndSidebar( size_t aTreebookIdx )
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


void DIALOG_SCHEMATIC_SETUP::refreshSummaryBadge()
{
    if( !m_summaryBadgeText || !m_frame )
        return;

    size_t sheetCount = 1;
    sheetCount = std::max<size_t>( 1, m_frame->Schematic().BuildSheetListSortedByPageNumbers().size() );

    size_t ncCount = 1;
    if( !m_frame->Prj().IsNullProject() )
    {
        if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
            ncCount = 1 + ns->GetNetclasses().size();
    }

    m_summaryBadgeText->SetLabel(
            wxString::Format( _( "原理图专属设置  |  图纸 %zu 页  |  网络类 %zu 个" ), sheetCount, ncCount ) );

    if( m_headerPanel )
        m_headerPanel->Layout();
}


void DIALOG_SCHEMATIC_SETUP::applyShellTheme()
{
    const bool            dark = IsAppDarkTheme();
    const SchThemePalette pal  = GetSchPalette( dark );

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
        m_summaryBadgePanel->SetBackgroundColour( pal.accentSoftBg );
    if( m_summaryBadgeText )
        m_summaryBadgeText->SetForegroundColour( pal.accentSoftFg );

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

    styleBtn( m_auxiliaryButton );
    styleBtn( m_resetButton );
    styleBtn( m_applyErcPresetBtn );
    if( m_ercPresetChoice )
    {
        m_ercPresetChoice->SetBackgroundColour( pal.inputBg );
        m_ercPresetChoice->SetForegroundColour( pal.textPrimary );
        ApplyMswControlTheme( m_ercPresetChoice, dark );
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


void DIALOG_SCHEMATIC_SETUP::applyThemeToResolvedPage( wxWindow* aPage )
{
    if( !aPage )
        return;

    const bool            dark = IsAppDarkTheme();
    const SchThemePalette pal  = GetSchPalette( dark );

    if( auto* sev = dynamic_cast<PANEL_SETUP_SEVERITIES*>( aPage ) )
    {
        sev->ApplyThemeColors( dark );
        return;
    }

    if( auto* pm = dynamic_cast<PANEL_SETUP_PINMAP*>( aPage ) )
    {
        pm->ApplyThemeColors( dark );
        return;
    }

    if( m_severitiesPanel && ( aPage == m_severitiesPanel->GetParent() ) )
    {
        LixteenApplyRecursiveDialogTheme( aPage, false );
        m_severitiesPanel->ApplyThemeColors( dark );
        if( m_ercGuideCanvas )
            m_ercGuideCanvas->Refresh( false );
        return;
    }

    if( auto* nc = dynamic_cast<PANEL_SETUP_NETCLASSES*>( aPage ) )
        nc->ApplyThemeColors( dark );

    std::function<void( wxWindow*, const wxColour& )> walk =
            [&]( wxWindow* aWin, const wxColour& aContainerBg )
            {
                if( !aWin )
                    return;

                const wxString name = aWin->GetName();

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
                         || dynamic_cast<wxSpinCtrl*>( aWin ) || dynamic_cast<wxSpinCtrlDouble*>( aWin )
                         || dynamic_cast<wxChoice*>( aWin ) )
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
                    btn->SetBackgroundColour( pal.capsuleBg );
                    btn->SetForegroundColour( pal.textPrimary );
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
                else if( WX_GRID* grid = dynamic_cast<WX_GRID*>( aWin ) )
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
                    ApplyMswControlTheme( rpt, dark );
                    return;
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


void DIALOG_SCHEMATIC_SETUP::onPageChanged( wxBookCtrlEvent& aEvent )
{
    PAGED_DIALOG::onPageChanged( aEvent );

    const int rawPage = aEvent.GetSelection();
    if( rawPage == wxNOT_FOUND )
        return;

    const size_t page     = static_cast<size_t>( rawPage );
    wxWindow*    resolved = m_treebook->ResolvePage( page );

    if( resolved )
        applyThemeToResolvedPage( resolved );

    if( Prj().IsReadOnly() && resolved )
        KIUI::Disable( m_treebook->GetPage( page ) );

    syncHeaderAndSidebar( page );
    refreshSummaryBadge();
    m_currentPage = page;
}


void DIALOG_SCHEMATIC_SETUP::NotifySidebarItemClicked( size_t aTreebookIdx )
{
    if( aTreebookIdx >= m_treebook->GetPageCount() || isGroupHeaderPage( aTreebookIdx ) )
        return;

    const int cur = m_treebook->GetSelection();
    if( cur == static_cast<int>( aTreebookIdx ) )
        return;

    if( cur != wxNOT_FOUND )
    {
        if( wxWindow* page = m_treebook->GetPage( static_cast<size_t>( cur ) ) )
        {
            if( !page->Validate() || !page->TransferDataFromWindow() )
                return;
        }
    }

    m_treebook->SetSelection( aTreebookIdx );
}


void DIALOG_SCHEMATIC_SETUP::onSidebarSearchChanged( wxCommandEvent& )
{
    if( m_sidebarCanvas && m_sidebarSearch )
        m_sidebarCanvas->SetFilterQuery( m_sidebarSearch->GetValue() );
}


size_t DIALOG_SCHEMATIC_SETUP::GetSetupCategoryCount() const
{
    return m_groupHeaderPages.size();
}


size_t DIALOG_SCHEMATIC_SETUP::GetSetupLeafPageCount() const
{
    return m_pageMetas.size();
}


bool DIALOG_SCHEMATIC_SETUP::SelectSetupPageByKey( const wxString& aKey )
{
    int idx = resolvePageAliasIndex( aKey );
    if( idx == wxNOT_FOUND )
        return false;

    NotifySidebarItemClicked( static_cast<size_t>( idx ) );
    return m_treebook->GetSelection() == idx;
}


wxString DIALOG_SCHEMATIC_SETUP::GetActiveSetupPageKey() const
{
    const int sel = m_treebook->GetSelection();
    for( const auto& m : m_pageMetas )
    {
        if( static_cast<int>( m.treebookIndex ) == sel )
            return m.key;
    }
    return wxEmptyString;
}


void DIALOG_SCHEMATIC_SETUP::FilterSidebar( const wxString& aQuery )
{
    if( m_sidebarSearch )
        m_sidebarSearch->ChangeValue( aQuery );
    if( m_sidebarCanvas )
        m_sidebarCanvas->SetFilterQuery( aQuery );
}


size_t DIALOG_SCHEMATIC_SETUP::GetVisibleSidebarItemCount() const
{
    return m_sidebarCanvas ? m_sidebarCanvas->GetVisibleLeafCount() : 0;
}


bool DIALOG_SCHEMATIC_SETUP::HasVisibleLegacyTreeCtrl() const
{
    wxTreeCtrl* tc = m_treebook ? m_treebook->GetTreeCtrl() : nullptr;
    return tc && tc->IsShownOnScreen();
}


bool DIALOG_SCHEMATIC_SETUP::CheckVisibleButtonsNoClipping( wxString* aOutFirstClipped ) const
{
    bool ok = true;
    std::function<void( const wxWindow* )> scan = [&]( const wxWindow* w )
    {
        if( !w || !w->IsShownOnScreen() )
            return;
        if( const auto* btn = dynamic_cast<const wxButton*>( w ) )
        {
            const wxString lbl = btn->GetLabelText();
            if( !lbl.IsEmpty() )
            {
                const int tw = btn->GetTextExtent( lbl ).x;
                const int bw = btn->GetSize().x;
                if( bw > 0 && bw + 2 < tw + btn->FromDIP( 10 ) )
                {
                    if( ok && aOutFirstClipped )
                        *aOutFirstClipped = wxString::Format( wxS( "%s (w=%d, text=%d)" ), lbl, bw, tw );
                    ok = false;
                }
            }
        }
        for( const wxWindow* ch : w->GetChildren() )
            scan( ch );
    };
    scan( this );
    return ok;
}


bool DIALOG_SCHEMATIC_SETUP::ApplyBuiltInErcPreset( int aPresetIdx )
{
    if( aPresetIdx < 0 || aPresetIdx > 3 || !m_frame )
        return false;

    ERC_SETTINGS& erc = m_frame->Schematic().ErcSettings();
    ERC_SETTINGS  defaults( nullptr, "" );
    std::map<int, SEVERITY> target = defaults.m_ERCSeverities;

    if( aPresetIdx == 0 )
    {
        // Standard balanced hardware review
        erc.m_AutoDrivePowerPorts   = true;
        erc.m_PassThruPowerPassives = true;
        erc.m_CheckUartIcReversal   = true;
        target[ERCE_SINGLE_GLOBAL_LABEL] = RPT_SEVERITY_WARNING;
        target[ERCE_FOUR_WAY_JUNCTION]   = RPT_SEVERITY_IGNORE;
    }
    else if( aPresetIdx == 1 )
    {
        // Strict production signoff (keep 4-way junction ignored)
        erc.m_AutoDrivePowerPorts   = true;
        erc.m_PassThruPowerPassives = true;
        erc.m_CheckUartIcReversal   = true;
        const int strictCodes[] = {
            ERCE_PIN_NOT_CONNECTED, ERCE_PIN_NOT_DRIVEN, ERCE_POWERPIN_NOT_DRIVEN,
            ERCE_HIERACHICAL_LABEL, ERCE_SIMILAR_LABELS, ERCE_SIMILAR_POWER,
            ERCE_SIMILAR_LABEL_AND_POWER, ERCE_DIFFERENT_UNIT_NET, ERCE_DRIVER_CONFLICT,
            ERCE_BUS_ENTRY_CONFLICT, ERCE_GROUND_PIN_NOT_GROUND, ERCE_ENDPOINT_OFF_GRID,
            ERCE_SINGLE_GLOBAL_LABEL
        };
        for( int code : strictCodes )
            target[code] = RPT_SEVERITY_ERROR;
        target[ERCE_FOUR_WAY_JUNCTION] = RPT_SEVERITY_IGNORE;
    }
    else if( aPresetIdx == 2 )
    {
        // External project import compatibility
        erc.m_AutoDrivePowerPorts   = true;
        erc.m_PassThruPowerPassives = true;
        erc.m_CheckUartIcReversal   = true;
        target[ERCE_LIB_SYMBOL_ISSUES]     = RPT_SEVERITY_IGNORE;
        target[ERCE_LIB_SYMBOL_MISMATCH]   = RPT_SEVERITY_IGNORE;
        target[ERCE_FOOTPRINT_FILTERS]     = RPT_SEVERITY_IGNORE;
        target[ERCE_ENDPOINT_OFF_GRID]     = RPT_SEVERITY_IGNORE;
        target[ERCE_SIMILAR_POWER]         = RPT_SEVERITY_IGNORE;
        target[ERCE_FOUR_WAY_JUNCTION]     = RPT_SEVERITY_IGNORE;
        target[ERCE_FIELD_NAME_WHITESPACE] = RPT_SEVERITY_IGNORE;
        target[ERCE_SINGLE_GLOBAL_LABEL]   = RPT_SEVERITY_WARNING;
        target[ERCE_PIN_NOT_CONNECTED]     = RPT_SEVERITY_ERROR;
        target[ERCE_DUPLICATE_REFERENCE]   = RPT_SEVERITY_ERROR;
    }
    else if( aPresetIdx == 3 )
    {
        // Early schematic draft
        erc.m_AutoDrivePowerPorts   = true;
        erc.m_PassThruPowerPassives = true;
        erc.m_CheckUartIcReversal   = false;
        target[ERCE_PIN_NOT_CONNECTED]     = RPT_SEVERITY_WARNING;
        target[ERCE_ENDPOINT_OFF_GRID]     = RPT_SEVERITY_WARNING;
        target[ERCE_LIB_SYMBOL_ISSUES]     = RPT_SEVERITY_WARNING;
        target[ERCE_LIB_SYMBOL_MISMATCH]   = RPT_SEVERITY_WARNING;
        target[ERCE_FOOTPRINT_LINK_ISSUES] = RPT_SEVERITY_IGNORE;
        target[ERCE_SIMILAR_LABELS]        = RPT_SEVERITY_IGNORE;
        target[ERCE_FOUR_WAY_JUNCTION]     = RPT_SEVERITY_IGNORE;
        target[ERCE_UNANNOTATED]           = RPT_SEVERITY_WARNING;
        target[ERCE_FIELD_NAME_WHITESPACE] = RPT_SEVERITY_IGNORE;
    }

    (void)m_treebook->ResolvePage( m_severitiesPage );
    if( m_severitiesPanel )
    {
        m_severitiesPanel->ImportSettingsFrom( target );
        applyThemeToResolvedPage( m_treebook->ResolvePage( m_severitiesPage ) );
    }
    if( m_cbAutoPowerDrive )
        m_cbAutoPowerDrive->SetValue( erc.m_AutoDrivePowerPorts );
    if( m_cbPassThruPassives )
        m_cbPassThruPassives->SetValue( erc.m_PassThruPowerPassives );
    if( m_cbUartIcReversal )
        m_cbUartIcReversal->SetValue( erc.m_CheckUartIcReversal );
    if( auto* guide = dynamic_cast<ErcGuideDiagramPanel*>( m_ercGuideCanvas ) )
        guide->SetFlags( erc.m_AutoDrivePowerPorts, erc.m_PassThruPowerPassives, erc.m_CheckUartIcReversal );

    if( aPresetIdx == 2 )
    {
        (void)m_treebook->ResolvePage( m_pinMapPage );
        if( m_pinMapPanel )
            m_pinMapPanel->ApplyPinMapPreset( 1 );
    }

    refreshSummaryBadge();

    if( m_infoBar )
    {
        m_infoBar->ShowMessageFor(
                wxString::Format( _( "已应用原理图 ERC 策略「%s」。点击「应用并保存原理图设置」即可生效。" ),
                                  wxString::FromUTF8( kErcPresets[aPresetIdx].name ) ),
                5000, wxICON_INFORMATION );
    }
    if( m_ercPresetChoice )
        m_ercPresetChoice->SetSelection( aPresetIdx );
    if( m_ercPresetDescText )
        m_ercPresetDescText->SetLabel( wxString::FromUTF8( kErcPresets[aPresetIdx].desc ) );

    return true;
}


void DIALOG_SCHEMATIC_SETUP::onAuxiliaryAction( wxCommandEvent& event )
{
    DIALOG_SCH_IMPORT_SETTINGS importDlg( this, m_frame );

    if( importDlg.ShowModal() == wxID_CANCEL )
        return;

    wxFileName projectFn( importDlg.GetFilePath() );
    bool       alreadyLoaded = false;

    if( m_frame->GetSettingsManager()->GetProject( projectFn.GetFullPath() ) )
    {
        alreadyLoaded = true;
    }
    else if( !m_frame->GetSettingsManager()->LoadProject( projectFn.GetFullPath(), false ) )
    {
        wxString msg = wxString::Format( _( "Error importing settings from project:\n"
                                            "Project file %s could not be loaded." ),
                                         projectFn.GetFullPath() );
        DisplayErrorMessage( this, msg );

        return;
    }

    PROJECT*      otherPrj = m_frame->GetSettingsManager()->GetProject( projectFn.GetFullPath() );
    SCHEMATIC     otherSch( otherPrj );
    PROJECT_FILE& file = otherPrj->GetProjectFile();

    wxASSERT( file.m_SchematicSettings );

    file.m_SchematicSettings->LoadFromFile();

    if( importDlg.m_FormattingOpt->GetValue() )
    {
        static_cast<PANEL_SETUP_FORMATTING*>( m_treebook->ResolvePage( m_formattingPage ) )
                ->ImportSettingsFrom( *file.m_SchematicSettings );
    }

    if( importDlg.m_FieldNameTemplatesOpt->GetValue() )
    {
        static_cast<PANEL_TEMPLATE_FIELDNAMES*>( m_treebook->ResolvePage( m_fieldNameTemplatesPage ) )
                ->ImportSettingsFrom( &otherSch.Settings().m_TemplateFieldNames );
    }

    if( importDlg.m_PinMapOpt->GetValue() )
    {
        static_cast<PANEL_SETUP_PINMAP*>( m_treebook->ResolvePage( m_pinMapPage ) )
                ->ImportSettingsFrom( file.m_ErcSettings->m_PinMap );
    }

    if( importDlg.m_SeveritiesOpt->GetValue() )
    {
        (void)m_treebook->ResolvePage( m_severitiesPage );
        if( m_severitiesPanel )
            m_severitiesPanel->ImportSettingsFrom( file.m_ErcSettings->m_ERCSeverities );
    }

    if( importDlg.m_NetClassesOpt->GetValue() )
    {
        static_cast<PANEL_SETUP_NETCLASSES*>( m_treebook->ResolvePage( m_netclassesPage ) )
                ->ImportSettingsFrom( file.m_NetSettings );
    }

    if( importDlg.m_BomPresetsOpt->GetValue() )
    {
        static_cast<PANEL_BOM_PRESETS*>( m_treebook->ResolvePage( m_bomPresetsPage ) )
                ->ImportBomPresetsFrom( *file.m_SchematicSettings );
    }

    if( importDlg.m_BomFmtPresetsOpt->GetValue() )
    {
        static_cast<PANEL_BOM_PRESETS*>( m_treebook->ResolvePage( m_bomPresetsPage ) )
                ->ImportBomFmtPresetsFrom( *file.m_SchematicSettings );
    }

    if( importDlg.m_annotationOpt->GetValue() )
    {
        static_cast<PANEL_EESCHEMA_ANNOTATION_OPTIONS*>( m_treebook->ResolvePage( m_annotationPage ) )
                ->ImportSettingsFrom( *file.m_SchematicSettings );
    }

    if( importDlg.m_BusAliasesOpt->GetValue() )
    {
        static_cast<PANEL_SETUP_BUSES*>( m_treebook->ResolvePage( m_busesPage ) )
                ->ImportSettingsFrom( file.m_BusAliases );
    }

    if( importDlg.m_TextVarsOpt->GetValue() )
    {
        static_cast<PANEL_TEXT_VARIABLES*>( m_treebook->ResolvePage( m_textVarsPage ) )
                ->ImportSettingsFrom( otherPrj );
    }

    if( !alreadyLoaded )
        m_frame->GetSettingsManager()->UnloadProject( otherPrj, false );

    refreshSummaryBadge();
    applyThemeToResolvedPage( m_treebook->ResolvePage( static_cast<size_t>( m_treebook->GetSelection() ) ) );
}
