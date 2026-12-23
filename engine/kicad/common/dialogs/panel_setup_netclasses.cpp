/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2004-2009 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2009 Dick Hollenbeck, dick@softplc.com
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

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <wx/wupdlock.h>
#include <pgm_base.h>
#include <eda_draw_frame.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen/pcb/drc_rule_studio.h>
#include <lixteen/pcb/rigid_flex_model.h>
#include <bitmaps.h>
#include <netclass.h>
#include <gal/painter.h>
#include <grid_tricks.h>
#include <dialogs/panel_setup_netclasses.h>
#include <tool/tool_manager.h>
#include <pcb_painter.h>
#include <board_design_settings.h>
#include <string_utils.h>
#include <view/view.h>
#include <widgets/grid_color_swatch_helpers.h>
#include <widgets/grid_icon_text_helpers.h>
#include <widgets/grid_text_helpers.h>
#include <widgets/wx_html_report_box.h>
#include <widgets/wx_panel.h>
#include <widgets/std_bitmap_button.h>
#include <project.h>
#include <project/net_settings.h>
#include <settings/common_settings.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/textctrl.h>
#include <confirm.h>
#include <memory>

namespace
{
class ImpedanceCrossSectionPanel : public wxPanel
{
public:
    struct State
    {
        int      mode         = 0;     // 0=off, 1=single-ended, 2=differential
        bool     isStripline  = false;
        bool     isCoplanar   = false;
        double   targetOhms   = 90.0;
        double   actualOhms   = 0.0;
        double   widthMm      = 0.15;
        double   gapMm        = 0.15;
        double   dielectricMm = 0.20;
        double   er           = 4.5;
        bool     imperial     = false;
        wxString layerName;
        wxString netclassName;
    };

    ImpedanceCrossSectionPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition,
                     wxSize( aParent->FromDIP( 268 ), aParent->FromDIP( 134 ) ),
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenImpDiagram" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 256 ), FromDIP( 134 ) ) );
        Bind( wxEVT_PAINT, &ImpedanceCrossSectionPanel::onPaint, this );
    }

    void SetState( const State& aState )
    {
        m_st = aState;
        Refresh();
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc ) return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        const wxColour boxBg  = pal.surfaceBg;
        const wxColour fr4Col = pal.dark ? wxColour( 34, 72, 52 ) : wxColour( 202, 234, 214 );
        const wxColour gndCol = pal.dark ? wxColour( 186, 146, 52 ) : wxColour( 206, 152, 34 );
        const wxColour cuCol  = pal.dark ? wxColour( 236, 98, 76 ) : wxColour( 212, 70, 52 );
        const wxColour cuCol2 = pal.dark ? wxColour( 76, 162, 246 ) : wxColour( 37, 99, 235 );

        gc->SetBrush( wxBrush( boxBg ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 8 ) );

        wxFont hdrF = GetFont();
        hdrF.SetPointSize( 8 );
        hdrF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont dimF = GetFont();
        dimF.SetPointSize( 8 );

        auto fmtLen = [&]( double mm ) -> wxString
        {
            return m_st.imperial ? wxString::Format( wxS( "%.1fmil" ), mm / 0.0254 )
                                 : wxString::Format( wxS( "%.2fmm" ), mm );
        };

        auto drawArrowH = [&]( double x1, double x2, double y, const wxColour& col )
        {
            gc->SetPen( wxPen( col, 1.3 ) );
            gc->StrokeLine( x1, y, x2, y );
            const double a = FromDIP( 3 );
            gc->StrokeLine( x1, y, x1 + a, y - a * 0.7 );
            gc->StrokeLine( x1, y, x1 + a, y + a * 0.7 );
            gc->StrokeLine( x2, y, x2 - a, y - a * 0.7 );
            gc->StrokeLine( x2, y, x2 - a, y + a * 0.7 );
        };

        wxString title = ( m_st.mode == 2 )
                             ? ( m_st.isStripline ? _( "差分带状线截面 (Zdiff)" ) : _( "差分微带线截面 (Zdiff)" ) )
                             : ( m_st.mode == 1
                                     ? ( m_st.isStripline ? _( "单端带状线截面 (Z0)" ) : _( "单端微带线截面 (Z0)" ) )
                                     : _( "常规走线截面示意图" ) );
        gc->SetFont( hdrF, pal.textPrimary );
        gc->DrawText( title, FromDIP( 8 ), FromDIP( 5 ) );

        if( m_st.mode > 0 )
        {
            const wxString zTxt = ( m_st.actualOhms > 1.0 )
                                      ? wxString::Format( wxS( "%.1fΩ" ), m_st.actualOhms )
                                      : wxString::Format( wxS( "目标 %.0fΩ" ), m_st.targetOhms );
            double zw = 0.0, zh = 0.0;
            gc->SetFont( hdrF, pal.accentBlue );
            gc->GetTextExtent( zTxt, &zw, &zh );
            gc->DrawText( zTxt, sz.x - zw - FromDIP( 8 ), FromDIP( 5 ) );
        }

        const double padX   = FromDIP( 14 );
        const double w      = sz.x - padX * 2.0;
        const double fr4Top = FromDIP( 50 );
        const double fr4H   = FromDIP( 34 );
        const double gndH   = FromDIP( 15 );
        const double trH    = FromDIP( 13 );

        gc->SetBrush( wxBrush( fr4Col ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRectangle( padX, fr4Top, w, fr4H );

        gc->SetBrush( wxBrush( gndCol ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRectangle( padX, fr4Top + fr4H, w, gndH );
        gc->SetFont( dimF, pal.dark ? wxColour( 24, 24, 28 ) : wxColour( 40, 32, 10 ) );
        {
            double gw = 0.0, gh = 0.0;
            const wxString gndLbl = wxS( "GND 参考平面" );
            gc->GetTextExtent( gndLbl, &gw, &gh );
            gc->DrawText( gndLbl, padX + FromDIP( 6 ), fr4Top + fr4H + ( gndH - gh ) * 0.5 );
        }

        if( m_st.isStripline && m_st.mode > 0 )
        {
            gc->SetBrush( wxBrush( gndCol ) );
            gc->DrawRectangle( padX, fr4Top - gndH, w, gndH );
        }

        const double traceY = m_st.isStripline ? ( fr4Top + ( fr4H - trH ) * 0.5 ) : ( fr4Top - trH );

        if( m_st.mode == 2 )
        {
            const double tw = w * 0.19;
            const double sg = w * 0.14;
            const double x1 = padX + ( w - tw * 2.0 - sg ) * 0.5;
            const double x2 = x1 + tw + sg;

            if( m_st.isCoplanar )
            {
                gc->SetBrush( wxBrush( gndCol ) );
                gc->DrawRectangle( padX, traceY, x1 - padX - FromDIP( 10 ), trH );
                gc->DrawRectangle( x2 + tw + FromDIP( 10 ), traceY, ( padX + w ) - ( x2 + tw + FromDIP( 10 ) ), trH );
            }

            gc->SetBrush( wxBrush( cuCol ) );
            gc->DrawRoundedRectangle( x1, traceY, tw, trH, 2.0 );
            gc->SetBrush( wxBrush( cuCol2 ) );
            gc->DrawRoundedRectangle( x2, traceY, tw, trH, 2.0 );

            gc->SetFont( dimF, *wxWHITE );
            gc->DrawText( wxS( "D+" ), x1 + tw * 0.25, traceY - FromDIP( 1 ) );
            gc->DrawText( wxS( "D-" ), x2 + tw * 0.28, traceY - FromDIP( 1 ) );

            const double dimY = traceY - FromDIP( 10 );
            drawArrowH( x1, x1 + tw, dimY, cuCol );
            drawArrowH( x1 + tw, x2, dimY, pal.accentBlue );
            gc->SetFont( dimF, pal.textPrimary );
            gc->DrawText( wxS( "W" ), x1 + tw * 0.35, dimY - FromDIP( 13 ) );
            gc->SetFont( dimF, pal.accentBlue );
            gc->DrawText( wxS( "S" ), x1 + tw + sg * 0.35, dimY - FromDIP( 13 ) );

            if( !m_st.isCoplanar )
            {
                const double guardX = x2 + tw + FromDIP( 4 );
                const double guardEnd = padX + w - FromDIP( 4 );
                if( guardEnd - guardX > FromDIP( 26 ) )
                {
                    drawArrowH( guardX, guardEnd, traceY + trH * 0.5, pal.textSecondary );
                    gc->SetFont( dimF, pal.textSecondary );
                    gc->DrawText( wxS( "≥3W" ), guardX + ( guardEnd - guardX ) * 0.16, traceY - FromDIP( 12 ) );
                }
            }
        }
        else
        {
            const double tw = w * 0.24;
            const double x1 = padX + ( w - tw ) * 0.5;
            gc->SetBrush( wxBrush( cuCol ) );
            gc->DrawRoundedRectangle( x1, traceY, tw, trH, 2.0 );
            gc->SetFont( dimF, *wxWHITE );
            {
                double sw = 0.0, sh = 0.0;
                gc->GetTextExtent( wxS( "SIG" ), &sw, &sh );
                gc->DrawText( wxS( "SIG" ), x1 + ( tw - sw ) * 0.5, traceY + ( trH - sh ) * 0.5 );
            }

            const double dimY = traceY - FromDIP( 8 );
            drawArrowH( x1, x1 + tw, dimY, pal.accentBlue );
            gc->SetFont( dimF, pal.accentBlue );
            gc->DrawText( wxS( "W" ), x1 + tw * 0.42, dimY - FromDIP( 13 ) );

            // Dielectric height H callout on the right side
            const double hx = padX + w - FromDIP( 14 );
            gc->SetPen( wxPen( pal.accentBlue, 1.2 ) );
            gc->StrokeLine( hx, fr4Top + 2.0, hx, fr4Top + fr4H - 2.0 );
            gc->SetFont( dimF, pal.accentBlue );
            gc->DrawText( wxS( "H" ), hx - FromDIP( 12 ), fr4Top + fr4H * 0.25 );
        }

        gc->SetFont( dimF, pal.textSecondary );
        {
            const wxString fr4Lbl = wxString::Format( wxS( "FR4 · H=%s · εr=%.2f" ), fmtLen( m_st.dielectricMm ), m_st.er );
            double fw = 0.0, fh = 0.0;
            gc->GetTextExtent( fr4Lbl, &fw, &fh );
            gc->DrawText( fr4Lbl, padX + FromDIP( 6 ), fr4Top + ( fr4H - fh ) * 0.5 );
        }

        wxString foot;
        if( m_st.mode == 2 )
            foot = wxString::Format( wxS( "W=%s  S=%s  层:%s" ), fmtLen( m_st.widthMm ), fmtLen( m_st.gapMm ), m_st.layerName );
        else if( m_st.mode == 1 )
            foot = wxString::Format( wxS( "W=%s  层:%s" ), fmtLen( m_st.widthMm ), m_st.layerName );
        else
            foot = _( "选择「单端」或「差分」即可按叠构反算线宽" );
        gc->SetFont( dimF, pal.textPrimary );
        gc->DrawText( foot, FromDIP( 8 ), sz.y - FromDIP( 18 ) );
    }

    State m_st;
};

class NetclassStudioCardPanel : public wxPanel
{
public:
    NetclassStudioCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenNcQuickBar" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &NetclassStudioCardPanel::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( pal.cardBg ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 10 ) );
    }
};
} // namespace

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif


// columns of netclasses grid
enum
{
    GRID_NAME = 0,

    GRID_FIRST_PCBNEW,
    GRID_CLEARANCE = GRID_FIRST_PCBNEW,
    GRID_TRACKSIZE,
    GRID_VIASIZE,
    GRID_VIADRILL,
    GRID_uVIASIZE,
    GRID_uVIADRILL,
    GRID_DIFF_PAIR_WIDTH,
    GRID_DIFF_PAIR_GAP,
    GRID_DELAY_PROFILE,
    GRID_PCB_COLOR,

    GRID_FIRST_EESCHEMA,
    GRID_WIREWIDTH = GRID_FIRST_EESCHEMA,
    GRID_BUSWIDTH,
    GRID_SCHEMATIC_COLOR,
    GRID_LINESTYLE,

    GRID_END
};

std::vector<BITMAPS> g_lineStyleIcons;
wxArrayString        g_lineStyleNames;


PANEL_SETUP_NETCLASSES::PANEL_SETUP_NETCLASSES( wxWindow* aParentWindow, EDA_DRAW_FRAME* aFrame,
                                                std::shared_ptr<NET_SETTINGS> aNetSettings,
                                                const std::set<wxString>& aNetNames, bool aIsEEschema ) :
        PANEL_SETUP_NETCLASSES_BASE( aParentWindow ),
        m_frame( aFrame ),
        m_isEEschema( aIsEEschema ),
        m_netSettings( std::move( aNetSettings ) ),
        m_netNames( aNetNames ),
        m_lastCheckedTicker( 0 ),
        m_hoveredCol( -1 ),
        m_lastNetclassGridWidth( -1 ),
        m_sortAsc( false ),
        m_sortCol( 0 )
{
    // Clear and re-load each time.  Language (or darkmode) might have changed.
    g_lineStyleIcons.clear();
    g_lineStyleNames.clear();

    g_lineStyleIcons.push_back( BITMAPS::stroke_none );
    g_lineStyleNames.push_back( _( "<Not defined>" ) );
    g_lineStyleIcons.push_back( BITMAPS::stroke_solid );
    g_lineStyleNames.push_back( _( "Solid" ) );
    g_lineStyleIcons.push_back( BITMAPS::stroke_dash );
    g_lineStyleNames.push_back( _( "Dashed" ) );
    g_lineStyleIcons.push_back( BITMAPS::stroke_dot );
    g_lineStyleNames.push_back( _( "Dotted" ) );
    g_lineStyleIcons.push_back( BITMAPS::stroke_dashdot );
    g_lineStyleNames.push_back( _( "Dash-Dot" ) );
    g_lineStyleIcons.push_back( BITMAPS::stroke_dashdotdot );
    g_lineStyleNames.push_back( _( "Dash-Dot-Dot" ) );

    m_netclassesDirty = true;

    m_schUnitsProvider = std::make_unique<UNITS_PROVIDER>( schIUScale, m_frame->GetUserUnits() );
    m_pcbUnitsProvider = std::make_unique<UNITS_PROVIDER>( pcbIUScale, m_frame->GetUserUnits() );

    m_netclassesPane->SetBorders( true, false, false, false );
    m_membershipPane->SetBorders( true, false, false, false );

    // Prevent Size events from firing before we are ready
    wxWindowUpdateLocker updateLock( this );

    m_netclassGrid->BeginBatch();
    m_netclassGrid->SetRowLabelSize( 0 );
    m_netclassGrid->SetUseNativeColLabels();
    m_assignmentGrid->BeginBatch();
    m_assignmentGrid->SetRowLabelSize( 0 );
    m_assignmentGrid->SetUseNativeColLabels();

    m_splitter->SetMinimumPaneSize( FromDIP( m_splitter->GetMinimumPaneSize() ) );

    wxASSERT( m_netclassGrid->GetNumberCols() == GRID_END );

    // Give generous, clean column widths so Name is never clipped and numbers never collide:
    int const min_best_width = std::max( m_netclassGrid->GetTextExtent( "23.62 mil  " ).x + FromDIP( 12 ),
                                         FromDIP( 78 ) );
    int const clr_best_width = std::max( min_best_width, FromDIP( 84 ) );

    for( int i = 0; i < m_netclassGrid->GetNumberCols(); ++i )
    {
        int const min_width = m_netclassGrid->GetVisibleWidth( i, true, true ) + FromDIP( 8 );

        int weighted_min_best_width = min_best_width;
        if( i == GRID_NAME )
            weighted_min_best_width = FromDIP( 116 );
        else if( i == GRID_LINESTYLE )
            weighted_min_best_width = min_best_width * 3 / 2;
        else if( i == GRID_DELAY_PROFILE )
            weighted_min_best_width = FromDIP( 96 );
        else if( i == GRID_PCB_COLOR || i == GRID_SCHEMATIC_COLOR )
            weighted_min_best_width = FromDIP( 68 );
        else if( i == GRID_CLEARANCE || i == GRID_TRACKSIZE )
            weighted_min_best_width = clr_best_width;

        m_originalColWidths[ i ] = std::max( min_width, weighted_min_best_width );
        m_netclassGrid->SetColSize( i, m_originalColWidths[ i ] );

        if( i >= GRID_FIRST_EESCHEMA )
            m_netclassGrid->SetUnitsProvider( m_schUnitsProvider.get(), i );
        else
            m_netclassGrid->SetUnitsProvider( m_pcbUnitsProvider.get(), i );
    }

    if( m_isEEschema )
        m_netclassGrid->ShowHideColumns( "0 11 12 13 14" );
    else
        m_netclassGrid->ShowHideColumns( "0 1 2 3 4 5 6 7 8 9 10" );

    m_shownColumns = m_netclassGrid->GetShownColumns();

    wxGridCellAttr* attr = new wxGridCellAttr;
    attr->SetRenderer( new GRID_CELL_COLOR_RENDERER( PAGED_DIALOG::GetDialog( this ) ) );
    attr->SetEditor( new GRID_CELL_COLOR_SELECTOR( PAGED_DIALOG::GetDialog( this ), m_netclassGrid ) );
    m_netclassGrid->SetColAttr( GRID_SCHEMATIC_COLOR, attr );

    attr = new wxGridCellAttr;
    attr->SetRenderer( new GRID_CELL_COLOR_RENDERER( PAGED_DIALOG::GetDialog( this ) ) );
    attr->SetEditor( new GRID_CELL_COLOR_SELECTOR( PAGED_DIALOG::GetDialog( this ), m_netclassGrid ) );
    m_netclassGrid->SetColAttr( GRID_PCB_COLOR, attr );

    attr = new wxGridCellAttr;
    attr->SetRenderer( new GRID_CELL_ICON_TEXT_RENDERER( g_lineStyleIcons, g_lineStyleNames ) );
    attr->SetEditor( new GRID_CELL_ICON_TEXT_POPUP( g_lineStyleIcons, g_lineStyleNames ) );
    m_netclassGrid->SetColAttr( GRID_LINESTYLE, attr );

    if( m_isEEschema )
    {
        m_importColorsButton->Hide();
    }
    else
    {
        m_colorDefaultHelpText->SetLabel( _( "Set color to transparent to use layer default color." ) );
        m_colorDefaultHelpText->GetParent()->Layout();
    }

    m_colorDefaultHelpText->SetFont( KIUI::GetInfoFont( this ).Italic() );

    m_netclassGrid->SetAutoEvalCols( { GRID_WIREWIDTH,
                                       GRID_BUSWIDTH,
                                       GRID_CLEARANCE,
                                       GRID_TRACKSIZE,
                                       GRID_VIASIZE,
                                       GRID_VIADRILL,
                                       GRID_uVIASIZE,
                                       GRID_uVIADRILL,
                                       GRID_DIFF_PAIR_WIDTH,
                                       GRID_DIFF_PAIR_GAP } );

    // Be sure the column labels are readable
    m_netclassGrid->EnsureColLabelsVisible();

    m_netclassGrid->PushEventHandler( new GRID_TRICKS( m_netclassGrid ) );
    m_assignmentGrid->PushEventHandler( new GRID_TRICKS( m_assignmentGrid ) );

    m_netclassGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_assignmentGrid->SetSelectionMode( wxGrid::wxGridSelectRows );

    m_addButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_removeButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );

    m_addAssignmentButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_removeAssignmentButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );

    m_moveUpButton->SetBitmap( KiBitmapBundle( BITMAPS::small_up ) );
    m_moveDownButton->SetBitmap( KiBitmapBundle( BITMAPS::small_down ) );

    // wxFormBuilder doesn't include this event...
    m_netclassGrid->Connect( wxEVT_GRID_CELL_CHANGING,
                             wxGridEventHandler( PANEL_SETUP_NETCLASSES::OnNetclassGridCellChanging ),
                             nullptr, this );

    // Handle tooltips for grid
    m_netclassGrid->GetGridColLabelWindow()->Bind( wxEVT_MOTION, &PANEL_SETUP_NETCLASSES::OnNetclassGridMouseEvent,
                                                   this );

    // Allow sorting assignments by column
    m_assignmentGrid->Connect( wxEVT_GRID_LABEL_LEFT_CLICK,
                               wxGridEventHandler( PANEL_SETUP_NETCLASSES::OnNetclassAssignmentSort ),
                               nullptr, this );

    m_frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_NETCLASSES::onUnitsChanged, this );

    m_netclassGrid->EndBatch();
    m_assignmentGrid->EndBatch();

    Bind( wxEVT_IDLE,
          [this]( wxIdleEvent& aEvent )
          {
              // Careful of consuming CPU in an idle event handler.  Check the ticker first to
              // see if there's even a possibility of the netclasses having changed.
              if( m_frame->Prj().GetNetclassesTicker() > m_lastCheckedTicker )
              {
                  wxWindow* dialog = wxGetTopLevelParent( this );
                  wxWindow* topLevelFocus = wxGetTopLevelParent( wxWindow::FindFocus() );

                  if( topLevelFocus == dialog && m_lastLoaded != m_netSettings->GetNetclasses() )
                      checkReload();
              }
          } );

    m_matchingNets->SetFont( KIUI::GetInfoFont( this ) );

    buildLixteenQuickAndImpedanceBar();
    buildAllegroAllNetsView();

    m_netclassGrid->Bind( wxEVT_GRID_SELECT_CELL,
                          [this]( wxGridEvent& aEvent )
                          {
                              aEvent.Skip();
                              CallAfter( [this]() { syncImpedanceControlsFromSelectedRow(); } );
                          } );
    m_netclassGrid->Bind( wxEVT_GRID_CELL_CHANGED,
                          [this]( wxGridEvent& aEvent )
                          {
                              aEvent.Skip();
                              CallAfter( [this]()
                              {
                                  formatNetclassGridValuesCleanly();
                                  refreshAllegroAllNetsGrid();
                              } );
                          } );

    const bool dark = PgmOrNull() && Pgm().GetCommonSettings()
                      && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );
    ApplyThemeColors( dark );
}


PANEL_SETUP_NETCLASSES::~PANEL_SETUP_NETCLASSES()
{
    // Delete the GRID_TRICKS.
    m_netclassGrid->PopEventHandler( true );
    m_assignmentGrid->PopEventHandler( true );

    m_netclassGrid->Disconnect( wxEVT_GRID_CELL_CHANGING,
                                wxGridEventHandler( PANEL_SETUP_NETCLASSES::OnNetclassGridCellChanging ),
                                nullptr, this );

    m_assignmentGrid->Disconnect( wxEVT_GRID_LABEL_LEFT_CLICK,
                                  wxGridEventHandler( PANEL_SETUP_NETCLASSES::OnNetclassAssignmentSort ),
                                  nullptr, this );

    m_frame->Unbind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_NETCLASSES::onUnitsChanged, this );
}


void PANEL_SETUP_NETCLASSES::loadNetclasses()
{
    auto netclassToGridRow =
            [&]( int aRow, const NETCLASS* nc )
            {
                m_netclassGrid->SetCellValue( aRow, GRID_NAME, nc->GetName() );
                m_netclassGrid->SetCellValue( aRow, GRID_DELAY_PROFILE, nc->GetTuningProfile() );

                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_WIREWIDTH, nc->GetWireWidthOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_BUSWIDTH, nc->GetBusWidthOpt() );

                wxString colorAsString = nc->GetSchematicColor().ToCSSString();
                m_netclassGrid->SetCellValue( aRow, GRID_SCHEMATIC_COLOR, colorAsString );

                if( nc->HasLineStyle() )
                {
                    int lineStyleIdx = std::max( 0, nc->GetLineStyle() );

                    if( lineStyleIdx >= (int) g_lineStyleNames.size() + 1 )
                        lineStyleIdx = 0;

                    m_netclassGrid->SetCellValue( aRow, GRID_LINESTYLE, g_lineStyleNames[lineStyleIdx + 1] );
                }
                else
                {
                    // <Not defined> line style in list.
                    m_netclassGrid->SetCellValue( aRow, GRID_LINESTYLE, g_lineStyleNames[0] );
                }

                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_CLEARANCE, nc->GetClearanceOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_TRACKSIZE, nc->GetTrackWidthOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_VIASIZE, nc->GetViaDiameterOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_VIADRILL, nc->GetViaDrillOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_uVIASIZE, nc->GetuViaDiameterOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_uVIADRILL, nc->GetuViaDrillOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_DIFF_PAIR_WIDTH, nc->GetDiffPairWidthOpt() );
                m_netclassGrid->SetOptionalUnitValue( aRow, GRID_DIFF_PAIR_GAP, nc->GetDiffPairGapOpt() );

                colorAsString = nc->GetPcbColor().ToCSSString();
                m_netclassGrid->SetCellValue( aRow, GRID_PCB_COLOR, colorAsString );

                if( nc->IsDefault() )
                {
                    m_netclassGrid->SetReadOnly( aRow, GRID_NAME );
                    m_netclassGrid->SetReadOnly( aRow, GRID_PCB_COLOR );
                    m_netclassGrid->SetReadOnly( aRow, GRID_SCHEMATIC_COLOR );
                    m_netclassGrid->SetReadOnly( aRow, GRID_LINESTYLE );
                }

                setNetclassRowNullableEditors( aRow, nc->IsDefault() );
            };

    // Get the netclasses sorted by priority
    std::vector<const NETCLASS*> netclasses;
    netclasses.reserve( m_netSettings->GetNetclasses().size() );

    for( const auto& [name, netclass] : m_netSettings->GetNetclasses() )
        netclasses.push_back( netclass.get() );

    std::sort( netclasses.begin(), netclasses.end(),
               []( const NETCLASS* nc1, const NETCLASS* nc2 )
               {
                   return nc1->GetPriority() < nc2->GetPriority();
               } );

    // Enter user-defined netclasses
    m_netclassGrid->ClearRows();
    m_netclassGrid->AppendRows( static_cast<int>( netclasses.size() ) );

    int row = 0;

    for( const NETCLASS* nc : netclasses )
        netclassToGridRow( row++, nc );

    // Enter the Default netclass.
    m_netclassGrid->AppendRows( 1 );
    netclassToGridRow( row, m_netSettings->GetDefaultNetclass().get() );

    m_assignmentGrid->ClearRows();
    std::vector<std::pair<std::string, std::string>> rawLoadedAssigns;
    rawLoadedAssigns.reserve( m_netSettings->GetNetclassPatternAssignments().size() );
    for( const auto& [matcher, netclassName] : m_netSettings->GetNetclassPatternAssignments() )
    {
        rawLoadedAssigns.emplace_back( matcher->GetPattern().ToStdString(), netclassName.ToStdString() );
    }

    std::set<std::string> knownExactNets;
    for( const wxString& n : m_netNames )
    {
        if( !n.IsEmpty() )
            knownExactNets.insert( n.ToStdString() );
    }
    const auto orderedLoadedAssigns = lixteen::pcb::OrderExactBeforeWildcardNetAssignments(
            rawLoadedAssigns, &knownExactNets );

    m_assignmentGrid->AppendRows( static_cast<int>( orderedLoadedAssigns.size() ) );
    row = 0;
    for( const auto& [patternUtf8, netclassUtf8] : orderedLoadedAssigns )
    {
        m_assignmentGrid->SetCellValue( row, 0, wxString::FromUTF8( patternUtf8 ) );
        m_assignmentGrid->SetCellValue( row, 1, wxString::FromUTF8( netclassUtf8 ) );
        row++;
    }

    formatNetclassGridValuesCleanly();
    refreshAllegroAllNetsGrid();
}


void PANEL_SETUP_NETCLASSES::setNetclassRowNullableEditors( int aRowId, bool aIsDefault )
{
    // Set nullable editors
    auto setCellEditor =
            [this, aRowId, aIsDefault]( int aCol )
            {
                GRID_CELL_MARK_AS_NULLABLE* cellEditor;

                if( aIsDefault )
                    cellEditor = new GRID_CELL_MARK_AS_NULLABLE( false );
                else
                    cellEditor = new GRID_CELL_MARK_AS_NULLABLE( true );

                wxGridCellAttr* attr = m_netclassGrid->GetOrCreateCellAttr( aRowId, aCol );
                attr->SetEditor( cellEditor );
                attr->DecRef();
            };

    setCellEditor( GRID_WIREWIDTH );
    setCellEditor( GRID_BUSWIDTH );
    setCellEditor( GRID_CLEARANCE );
    setCellEditor( GRID_TRACKSIZE );
    setCellEditor( GRID_VIASIZE );
    setCellEditor( GRID_VIADRILL );
    setCellEditor( GRID_VIADRILL );
    setCellEditor( GRID_uVIASIZE );
    setCellEditor( GRID_uVIADRILL );
    setCellEditor( GRID_DIFF_PAIR_WIDTH );
    setCellEditor( GRID_DIFF_PAIR_GAP );
}


void PANEL_SETUP_NETCLASSES::checkReload()
{
    // MUST update the ticker before calling IsOK (or we'll end up re-entering through the idle
    // event until we crash the stack).
    m_lastCheckedTicker = m_frame->Prj().GetTextVarsTicker();

    if( IsOK( m_parent, _( "The netclasses have been changed outside the Setup dialog.\n"
                           "Do you wish to reload them?" ) ) )
    {
        m_lastLoaded = m_netSettings->GetNetclasses();
        loadNetclasses();
    }
}


void PANEL_SETUP_NETCLASSES::onUnitsChanged( wxCommandEvent& aEvent )
{
    std::shared_ptr<NET_SETTINGS> tempNetSettings = std::make_shared<NET_SETTINGS>( nullptr, "" );
    std::shared_ptr<NET_SETTINGS> saveNetSettings = m_netSettings;

    m_netSettings         = tempNetSettings;
    m_skipImpedanceDiskIo = true;

    TransferDataFromWindow();

    m_schUnitsProvider->SetUserUnits( m_frame->GetUserUnits() );
    m_pcbUnitsProvider->SetUserUnits( m_frame->GetUserUnits() );

    TransferDataToWindow();

    m_skipImpedanceDiskIo = false;
    m_netSettings         = saveNetSettings;

    const bool nowImp = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
    if( nowImp != m_lastGapImperial )
    {
        if( m_impGapCtrl )
        {
            double val = 0.0;
            if( m_impGapCtrl->GetValue().ToDouble( &val ) && val > 0.0 )
            {
                const double converted = nowImp ? ( val / 0.0254 ) : ( val * 0.0254 );
                m_impGapCtrl->ChangeValue( wxString::Format( nowImp ? wxS( "%.1f" ) : wxS( "%.3f" ),
                                                             converted ) );
            }
            m_impGapCtrl->SetToolTip( nowImp ? _( "差分对耦合开距或共面波导缝隙宽度 (mil)" )
                                             : _( "差分对耦合开距或共面波导缝隙宽度 (mm)" ) );
        }
        if( m_impGapUnitLabel )
            m_impGapUnitLabel->SetLabel( nowImp ? wxS( "mil" ) : wxS( "mm" ) );
        m_lastGapImperial = nowImp;
    }
    RefreshFromLiveStackupAndRecalc( false );

    aEvent.Skip();
}


bool PANEL_SETUP_NETCLASSES::TransferDataToWindow()
{
    m_lastLoaded = m_netSettings->GetNetclasses();
    m_lastCheckedTicker = m_frame->Prj().GetNetclassesTicker();

    if( !m_skipImpedanceDiskIo && m_frame && !m_frame->Prj().IsNullProject() )
    {
        const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_frame->Prj().GetProjectFullName() );
        m_projectImpedanceCfg = lixteen::pcb::ProjectImpedanceConfig{};
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, m_projectImpedanceCfg );
    }

    loadNetclasses();
    AdjustAssignmentGridColumns( GetSize().x * 3 / 5 );
    RefreshFromLiveStackupAndRecalc( false );
    CallAfter( [this]()
    {
        if( m_assignmentGrid )
            AdjustAssignmentGridColumns( m_assignmentGrid->GetClientSize().x );
    } );

    return true;
}


void PANEL_SETUP_NETCLASSES::rebuildNetclassDropdowns()
{
    m_assignmentGrid->CommitPendingChanges( true );

    wxArrayString netclassNames;

    for( int ii = 0; ii < m_netclassGrid->GetNumberRows(); ii++ )
    {
        wxString netclassName = m_netclassGrid->GetCellValue( ii, GRID_NAME );

        if( !netclassName.IsEmpty() )
            netclassNames.push_back( netclassName );
    }

    wxGridCellAttr* attr = new wxGridCellAttr;
    attr->SetEditor( new wxGridCellChoiceEditor( netclassNames ) );
    m_assignmentGrid->SetColAttr( 1, attr );
}


bool PANEL_SETUP_NETCLASSES::TransferDataFromWindow()
{
    if( !Validate() )
        return false;

    auto gridRowToNetclass =
            [&]( int aRow, const std::shared_ptr<NETCLASS>& nc )
            {
                if( nc->IsDefault() )
                    nc->SetPriority( std::numeric_limits<int>::max() );
                else
                    nc->SetPriority( aRow );

                nc->SetName( m_netclassGrid->GetCellValue( aRow, GRID_NAME ) );
                nc->SetTuningProfile( m_netclassGrid->GetCellValue( aRow, GRID_DELAY_PROFILE ) );

                nc->SetWireWidth( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_WIREWIDTH ) );
                nc->SetBusWidth( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_BUSWIDTH ) );

                wxString lineStyle = m_netclassGrid->GetCellValue( aRow, GRID_LINESTYLE );
                int      lineIdx = g_lineStyleNames.Index( lineStyle );

                if( lineIdx == 0 )
                    nc->SetLineStyle( std::optional<int>() );
                else
                    nc->SetLineStyle( lineIdx - 1 );

                wxASSERT_MSG( lineIdx >= 0, "Line style name not found." );

                // clang-format off
                nc->SetClearance( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_CLEARANCE ) );
                nc->SetTrackWidth( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_TRACKSIZE ) );
                nc->SetViaDiameter( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_VIASIZE ) );
                nc->SetViaDrill( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_VIADRILL ) );
                nc->SetuViaDiameter( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_uVIASIZE ) );
                nc->SetuViaDrill( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_uVIADRILL ) );
                nc->SetDiffPairWidth( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_DIFF_PAIR_WIDTH ) );
                nc->SetDiffPairGap( m_netclassGrid->GetOptionalUnitValue( aRow, GRID_DIFF_PAIR_GAP ) );
                // clang-format on

                if( !nc->IsDefault() )
                {
                    wxString color = m_netclassGrid->GetCellValue( aRow, GRID_PCB_COLOR );
                    KIGFX::COLOR4D newPcbColor( color );

                    if( newPcbColor != KIGFX::COLOR4D::UNSPECIFIED )
                        nc->SetPcbColor( newPcbColor );

                    color = m_netclassGrid->GetCellValue( aRow, GRID_SCHEMATIC_COLOR );
                    KIGFX::COLOR4D newSchematicColor( color );

                    if( newSchematicColor != KIGFX::COLOR4D::UNSPECIFIED )
                        nc->SetSchematicColor( newSchematicColor );
                }
            };

    m_netSettings->ClearNetclasses();

    // Copy the default NetClass:
    gridRowToNetclass( m_netclassGrid->GetNumberRows() - 1, m_netSettings->GetDefaultNetclass() );

    // Copy other NetClasses:
    for( int row = 0; row < m_netclassGrid->GetNumberRows() - 1; ++row )
    {
        auto nc = std::make_shared<NETCLASS>( m_netclassGrid->GetCellValue( row, GRID_NAME ), false );
        gridRowToNetclass( row, nc );
        m_netSettings->SetNetclass( nc->GetName(), nc );
    }

    m_netSettings->ClearNetclassPatternAssignments();
    m_netSettings->ClearAllCaches();

    // Sort/emit exact single-net assignments BEFORE wildcard/regex assignments so manual overrides
    // (e.g. USB_VBUS -> Power) are never swallowed by earlier wildcard rules (e.g. USB* -> HighSpeed)!
    m_assignmentGrid->CommitPendingChanges( true );
    std::vector<std::pair<std::string, std::string>> rawAssigns;
    rawAssigns.reserve( static_cast<size_t>( m_assignmentGrid->GetNumberRows() ) );
    for( int row = 0; row < m_assignmentGrid->GetNumberRows(); ++row )
    {
        rawAssigns.emplace_back( m_assignmentGrid->GetCellValue( row, 0 ).ToStdString(),
                                 m_assignmentGrid->GetCellValue( row, 1 ).ToStdString() );
    }

    std::set<std::string> knownExactNets;
    for( const wxString& n : m_netNames )
    {
        if( !n.IsEmpty() )
            knownExactNets.insert( n.ToStdString() );
    }
    const auto orderedAssigns = lixteen::pcb::OrderExactBeforeWildcardNetAssignments(
            rawAssigns, &knownExactNets );

    for( const auto& [patternUtf8, netclassUtf8] : orderedAssigns )
    {
        m_netSettings->SetNetclassPatternAssignment( wxString::FromUTF8( patternUtf8 ),
                                                     wxString::FromUTF8( netclassUtf8 ) );
    }

    if( !m_skipImpedanceDiskIo && m_frame && !m_frame->Prj().IsNullProject() )
    {
        const std::filesystem::path prjPath( m_frame->Prj().GetProjectFullName().ToStdWstring() );
        const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_frame->Prj().GetProjectFullName() );
        lixteen::pcb::ProjectImpedanceConfig diskCfg;
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, diskCfg );

        std::set<std::string> validNetclasses;
        for( int row = 0; row < m_netclassGrid->GetNumberRows(); ++row )
        {
            const std::string ncName = m_netclassGrid->GetCellValue( row, GRID_NAME ).Trim( true ).Trim( false ).ToStdString();
            if( !ncName.empty() )
                validNetclasses.insert( ncName );
        }

        std::vector<lixteen::pcb::NetImpedanceRule> mergedRules;
        for( const auto& r : m_projectImpedanceCfg.rules )
        {
            if( r.scope_kind != "netclass" || validNetclasses.count( r.scope_name ) > 0 )
                mergedRules.push_back( r );
        }
        diskCfg.rules = std::move( mergedRules );
        lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, diskCfg );

        // Emit per-copper-layer controlled impedance rules (outer microstrip vs inner stripline) into .kicad_dru
        if( !m_isEEschema && !prjPath.empty() )
        {
            std::filesystem::path druPath = prjPath;
            druPath.replace_extension( ".kicad_dru" );

            std::string     existingDru;
            std::error_code ec;
            if( std::filesystem::exists( druPath, ec ) )
            {
                std::ifstream ifs( druPath, std::ios::binary );
                if( ifs.is_open() )
                {
                    std::ostringstream ss;
                    ss << ifs.rdbuf();
                    existingDru = ss.str();
                }
            }

            const lixteen::pcb::StackupSnapshot snap     = getEffectiveStackupSnapshot();
            const std::string                   impBlock = lixteen::pcb::BuildPerLayerImpedanceDruBlock( snap, diskCfg );
            const bool hadExistingImpBlock =
                    existingDru.find( lixteen::pcb::kImpedanceLayerBeginMarker ) != std::string::npos;

            if( !impBlock.empty() || hadExistingImpBlock )
            {
                const std::string mergedDru = lixteen::pcb::UpsertManagedDruBlock(
                        existingDru,
                        lixteen::pcb::kImpedanceLayerBeginMarker,
                        lixteen::pcb::kImpedanceLayerEndMarker,
                        impBlock );
                std::ofstream ofs( druPath, std::ios::binary | std::ios::trunc );
                if( ofs.is_open() )
                    ofs.write( mergedDru.data(), static_cast<std::streamsize>( mergedDru.size() ) );
            }
        }
    }

    return true;
}


bool PANEL_SETUP_NETCLASSES::validateNetclassName( int aRow, const wxString& aName, bool focusFirst )
{
    wxString tmp = aName;

    tmp.Trim( true );
    tmp.Trim( false );

    if( tmp.IsEmpty() )
    {
        wxString msg =  _( "Netclass must have a name." );
        PAGED_DIALOG::GetDialog( this )->SetError( msg, this, m_netclassGrid, aRow, GRID_NAME );
        return false;
    }

    for( int ii = 0; ii < m_netclassGrid->GetNumberRows(); ii++ )
    {
        if( ii != aRow && m_netclassGrid->GetCellValue( ii, GRID_NAME ).CmpNoCase( tmp ) == 0 )
        {
            wxString msg = _( "Netclass name already in use." );
            PAGED_DIALOG::GetDialog( this )->SetError( msg, this, m_netclassGrid, focusFirst ? aRow : ii,
                                                       GRID_NAME );
            return false;
        }
    }

    return true;
}


bool PANEL_SETUP_NETCLASSES::validateNetclassClearance( int aRow )
{
    // Clip clearance.  This is not a nag; we can end up with overflow errors and very poor
    // performance if the clearance is too large.

    std::optional<int> clearance = m_netclassGrid->GetOptionalUnitValue( aRow, GRID_CLEARANCE );

    if( clearance.has_value() && clearance.value() > MAXIMUM_CLEARANCE )
    {
        wxString msg = wxString::Format( _( "Clearance was too large.  It has been clipped to %s." ),
                                         m_frame->StringFromValue( MAXIMUM_CLEARANCE, true ) );
        PAGED_DIALOG::GetDialog( this )->SetError( msg, this, m_netclassGrid, aRow, GRID_CLEARANCE );
        m_netclassGrid->SetUnitValue( aRow, GRID_CLEARANCE, MAXIMUM_CLEARANCE );
        return false;
    }

    return true;
}


void PANEL_SETUP_NETCLASSES::OnNetclassGridCellChanging( wxGridEvent& event )
{
    if( event.GetCol() == GRID_NAME )
    {
        if( validateNetclassName( event.GetRow(), event.GetString() ) )
        {
            wxString oldName = m_netclassGrid->GetCellValue( event.GetRow(), GRID_NAME );
            wxString newName = event.GetString();

            if( !oldName.IsEmpty() )
            {
                for( int row = 0; row < m_assignmentGrid->GetNumberRows(); ++row )
                {
                    if( m_assignmentGrid->GetCellValue( row, 1 ) == oldName )
                        m_assignmentGrid->SetCellValue( row, 1, newName );
                }
            }

            m_netclassesDirty = true;
        }
        else
        {
            event.Veto();
        }
    }
    else if( event.GetCol() == GRID_CLEARANCE )
    {
        validateNetclassClearance( event.GetRow() );
    }
}

void PANEL_SETUP_NETCLASSES::OnNetclassAssignmentSort( wxGridEvent& event )
{
    event.Skip();

    if( !m_assignmentGrid->CommitPendingChanges() )
        return;

    if( ( event.GetCol() < 0 ) || ( event.GetCol() >= m_assignmentGrid->GetNumberCols() ) )
        return;

    // Toggle sort order if the same column is clicked
    if( event.GetCol() != m_sortCol )
    {
        m_sortCol = event.GetCol();
        m_sortAsc = true;
    }
    else
    {
        m_sortAsc = !m_sortAsc;
    }

    std::vector<std::pair<wxString, wxString>> netclassesassignments;
    netclassesassignments.reserve( m_assignmentGrid->GetNumberRows() );

    for( int row = 0; row < m_assignmentGrid->GetNumberRows(); ++row )
    {
        netclassesassignments.emplace_back( m_assignmentGrid->GetCellValue( row, 0 ),
                                            m_assignmentGrid->GetCellValue( row, 1 ) );
    }

    std::sort( netclassesassignments.begin(), netclassesassignments.end(),
               [this]( const std::pair<wxString, wxString>& assign1,
                       const std::pair<wxString, wxString>& assign2 )
               {
                   const wxString& str1 = ( m_sortCol == 0 ) ? assign1.first : assign1.second;
                   const wxString& str2 = ( m_sortCol == 0 ) ? assign2.first : assign2.second;
                   return m_sortAsc ? ( str1 < str2 ) : ( str1 > str2 );
               } );

    m_assignmentGrid->ClearRows();
    m_assignmentGrid->AppendRows( netclassesassignments.size() );

    int row = 0;

    for( const auto& [pattern, netclassName] : netclassesassignments )
    {
        m_assignmentGrid->SetCellValue( row, 0, pattern );
        m_assignmentGrid->SetCellValue( row, 1, netclassName );
        row++;
    }
}

void PANEL_SETUP_NETCLASSES::OnNetclassGridMouseEvent( wxMouseEvent& aEvent )
{
    int col = m_netclassGrid->XToCol( aEvent.GetPosition().x );

    if( aEvent.Moving() || aEvent.Entering() )
    {
        aEvent.Skip();

        if( col == wxNOT_FOUND )
        {
            m_netclassGrid->GetGridColLabelWindow()->UnsetToolTip();
            return;
        }

        if( col == m_hoveredCol )
            return;

        m_hoveredCol = col;

        wxString tip;

        switch( col )
        {
        case GRID_CLEARANCE:        tip = _( "Minimum copper clearance" );      break;
        case GRID_TRACKSIZE:        tip = _( "Minimum track width" );           break;
        case GRID_VIASIZE:          tip = _( "Via pad diameter" );              break;
        case GRID_VIADRILL:         tip = _( "Via plated hole diameter" );      break;
        case GRID_uVIASIZE:         tip = _( "Microvia pad diameter" );         break;
        case GRID_uVIADRILL:        tip = _( "Microvia plated hole diameter" ); break;
        case GRID_DIFF_PAIR_WIDTH:  tip = _( "Differential pair track width" ); break;
        case GRID_DIFF_PAIR_GAP:    tip = _( "Differential pair gap" );         break;
        case GRID_WIREWIDTH:        tip = _( "Schematic wire thickness" );      break;
        case GRID_BUSWIDTH:         tip = _( "Bus wire thickness" );            break;
        case GRID_SCHEMATIC_COLOR:  tip = _( "Schematic wire color" );          break;
        case GRID_LINESTYLE:        tip = _( "Schematic wire line style" );     break;
        case GRID_PCB_COLOR:        tip = _( "PCB netclass color" );            break;
        }

        m_netclassGrid->GetGridColLabelWindow()->UnsetToolTip();
        m_netclassGrid->GetGridColLabelWindow()->SetToolTip( tip );
    }
    else if( aEvent.Leaving() )
    {
        m_netclassGrid->GetGridColLabelWindow()->UnsetToolTip();
        aEvent.Skip();
    }

    aEvent.Skip();
}


void PANEL_SETUP_NETCLASSES::OnAddNetclassClick( wxCommandEvent& event )
{
    m_netclassGrid->OnAddRow(
            [&]() -> std::pair<int, int>
            {
                m_netclassGrid->InsertRows();

                // Set defaults where required
                wxString colorAsString = KIGFX::COLOR4D::UNSPECIFIED.ToCSSString();
                m_netclassGrid->SetCellValue( 0, GRID_PCB_COLOR, colorAsString );
                m_netclassGrid->SetCellValue( 0, GRID_SCHEMATIC_COLOR, colorAsString );
                m_netclassGrid->SetCellValue( 0, GRID_LINESTYLE, g_lineStyleNames[0] );

                // Set the row nullable editors
                setNetclassRowNullableEditors( 0, false );

                m_netclassesDirty = true;
                return { 0, GRID_NAME };
            } );
}


void PANEL_SETUP_NETCLASSES::OnRemoveNetclassClick( wxCommandEvent& event )
{
    m_netclassGrid->OnDeleteRows(
            [&]( int row )
            {
                if( row == m_netclassGrid->GetNumberRows() - 1 )
                {
                    DisplayErrorMessage( wxGetTopLevelParent( this ), _( "The default net class is required." ) );
                    return false;
                }

                return true;
            },
            [&]( int row )
            {
                // reset the net class to default for members of the removed class
                wxString classname = m_netclassGrid->GetCellValue( row, GRID_NAME );

                for( int assignment = 0; assignment < m_assignmentGrid->GetNumberRows(); ++assignment )
                {
                    if( m_assignmentGrid->GetCellValue( assignment, 1 ) == classname )
                        m_assignmentGrid->SetCellValue( assignment, 1, NETCLASS::Default );
                }

                m_netclassGrid->DeleteRows( row, 1 );
                m_netclassesDirty = true;
            } );
}


void PANEL_SETUP_NETCLASSES::AdjustNetclassGridColumns( int aWidth )
{
    if( aWidth != m_lastNetclassGridWidth )
    {
        m_lastNetclassGridWidth = aWidth;

        // Account for scroll bars
        aWidth -= ( m_netclassGrid->GetSize().x - m_netclassGrid->GetClientSize().x );

        for( int i = 1; i < m_netclassGrid->GetNumberCols(); i++ )
        {
            if( m_netclassGrid->GetColSize( i ) > 0 )
            {
                m_netclassGrid->SetColSize( i, m_originalColWidths[ i ] );
                aWidth -= m_originalColWidths[ i ];
            }
        }

        const int minNameCol = std::max( FromDIP( 116 ), m_originalColWidths[ 0 ] );
        m_netclassGrid->SetColSize( 0, std::max( aWidth - 2, minNameCol ) );
    }
}


void PANEL_SETUP_NETCLASSES::OnSizeNetclassGrid( wxSizeEvent& event )
{
    AdjustNetclassGridColumns( event.GetSize().GetX() );

    event.Skip();
}


void PANEL_SETUP_NETCLASSES::OnAddAssignmentClick( wxCommandEvent& event )
{
    m_assignmentGrid->OnAddRow(
            [&]() -> std::pair<int, int>
            {
                int row = m_assignmentGrid->GetNumberRows();
                m_assignmentGrid->AppendRows();
                m_assignmentGrid->SetCellValue( row, 1, m_netSettings->GetDefaultNetclass()->GetName() );
                return { row, 0 };
            } );
}


void PANEL_SETUP_NETCLASSES::OnRemoveAssignmentClick( wxCommandEvent& event )
{
    m_assignmentGrid->OnDeleteRows(
            [&]( int row )
            {
                m_assignmentGrid->DeleteRows( row, 1 );
            } );
}


void PANEL_SETUP_NETCLASSES::OnImportColorsClick( wxCommandEvent& event )
{
    const std::map<wxString, std::shared_ptr<NETCLASS>>& netclasses =
            m_netSettings->GetNetclasses();

    for( int row = 0; row < m_netclassGrid->GetNumberRows() - 1; ++row )
    {
        wxString netclassName = m_netclassGrid->GetCellValue( row, GRID_NAME );

        if( netclasses.find( netclassName ) != netclasses.end() )
        {
            const KIGFX::COLOR4D ncColor = netclasses.at( netclassName )->GetSchematicColor();
            m_netclassGrid->SetCellValue( row, GRID_PCB_COLOR, ncColor.ToCSSString() );
        }
    }
}


void PANEL_SETUP_NETCLASSES::AdjustAssignmentGridColumns( int aWidth )
{
    if( !m_assignmentGrid )
        return;

    int availW = m_assignmentGrid->GetClientSize().x;
    if( availW <= 0 )
        availW = aWidth - ( m_assignmentGrid->GetSize().x - m_assignmentGrid->GetClientSize().x );
    if( availW <= 0 )
        return;

    const int classNameWidth = FromDIP( 160 );
    m_assignmentGrid->SetColSize( 1, classNameWidth );
    m_assignmentGrid->SetColSize( 0, std::max( availW - classNameWidth, classNameWidth ) );
}


void PANEL_SETUP_NETCLASSES::OnSizeAssignmentGrid( wxSizeEvent& event )
{
    AdjustAssignmentGridColumns( event.GetSize().GetX() );

    event.Skip();
}


void PANEL_SETUP_NETCLASSES::OnUpdateUI( wxUpdateUIEvent& event )
{
    if( m_netclassesDirty )
    {
        rebuildNetclassDropdowns();
        m_netclassesDirty = false;
    }

    if( m_shownColumns != m_netclassGrid->GetShownColumns() )
    {
        AdjustNetclassGridColumns( GetSize().x - 1 );
        m_shownColumns = m_netclassGrid->GetShownColumns();
    }

    if( m_assignmentGrid->GetNumberRows() == 0 )
    {
        if( m_lastPattern != wxS( "__LIXTEEN_EMPTY_RULES__" ) )
        {
            m_matchingNets->Clear();
            m_matchingNets->Report( _( "<b>暂无网络匹配规则</b>" ) );
            m_matchingNets->Report( _( "可通过上方「一键创建」<br>或左下角「+」新增规则" ) );
            m_matchingNets->Report( _( "支持通配符，如 USB_* / CLK_*" ) );
            m_matchingNets->Flush();
            m_lastPattern = wxS( "__LIXTEEN_EMPTY_RULES__" );
        }
        return;
    }

    wxString pattern;
    int      row = m_assignmentGrid->GetGridCursorRow();
    int      col = m_assignmentGrid->GetGridCursorCol();

    if( row >= 0 )
        pattern = m_assignmentGrid->GetCellValue( row, 0 );

    if( col == 0 && m_assignmentGrid->IsCellEditControlShown() )
    {
        wxGridCellEditor* cellEditor = m_assignmentGrid->GetCellEditor( row, 0 );

        if( wxTextEntry* txt = dynamic_cast<wxTextEntry*>( cellEditor->GetControl() ) )
            pattern = txt->GetValue();

        cellEditor->DecRef();
    }

    const wxString stateKey = pattern.IsEmpty() ? wxString( wxS( "__LIXTEEN_EMPTY_PATTERN__" ) ) : pattern;

    if( stateKey != m_lastPattern )
    {
        m_matchingNets->Clear();

        if( pattern.IsEmpty() )
        {
            m_matchingNets->Report( _( "<b>当前匹配表达式为空</b>" ) );
            m_matchingNets->Report( _( "请在左侧表格「网络名称匹配」列<br>输入通配符（如 *DDR* / VBUS）" ) );
        }
        else
        {
            EDA_COMBINED_MATCHER matcher( pattern, CTX_NETCLASS );
            int matchCount = 0;

            m_matchingNets->Report( wxString::Format( _( "<b>匹配 '%s' 的网络：</b>" ), pattern ) );

            for( const wxString& net : m_netNames )
            {
                if( matcher.StartsWith( net ) )
                {
                    m_matchingNets->Report( net );
                    ++matchCount;
                }
            }

            if( matchCount == 0 )
                m_matchingNets->Report( _( "（当前板内暂无符合该匹配式的网络）" ) );
        }

        m_matchingNets->Flush();
        m_lastPattern = stateKey;
    }
}


bool PANEL_SETUP_NETCLASSES::Validate()
{
    if( !m_netclassGrid->CommitPendingChanges() || !m_assignmentGrid->CommitPendingChanges() )
        return false;

    // Test net class parameters.
    for( int row = 0; row < m_netclassGrid->GetNumberRows(); row++ )
    {
        wxString netclassName = m_netclassGrid->GetCellValue( row, GRID_NAME );
        netclassName.Trim( true );
        netclassName.Trim( false );

        if( !validateNetclassName( row, netclassName, false ) )
            return false;

        if( !validateNetclassClearance( row ) )
            return false;
    }

    return true;
}


void PANEL_SETUP_NETCLASSES::ImportSettingsFrom( const std::shared_ptr<NET_SETTINGS>& aNetSettings )
{
    std::shared_ptr<NET_SETTINGS> savedSettings = m_netSettings;

    m_netSettings = aNetSettings;
    TransferDataToWindow();

    rebuildNetclassDropdowns();

    m_netclassGrid->ForceRefresh();
    m_assignmentGrid->ForceRefresh();

    m_netSettings = std::move( savedSettings );
}


void PANEL_SETUP_NETCLASSES::OnMoveNetclassUpClick( wxCommandEvent& event )
{
    m_netclassGrid->OnMoveRowUp(
            [&]( int row )
            {
                // Can't move the Default netclass
                return row != m_netclassGrid->GetNumberRows() - 1;
            },
            [&]( int row )
            {
                m_netclassGrid->SwapRows( row, row - 1 );
                m_netclassesDirty = true;
            } );
}


void PANEL_SETUP_NETCLASSES::OnMoveNetclassDownClick( wxCommandEvent& event )
{
    m_netclassGrid->OnMoveRowDown(
            [&]( int row )
            {
                // Can't move the Default netclass
                return row + 1 != m_netclassGrid->GetNumberRows() - 1;
            },
            [&]( int row )
            {
                m_netclassGrid->SwapRows( row, row + 1 );
                m_netclassesDirty = true;
            } );
}


void PANEL_SETUP_NETCLASSES::UpdateDelayProfileNames( const std::vector<wxString>& aNames ) const
{
    wxArrayString profileNames;
    profileNames.push_back( wxEmptyString );
    std::ranges::for_each( aNames,
                           [&]( const wxString& aName )
                           {
                               profileNames.push_back( aName );
                           } );

    wxGridCellAttr* attr = new wxGridCellAttr;
    attr->SetEditor( new wxGridCellChoiceEditor( profileNames, false ) );
    m_netclassGrid->SetColAttr( GRID_DELAY_PROFILE, attr );
}


void PANEL_SETUP_NETCLASSES::ApplyThemeColors( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
    const wxColour            dlgBg     = pal.chromeBg;
    const wxColour            cardBg    = pal.cardBg;
    const wxColour            headerBg  = pal.subBarBg;
    const wxColour            capsuleBg = pal.btnCapsuleBg;
    const wxColour            inputBg   = pal.inputBg;
    const wxColour            accent    = pal.accentBlue;
    const wxColour            accentBg  = pal.accentBlueSoftBg;
    const wxColour            accentFg  = pal.accentBlueSoftFg;
    const wxColour            hairline  = pal.hairline;
    const wxColour            textMain  = pal.textPrimary;
    const wxColour            textMuted = pal.textSecondary;
    const wxColour            selBg     = pal.accentBlueSoftBg;

    auto syncMsw = []( wxWindow* w )
    {
        LixteenSyncMswControlSubtree( w );
    };

    SetBackgroundColour( dlgBg );
    SetForegroundColour( textMain );

    auto styleGrid = [&]( WX_GRID* g )
    {
        if( !g )
            return;
        g->SetBackgroundColour( cardBg );
        g->SetDefaultCellBackgroundColour( cardBg );
        g->SetDefaultCellTextColour( textMain );
        g->SetGridLineColour( hairline );
        g->SetLabelBackgroundColour( headerBg );
        g->SetLabelTextColour( textMain );
        g->SetSelectionBackground( selBg );
        g->SetSelectionForeground( textMain );
        if( g->GetGridWindow() )
            g->GetGridWindow()->SetBackgroundColour( cardBg );
        if( g->GetGridColLabelWindow() )
            g->GetGridColLabelWindow()->SetBackgroundColour( headerBg );
        if( g->GetGridRowLabelWindow() )
            g->GetGridRowLabelWindow()->SetBackgroundColour( headerBg );
        syncMsw( g );
    };

    if( m_quickBar )
    {
        m_quickBar->SetBackgroundColour( cardBg );
        m_quickBar->SetForegroundColour( textMain );
        for( wxWindow* qch : m_quickBar->GetChildren() )
        {
            if( qch->GetName() == wxS( "LixteenHairline" ) )
            {
                qch->SetBackgroundColour( hairline );
            }
            else if( qch == m_impDiagramCanvas )
            {
                qch->Refresh();
            }
            else if( wxButton* btn = dynamic_cast<wxButton*>( qch ) )
            {
                if( btn == m_calcApplyBtn || btn == m_bindSchImpBtn )
                {
                    btn->SetBackgroundColour( accent );
                    btn->SetForegroundColour( *wxWHITE );
                }
                else
                {
                    btn->SetBackgroundColour( capsuleBg );
                    btn->SetForegroundColour( textMain );
                }
                syncMsw( btn );
            }
            else if( dynamic_cast<wxChoice*>( qch ) || dynamic_cast<wxComboBox*>( qch )
                     || dynamic_cast<wxTextCtrl*>( qch ) )
            {
                qch->SetBackgroundColour( inputBg );
                qch->SetForegroundColour( textMain );
                syncMsw( qch );
            }
            else if( wxStaticText* qst = dynamic_cast<wxStaticText*>( qch ) )
            {
                qst->SetBackgroundColour( cardBg );
                if( qst == m_impStackupBadge || qst == m_impResultText )
                    qst->SetForegroundColour( accentFg );
                else
                    qst->SetForegroundColour( qst->GetName() == wxS( "LixteenMacMuted" ) ? textMuted : textMain );
            }
            else
            {
                qch->SetBackgroundColour( cardBg );
                qch->SetForegroundColour( textMain );
            }
        }
    }

    if( m_allNetsContainer )
    {
        m_allNetsContainer->SetBackgroundColour( dlgBg );
        m_allNetsContainer->SetForegroundColour( textMain );
        if( m_allNetsSearchCtrl )
        {
            m_allNetsSearchCtrl->SetBackgroundColour( inputBg );
            m_allNetsSearchCtrl->SetForegroundColour( textMain );
            syncMsw( m_allNetsSearchCtrl );
        }
        if( m_allNetsFilterChoice )
        {
            m_allNetsFilterChoice->SetBackgroundColour( inputBg );
            m_allNetsFilterChoice->SetForegroundColour( textMain );
            syncMsw( m_allNetsFilterChoice );
        }
        if( m_allNetsCountLbl )
        {
            m_allNetsCountLbl->SetBackgroundColour( dlgBg );
            m_allNetsCountLbl->SetForegroundColour( textMuted );
        }
        if( m_allNetsGrid )
        {
            m_allNetsGrid->SetBackgroundColour( cardBg );
            m_allNetsGrid->SetDefaultCellBackgroundColour( cardBg );
            m_allNetsGrid->SetDefaultCellTextColour( textMain );
            m_allNetsGrid->SetGridLineColour( hairline );
            m_allNetsGrid->SetLabelBackgroundColour( headerBg );
            m_allNetsGrid->SetLabelTextColour( textMain );
            m_allNetsGrid->SetSelectionBackground( selBg );
            m_allNetsGrid->SetSelectionForeground( textMain );
            if( m_allNetsGrid->GetGridWindow() )
                m_allNetsGrid->GetGridWindow()->SetBackgroundColour( cardBg );
            if( m_allNetsGrid->GetGridColLabelWindow() )
                m_allNetsGrid->GetGridColLabelWindow()->SetBackgroundColour( headerBg );
            syncMsw( m_allNetsGrid );
        }
    }
    if( m_membershipToggleBar )
    {
        m_membershipToggleBar->SetBackgroundColour( dlgBg );
        if( m_btnViewAllNets )
        {
            m_btnViewAllNets->SetBackgroundColour( m_showingAllNetsView ? accent : capsuleBg );
            m_btnViewAllNets->SetForegroundColour( m_showingAllNetsView ? *wxWHITE : textMain );
            syncMsw( m_btnViewAllNets );
        }
        if( m_btnViewPatternRules )
        {
            m_btnViewPatternRules->SetBackgroundColour( !m_showingAllNetsView ? accent : capsuleBg );
            m_btnViewPatternRules->SetForegroundColour( !m_showingAllNetsView ? *wxWHITE : textMain );
            syncMsw( m_btnViewPatternRules );
        }
    }

    if( m_splitter )
        m_splitter->SetBackgroundColour( dlgBg );

    for( WX_PANEL* p : { m_netclassesPane, m_membershipPane } )
    {
        if( !p )
            continue;
        p->SetBackgroundColour( dlgBg );
        p->SetForegroundColour( textMain );
        for( wxWindow* ch : p->GetChildren() )
        {
            if( ch->GetName() == wxS( "LixteenNcQuickBar" ) )
            {
                ch->SetBackgroundColour( cardBg );
                ch->SetForegroundColour( textMain );
                for( wxWindow* qch : ch->GetChildren() )
                {
                    if( qch->GetName() == wxS( "LixteenHairline" ) )
                    {
                        qch->SetBackgroundColour( hairline );
                    }
                    else if( wxButton* btn = dynamic_cast<wxButton*>( qch ) )
                    {
                        if( btn == m_calcApplyBtn || btn == m_bindSchImpBtn )
                        {
                            btn->SetBackgroundColour( accent );
                            btn->SetForegroundColour( *wxWHITE );
                        }
                        else
                        {
                            btn->SetBackgroundColour( capsuleBg );
                            btn->SetForegroundColour( textMain );
                        }
                        syncMsw( btn );
                    }
                    else if( dynamic_cast<wxChoice*>( qch ) || dynamic_cast<wxComboBox*>( qch )
                             || dynamic_cast<wxTextCtrl*>( qch ) )
                    {
                        qch->SetBackgroundColour( inputBg );
                        qch->SetForegroundColour( textMain );
                        syncMsw( qch );
                    }
                    else if( wxStaticText* qst = dynamic_cast<wxStaticText*>( qch ) )
                    {
                        qst->SetBackgroundColour( cardBg );
                        if( qst == m_impStackupBadge )
                            qst->SetForegroundColour( accentFg );
                        else if( qst == m_impResultText )
                            qst->SetForegroundColour( accentFg );
                        else
                            qst->SetForegroundColour( qst->GetName() == wxS( "LixteenMacMuted" ) ? textMuted : textMain );
                    }
                    else
                    {
                        qch->SetBackgroundColour( cardBg );
                        qch->SetForegroundColour( textMain );
                    }
                }
            }
            else if( dynamic_cast<wxButton*>( ch ) )
            {
                ch->SetBackgroundColour( capsuleBg );
                ch->SetForegroundColour( textMain );
                syncMsw( ch );
            }
            else if( wxStaticText* st = dynamic_cast<wxStaticText*>( ch ) )
            {
                st->SetBackgroundColour( dlgBg );
                st->SetForegroundColour( ch == m_colorDefaultHelpText ? textMuted : textMain );
            }
        }
    }

    (void)accentBg;

    styleGrid( m_netclassGrid );
    styleGrid( m_assignmentGrid );

    if( m_matchingNets )
    {
        m_matchingNets->SetBackgroundColour( cardBg );
        m_matchingNets->SetForegroundColour( textMain );
        m_matchingNets->Flush();
        syncMsw( m_matchingNets );
    }

    if( m_assignmentGrid && m_assignmentGrid->GetClientSize().x > 0 )
        AdjustAssignmentGridColumns( m_assignmentGrid->GetClientSize().x );

    Refresh();
}


bool PANEL_SETUP_NETCLASSES::AddQuickNetclassPreset( const wxString& aPresetId )
{
    if( !m_netclassGrid || aPresetId.IsEmpty() )
        return false;

    for( int row = 0; row < m_netclassGrid->GetNumberRows(); ++row )
    {
        if( m_netclassGrid->GetCellValue( row, GRID_NAME ).IsSameAs( aPresetId, false ) )
        {
            m_netclassGrid->SelectRow( row );
            m_netclassGrid->SetGridCursor( row, GRID_NAME );
            return true;
        }
    }

    m_netclassGrid->InsertRows( 0, 1 );
    m_netclassGrid->SetCellValue( 0, GRID_NAME, aPresetId );
    m_netclassGrid->SetCellValue( 0, GRID_DELAY_PROFILE, wxEmptyString );
    m_netclassGrid->SetCellValue( 0, GRID_SCHEMATIC_COLOR, KIGFX::COLOR4D::UNSPECIFIED.ToCSSString() );
    m_netclassGrid->SetCellValue( 0, GRID_LINESTYLE, g_lineStyleNames[0] );

    double clearanceMm = 0.20;
    double trackMm     = 0.25;
    double viaDiaMm    = 0.60;
    double viaDrillMm  = 0.30;
    double dpWidthMm   = -1.0;
    double dpGapMm     = -1.0;
    KIGFX::COLOR4D pcbCol = KIGFX::COLOR4D::UNSPECIFIED;

    if( aPresetId.IsSameAs( wxS( "Power" ), false ) )
    {
        clearanceMm = 0.25;
        trackMm     = 0.50;
        viaDiaMm    = 0.80;
        viaDrillMm  = 0.40;
        pcbCol      = KIGFX::COLOR4D( 0.94, 0.34, 0.26, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "USB_90R" ), false ) )
    {
        clearanceMm = 0.15;
        trackMm     = 0.15;
        viaDiaMm    = 0.45;
        viaDrillMm  = 0.20;
        dpWidthMm   = 0.15;
        dpGapMm     = 0.15;
        pcbCol      = KIGFX::COLOR4D( 0.20, 0.72, 0.96, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "DIFF_100R" ), false ) )
    {
        clearanceMm = 0.15;
        trackMm     = 0.12;
        viaDiaMm    = 0.45;
        viaDrillMm  = 0.20;
        dpWidthMm   = 0.12;
        dpGapMm     = 0.15;
        pcbCol      = KIGFX::COLOR4D( 0.28, 0.56, 0.96, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "DIFF_85R" ), false ) )
    {
        clearanceMm = 0.15;
        trackMm     = 0.15;
        viaDiaMm    = 0.45;
        viaDrillMm  = 0.20;
        dpWidthMm   = 0.16;
        dpGapMm     = 0.15;
        pcbCol      = KIGFX::COLOR4D( 0.52, 0.48, 0.96, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "SE_50R" ), false ) )
    {
        clearanceMm = 0.20;
        trackMm     = 0.25;
        viaDiaMm    = 0.50;
        viaDrillMm  = 0.25;
        pcbCol      = KIGFX::COLOR4D( 0.96, 0.54, 0.20, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "HighSpeed" ), false ) )
    {
        clearanceMm = 0.12;
        trackMm     = 0.12;
        viaDiaMm    = 0.45;
        viaDrillMm  = 0.20;
        dpWidthMm   = 0.12;
        dpGapMm     = 0.15;
        pcbCol      = KIGFX::COLOR4D( 0.30, 0.82, 0.48, 1.0 );
    }
    else if( aPresetId.IsSameAs( wxS( "HV_Isolation" ), false ) )
    {
        clearanceMm = 1.00;
        trackMm     = 0.40;
        viaDiaMm    = 0.90;
        viaDrillMm  = 0.45;
        pcbCol      = KIGFX::COLOR4D( 0.95, 0.72, 0.16, 1.0 );
    }

    m_netclassGrid->SetOptionalUnitValue( 0, GRID_CLEARANCE, std::optional<int>( pcbIUScale.mmToIU( clearanceMm ) ) );
    m_netclassGrid->SetOptionalUnitValue( 0, GRID_TRACKSIZE, std::optional<int>( pcbIUScale.mmToIU( trackMm ) ) );
    m_netclassGrid->SetOptionalUnitValue( 0, GRID_VIASIZE, std::optional<int>( pcbIUScale.mmToIU( viaDiaMm ) ) );
    m_netclassGrid->SetOptionalUnitValue( 0, GRID_VIADRILL, std::optional<int>( pcbIUScale.mmToIU( viaDrillMm ) ) );
    if( dpWidthMm > 0.0 )
        m_netclassGrid->SetOptionalUnitValue( 0, GRID_DIFF_PAIR_WIDTH, std::optional<int>( pcbIUScale.mmToIU( dpWidthMm ) ) );
    if( dpGapMm > 0.0 )
        m_netclassGrid->SetOptionalUnitValue( 0, GRID_DIFF_PAIR_GAP, std::optional<int>( pcbIUScale.mmToIU( dpGapMm ) ) );

    m_netclassGrid->SetCellValue( 0, GRID_PCB_COLOR, pcbCol.ToCSSString() );
    setNetclassRowNullableEditors( 0, false );
    m_netclassesDirty = true;
    rebuildNetclassDropdowns();
    m_netclassGrid->SelectRow( 0 );
    m_netclassGrid->SetGridCursor( 0, GRID_NAME );

    bool   impIsDiff = false;
    double impTarget = 0.0;
    if( lixteen::pcb::TryInferImpedanceFromIdentifier( aPresetId.ToStdString(), impIsDiff, impTarget ) )
    {
        if( !m_isEEschema )
        {
            (void)CalculateAndApplyNetclassImpedance( aPresetId, impIsDiff, impTarget, 0, 0,
                                                      impIsDiff ? 0.15 : 0.20 );
        }
        else
        {
            lixteen::pcb::NetImpedanceRule rule;
            rule.id              = aPresetId.ToStdString();
            rule.scope_kind      = "netclass";
            rule.scope_name      = aPresetId.ToStdString();
            rule.is_differential = impIsDiff;
            rule.target_ohms     = impTarget;
            rule.preferred_gap_mm = impIsDiff ? 0.15 : 0.20;
            rule.enabled         = true;
            m_projectImpedanceCfg.rules.push_back( std::move( rule ) );
        }
    }

    syncImpedanceControlsFromSelectedRow();
    m_netclassGrid->ForceRefresh();
    if( m_netclassesPane )
        m_netclassesPane->Layout();
    Layout();
    return true;
}


int PANEL_SETUP_NETCLASSES::GetNetclassCount() const
{
    return m_netclassGrid ? m_netclassGrid->GetNumberRows() : 0;
}


void PANEL_SETUP_NETCLASSES::sizeStudioButton( wxButton* aBtn, int aMinWidthPx )
{
    if( !aBtn )
        return;

    const int tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
    const wxSize sz( std::max( FromDIP( aMinWidthPx ), tw + FromDIP( 26 ) ), FromDIP( 28 ) );
    aBtn->SetMinSize( sz );
    aBtn->SetSize( sz );
}


void PANEL_SETUP_NETCLASSES::buildLixteenQuickAndImpedanceBar()
{
    // Place the redesigned 2-Column NetClass & Impedance Studio Card ABOVE m_splitter in the top-level
    // sizer so m_netclassGrid NEVER gets squished or collapses to 0 rows when creating new NetClasses!
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    if( m_netclassGrid )
        m_netclassGrid->SetMinSize( wxSize( -1, FromDIP( 155 ) ) );
    if( m_splitter )
    {
        m_splitter->SetMinimumPaneSize( FromDIP( 170 ) );
        m_splitter->SetSashGravity( 0.55 );
    }

    m_quickBar = new NetclassStudioCardPanel( this );
    wxBoxSizer* outerV = new wxBoxSizer( wxVERTICAL );

    wxFont baseFont = GetFont();
    wxFont smallFont = baseFont;
    smallFont.SetPointSize( std::max( 8, baseFont.GetPointSize() - 1 ) );
    wxFont boldFont = smallFont;
    boldFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );

    // Top Strip: Quick NetClass Preset + Stackup Badge
    wxBoxSizer* topStrip = new wxBoxSizer( wxHORIZONTAL );

    wxStaticText* tplLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "快速添加网络类：" ) );
    tplLbl->SetFont( boldFont );
    topStrip->Add( tplLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    static const char* kTplIds[7] = {
        "Power", "USB_90R", "DIFF_100R", "DIFF_85R", "SE_50R", "HighSpeed", "HV_Isolation"
    };
    wxArrayString tplLabels;
    tplLabels.Add( _( "Power (电源大电流 0.50mm)" ) );
    tplLabels.Add( _( "USB_90R (USB 2.0 90Ω 差分)" ) );
    tplLabels.Add( _( "DIFF_100R (MIPI/LVDS/以太网 100Ω)" ) );
    tplLabels.Add( _( "DIFF_85R (USB3/PCIe/DDR 85Ω)" ) );
    tplLabels.Add( _( "SE_50R (RF 射频/时钟 50Ω 单端)" ) );
    tplLabels.Add( _( "HighSpeed (高速通用 0.12mm)" ) );
    tplLabels.Add( _( "HV_Isolation (高压安全间距 1.00mm)" ) );

    m_ncTemplateChoice = new wxChoice( m_quickBar, wxID_ANY, wxDefaultPosition,
                                       wxSize( FromDIP( 224 ), -1 ), tplLabels );
    m_ncTemplateChoice->SetSelection( 1 );
    m_ncTemplateChoice->SetFont( smallFont );
    topStrip->Add( m_ncTemplateChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_addTemplateBtn = new wxButton( m_quickBar, wxID_ANY, _( "+ 一键创建" ),
                                     wxDefaultPosition, wxDefaultSize );
    m_addTemplateBtn->SetFont( boldFont );
    sizeStudioButton( m_addTemplateBtn, 94 );
    m_addTemplateBtn->SetToolTip( _( "创建所选常用网络类；带阻抗目标的模板会自动按当前叠构计算建议线宽与差分开距" ) );
    m_addTemplateBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        if( !m_ncTemplateChoice )
            return;
        const int idx = std::clamp( m_ncTemplateChoice->GetSelection(), 0, 6 );
        AddQuickNetclassPreset( wxString::FromUTF8( kTplIds[idx] ) );
    } );
    topStrip->Add( m_addTemplateBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_impStackupBadge = new wxStaticText( m_quickBar, wxID_ANY, wxEmptyString );
    m_impStackupBadge->SetFont( smallFont );
    topStrip->Add( m_impStackupBadge, 1, wxALIGN_CENTER_VERTICAL );

    outerV->Add( topStrip, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 7 ) );

    wxPanel* divider = new wxPanel( m_quickBar, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    divider->SetName( wxS( "LixteenHairline" ) );
    outerV->Add( divider, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 6 ) );

    // Main 2-Column Body: Left = Clear Step-by-Step Impedance Controls; Right = Live Cross-Section Vector Diagram
    wxBoxSizer* bodyH = new wxBoxSizer( wxHORIZONTAL );
    wxBoxSizer* leftForm = new wxBoxSizer( wxVERTICAL );

    // Row A: Selected NetClass + Impedance Type + Target Ohms
    wxBoxSizer* rowA = new wxBoxSizer( wxHORIZONTAL );
    m_impSelectedLabel = new wxStaticText( m_quickBar, wxID_ANY, _( "当前类 [Default]" ) );
    m_impSelectedLabel->SetFont( boldFont );
    m_impSelectedLabel->SetMinSize( wxSize( FromDIP( 140 ), -1 ) );
    rowA->Add( m_impSelectedLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxStaticText* modeLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "阻抗类型:" ) );
    modeLbl->SetName( wxS( "LixteenMacMuted" ) );
    modeLbl->SetFont( smallFont );
    rowA->Add( modeLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    wxArrayString modeChoices;
    modeChoices.Add( _( "不限制阻抗" ) );
    modeChoices.Add( _( "单端阻抗 (Z0)" ) );
    modeChoices.Add( _( "差分对阻抗 (Zdiff)" ) );
    m_impModeChoice = new wxChoice( m_quickBar, wxID_ANY, wxDefaultPosition,
                                    wxSize( FromDIP( 138 ), -1 ), modeChoices );
    m_impModeChoice->SetSelection( 0 );
    m_impModeChoice->SetFont( smallFont );
    rowA->Add( m_impModeChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    wxStaticText* targetLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "目标阻抗:" ) );
    targetLbl->SetName( wxS( "LixteenMacMuted" ) );
    targetLbl->SetFont( smallFont );
    rowA->Add( targetLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    wxArrayString omegaChoices;
    omegaChoices.Add( wxS( "50" ) );
    omegaChoices.Add( wxS( "75" ) );
    omegaChoices.Add( wxS( "85" ) );
    omegaChoices.Add( wxS( "90" ) );
    omegaChoices.Add( wxS( "100" ) );
    omegaChoices.Add( wxS( "120" ) );
    m_impTargetCombo = new wxComboBox( m_quickBar, wxID_ANY, wxS( "90" ), wxDefaultPosition,
                                       wxSize( FromDIP( 68 ), -1 ), omegaChoices, wxCB_DROPDOWN );
    m_impTargetCombo->SetFont( smallFont );
    rowA->Add( m_impTargetCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );

    wxStaticText* ohmLbl = new wxStaticText( m_quickBar, wxID_ANY, wxS( "Ω" ) );
    ohmLbl->SetFont( boldFont );
    rowA->Add( ohmLbl, 0, wxALIGN_CENTER_VERTICAL );
    leftForm->Add( rowA, 0, wxEXPAND | wxBOTTOM, FromDIP( 7 ) );

    // Row B: Copper Layer + Transmission Line Model + Differential Coupling Gap S
    wxBoxSizer* rowB = new wxBoxSizer( wxHORIZONTAL );
    if( !m_isEEschema )
    {
        wxStaticText* layLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "走线铜层:" ) );
        layLbl->SetName( wxS( "LixteenMacMuted" ) );
        layLbl->SetFont( smallFont );
        rowB->Add( layLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

        m_impLayerChoice = new wxChoice( m_quickBar, wxID_ANY, wxDefaultPosition,
                                         wxSize( FromDIP( 108 ), -1 ) );
        m_impLayerChoice->SetFont( smallFont );
        rowB->Add( m_impLayerChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

        wxStaticText* mdlLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "模型:" ) );
        mdlLbl->SetName( wxS( "LixteenMacMuted" ) );
        mdlLbl->SetFont( smallFont );
        rowB->Add( mdlLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

        m_impModelChoice = new wxChoice( m_quickBar, wxID_ANY, wxDefaultPosition,
                                         wxSize( FromDIP( 148 ), -1 ) );
        m_impModelChoice->SetFont( smallFont );
        rowB->Add( m_impModelChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

        wxStaticText* gapLbl = new wxStaticText( m_quickBar, wxID_ANY, _( "差分间距 S:" ) );
        gapLbl->SetName( wxS( "LixteenMacMuted" ) );
        gapLbl->SetFont( smallFont );
        rowB->Add( gapLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

        m_lastGapImperial = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
        m_impGapCtrl = new wxTextCtrl( m_quickBar, wxID_ANY,
                                       m_lastGapImperial ? wxS( "5.9" ) : wxS( "0.15" ),
                                       wxDefaultPosition, wxSize( FromDIP( 54 ), -1 ) );
        m_impGapCtrl->SetFont( smallFont );
        m_impGapCtrl->SetToolTip( m_lastGapImperial ? _( "差分对耦合间距 S (mil)" )
                                                    : _( "差分对耦合间距 S (mm)" ) );
        rowB->Add( m_impGapCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

        m_impGapUnitLabel = new wxStaticText( m_quickBar, wxID_ANY,
                                              m_lastGapImperial ? wxS( "mil" ) : wxS( "mm" ) );
        m_impGapUnitLabel->SetName( wxS( "LixteenMacMuted" ) );
        m_impGapUnitLabel->SetFont( smallFont );
        rowB->Add( m_impGapUnitLabel, 0, wxALIGN_CENTER_VERTICAL );
        leftForm->Add( rowB, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );
    }

    // Row C: Primary Action Buttons + Live Impedance Calculation Readout
    wxBoxSizer* rowC = new wxBoxSizer( wxHORIZONTAL );
    if( !m_isEEschema )
    {
        m_calcApplyBtn = new wxButton( m_quickBar, wxID_ANY, _( "按层叠算线宽并写入" ),
                                       wxDefaultPosition, wxDefaultSize );
        m_calcApplyBtn->SetFont( boldFont );
        sizeStudioButton( m_calcApplyBtn, 154 );
        m_calcApplyBtn->SetToolTip( _( "根据当前板层叠厚度与介电常数反算推荐线宽 W，并自动写入当前选中网络类" ) );
        m_calcApplyBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { applyImpedanceUiToSelectedRow( true ); } );
        rowC->Add( m_calcApplyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        m_recalcAllBtn = new wxButton( m_quickBar, wxID_ANY, _( "全部类重算" ),
                                       wxDefaultPosition, wxDefaultSize );
        m_recalcAllBtn->SetFont( smallFont );
        sizeStudioButton( m_recalcAllBtn, 92 );
        m_recalcAllBtn->SetToolTip( _( "按最新板层叠构批量重算所有已绑定阻抗的网络类线宽" ) );
        m_recalcAllBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { RefreshFromLiveStackupAndRecalc( true ); } );
        rowC->Add( m_recalcAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    }
    else
    {
        m_bindSchImpBtn = new wxButton( m_quickBar, wxID_ANY, _( "绑定目标阻抗" ),
                                        wxDefaultPosition, wxDefaultSize );
        m_bindSchImpBtn->SetFont( boldFont );
        sizeStudioButton( m_bindSchImpBtn, 122 );
        m_bindSchImpBtn->SetToolTip( _( "为当前原理图网络类记录目标阻抗；同步到 PCB 或导入时将自动按板层叠算线宽" ) );
        m_bindSchImpBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { applyImpedanceUiToSelectedRow( true ); } );
        rowC->Add( m_bindSchImpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    }

    m_impResultText = new wxStaticText( m_quickBar, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    m_impResultText->SetFont( boldFont );
    rowC->Add( m_impResultText, 1, wxALIGN_CENTER_VERTICAL );
    leftForm->Add( rowC, 0, wxEXPAND );

    bodyH->Add( leftForm, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    // Right Column: Live Transmission-Line Cross-Section Diagram
    m_impDiagramCanvas = new ImpedanceCrossSectionPanel( m_quickBar );
    bodyH->Add( m_impDiagramCanvas, 0, wxALIGN_CENTER_VERTICAL );

    outerV->Add( bodyH, 0, wxEXPAND | wxALL, FromDIP( 8 ) );

    m_impModeChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingImpUi )
            return;
        const int mode = m_impModeChoice->GetSelection();
        if( mode == 1 && ( m_impTargetCombo->GetValue() == wxS( "90" ) || m_impTargetCombo->GetValue().IsEmpty() ) )
            m_impTargetCombo->SetValue( wxS( "50" ) );
        else if( mode == 2 && ( m_impTargetCombo->GetValue() == wxS( "50" ) || m_impTargetCombo->GetValue().IsEmpty() ) )
            m_impTargetCombo->SetValue( wxS( "90" ) );
        rebuildImpedanceModelChoices( mode == 2, 0 );
        applyImpedanceUiToSelectedRow( false );
        updateImpedanceDiagram();
    } );
    if( m_impLayerChoice )
        m_impLayerChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateImpedanceDiagram(); } );
    if( m_impModelChoice )
        m_impModelChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { updateImpedanceDiagram(); } );
    if( m_impTargetCombo )
    {
        m_impTargetCombo->Bind( wxEVT_COMBOBOX, [this]( wxCommandEvent& ) { updateImpedanceDiagram(); } );
        m_impTargetCombo->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { updateImpedanceDiagram(); } );
    }
    if( m_impGapCtrl )
        m_impGapCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { updateImpedanceDiagram(); } );

    m_quickBar->SetSizer( outerV );
    rootSizer->Insert( 0, m_quickBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );
    Layout();
}


void PANEL_SETUP_NETCLASSES::updateImpedanceDiagram()
{
    auto* diag = dynamic_cast<ImpedanceCrossSectionPanel*>( m_impDiagramCanvas );
    if( !diag )
        return;

    ImpedanceCrossSectionPanel::State st;
    st.mode         = m_impModeChoice ? m_impModeChoice->GetSelection() : 0;
    st.imperial     = m_lastGapImperial;
    st.netclassName = getSelectedNetclassName();
    st.layerName    = ( m_impLayerChoice && m_impLayerChoice->GetSelection() != wxNOT_FOUND )
                          ? m_impLayerChoice->GetStringSelection()
                          : wxString( wxS( "F.Cu" ) );
    if( m_impTargetCombo )
        m_impTargetCombo->GetValue().ToCDouble( &st.targetOhms );

    int modelKind = 0;
    if( m_impModelChoice )
    {
        const int msel = m_impModelChoice->GetSelection();
        if( msel >= 0 && msel < static_cast<int>( m_modelChoiceKinds.size() ) )
            modelKind = m_modelChoiceKinds[static_cast<size_t>( msel )];
    }
    using M = lixteen::pcb::ImpedanceModelKind;
    const M mk = static_cast<M>( modelKind );
    const lixteen::pcb::StackupSnapshot snap = getEffectiveStackupSnapshot();
    const int layerIdx = m_impLayerChoice ? std::max( 0, m_impLayerChoice->GetSelection() ) : 0;
    const bool innerLayer = ( layerIdx > 0 && layerIdx + 1 < static_cast<int>( snap.copper_layers.size() ) );
    st.isStripline = ( mk == M::InnerStripline || mk == M::InnerDiffStripline ||
                       ( mk == M::AutoByLayer && innerLayer ) );
    st.isCoplanar  = ( mk == M::OuterGcpwSingle || mk == M::OuterGcpwDiff );

    if( !snap.dielectrics.empty() )
    {
        const size_t di = std::min<size_t>( static_cast<size_t>( std::max( 0, layerIdx ) ),
                                            snap.dielectrics.size() - 1 );
        st.dielectricMm = snap.dielectrics[di].thickness_mm;
        st.er           = snap.dielectrics[di].epsilon_r;
    }

    if( m_impGapCtrl )
    {
        double rawGap = 0.0;
        if( m_impGapCtrl->GetValue().ToCDouble( &rawGap ) && rawGap > 0.0 )
            st.gapMm = m_lastGapImperial ? ( rawGap * 0.0254 ) : rawGap;
    }

    bool matchedStoredRule = false;
    for( const auto& r : m_projectImpedanceCfg.rules )
    {
        if( r.scope_kind == "netclass" && wxString::FromUTF8( r.scope_name ).IsSameAs( st.netclassName, false ) &&
            r.enabled && r.computed_width_mm > 0.0 && r.is_differential == ( st.mode == 2 )
            && std::abs( r.target_ohms - st.targetOhms ) < 0.5 && static_cast<int>( r.model ) == modelKind
            && wxString::FromUTF8( r.preferred_layer ).IsSameAs( st.layerName, false )
            && std::abs( r.preferred_gap_mm - st.gapMm ) < 0.005 )
        {
            st.widthMm = r.computed_width_mm;
            if( r.computed_gap_mm > 0.01 )
                st.gapMm = r.computed_gap_mm;
            lixteen::pcb::ImpedanceGeometryParams ep;
            ep.copper_layer_index  = std::clamp( layerIdx, 0, std::max( 0, static_cast<int>( snap.copper_layers.size() ) - 1 ) );
            ep.model               = r.model;
            ep.is_differential     = r.is_differential;
            ep.width_mm            = st.widthMm;
            ep.diff_gap_mm         = st.gapMm;
            ep.coplanar_gnd_gap_mm = st.gapMm;
            const auto ev          = lixteen::pcb::AnalyzeTraceImpedance( snap, ep );
            st.actualOhms          = r.is_differential ? ev.zdiff_ohms : ev.z0_ohms;
            matchedStoredRule      = true;
            break;
        }
    }

    if( !matchedStoredRule && st.mode > 0 && !m_isEEschema && st.targetOhms >= 10.0 && st.targetOhms <= 200.0 )
    {
        lixteen::pcb::ImpedanceSynthesisRequest req;
        req.is_differential    = ( st.mode == 2 );
        req.target_ohms        = st.targetOhms;
        req.model              = mk;
        req.copper_layer_index = std::clamp( layerIdx, 0, std::max( 0, static_cast<int>( snap.copper_layers.size() ) - 1 ) );
        req.preferred_gap_mm   = std::clamp( st.gapMm, 0.08, 1.50 );
        const auto res         = lixteen::pcb::SynthesizeImpedanceGeometry( snap, req );
        if( res.ok )
        {
            st.widthMm    = res.width_mm;
            st.gapMm      = ( res.gap_mm > 0.01 ) ? res.gap_mm : req.preferred_gap_mm;
            st.actualOhms = res.achieved_ohms;

            if( !m_syncingImpUi && m_impResultText )
            {
                if( req.is_differential )
                {
                    m_impResultText->SetLabel( m_lastGapImperial
                            ? wxString::Format( _( "预估差分 %.1f/%.1f mil (%.1fΩ) · 点击左侧写入" ),
                                                st.widthMm / 0.0254, st.gapMm / 0.0254, st.actualOhms )
                            : wxString::Format( _( "预估差分 %.3f/%.3f mm (%.1fΩ) · 点击左侧写入" ),
                                                st.widthMm, st.gapMm, st.actualOhms ) );
                }
                else
                {
                    m_impResultText->SetLabel( m_lastGapImperial
                            ? wxString::Format( _( "预估线宽 %.1f mil (%.1fΩ) · 点击左侧写入" ),
                                                st.widthMm / 0.0254, st.actualOhms )
                            : wxString::Format( _( "预估线宽 %.3f mm (%.1fΩ) · 点击左侧写入" ),
                                                st.widthMm, st.actualOhms ) );
                }
                if( m_quickBar )
                    m_quickBar->Layout();
            }
        }
    }

    diag->SetState( st );
}


void PANEL_SETUP_NETCLASSES::rebuildImpedanceModelChoices( bool aIsDiff, int aPreferredModel )
{
    if( !m_impModelChoice )
        return;

    m_impModelChoice->Clear();
    m_modelChoiceKinds.clear();

    using M = lixteen::pcb::ImpedanceModelKind;
    std::vector<M> models;
    if( aIsDiff )
        models = { M::AutoByLayer, M::OuterDiffMicrostrip, M::InnerDiffStripline, M::OuterGcpwDiff };
    else
        models = { M::AutoByLayer, M::OuterMicrostrip, M::CoatedMicrostrip, M::InnerStripline, M::OuterGcpwSingle };

    int selIdx = 0;
    for( size_t i = 0; i < models.size(); ++i )
    {
        const int kind = static_cast<int>( models[i] );
        m_modelChoiceKinds.push_back( kind );
        const std::string_view sv = lixteen::pcb::ImpedanceModelDisplayName( models[i] );
        m_impModelChoice->Append( wxString::FromUTF8( sv.data(), sv.size() ) );
        if( kind == aPreferredModel )
            selIdx = static_cast<int>( i );
    }

    if( m_impModelChoice->GetCount() > 0 )
        m_impModelChoice->SetSelection( selIdx );
}


lixteen::pcb::StackupSnapshot PANEL_SETUP_NETCLASSES::getEffectiveStackupSnapshot() const
{
    lixteen::pcb::StackupSnapshot snap;
    if( LixteenGetLiveDialogStackup( snap ) && !snap.copper_layers.empty() )
        return snap;

    if( !m_projectImpedanceCfg.active_stackup_preset_id.empty() )
    {
        if( const auto* p = lixteen::pcb::FindJlcpcbPresetById( m_projectImpedanceCfg.active_stackup_preset_id ) )
            return p->stackup;
    }

    if( const auto* jlc4 = lixteen::pcb::FindJlcpcbPresetById( "JLC04161H-3313" ) )
        return jlc4->stackup;

    snap.NormalizeDefaultIfEmpty( 4 );
    return snap;
}


int PANEL_SETUP_NETCLASSES::findNetclassRowIndex( const wxString& aName ) const
{
    if( !m_netclassGrid || aName.IsEmpty() )
        return wxNOT_FOUND;

    for( int row = 0; row < m_netclassGrid->GetNumberRows(); ++row )
    {
        if( m_netclassGrid->GetCellValue( row, GRID_NAME ).IsSameAs( aName, false ) )
            return row;
    }

    return wxNOT_FOUND;
}


wxString PANEL_SETUP_NETCLASSES::getSelectedNetclassName() const
{
    if( !m_netclassGrid || m_netclassGrid->GetNumberRows() == 0 )
        return NETCLASS::Default;

    int row = m_netclassGrid->GetGridCursorRow();
    if( row < 0 || row >= m_netclassGrid->GetNumberRows() )
        row = 0;

    wxString name = m_netclassGrid->GetCellValue( row, GRID_NAME );
    return name.IsEmpty() ? wxString( NETCLASS::Default ) : name;
}


void PANEL_SETUP_NETCLASSES::syncImpedanceControlsFromSelectedRow()
{
    if( !m_impModeChoice || !m_impSelectedLabel )
        return;

    m_syncingImpUi = true;
    const wxString ncName = getSelectedNetclassName();
    m_impSelectedLabel->SetLabel( wxString::Format( _( "当前类 [%s] 阻抗：" ), ncName ) );

    const lixteen::pcb::NetImpedanceRule* foundRule = nullptr;
    const std::string ncStd = ncName.ToStdString();
    for( const auto& r : m_projectImpedanceCfg.rules )
    {
        if( r.scope_kind == "netclass" && wxString::FromUTF8( r.scope_name ).IsSameAs( ncName, false ) )
        {
            foundRule = &r;
            break;
        }
    }

    bool   inferredDiff   = false;
    double inferredOhms   = 0.0;
    const bool hasInferred = !foundRule
                             && lixteen::pcb::TryInferImpedanceFromIdentifier( ncStd, inferredDiff, inferredOhms );

    if( foundRule && foundRule->enabled )
    {
        m_impModeChoice->SetSelection( foundRule->is_differential ? 2 : 1 );
        m_impTargetCombo->SetValue( wxString::Format( wxS( "%.1f" ), foundRule->target_ohms ) );
        rebuildImpedanceModelChoices( foundRule->is_differential, static_cast<int>( foundRule->model ) );

        if( m_impLayerChoice && m_impLayerChoice->GetCount() > 0 )
        {
            const lixteen::pcb::StackupSnapshot snap = getEffectiveStackupSnapshot();
            const int lidx = lixteen::pcb::ResolveCopperLayerIndexByName( snap, foundRule->preferred_layer );
            if( lidx >= 0 && lidx < static_cast<int>( m_impLayerChoice->GetCount() ) )
                m_impLayerChoice->SetSelection( lidx );
        }
        if( m_impGapCtrl )
        {
            const double gapMm = std::max( 0.08, foundRule->preferred_gap_mm );
            m_impGapCtrl->ChangeValue( m_lastGapImperial
                                               ? wxString::Format( wxS( "%.1f" ), gapMm / 0.0254 )
                                               : wxString::Format( wxS( "%.3f" ), gapMm ) );
        }

        if( m_impResultText )
        {
            if( m_isEEschema )
            {
                m_impResultText->SetLabel( wxString::Format(
                        _( "已绑定 %s %.1fΩ · 同步 PCB 时自动算线宽" ),
                        foundRule->is_differential ? _( "差分" ) : _( "单端" ),
                        foundRule->target_ohms ) );
            }
            else if( foundRule->computed_width_mm > 0.0 )
            {
                const lixteen::pcb::StackupSnapshot snap = getEffectiveStackupSnapshot();
                lixteen::pcb::ImpedanceGeometryParams evalP;
                evalP.copper_layer_index  = lixteen::pcb::ResolveCopperLayerIndexByName( snap, foundRule->preferred_layer );
                evalP.model               = foundRule->model;
                evalP.is_differential     = foundRule->is_differential;
                evalP.width_mm            = foundRule->computed_width_mm;
                evalP.diff_gap_mm         = ( foundRule->computed_gap_mm > 0.01 ) ? foundRule->computed_gap_mm : foundRule->preferred_gap_mm;
                evalP.coplanar_gnd_gap_mm = foundRule->preferred_gap_mm;
                const auto evalRes        = lixteen::pcb::AnalyzeTraceImpedance( snap, evalP );
                const double actualOhms   = foundRule->is_differential ? evalRes.zdiff_ohms : evalRes.z0_ohms;

                if( foundRule->is_differential )
                {
                    const double gapMm = ( foundRule->computed_gap_mm > 0.01 ? foundRule->computed_gap_mm : foundRule->preferred_gap_mm );
                    if( m_lastGapImperial )
                    {
                        m_impResultText->SetLabel( wxString::Format(
                                _( "→ 差分 %.1f/%.1f mil (实算 %.1fΩ)" ),
                                foundRule->computed_width_mm / 0.0254, gapMm / 0.0254, actualOhms ) );
                    }
                    else
                    {
                        m_impResultText->SetLabel( wxString::Format(
                                _( "→ 差分 %.3f/%.3f mm (实算 %.1fΩ)" ),
                                foundRule->computed_width_mm, gapMm, actualOhms ) );
                    }
                }
                else
                {
                    if( m_lastGapImperial )
                    {
                        m_impResultText->SetLabel( wxString::Format(
                                _( "→ 线宽 %.1f mil (实算 %.1fΩ)" ),
                                foundRule->computed_width_mm / 0.0254, actualOhms ) );
                    }
                    else
                    {
                        m_impResultText->SetLabel( wxString::Format(
                                _( "→ 线宽 %.3f mm (实算 %.1fΩ)" ),
                                foundRule->computed_width_mm, actualOhms ) );
                    }
                }
            }
            else
            {
                m_impResultText->SetLabel( _( "已启用 · 点击「按层叠算线宽」写入规则" ) );
            }
        }
    }
    else if( hasInferred )
    {
        m_impModeChoice->SetSelection( inferredDiff ? 2 : 1 );
        m_impTargetCombo->SetValue( wxString::Format( wxS( "%.1f" ), inferredOhms ) );
        rebuildImpedanceModelChoices( inferredDiff, 0 );
        if( m_impResultText )
        {
            m_impResultText->SetLabel( wxString::Format(
                    _( "名称含 %s %.0fΩ 标识 · 点击右侧按钮即可生效" ),
                    inferredDiff ? _( "差分" ) : _( "单端" ), inferredOhms ) );
        }
    }
    else
    {
        m_impModeChoice->SetSelection( 0 );
        rebuildImpedanceModelChoices( false, 0 );
        if( m_impResultText )
            m_impResultText->SetLabel( m_isEEschema ? _( "未绑定受控阻抗" ) : _( "常规布线（无阻抗约束）" ) );
    }

    const int mode = m_impModeChoice->GetSelection();
    if( m_impTargetCombo )
        m_impTargetCombo->Enable( mode > 0 );
    if( m_impLayerChoice )
        m_impLayerChoice->Enable( mode > 0 );
    if( m_impModelChoice )
        m_impModelChoice->Enable( mode > 0 );
    if( m_impGapCtrl )
        m_impGapCtrl->Enable( mode == 2 );
    if( m_calcApplyBtn )
        m_calcApplyBtn->Enable( mode > 0 );
    if( m_bindSchImpBtn )
        m_bindSchImpBtn->Enable( mode > 0 );

    if( m_quickBar )
        m_quickBar->Layout();
    updateImpedanceDiagram();
    m_syncingImpUi = false;
}


bool PANEL_SETUP_NETCLASSES::applyImpedanceUiToSelectedRow( bool aShowWarningOnError )
{
    if( !m_impModeChoice || !m_impTargetCombo )
        return false;

    const wxString ncName = getSelectedNetclassName();
    const int      mode   = m_impModeChoice->GetSelection();

    if( mode == 0 )
    {
        for( auto& r : m_projectImpedanceCfg.rules )
        {
            if( r.scope_kind == "netclass" && wxString::FromUTF8( r.scope_name ).IsSameAs( ncName, false ) )
                r.enabled = false;
        }
        syncImpedanceControlsFromSelectedRow();
        return true;
    }

    double targetOhms = 50.0;
    if( !m_impTargetCombo->GetValue().ToDouble( &targetOhms ) || targetOhms < 10.0 || targetOhms > 200.0 )
    {
        if( aShowWarningOnError )
            DisplayErrorMessage( this, _( "请输入有效的特性阻抗目标值（10 ~ 200 Ω）。" ) );
        return false;
    }

    const bool isDiff = ( mode == 2 );

    if( m_isEEschema )
    {
        bool updated = false;
        for( auto& r : m_projectImpedanceCfg.rules )
        {
            if( r.scope_kind == "netclass" && wxString::FromUTF8( r.scope_name ).IsSameAs( ncName, false ) )
            {
                r.enabled         = true;
                r.is_differential = isDiff;
                r.target_ohms     = targetOhms;
                updated           = true;
                break;
            }
        }
        if( !updated )
        {
            lixteen::pcb::NetImpedanceRule r;
            r.id              = ncName.ToStdString();
            r.scope_kind      = "netclass";
            r.scope_name      = ncName.ToStdString();
            r.enabled         = true;
            r.is_differential = isDiff;
            r.target_ohms     = targetOhms;
            m_projectImpedanceCfg.rules.push_back( std::move( r ) );
        }
        syncImpedanceControlsFromSelectedRow();
        return true;
    }

    int modelKind = 0;
    if( m_impModelChoice )
    {
        const int sel = m_impModelChoice->GetSelection();
        if( sel >= 0 && sel < static_cast<int>( m_modelChoiceKinds.size() ) )
            modelKind = m_modelChoiceKinds[static_cast<size_t>( sel )];
    }

    const int layerIdx = m_impLayerChoice ? std::max( 0, m_impLayerChoice->GetSelection() ) : 0;
    double gapMm = 0.15;
    if( m_impGapCtrl )
    {
        double rawGap = 0.0;
        if( m_impGapCtrl->GetValue().ToDouble( &rawGap ) && rawGap > 0.0 )
            gapMm = m_lastGapImperial ? ( rawGap * 0.0254 ) : rawGap;
    }
    gapMm = std::clamp( gapMm, 0.08, 1.50 );

    const bool ok = CalculateAndApplyNetclassImpedance( ncName, isDiff, targetOhms, modelKind, layerIdx, gapMm );
    if( !ok && aShowWarningOnError && m_impResultText )
        DisplayErrorMessage( this, m_impResultText->GetLabel() );
    return ok;
}


bool PANEL_SETUP_NETCLASSES::CalculateAndApplyNetclassImpedance( const wxString& aNetclassName,
                                                                 bool            aIsDiff,
                                                                 double          aTargetOhms,
                                                                 int             aModelKind,
                                                                 int             aLayerIndex,
                                                                 double          aPreferredGapMm )
{
    const int row = findNetclassRowIndex( aNetclassName );
    if( row == wxNOT_FOUND )
        return false;

    const lixteen::pcb::StackupSnapshot snap = getEffectiveStackupSnapshot();

    lixteen::pcb::ImpedanceSynthesisRequest req;
    req.is_differential    = aIsDiff;
    req.target_ohms        = aTargetOhms;
    req.model              = static_cast<lixteen::pcb::ImpedanceModelKind>( aModelKind );
    req.copper_layer_index = std::clamp( aLayerIndex, 0, std::max( 0, static_cast<int>( snap.copper_layers.size() ) - 1 ) );
    req.preferred_gap_mm   = ( aPreferredGapMm > 0.04 ) ? aPreferredGapMm : ( aIsDiff ? 0.15 : 0.20 );

    const auto res = lixteen::pcb::SynthesizeImpedanceGeometry( snap, req );
    if( !res.ok )
    {
        if( m_impResultText )
            m_impResultText->SetLabel( wxString::FromUTF8( res.note ) );
        return false;
    }

    if( aIsDiff )
    {
        m_netclassGrid->SetOptionalUnitValue( row, GRID_DIFF_PAIR_WIDTH,
                                              std::optional<int>( pcbIUScale.mmToIU( res.width_mm ) ) );
        m_netclassGrid->SetOptionalUnitValue( row, GRID_DIFF_PAIR_GAP,
                                              std::optional<int>( pcbIUScale.mmToIU( res.gap_mm ) ) );
    }
    else
    {
        m_netclassGrid->SetOptionalUnitValue( row, GRID_TRACKSIZE,
                                              std::optional<int>( pcbIUScale.mmToIU( res.width_mm ) ) );
    }

    const std::string layerName = lixteen::pcb::CopperLayerDisplayName( snap, req.copper_layer_index );
    bool              updated   = false;
    for( auto& r : m_projectImpedanceCfg.rules )
    {
        if( r.scope_kind == "netclass" && wxString::FromUTF8( r.scope_name ).IsSameAs( aNetclassName, false ) )
        {
            r.enabled           = true;
            r.is_differential   = aIsDiff;
            r.target_ohms       = aTargetOhms;
            r.model             = req.model;
            r.preferred_layer   = layerName;
            r.preferred_gap_mm  = req.preferred_gap_mm;
            r.computed_width_mm = res.width_mm;
            r.computed_gap_mm   = res.gap_mm;
            updated             = true;
            break;
        }
    }

    if( !updated )
    {
        lixteen::pcb::NetImpedanceRule r;
        r.id                = aNetclassName.ToStdString();
        r.scope_kind        = "netclass";
        r.scope_name        = aNetclassName.ToStdString();
        r.enabled           = true;
        r.is_differential   = aIsDiff;
        r.target_ohms       = aTargetOhms;
        r.model             = req.model;
        r.preferred_layer   = layerName;
        r.preferred_gap_mm  = req.preferred_gap_mm;
        r.computed_width_mm = res.width_mm;
        r.computed_gap_mm   = res.gap_mm;
        m_projectImpedanceCfg.rules.push_back( std::move( r ) );
    }

    m_netclassesDirty = true;
    m_netclassGrid->ForceRefresh();
    if( getSelectedNetclassName().IsSameAs( aNetclassName, false ) )
        syncImpedanceControlsFromSelectedRow();
    return true;
}


void PANEL_SETUP_NETCLASSES::RefreshFromLiveStackupAndRecalc( bool aAutoApply )
{
    const lixteen::pcb::StackupSnapshot snap = getEffectiveStackupSnapshot();

    if( m_impStackupBadge )
    {
        if( m_isEEschema )
        {
            m_impStackupBadge->SetLabel( _( "在原理图绑定目标阻抗后，更新到 PCB 或外部导入时自动算线宽" ) );
        }
        else
        {
            const std::string matchedId = lixteen::pcb::MatchClosestJlcpcbPresetId( snap );
            wxString presetTxt = matchedId.empty() ? _( "自定义叠构" ) : wxString::FromUTF8( matchedId );
            const bool isImp   = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
            if( isImp )
            {
                m_impStackupBadge->SetLabel( wxString::Format( _( "参考叠构: %s (%d层 · 总厚 %.1f mil)" ),
                                                               presetTxt, snap.copper_layer_count,
                                                               snap.TotalThicknessMm() / 0.0254 ) );
            }
            else
            {
                m_impStackupBadge->SetLabel( wxString::Format( _( "参考叠构: %s (%d层 · 总厚 %.2f mm)" ),
                                                               presetTxt, snap.copper_layer_count,
                                                               snap.TotalThicknessMm() ) );
            }
        }
    }

    if( m_impLayerChoice )
    {
        const int prevSel = m_impLayerChoice->GetSelection();
        m_impLayerChoice->Clear();
        for( size_t i = 0; i < snap.copper_layers.size(); ++i )
        {
            const std::string disp = lixteen::pcb::CopperLayerDisplayName( snap, static_cast<int>( i ) );
            m_impLayerChoice->Append( wxString::FromUTF8( disp ) );
        }
        if( m_impLayerChoice->GetCount() > 0 )
            m_impLayerChoice->SetSelection( std::clamp( prevSel == wxNOT_FOUND ? 0 : prevSel, 0,
                                                        static_cast<int>( m_impLayerChoice->GetCount() ) - 1 ) );
    }

    if( aAutoApply && !m_isEEschema )
    {
        const auto rulesCopy = m_projectImpedanceCfg.rules;
        for( const auto& r : rulesCopy )
        {
            if( !r.enabled || r.scope_kind != "netclass" )
                continue;
            const wxString ncName = wxString::FromUTF8( r.scope_name );
            if( findNetclassRowIndex( ncName ) == wxNOT_FOUND )
                continue;
            const int layerIdx = lixteen::pcb::ResolveCopperLayerIndexByName( snap, r.preferred_layer );
            (void)CalculateAndApplyNetclassImpedance( ncName, r.is_differential, r.target_ohms,
                                                      static_cast<int>( r.model ), layerIdx,
                                                      r.preferred_gap_mm );
        }
    }

    syncImpedanceControlsFromSelectedRow();
    formatNetclassGridValuesCleanly();
    refreshAllegroAllNetsGrid();
    if( m_quickBar )
        m_quickBar->Layout();
}


void PANEL_SETUP_NETCLASSES::formatNetclassGridValuesCleanly()
{
    if( !m_netclassGrid )
        return;

    static const int kUnitCols[] = {
        GRID_CLEARANCE, GRID_TRACKSIZE, GRID_VIASIZE, GRID_VIADRILL,
        GRID_uVIASIZE, GRID_uVIADRILL, GRID_DIFF_PAIR_WIDTH, GRID_DIFF_PAIR_GAP,
        GRID_WIREWIDTH, GRID_BUSWIDTH
    };

    for( int r = 0; r < m_netclassGrid->GetNumberRows(); ++r )
    {
        for( int col : kUnitCols )
        {
            if( m_netclassGrid->GetColSize( col ) <= 0 )
                continue;
            wxString raw = m_netclassGrid->GetCellValue( r, col ).Trim( true ).Trim( false );
            if( raw.IsEmpty() )
                continue;

            wxString unitSuffix;
            wxString numPart = raw;
            if( raw.EndsWith( wxS( " mils" ) ) || raw.EndsWith( wxS( "mils" ) ) )
            {
                unitSuffix = wxS( " mil" );
                numPart.Replace( wxS( "mils" ), wxEmptyString );
            }
            else if( raw.EndsWith( wxS( " mil" ) ) || raw.EndsWith( wxS( "mil" ) ) )
            {
                unitSuffix = wxS( " mil" );
                numPart.Replace( wxS( "mil" ), wxEmptyString );
            }
            else if( raw.EndsWith( wxS( " mm" ) ) || raw.EndsWith( wxS( "mm" ) ) )
            {
                unitSuffix = wxS( " mm" );
                numPart = numPart.Left( numPart.Length() - 2 );
            }
            else
            {
                continue;
            }

            numPart.Trim( true ).Trim( false );
            double v = 0.0;
            if( numPart.ToCDouble( &v ) )
            {
                wxString clean = ( unitSuffix == wxS( " mil" ) )
                                 ? wxString::Format( wxS( "%.2f" ), v )
                                 : wxString::Format( wxS( "%.3f" ), v );
                if( clean.Contains( wxS( "." ) ) )
                {
                    while( clean.EndsWith( wxS( "0" ) ) )
                        clean.RemoveLast();
                    if( clean.EndsWith( wxS( "." ) ) )
                        clean.RemoveLast();
                }
                clean += unitSuffix;
                if( clean != raw )
                    m_netclassGrid->SetCellValue( r, col, clean );
            }
        }
    }
}


wxString PANEL_SETUP_NETCLASSES::resolveNetclassImpedanceTag( const wxString& aNetclassName ) const
{
    for( const auto& r : m_projectImpedanceCfg.rules )
    {
        if( r.enabled && r.scope_kind == "netclass"
            && wxString::FromUTF8( r.scope_name ).IsSameAs( aNetclassName, false ) )
        {
            return wxString::Format( wxS( "%s %.0fΩ" ),
                                     r.is_differential ? _( "差分" ) : _( "单端" ),
                                     r.target_ohms );
        }
    }

    bool   infDiff = false;
    double infOhms = 0.0;
    if( lixteen::pcb::TryInferImpedanceFromIdentifier( aNetclassName.ToStdString(), infDiff, infOhms ) )
    {
        return wxString::Format( wxS( "%s %.0fΩ (自动识别)" ),
                                 infDiff ? _( "差分" ) : _( "单端" ), infOhms );
    }

    // Also catch numeric-named imported AD/Allegro classes like "100", "90", "85", "50"
    double numVal = 0.0;
    if( aNetclassName.ToCDouble( &numVal ) )
    {
        if( std::abs( numVal - 50.0 ) < 0.5 || std::abs( numVal - 75.0 ) < 0.5 )
            return wxString::Format( _( "单端 %.0fΩ (按类名识别)" ), numVal );
        if( numVal >= 80.0 && numVal <= 125.0 )
            return wxString::Format( _( "差分 %.0fΩ (按类名识别)" ), numVal );
    }

    return _( "常规 (无阻抗)" );
}


wxString PANEL_SETUP_NETCLASSES::resolveEffectiveCellForNetclass( const wxString& aNetclassName, int aCol ) const
{
    if( !m_netclassGrid || m_netclassGrid->GetNumberRows() == 0 )
        return wxS( "-" );

    int row = findNetclassRowIndex( aNetclassName );
    if( row != wxNOT_FOUND )
    {
        wxString v = m_netclassGrid->GetCellValue( row, aCol ).Trim( true ).Trim( false );
        if( !v.IsEmpty() )
            return v;
    }

    // Fallback to Default netclass (last row)
    const int defRow = m_netclassGrid->GetNumberRows() - 1;
    wxString defV = m_netclassGrid->GetCellValue( defRow, aCol ).Trim( true ).Trim( false );
    return defV.IsEmpty() ? wxString( wxS( "-" ) ) : defV;
}


void PANEL_SETUP_NETCLASSES::buildAllegroAllNetsView()
{
    if( !m_membershipPane )
        return;

    wxSizer* memSizer = m_membershipPane->GetSizer();
    if( !memSizer )
        return;

    wxFont baseF  = GetFont();
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    // Top toggle bar inside m_membershipPane
    m_membershipToggleBar = new wxPanel( m_membershipPane, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* barRow = new wxBoxSizer( wxHORIZONTAL );

    m_btnViewAllNets = new wxButton( m_membershipToggleBar, wxID_ANY,
                                     _( "全板网络实时约束总览" ),
                                     wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    m_btnViewAllNets->SetFont( smallF );
    m_btnViewPatternRules = new wxButton( m_membershipToggleBar, wxID_ANY,
                                          _( "批量通配符分配规则" ),
                                          wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    m_btnViewPatternRules->SetFont( smallF );

    barRow->Add( m_btnViewAllNets, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    barRow->Add( m_btnViewPatternRules, 0, wxALIGN_CENTER_VERTICAL );
    barRow->AddStretchSpacer( 1 );
    m_membershipToggleBar->SetSizer( barRow );

    // Build Allegro All-Nets container
    m_allNetsContainer = new wxPanel( m_membershipPane, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* allV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* filterRow = new wxBoxSizer( wxHORIZONTAL );
    m_allNetsSearchCtrl = new wxTextCtrl( m_allNetsContainer, wxID_ANY, wxEmptyString,
                                          wxDefaultPosition, wxSize( FromDIP( 240 ), FromDIP( 25 ) ) );
    m_allNetsSearchCtrl->SetHint( _( "搜索网络名 / 网络类 / 阻抗 (如 MIPI / 50 / USB)..." ) );
    m_allNetsSearchCtrl->SetFont( smallF );
    filterRow->Add( m_allNetsSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxArrayString filters;
    filters.Add( _( "显示全部网络" ) );
    filters.Add( _( "仅受控阻抗 / 非默认类" ) );
    filters.Add( _( "仅差分对 (_P/_N / +/-)" ) );
    m_allNetsFilterChoice = new wxChoice( m_allNetsContainer, wxID_ANY, wxDefaultPosition,
                                          wxSize( FromDIP( 168 ), -1 ), filters );
    m_allNetsFilterChoice->SetSelection( 0 );
    m_allNetsFilterChoice->SetFont( smallF );
    filterRow->Add( m_allNetsFilterChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_allNetsCountLbl = new wxStaticText( m_allNetsContainer, wxID_ANY, wxEmptyString );
    m_allNetsCountLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_allNetsCountLbl->SetFont( smallF );
    filterRow->Add( m_allNetsCountLbl, 0, wxALIGN_CENTER_VERTICAL );
    allV->Add( filterRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_allNetsGrid = new wxGrid( m_allNetsContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize );
    m_allNetsGrid->CreateGrid( 0, 7 );
    m_allNetsGrid->SetRowLabelSize( 0 );
    m_allNetsGrid->SetColLabelSize( FromDIP( 26 ) );
    m_allNetsGrid->SetDefaultRowSize( FromDIP( 24 ), true );
    m_allNetsGrid->EnableDragRowSize( false );
    m_allNetsGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_allNetsGrid->SetFont( smallF );
    m_allNetsGrid->SetLabelFont( smallF );

    m_allNetsGrid->SetColLabelValue( 0, _( "网络名称 (Net)" ) );
    m_allNetsGrid->SetColLabelValue( 1, _( "所属网络类 (可下拉修改)" ) );
    m_allNetsGrid->SetColLabelValue( 2, _( "阻抗目标" ) );
    m_allNetsGrid->SetColLabelValue( 3, _( "生效线宽" ) );
    m_allNetsGrid->SetColLabelValue( 4, _( "生效间距" ) );
    m_allNetsGrid->SetColLabelValue( 5, _( "差分宽 / 间距" ) );
    m_allNetsGrid->SetColLabelValue( 6, _( "生效过孔 (外/孔)" ) );

    m_allNetsGrid->SetColSize( 0, FromDIP( 185 ) );
    m_allNetsGrid->SetColSize( 1, FromDIP( 126 ) );
    m_allNetsGrid->SetColSize( 2, FromDIP( 128 ) );
    m_allNetsGrid->SetColSize( 3, FromDIP( 86 ) );
    m_allNetsGrid->SetColSize( 4, FromDIP( 86 ) );
    m_allNetsGrid->SetColSize( 5, FromDIP( 116 ) );
    m_allNetsGrid->SetColSize( 6, FromDIP( 116 ) );

    allV->Add( m_allNetsGrid, 1, wxEXPAND );
    m_allNetsContainer->SetSizer( allV );

    memSizer->Insert( 0, m_membershipToggleBar, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );
    memSizer->Add( m_allNetsContainer, 1, wxEXPAND );

    m_btnViewAllNets->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { switchMembershipViewMode( true ); } );
    m_btnViewPatternRules->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { switchMembershipViewMode( false ); } );
    m_allNetsSearchCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { refreshAllegroAllNetsGrid(); } );
    m_allNetsFilterChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshAllegroAllNetsGrid(); } );
    m_allNetsGrid->Bind( wxEVT_GRID_CELL_CHANGED, &PANEL_SETUP_NETCLASSES::onAllNetsCellChanged, this );
    m_allNetsGrid->Bind( wxEVT_GRID_SELECT_CELL, [this]( wxGridEvent& e )
    {
        const int r = e.GetRow();
        if( r >= 0 && r < m_allNetsGrid->GetNumberRows() )
        {
            const wxString ncName = m_allNetsGrid->GetCellValue( r, 1 );
            const int ncRow = findNetclassRowIndex( ncName );
            if( ncRow != wxNOT_FOUND && m_netclassGrid )
            {
                m_netclassGrid->SetGridCursor( ncRow, 0 );
                m_netclassGrid->SelectRow( ncRow );
                syncImpedanceControlsFromSelectedRow();
            }
        }
        e.Skip();
    } );

    switchMembershipViewMode( !m_isEEschema );
}


void PANEL_SETUP_NETCLASSES::switchMembershipViewMode( bool aShowAllNets )
{
    m_showingAllNetsView = aShowAllNets;

    if( m_allNetsContainer )
        m_allNetsContainer->Show( aShowAllNets );

    // Toggle visibility of the original pattern rules widgets inside m_membershipPane
    if( m_staticText5 )          m_staticText5->Show( !aShowAllNets );
    if( m_assignmentGrid )       m_assignmentGrid->Show( !aShowAllNets );
    if( m_matchingNets )         m_matchingNets->Show( !aShowAllNets );
    if( m_addAssignmentButton )  m_addAssignmentButton->Show( !aShowAllNets );
    if( m_removeAssignmentButton ) m_removeAssignmentButton->Show( !aShowAllNets );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    if( m_btnViewAllNets )
    {
        m_btnViewAllNets->SetName( aShowAllNets ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        m_btnViewAllNets->SetBackgroundColour( aShowAllNets ? pal.accentBlue : pal.btnCapsuleBg );
        m_btnViewAllNets->SetForegroundColour( aShowAllNets ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( m_btnViewAllNets );
        m_btnViewAllNets->Refresh( false );
    }
    if( m_btnViewPatternRules )
    {
        m_btnViewPatternRules->SetName( !aShowAllNets ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        m_btnViewPatternRules->SetBackgroundColour( !aShowAllNets ? pal.accentBlue : pal.btnCapsuleBg );
        m_btnViewPatternRules->SetForegroundColour( !aShowAllNets ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( m_btnViewPatternRules );
        m_btnViewPatternRules->Refresh( false );
    }

    if( aShowAllNets && m_netclassGrid && m_netclassGrid->GetNumberRows() > 0 )
        refreshAllegroAllNetsGrid();

    if( m_membershipPane )
        m_membershipPane->Layout();
}


void PANEL_SETUP_NETCLASSES::refreshAllegroAllNetsGrid()
{
    if( !m_allNetsGrid || !m_netclassGrid )
        return;

    m_syncingAllNetsUi = true;
    m_allNetsGrid->BeginBatch();

    if( m_allNetsGrid->GetNumberRows() > 0 )
        m_allNetsGrid->DeleteRows( 0, m_allNetsGrid->GetNumberRows() );

    // Build netclass dropdown list & pattern matchers in current table order
    wxArrayString ncChoices;
    for( int r = 0; r < m_netclassGrid->GetNumberRows(); ++r )
    {
        wxString nm = m_netclassGrid->GetCellValue( r, GRID_NAME ).Trim( true ).Trim( false );
        if( !nm.IsEmpty() )
            ncChoices.Add( nm );
    }
    wxGridCellAttr* col1Attr = new wxGridCellAttr;
    col1Attr->SetEditor( new wxGridCellChoiceEditor( ncChoices, false ) );
    m_allNetsGrid->SetColAttr( 1, col1Attr );

    // Snapshot assignment rules from m_assignmentGrid
    struct AssignRule { std::unique_ptr<EDA_COMBINED_MATCHER> matcher; wxString ncName; };
    std::vector<AssignRule> rules;
    if( m_assignmentGrid )
    {
        rules.reserve( m_assignmentGrid->GetNumberRows() );
        for( int r = 0; r < m_assignmentGrid->GetNumberRows(); ++r )
        {
            wxString pat = m_assignmentGrid->GetCellValue( r, 0 ).Trim( true ).Trim( false );
            wxString nc  = m_assignmentGrid->GetCellValue( r, 1 ).Trim( true ).Trim( false );
            if( !pat.IsEmpty() && !nc.IsEmpty() )
                rules.push_back( AssignRule{ std::make_unique<EDA_COMBINED_MATCHER>( pat, CTX_NETCLASS ), nc } );
        }
    }

    const wxString query = m_allNetsSearchCtrl
                           ? m_allNetsSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower()
                           : wxString();
    const int filterMode = m_allNetsFilterChoice ? m_allNetsFilterChoice->GetSelection() : 0;

    // Pre-cache effective display values per netclass (avoids 15,000+ grid lookups on 2,600-net boards!)
    struct CachedNcDisplay
    {
        wxString impTag;
        wxString trackSize;
        wxString clearance;
        wxString diffPairStr;
        wxString viaStr;
        bool     impIsRegular = false;
        bool     impIsDiff    = false;
        wxString ncLower;
        wxString impLower;
    };
    std::unordered_map<wxString, CachedNcDisplay> ncCache;
    ncCache.reserve( static_cast<size_t>( m_netclassGrid->GetNumberRows() ) + 2u );

    auto getNcDisplay = [&]( const wxString& aNcName ) -> const CachedNcDisplay&
    {
        auto it = ncCache.find( aNcName );
        if( it != ncCache.end() )
            return it->second;

        CachedNcDisplay d;
        d.impTag       = resolveNetclassImpedanceTag( aNcName );
        d.trackSize    = resolveEffectiveCellForNetclass( aNcName, GRID_TRACKSIZE );
        d.clearance    = resolveEffectiveCellForNetclass( aNcName, GRID_CLEARANCE );
        d.diffPairStr  = resolveEffectiveCellForNetclass( aNcName, GRID_DIFF_PAIR_WIDTH ) + wxS( " / " )
                       + resolveEffectiveCellForNetclass( aNcName, GRID_DIFF_PAIR_GAP );
        d.viaStr       = resolveEffectiveCellForNetclass( aNcName, GRID_VIASIZE ) + wxS( " / " )
                       + resolveEffectiveCellForNetclass( aNcName, GRID_VIADRILL );
        d.impIsRegular = d.impTag.StartsWith( _( "常规" ) );
        d.impIsDiff    = d.impTag.Contains( _( "差分" ) );
        d.ncLower      = aNcName.Lower();
        d.impLower     = d.impTag.Lower();
        return ncCache.emplace( aNcName, std::move( d ) ).first->second;
    };

    // Column-level read-only attributes (replaces 15,000+ per-cell SetReadOnly heap allocations!)
    for( int c : { 0, 2, 3, 4, 5, 6 } )
    {
        wxGridCellAttr* roAttr = new wxGridCellAttr;
        roAttr->SetReadOnly( true );
        m_allNetsGrid->SetColAttr( c, roAttr );
    }

    struct PendingNetRow
    {
        const wxString*        net;
        wxString               assignedNc;
        const CachedNcDisplay* disp;
    };
    std::vector<PendingNetRow> pendingRows;
    pendingRows.reserve( m_netNames.size() );

    const wxString defaultNc = NETCLASS::Default;
    for( const wxString& net : m_netNames )
    {
        if( net.IsEmpty() )
            continue;

        wxString assignedNc = defaultNc;
        for( auto& ar : rules )
        {
            if( ar.matcher && ar.matcher->StartsWith( net ) )
            {
                assignedNc = ar.ncName;
                break;
            }
        }

        const CachedNcDisplay& disp = getNcDisplay( assignedNc );

        if( filterMode == 1 )
        {
            if( assignedNc.IsSameAs( defaultNc, false ) && disp.impIsRegular )
                continue;
        }
        else if( filterMode == 2 )
        {
            const wxString up = net.Upper();
            const bool looksDiff = up.EndsWith( wxS( "_P" ) ) || up.EndsWith( wxS( "_N" ) )
                                || up.EndsWith( wxS( "+" ) )  || up.EndsWith( wxS( "-" ) )
                                || up.EndsWith( wxS( "_DP" ) ) || up.EndsWith( wxS( "_DN" ) )
                                || disp.impIsDiff;
            if( !looksDiff )
                continue;
        }

        if( !query.IsEmpty() )
        {
            if( !net.Lower().Contains( query )
                && !disp.ncLower.Contains( query )
                && !disp.impLower.Contains( query ) )
                continue;
        }

        pendingRows.push_back( PendingNetRow{ &net, std::move( assignedNc ), &disp } );
    }

    const int shown = static_cast<int>( pendingRows.size() );
    if( shown > 0 )
    {
        m_allNetsGrid->AppendRows( shown );
        for( int row = 0; row < shown; ++row )
        {
            const PendingNetRow& pr = pendingRows[static_cast<size_t>( row )];
            m_allNetsGrid->SetCellValue( row, 0, *pr.net );
            m_allNetsGrid->SetCellValue( row, 1, pr.assignedNc );
            m_allNetsGrid->SetCellValue( row, 2, pr.disp->impTag );
            m_allNetsGrid->SetCellValue( row, 3, pr.disp->trackSize );
            m_allNetsGrid->SetCellValue( row, 4, pr.disp->clearance );
            m_allNetsGrid->SetCellValue( row, 5, pr.disp->diffPairStr );
            m_allNetsGrid->SetCellValue( row, 6, pr.disp->viaStr );
        }
    }

    m_allNetsGrid->EndBatch();
    m_allNetsGrid->ForceRefresh();
    if( m_allNetsCountLbl )
        m_allNetsCountLbl->SetLabel( wxString::Format( _( "显示 %d / 共 %zu 条网络" ), shown, m_netNames.size() ) );

    m_syncingAllNetsUi = false;
}


void PANEL_SETUP_NETCLASSES::onAllNetsCellChanged( wxGridEvent& aEvent )
{
    if( m_syncingAllNetsUi || aEvent.GetCol() != 1 || !m_allNetsGrid || !m_assignmentGrid )
        return;

    const int row = aEvent.GetRow();
    const wxString netName = m_allNetsGrid->GetCellValue( row, 0 ).Trim( true ).Trim( false );
    const wxString newNc   = m_allNetsGrid->GetCellValue( row, 1 ).Trim( true ).Trim( false );
    if( netName.IsEmpty() || newNc.IsEmpty() )
        return;

    // Update existing exact-net rule in m_assignmentGrid or insert BEFORE the first wildcard/regex rule
    // so earlier wildcard rules (e.g. USB*) never swallow manual single-net overrides (e.g. USB_VBUS)!
    std::set<std::string> knownExactNets;
    for( const wxString& n : m_netNames )
    {
        if( !n.IsEmpty() )
            knownExactNets.insert( n.ToStdString() );
    }

    int existingRow      = wxNOT_FOUND;
    int firstWildcardRow = wxNOT_FOUND;
    for( int r = 0; r < m_assignmentGrid->GetNumberRows(); ++r )
    {
        const wxString rPat = m_assignmentGrid->GetCellValue( r, 0 ).Trim( true ).Trim( false );
        if( rPat == netName )
        {
            existingRow = r;
            break;
        }
        if( firstWildcardRow == wxNOT_FOUND
            && lixteen::pcb::IsWildcardOrRegexNetPattern( rPat.ToStdString(), &knownExactNets ) )
        {
            firstWildcardRow = r;
        }
    }

    if( existingRow != wxNOT_FOUND )
    {
        if( firstWildcardRow != wxNOT_FOUND && existingRow > firstWildcardRow )
        {
            m_assignmentGrid->DeleteRows( existingRow, 1 );
            m_assignmentGrid->InsertRows( firstWildcardRow, 1 );
            m_assignmentGrid->SetCellValue( firstWildcardRow, 0, netName );
            m_assignmentGrid->SetCellValue( firstWildcardRow, 1, newNc );
        }
        else
        {
            m_assignmentGrid->SetCellValue( existingRow, 1, newNc );
        }
    }
    else if( firstWildcardRow != wxNOT_FOUND )
    {
        m_assignmentGrid->InsertRows( firstWildcardRow, 1 );
        m_assignmentGrid->SetCellValue( firstWildcardRow, 0, netName );
        m_assignmentGrid->SetCellValue( firstWildcardRow, 1, newNc );
    }
    else
    {
        const int nr = m_assignmentGrid->GetNumberRows();
        m_assignmentGrid->AppendRows( 1 );
        m_assignmentGrid->SetCellValue( nr, 0, netName );
        m_assignmentGrid->SetCellValue( nr, 1, newNc );
    }

    // Immediately update effective rule columns for this net row
    m_syncingAllNetsUi = true;
    m_allNetsGrid->SetCellValue( row, 2, resolveNetclassImpedanceTag( newNc ) );
    m_allNetsGrid->SetCellValue( row, 3, resolveEffectiveCellForNetclass( newNc, GRID_TRACKSIZE ) );
    m_allNetsGrid->SetCellValue( row, 4, resolveEffectiveCellForNetclass( newNc, GRID_CLEARANCE ) );
    m_allNetsGrid->SetCellValue( row, 5,
            resolveEffectiveCellForNetclass( newNc, GRID_DIFF_PAIR_WIDTH ) + wxS( " / " )
            + resolveEffectiveCellForNetclass( newNc, GRID_DIFF_PAIR_GAP ) );
    m_allNetsGrid->SetCellValue( row, 6,
            resolveEffectiveCellForNetclass( newNc, GRID_VIASIZE ) + wxS( " / " )
            + resolveEffectiveCellForNetclass( newNc, GRID_VIADRILL ) );
    m_syncingAllNetsUi = false;
    m_allNetsGrid->ForceRefresh();
}
