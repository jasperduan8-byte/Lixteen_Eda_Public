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

#include <lixteen/pcb/drc_draft_files.h>
#include <wx/file.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>

#include <board_design_settings.h>
#include <lixteen/pcb/drc_rule_studio.h>
#include <board.h>
#include <drc/drc_engine.h>
#include <math/util.h>
#include <panel_setup_constraints.h>
#include <panel_setup_constraints_base.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <widgets/paged_dialog.h>
#include <widgets/ui_common.h>
#include <zone.h>
#include <zones.h>
#include <pgm_base.h>
#include <settings/common_settings.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/radiobut.h>
#include <wx/spinctrl.h>
#include <wx/treebook.h>
#include <bitmaps.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <advanced_config.h>
#include <memory>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif


namespace
{
static void applyMswConstraintsTheme( wxWindow* aWin, bool /*aDark*/ )
{
    LixteenSyncMswControlSubtree( aWin );
}

enum class RuleVectorIconKind
{
    Clearance,
    TrackWidth,
    MinConn,
    ViaAnnulus,
    ViaDiameter,
    ViaDrill,
    HoleClearance,
    HoleToHole,
    EdgeClearance,
    ZoneFillet,
    ThermalSpokes,
};

static wxBitmap MakeCrispRuleVectorIcon( RuleVectorIconKind aKind, int aPx, bool aDark )
{
    wxBitmap bmp( aPx, aPx, 32 );
    bmp.UseAlpha();
    wxMemoryDC dc( bmp );
    dc.SetBackground( wxBrush( wxColour( 0, 0, 0, 0 ) ) );
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
    if( !gc )
    {
        dc.SelectObject( wxNullBitmap );
        return bmp;
    }

    gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const wxColour copper  = pal.accentAmber;
    const wxColour accent  = pal.accentBlue;
    const wxColour gold    = pal.accentCopper;
    const wxColour neutral = pal.textPrimary;
    const wxColour holeCol = pal.cardBg;
    const double   s       = static_cast<double>( aPx );
    const double   cx      = s * 0.5;
    const double   cy      = s * 0.5;

    switch( aKind )
    {
    case RuleVectorIconKind::Clearance:
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.10, s * 0.18, s * 0.24, s * 0.64, 2.0 );
        gc->DrawRoundedRectangle( s * 0.66, s * 0.18, s * 0.24, s * 0.64, 2.0 );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->StrokeLine( s * 0.36, cy, s * 0.64, cy );
        break;
    case RuleVectorIconKind::TrackWidth:
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.14, s * 0.34, s * 0.72, s * 0.32, 2.5 );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->StrokeLine( cx, s * 0.12, cx, s * 0.30 );
        gc->StrokeLine( cx, s * 0.70, cx, s * 0.88 );
        break;
    case RuleVectorIconKind::MinConn:
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.10, s * 0.22, s * 0.30, s * 0.56, 2.0 );
        gc->DrawRoundedRectangle( s * 0.60, s * 0.22, s * 0.30, s * 0.56, 2.0 );
        gc->DrawRectangle( s * 0.38, s * 0.42, s * 0.24, s * 0.16 );
        break;
    case RuleVectorIconKind::ViaAnnulus:
        gc->SetBrush( wxBrush( gold ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawEllipse( s * 0.14, s * 0.14, s * 0.72, s * 0.72 );
        gc->SetBrush( wxBrush( holeCol ) );
        gc->DrawEllipse( s * 0.32, s * 0.32, s * 0.36, s * 0.36 );
        gc->SetPen( wxPen( accent, 1.5 ) );
        gc->StrokeLine( s * 0.68, cy, s * 0.88, cy );
        break;
    case RuleVectorIconKind::ViaDiameter:
        gc->SetBrush( wxBrush( gold ) );
        gc->SetPen( wxPen( accent, 1.3 ) );
        gc->DrawEllipse( s * 0.18, s * 0.18, s * 0.64, s * 0.64 );
        gc->SetBrush( wxBrush( holeCol ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawEllipse( s * 0.36, s * 0.36, s * 0.28, s * 0.28 );
        break;
    case RuleVectorIconKind::ViaDrill:
        gc->SetBrush( wxBrush( neutral ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawEllipse( s * 0.18, s * 0.18, s * 0.64, s * 0.64 );
        gc->SetBrush( wxBrush( holeCol ) );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->DrawEllipse( s * 0.32, s * 0.32, s * 0.36, s * 0.36 );
        break;
    case RuleVectorIconKind::HoleClearance:
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.66, s * 0.16, s * 0.22, s * 0.68, 2.0 );
        gc->SetBrush( *wxTRANSPARENT_BRUSH );
        gc->SetPen( wxPen( neutral, 1.6 ) );
        gc->DrawEllipse( s * 0.12, s * 0.28, s * 0.36, s * 0.44 );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->StrokeLine( s * 0.48, cy, s * 0.65, cy );
        break;
    case RuleVectorIconKind::HoleToHole:
        gc->SetBrush( *wxTRANSPARENT_BRUSH );
        gc->SetPen( wxPen( neutral, 1.6 ) );
        gc->DrawEllipse( s * 0.10, s * 0.30, s * 0.32, s * 0.40 );
        gc->DrawEllipse( s * 0.58, s * 0.30, s * 0.32, s * 0.40 );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->StrokeLine( s * 0.42, cy, s * 0.58, cy );
        break;
    case RuleVectorIconKind::EdgeClearance:
        gc->SetPen( wxPen( gold, 1.8 ) );
        gc->StrokeLine( s * 0.18, s * 0.12, s * 0.18, s * 0.88 );
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.56, s * 0.22, s * 0.32, s * 0.56, 2.0 );
        gc->SetPen( wxPen( accent, 1.4 ) );
        gc->StrokeLine( s * 0.22, cy, s * 0.54, cy );
        break;
    case RuleVectorIconKind::ZoneFillet:
        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( s * 0.16, s * 0.16, s * 0.68, s * 0.68, s * 0.24 );
        break;
    case RuleVectorIconKind::ThermalSpokes:
        gc->SetPen( wxPen( copper, 2.0 ) );
        gc->StrokeLine( cx, s * 0.12, cx, s * 0.88 );
        gc->StrokeLine( s * 0.12, cy, s * 0.88, cy );
        gc->SetBrush( wxBrush( gold ) );
        gc->SetPen( wxPen( aDark ? wxColour( 30, 34, 42 ) : wxColour( 255, 255, 255 ), 1.4 ) );
        gc->DrawEllipse( s * 0.28, s * 0.28, s * 0.44, s * 0.44 );
        break;
    }

    gc.reset();
    dc.SelectObject( wxNullBitmap );
    return bmp;
}

// Compact AD-style Clearance vector diagram (bent gold trace + circular pad + min clearance callout)
class AdClearanceDiagramCanvas : public wxPanel
{
public:
    AdClearanceDiagramCanvas( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition,
                     wxSize( aParent->FromDIP( 214 ), aParent->FromDIP( 96 ) ),
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 214 ), FromDIP( 96 ) ) );
        Bind( wxEVT_PAINT, &AdClearanceDiagramCanvas::onPaint, this );
    }

    void SetLabelValue( const wxString& aMinLabel, const wxString& aPairTitle )
    {
        m_minLabel = aMinLabel;
        m_pairTitle = aPairTitle;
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

        const wxColour canvasBg = pal.surfaceBg;
        const wxColour gold     = pal.dark ? wxColour( 236, 186, 62 ) : wxColour( 212, 162, 24 );
        const wxColour goldEdge = pal.dark ? wxColour( 188, 140, 32 ) : wxColour( 168, 122, 14 );
        const wxColour holeBg   = canvasBg;

        gc->SetBrush( wxBrush( canvasBg ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 8 ) );

        const wxFont smallF = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO );
        const wxFont boldF  = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_BOLD );

        gc->SetFont( smallF, pal.accentBlue );
        gc->DrawText( m_pairTitle.IsEmpty() ? _( "不同网络最小间距" ) : m_pairTitle,
                      FromDIP( 10 ), FromDIP( 6 ) );

        // Draw bent copper trace (top-left -> middle -> 45 deg down-right)
        const double ty = FromDIP( 40 );
        const double tw = FromDIP( 10 );
        wxGraphicsPath tracePath = gc->CreatePath();
        tracePath.MoveToPoint( FromDIP( 34 ), ty );
        tracePath.AddLineToPoint( FromDIP( 116 ), ty );
        tracePath.AddLineToPoint( FromDIP( 158 ), ty + FromDIP( 32 ) );
        gc->SetPen( wxPen( gold, tw, wxPENSTYLE_SOLID ) );
        gc->StrokePath( tracePath );

        // Draw circular copper pad underneath trace
        const double padCx = FromDIP( 96 );
        const double padCy = FromDIP( 69 );
        const double padR  = FromDIP( 16 );
        const double holeR = FromDIP( 6 );
        gc->SetBrush( wxBrush( gold ) );
        gc->SetPen( wxPen( goldEdge, 1.0 ) );
        gc->DrawEllipse( padCx - padR, padCy - padR, padR * 2.0, padR * 2.0 );
        gc->SetBrush( wxBrush( holeBg ) );
        gc->SetPen( wxPen( goldEdge, 1.0 ) );
        gc->DrawEllipse( padCx - holeR, padCy - holeR, holeR * 2.0, holeR * 2.0 );

        // Draw vertical clearance dimension markers between bottom of trace and top of pad
        const double yTop = ty + tw * 0.5;
        const double yBot = padCy - padR;
        const double ax   = FromDIP( 44 );
        gc->SetPen( wxPen( pal.accentBlue, 1.2 ) );
        gc->StrokeLine( FromDIP( 26 ), yTop, FromDIP( 82 ), yTop );
        gc->StrokeLine( FromDIP( 26 ), yBot, padCx, yBot );
        gc->StrokeLine( ax, yTop - FromDIP( 8 ), ax, yTop );
        gc->StrokeLine( ax, yBot, ax, yBot + FromDIP( 8 ) );
        const double ah = FromDIP( 3 );
        gc->StrokeLine( ax, yTop, ax - ah, yTop - ah );
        gc->StrokeLine( ax, yTop, ax + ah, yTop - ah );
        gc->StrokeLine( ax, yBot, ax - ah, yBot + ah );
        gc->StrokeLine( ax, yBot, ax + ah, yBot + ah );

        gc->SetFont( boldF, pal.textPrimary );
        gc->DrawText( m_minLabel.IsEmpty() ? wxString( wxS( "0.15 mm" ) ) : m_minLabel,
                      FromDIP( 126 ), FromDIP( 18 ) );
    }

    wxString m_minLabel;
    wxString m_pairTitle;
};

// Compact AD-style Polygon Connect vector preview (Thermal Relief / Direct Solid / None)
class PolygonConnectDiagramCanvas : public wxPanel
{
public:
    PolygonConnectDiagramCanvas( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition,
                     wxSize( aParent->FromDIP( 190 ), aParent->FromDIP( 96 ) ),
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 190 ), FromDIP( 96 ) ) );
        Bind( wxEVT_PAINT, &PolygonConnectDiagramCanvas::onPaint, this );
    }

    void SetMode( int aMode, const wxString& aCaption )
    {
        m_mode = aMode;
        m_caption = aCaption;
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

        const wxColour canvasBg = pal.surfaceBg;
        const wxColour copper   = pal.dark ? wxColour( 184, 62, 54 ) : wxColour( 198, 66, 56 );
        const wxColour padGold  = pal.dark ? wxColour( 236, 186, 62 ) : wxColour( 212, 162, 24 );

        gc->SetBrush( wxBrush( canvasBg ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 8 ) );

        // Copper pour region on left side of preview
        const double boxX = FromDIP( 14 );
        const double boxY = FromDIP( 14 );
        const double boxS = FromDIP( 68 );
        const double cx   = boxX + boxS * 0.5;
        const double cy   = boxY + boxS * 0.5;
        const double gapR = FromDIP( 22 );
        const double padR = FromDIP( 13 );
        const double holeR = FromDIP( 5 );

        gc->SetBrush( wxBrush( copper ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( boxX, boxY, boxS, boxS, FromDIP( 6 ) );

        if( m_mode == 0 || m_mode == 2 )
        {
            // Thermal moat / isolation gap
            gc->SetBrush( wxBrush( canvasBg ) );
            gc->DrawEllipse( cx - gapR, cy - gapR, gapR * 2.0, gapR * 2.0 );
        }

        if( m_mode == 0 )
        {
            // 4 thermal relief spokes (cross)
            const double sw = FromDIP( 6 );
            gc->SetBrush( wxBrush( copper ) );
            gc->DrawRectangle( cx - sw * 0.5, cy - gapR - 1.0, sw, gapR * 2.0 + 2.0 );
            gc->DrawRectangle( cx - gapR - 1.0, cy - sw * 0.5, gapR * 2.0 + 2.0, sw );
        }

        // Pad & drill hole
        gc->SetBrush( wxBrush( padGold ) );
        gc->SetPen( wxPen( pal.dark ? wxColour( 140, 100, 20 ) : wxColour( 150, 110, 18 ), 1.0 ) );
        gc->DrawEllipse( cx - padR, cy - padR, padR * 2.0, padR * 2.0 );
        gc->SetBrush( wxBrush( canvasBg ) );
        gc->DrawEllipse( cx - holeR, cy - holeR, holeR * 2.0, holeR * 2.0 );

        // Mode caption on the right
        const wxFont titleF = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD );
        const wxFont subF   = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO );

        const double tx = boxX + boxS + FromDIP( 10 );
        const wxString modeTitle = ( m_mode == 0 ) ? _( "十字花热焊盘" )
                                 : ( m_mode == 1 ) ? _( "全连接实心铜" )
                                                   : _( "隔离不连接" );
        const wxString modeSub   = ( m_mode == 0 ) ? _( "易焊接防立碑" )
                                 : ( m_mode == 1 ) ? _( "低阻大电流" )
                                                   : _( "完全断开铜皮" );

        double tw1 = 0.0, th1 = 0.0, tw2 = 0.0, th2 = 0.0;
        gc->SetFont( titleF, pal.accentBlue );
        gc->GetTextExtent( modeTitle, &tw1, &th1 );
        gc->SetFont( subF, pal.textSecondary );
        gc->GetTextExtent( modeSub, &tw2, &th2 );

        const double gap   = FromDIP( 4 );
        const double total = th1 + gap + th2 + ( m_caption.IsEmpty() ? 0.0 : ( gap + th2 ) );
        const double y1    = std::max<double>( FromDIP( 8 ), ( sz.y - total ) * 0.5 );
        const double y2    = y1 + th1 + gap;
        const double y3    = y2 + th2 + gap;

        gc->SetFont( titleF, pal.accentBlue );
        gc->DrawText( modeTitle, tx, y1 );
        gc->SetFont( subF, pal.textSecondary );
        gc->DrawText( modeSub, tx, y2 );
        if( !m_caption.IsEmpty() )
            gc->DrawText( m_caption, tx, y3 );
    }

    int      m_mode = 0;
    wxString m_caption;
};

static const wxString kLixteenAdDruBegin = wxS( "# >>> LIXTEEN_AD_RULES_BEGIN" );
static const wxString kLixteenAdDruEnd   = wxS( "# <<< LIXTEEN_AD_RULES_END" );

static const char* const kMatrixLabels[7] = {
    "走线 Track", "贴片焊盘 SMD", "通孔焊盘 TH", "过孔 Via", "铺铜 Copper", "丝印 Text", "钻孔 Hole"
};
static const char* const kMatrixShortCols[7] = {
    "走线", "贴片焊盘", "通孔焊盘", "过孔", "铺铜", "丝印", "钻孔"
};

static std::string matrixItemExpr( int aIdx, const char* aVar )
{
    const std::string v( aVar );
    switch( aIdx )
    {
    case 0: return v + ".Type == 'Track'";
    case 1: return "(" + v + ".Type == 'Pad' && " + v + ".Pad_Type == 'SMD')";
    case 2: return "(" + v + ".Type == 'Pad' && " + v + ".Pad_Type == 'Through-hole')";
    case 3: return v + ".Type == 'Via'";
    case 4: return v + ".Type == 'Zone'";
    case 5: return v + ".Type == 'Text'";
    case 6: return "(" + v + ".Type == 'Pad' && " + v + ".Pad_Type == 'NPTH, mechanical')";
    default: return v + ".Type == 'Track'";
    }
}

static std::string polyChoiceToDruToken( int aSel )
{
    if( aSel == 1 ) return "solid";
    if( aSel == 2 ) return "none";
    return "thermal_reliefs";
}

static int druTokenToPolyChoice( const std::string& aTok )
{
    if( aTok == "solid" ) return 1;
    if( aTok == "none" ) return 2;
    return 0;
}
} // namespace


PANEL_SETUP_CONSTRAINTS::PANEL_SETUP_CONSTRAINTS( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame ) :
        PANEL_SETUP_CONSTRAINTS_BASE( aParentWindow ),
        m_minClearance( aFrame, m_clearanceTitle, m_clearanceCtrl, m_clearanceUnits ),
        m_minConn( aFrame, m_MinConnTitle, m_MinConnCtrl, m_MinConnUnits ),
        m_trackMinWidth( aFrame, m_TrackMinWidthTitle, m_TrackMinWidthCtrl, m_TrackMinWidthUnits ),
        m_viaMinAnnulus( aFrame, m_ViaMinAnnulusTitle, m_ViaMinAnnulusCtrl, m_ViaMinAnnulusUnits ),
        m_viaMinSize( aFrame, m_ViaMinTitle, m_SetViasMinSizeCtrl, m_ViaMinUnits ),
        m_throughHoleMin( aFrame, m_MinDrillTitle, m_MinDrillCtrl, m_MinDrillUnits ),
        m_uviaMinSize( aFrame, m_uviaMinSizeLabel, m_uviaMinSizeCtrl, m_uviaMinSizeUnits ),
        m_uviaMinDrill( aFrame, m_uviaMinDrillLabel, m_uviaMinDrillCtrl, m_uviaMinDrillUnits ),
        m_holeToHoleMin( aFrame, m_HoleToHoleTitle, m_SetHoleToHoleCtrl, m_HoleToHoleUnits ),
        m_holeClearance( aFrame, m_HoleClearanceLabel, m_HoleClearanceCtrl, m_HoleClearanceUnits ),
        m_edgeClearance( aFrame, m_EdgeClearanceLabel, m_EdgeClearanceCtrl, m_EdgeClearanceUnits ),
        m_silkClearance( aFrame, m_silkClearanceLabel, m_silkClearanceCtrl, m_silkClearanceUnits ),
        m_minGrooveWidth( aFrame, m_minGrooveWidthLabel, m_minGrooveWidthCtrl, m_minGrooveWidthUnits ),
        m_minTextHeight( aFrame, m_textHeightLabel, m_textHeightCtrl, m_textHeightUnits ),
        m_minTextThickness( aFrame, m_textThicknessLabel, m_textThicknessCtrl, m_textThicknessUnits ),
        m_maxError( aFrame, m_maxErrorTitle, m_maxErrorCtrl, m_maxErrorUnits )
{
    m_Frame = aFrame;
    m_BrdSettings = &m_Frame->GetBoard()->GetDesignSettings();

    const bool initDark = PgmOrNull() && Pgm().GetCommonSettings()
                          && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );
    refreshVectorIcons( initDark );

    m_stCircleToPolyWarning->SetFont( KIUI::GetSmallInfoFont( this ).Italic() );

    wxSize ctrlSize = m_minResolvedSpokeCountCtrl->GetSize();
    ctrlSize.x = std::max( ctrlSize.x, KIUI::GetTextSize( wxT( "XXXX" ), m_minResolvedSpokeCountCtrl ).x );
    m_minResolvedSpokeCountCtrl->SetSize( ctrlSize );

    if( !ADVANCED_CFG::GetCfg().m_EnableCreepageSlot )
    {
        m_bitmapMinGrooveWidth->Show( false );
        m_minGrooveWidthLabel->Show( false );
        m_minGrooveWidthCtrl->Show( false );
        if( wxWindow* shell = m_minGrooveWidthCtrl->GetParent();
            shell && shell->GetName() == wxS( "LixteenMacInputShell" ) )
        {
            shell->Show( false );
        }
        m_minGrooveWidthUnits->Show( false );
        for( const auto& pair : m_dualUnitHints )
        {
            if( pair.first == m_minGrooveWidthCtrl && pair.second )
                pair.second->Show( false );
        }
    }

    for( const auto& pair : m_dualUnitHints )
    {
        if( pair.first )
        {
            pair.first->Bind( wxEVT_TEXT, [this]( wxCommandEvent& aEvent )
            {
                const auto* source = aEvent.GetEventObject();
                if( !m_syncingMatrixUi && ( source == m_HoleClearanceCtrl
                        || source == m_silkClearanceCtrl || source == m_SetHoleToHoleCtrl ) )
                    refreshClearanceMatrixDisplay();
                UpdateDualUnitHints();
                updateClearanceDiagram();
                updateConstraintSanityBar();
                if( m_onConstraintsChanged )
                    m_onConstraintsChanged();
                aEvent.Skip();
            } );
        }
    }

    for( int r = 0; r < kMatrixCount; ++r )
        for( int c = 0; c < kMatrixCount; ++c )
            m_matrixMm[r][c] = 0.15;

    buildAdClearanceMatrixCard();
    buildPolygonConnectCard();
    buildSanityBanner();
    buildImpedanceDrcCard();

    if( m_Frame )
        m_Frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_CONSTRAINTS::onUnitsChanged, this );

    ApplyThemeColors( initDark );
}


PANEL_SETUP_CONSTRAINTS::~PANEL_SETUP_CONSTRAINTS()
{
    if( m_Frame )
        m_Frame->Unbind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_CONSTRAINTS::onUnitsChanged, this );
}


void PANEL_SETUP_CONSTRAINTS::onUnitsChanged( wxCommandEvent& aEvent )
{
    CallAfter( [this]()
    {
        applyCleanUnitFormatting();
        UpdateDualUnitHints();
        refreshClearanceMatrixDisplay();
        refreshPolygonControlsDisplay();
        updateClearanceDiagram();
        updatePolygonDiagram();
        updateConstraintSanityBar();
        if( m_onConstraintsChanged )
            m_onConstraintsChanged();
    } );
    aEvent.Skip();
}


void PANEL_SETUP_CONSTRAINTS::refreshVectorIcons( bool aDark )
{
    const int px = FromDIP( 18 );
    if( m_filletBitmap )          m_filletBitmap->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ZoneFillet, px, aDark ) ) );
    if( m_spokeBitmap )           m_spokeBitmap->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ThermalSpokes, px, aDark ) ) );
    if( m_bitmapClearance )       m_bitmapClearance->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::Clearance, px, aDark ) ) );
    if( m_bitmapMinTrackWidth )   m_bitmapMinTrackWidth->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::TrackWidth, px, aDark ) ) );
    if( m_bitmapMinConn )         m_bitmapMinConn->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::MinConn, px, aDark ) ) );
    if( m_bitmapMinViaAnnulus )   m_bitmapMinViaAnnulus->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ViaAnnulus, px, aDark ) ) );
    if( m_bitmapMinViaDiameter )  m_bitmapMinViaDiameter->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ViaDiameter, px, aDark ) ) );
    if( m_bitmapMinViaDrill )     m_bitmapMinViaDrill->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ViaDrill, px, aDark ) ) );
    if( m_bitmapMinuViaDiameter ) m_bitmapMinuViaDiameter->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ViaDiameter, px, aDark ) ) );
    if( m_bitmapMinuViaDrill )    m_bitmapMinuViaDrill->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::ViaDrill, px, aDark ) ) );
    if( m_bitmapHoleClearance )   m_bitmapHoleClearance->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::HoleClearance, px, aDark ) ) );
    if( m_bitmapMinHoleClearance ) m_bitmapMinHoleClearance->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::HoleToHole, px, aDark ) ) );
    if( m_bitmapEdgeClearance )   m_bitmapEdgeClearance->SetBitmap( wxBitmapBundle( MakeCrispRuleVectorIcon( RuleVectorIconKind::EdgeClearance, px, aDark ) ) );
}


wxString PANEL_SETUP_CONSTRAINTS::formatMmInCurrentUnit( double aMm ) const
{
    const bool isImp = m_Frame && EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    // The same text can be applied to the board again. Keep the shortest
    // representation which round-trips through the board's integer length.
    const double scale = isImp ? 0.0254 : 1.0;
    const double lengthIU = std::round( aMm * pcbIUScale.IU_PER_MM );
    wxString s;
    for( int places = isImp ? 2 : 3; places <= 6; ++places )
    {
        s = wxString::Format( wxS( "%.*f" ), places, aMm / scale );
        double parsed = 0.0;
        if( parseCurrentUnitToMm( s, parsed ) && std::round( parsed * pcbIUScale.IU_PER_MM ) == lengthIU )
            break;
    }

    if( s.Contains( wxS( "." ) ) )
    {
        while( s.EndsWith( wxS( "0" ) ) )
            s.RemoveLast();
        if( s.EndsWith( wxS( "." ) ) )
            s.RemoveLast();
    }
    return s;
}


bool PANEL_SETUP_CONSTRAINTS::parseCurrentUnitToMm( const wxString& aText, double& aOutMm ) const
{
    wxString raw = aText;
    raw.Trim( true ).Trim( false );
    raw.Replace( wxS( "," ), wxS( "." ) );
    if( raw.IsEmpty() )
        return false;

    double val = 0.0;
    if( raw.EndsWith( wxS( "mils" ) ) || raw.EndsWith( wxS( "mil" ) ) )
    {
        raw.Replace( wxS( "mils" ), wxEmptyString );
        raw.Replace( wxS( "mil" ), wxEmptyString );
        raw.Trim( true ).Trim( false );
        if( !raw.ToCDouble( &val ) )
            return false;
        aOutMm = std::max( 0.0, val * 0.0254 );
        return true;
    }
    if( raw.EndsWith( wxS( "mm" ) ) )
    {
        raw = raw.Left( raw.Length() - 2 );
        raw.Trim( true ).Trim( false );
        if( !raw.ToCDouble( &val ) )
            return false;
        aOutMm = std::max( 0.0, val );
        return true;
    }
    if( !raw.ToCDouble( &val ) )
        return false;

    const bool isImp = m_Frame && EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    aOutMm = std::max( 0.0, isImp ? ( val * 0.0254 ) : val );
    return true;
}


void PANEL_SETUP_CONSTRAINTS::buildAdClearanceMatrixCard()
{
    wxSizer* outerPad = m_scrolledWindow ? m_scrolledWindow->GetSizer() : nullptr;
    if( !outerPad )
        return;

    m_cardAdClearance = new wxPanel( m_scrolledWindow, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_cardAdClearance->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* cardSizer = new wxBoxSizer( wxVERTICAL );

    wxFont baseF  = GetFont();
    wxFont titleF = baseF;
    titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* cardTitle = new wxStaticText( m_cardAdClearance, wxID_ANY,
                                                _( "安全间距规则 · 对象间距矩阵" ) );
    cardTitle->SetFont( titleF );
    hdrRow->Add( cardTitle, 1, wxALIGN_CENTER_VERTICAL );

    wxStaticText* cardSub = new wxStaticText( m_cardAdClearance, wxID_ANY,
                                              _( "自动同步至自定义规则 .kicad_dru 与实时 DRC" ) );
    cardSub->SetName( wxS( "LixteenMacMuted" ) );
    cardSub->SetFont( smallF );
    hdrRow->Add( cardSub, 0, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );

    wxPanel* ruleLine = new wxPanel( m_cardAdClearance, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    ruleLine->SetName( wxS( "LixteenHairline" ) );
    cardSizer->Add( ruleLine, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );

    // Top row: AD vector diagram on left + mode & quick uniform controls on right
    wxBoxSizer* topRow = new wxBoxSizer( wxHORIZONTAL );
    m_clearanceDiagram = new AdClearanceDiagramCanvas( m_cardAdClearance );
    topRow->Add( m_clearanceDiagram, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );

    wxBoxSizer* ctrlCol = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* modeRow = new wxBoxSizer( wxHORIZONTAL );
    m_rbClearanceSimple = new wxRadioButton( m_cardAdClearance, wxID_ANY, _( "简单 (全对象统一间距)" ),
                                             wxDefaultPosition, wxDefaultSize, wxRB_GROUP );
    m_rbClearanceAdv    = new wxRadioButton( m_cardAdClearance, wxID_ANY, _( "高级 (7×7 对象间距矩阵细调)" ) );
    m_rbClearanceSimple->SetValue( true );
    modeRow->Add( m_rbClearanceSimple, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );
    modeRow->Add( m_rbClearanceAdv, 0, wxALIGN_CENTER_VERTICAL );
    ctrlCol->Add( modeRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    m_cbIgnoreSameFpPads = new wxCheckBox( m_cardAdClearance, wxID_ANY,
                                           _( "忽略同一封装内的焊盘间距 (避免密脚 IC 封装误报)" ) );
    m_cbIgnoreSameFpPads->SetValue( true );
    ctrlCol->Add( m_cbIgnoreSameFpPads, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    wxBoxSizer* uniformRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* uniLbl = new wxStaticText( m_cardAdClearance, wxID_ANY, _( "统一最小间距：" ) );
    uniformRow->Add( uniLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_matrixUniformInput = new wxTextCtrl( m_cardAdClearance, wxID_ANY, wxS( "0.15" ),
                                           wxDefaultPosition, wxSize( FromDIP( 76 ), -1 ) );
    uniformRow->Add( m_matrixUniformInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    m_matrixUnitLbl = new wxStaticText( m_cardAdClearance, wxID_ANY, wxS( "mm" ) );
    m_matrixUnitLbl->SetName( wxS( "LixteenMacMuted" ) );
    uniformRow->Add( m_matrixUnitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    wxButton* fillBtn = new wxButton( m_cardAdClearance, wxID_ANY, _( "一键填充全矩阵" ),
                                      wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    fillBtn->SetFont( smallF );
    uniformRow->Add( fillBtn, 0, wxALIGN_CENTER_VERTICAL );
    ctrlCol->Add( uniformRow, 0, wxEXPAND );

    topRow->Add( ctrlCol, 1, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( topRow, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    // 7x7 Lower-Triangular Object Clearance Matrix (AD style)
    m_clearanceGrid = new wxGrid( m_cardAdClearance, wxID_ANY, wxDefaultPosition,
                                  wxSize( -1, FromDIP( 206 ) ) );
    m_clearanceGrid->CreateGrid( kMatrixCount, kMatrixCount );
    m_clearanceGrid->SetRowLabelSize( FromDIP( 104 ) );
    m_clearanceGrid->SetColLabelSize( FromDIP( 25 ) );
    m_clearanceGrid->SetDefaultRowSize( FromDIP( 25 ), true );
    m_clearanceGrid->SetDefaultColSize( FromDIP( 76 ), true );
    m_clearanceGrid->EnableDragRowSize( false );
    m_clearanceGrid->EnableDragColSize( true );
    m_clearanceGrid->DisableDragGridSize();
    m_clearanceGrid->SetRowLabelAlignment( wxALIGN_LEFT, wxALIGN_CENTER );
    m_clearanceGrid->SetColLabelAlignment( wxALIGN_CENTER, wxALIGN_CENTER );
    m_clearanceGrid->SetDefaultCellAlignment( wxALIGN_CENTER, wxALIGN_CENTER );
    m_clearanceGrid->SetFont( smallF );
    m_clearanceGrid->SetLabelFont( smallF );

    for( int i = 0; i < kMatrixCount; ++i )
    {
        m_clearanceGrid->SetRowLabelValue( i, wxString::FromUTF8( kMatrixLabels[i] ) );
        m_clearanceGrid->SetColLabelValue( i, wxString::FromUTF8( kMatrixShortCols[i] ) );
        for( int j = 0; j < kMatrixCount; ++j )
        {
            if( j > i )
                m_clearanceGrid->SetReadOnly( i, j, true );
        }
    }

    cardSizer->Add( m_clearanceGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    m_cardAdClearance->SetSizer( cardSizer );
    outerPad->Insert( 0, m_cardAdClearance, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    // Wire events
    m_rbClearanceSimple->Bind( wxEVT_RADIOBUTTON, [this]( wxCommandEvent& )
    {
        m_matrixAdvancedMode = false;
        double mm = 0.15;
        if( parseCurrentUnitToMm( m_matrixUniformInput->GetValue(), mm ) && mm > 0.0 )
        {
            for( int r = 0; r < kMatrixCount; ++r )
                for( int c = 0; c < kMatrixCount; ++c )
                    m_matrixMm[r][c] = mm;
            refreshClearanceMatrixDisplay();
        }
        updateClearanceDiagram();
    } );

    m_rbClearanceAdv->Bind( wxEVT_RADIOBUTTON, [this]( wxCommandEvent& )
    {
        m_matrixAdvancedMode = true;
        updateClearanceDiagram();
    } );

    fillBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        double mm = 0.15;
        if( !parseCurrentUnitToMm( m_matrixUniformInput->GetValue(), mm ) )
            return;
        for( int r = 0; r < kMatrixCount; ++r )
            for( int c = 0; c < kMatrixCount; ++c )
                m_matrixMm[r][c] = mm;
        m_minClearance.SetValue( pcbIUScale.mmToIU( mm ) );
        refreshClearanceMatrixDisplay();
        UpdateDualUnitHints();
        updateClearanceDiagram();
        updateConstraintSanityBar();
        if( m_onConstraintsChanged )
            m_onConstraintsChanged();
    } );

    m_clearanceGrid->Bind( wxEVT_GRID_CELL_CHANGED, &PANEL_SETUP_CONSTRAINTS::onMatrixCellChanged, this );
    m_clearanceGrid->Bind( wxEVT_GRID_SELECT_CELL, [this]( wxGridEvent& e )
    {
        const int r = e.GetRow();
        const int c = e.GetCol();
        if( r >= 0 && r < kMatrixCount && c >= 0 && c <= r )
        {
            if( auto* diag = dynamic_cast<AdClearanceDiagramCanvas*>( m_clearanceDiagram ) )
            {
                const bool isImp = m_Frame && EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
                const wxString u = isImp ? wxS( " mil" ) : wxS( " mm" );
                wxString pairName = wxString::FromUTF8( kMatrixShortCols[r] ) + wxS( " ↔ " )
                                  + wxString::FromUTF8( kMatrixShortCols[c] );
                diag->SetLabelValue( formatMmInCurrentUnit( m_matrixMm[r][c] ) + u, pairName );
            }
        }
        e.Skip();
    } );
}


void PANEL_SETUP_CONSTRAINTS::onMatrixCellChanged( wxGridEvent& aEvent )
{
    if( m_syncingMatrixUi || !m_clearanceGrid )
        return;

    const int r = aEvent.GetRow();
    const int c = aEvent.GetCol();
    if( r < 0 || r >= kMatrixCount || c < 0 || c > r )
        return;

    double mm = 0.0;
    if( !parseCurrentUnitToMm( m_clearanceGrid->GetCellValue( r, c ), mm ) )
    {
        refreshClearanceMatrixDisplay();
        return;
    }

    m_matrixMm[r][c] = mm;
    m_matrixMm[c][r] = mm;
    m_matrixAdvancedMode = true;
    if( m_rbClearanceAdv )
        m_rbClearanceAdv->SetValue( true );

    // Keep native KiCad constraints aligned with key matrix cells
    if( r == 6 && c == 6 )
        m_holeToHoleMin.SetValue( pcbIUScale.mmToIU( mm ) );
    else if( r == 6 && c < 6 )
        m_holeClearance.SetValue( pcbIUScale.mmToIU( mm ) );
    else if( r == 5 && c <= 5 )
        m_silkClearance.SetValue( pcbIUScale.mmToIU( mm ) );

    refreshClearanceMatrixDisplay();
    UpdateDualUnitHints();
    updateClearanceDiagram();
    updateConstraintSanityBar();
    if( m_onConstraintsChanged )
        m_onConstraintsChanged();
}


void PANEL_SETUP_CONSTRAINTS::syncSharedMatrixValues()
{
    // Silk and hole rows are views on three board fields. Legacy per-cell
    // metadata must never override those actual constraints.
    const double silk = pcbIUScale.IUTomm( m_silkClearance.GetValue() );
    const double hole = pcbIUScale.IUTomm( m_holeClearance.GetValue() );
    for( int i = 0; i < 6; ++i )
    {
        m_matrixMm[5][i] = m_matrixMm[i][5] = silk;
        m_matrixMm[6][i] = m_matrixMm[i][6] = hole;
    }
    m_matrixMm[6][6] = pcbIUScale.IUTomm( m_holeToHoleMin.GetValue() );
}

void PANEL_SETUP_CONSTRAINTS::refreshClearanceMatrixDisplay()
{
    if( !m_clearanceGrid )
        return;

    m_syncingMatrixUi = true;
    syncSharedMatrixValues();
    const bool isImp = m_Frame && EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    if( m_matrixUnitLbl )
        m_matrixUnitLbl->SetLabel( isImp ? wxS( "mil" ) : wxS( "mm" ) );

    if( m_matrixUniformInput )
    {
        double baseMm = m_matrixMm[0][0];
        if( baseMm <= 0.0 && m_BrdSettings )
            baseMm = pcbIUScale.IUTomm( m_BrdSettings->m_MinClearance );
        m_matrixUniformInput->ChangeValue( formatMmInCurrentUnit( baseMm ) );
    }

    for( int r = 0; r < kMatrixCount; ++r )
    {
        for( int c = 0; c < kMatrixCount; ++c )
        {
            if( c > r )
                m_clearanceGrid->SetCellValue( r, c, wxEmptyString );
            else
                m_clearanceGrid->SetCellValue( r, c, formatMmInCurrentUnit( m_matrixMm[r][c] ) );
        }
    }
    m_syncingMatrixUi = false;
    m_clearanceGrid->ForceRefresh();
}


void PANEL_SETUP_CONSTRAINTS::updateClearanceDiagram()
{
    auto* diag = dynamic_cast<AdClearanceDiagramCanvas*>( m_clearanceDiagram );
    if( !diag || !m_Frame )
        return;

    const bool isImp = EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    const wxString u = isImp ? wxS( " mil" ) : wxS( " mm" );
    double mm = m_matrixMm[0][0];
    if( m_clearanceCtrl )
    {
        double parsed = 0.0;
        if( parseCurrentUnitToMm( m_clearanceCtrl->GetValue(), parsed ) && parsed > 0.0 )
            mm = parsed;
    }
    diag->SetLabelValue( formatMmInCurrentUnit( mm ) + u,
                         m_matrixAdvancedMode ? _( "高级对象矩阵模式" ) : _( "全局统一最小间距" ) );
}


void PANEL_SETUP_CONSTRAINTS::buildPolygonConnectCard()
{
    wxSizer* outerPad = m_scrolledWindow ? m_scrolledWindow->GetSizer() : nullptr;
    if( !outerPad )
        return;

    m_cardPolygonConnect = new wxPanel( m_scrolledWindow, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_cardPolygonConnect->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* cardSizer = new wxBoxSizer( wxVERTICAL );

    wxFont baseF  = GetFont();
    wxFont titleF = baseF;
    titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* cardTitle = new wxStaticText( m_cardPolygonConnect, wxID_ANY,
                                                _( "铺铜连接方式 · 热焊盘与全连接 (Polygon Connect)" ) );
    cardTitle->SetFont( titleF );
    hdrRow->Add( cardTitle, 1, wxALIGN_CENTER_VERTICAL );

    wxStaticText* cardSub = new wxStaticText( m_cardPolygonConnect, wxID_ANY,
                                              _( "支持按 SMD / 通孔 / 过孔分别设置，并一键同步已有铜皮" ) );
    cardSub->SetName( wxS( "LixteenMacMuted" ) );
    cardSub->SetFont( smallF );
    hdrRow->Add( cardSub, 0, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );

    wxPanel* ruleLine = new wxPanel( m_cardPolygonConnect, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    ruleLine->SetName( wxS( "LixteenHairline" ) );
    cardSizer->Add( ruleLine, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );

    wxBoxSizer* bodyRow = new wxBoxSizer( wxHORIZONTAL );
    m_polygonDiagram = new PolygonConnectDiagramCanvas( m_cardPolygonConnect );
    bodyRow->Add( m_polygonDiagram, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );

    wxBoxSizer* formCol = new wxBoxSizer( wxVERTICAL );

    wxArrayString connChoices;
    connChoices.Add( _( "十字花热焊盘 (Thermal)" ) );
    connChoices.Add( _( "全连接实心 (Direct)" ) );
    connChoices.Add( _( "隔离不连接 (None)" ) );

    wxFlexGridSizer* grid = new wxFlexGridSizer( 2, 4, FromDIP( 6 ), FromDIP( 8 ) );
    grid->AddGrowableCol( 1, 1 );
    grid->AddGrowableCol( 3, 1 );

    grid->Add( new wxStaticText( m_cardPolygonConnect, wxID_ANY, _( "贴片焊盘 SMD：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    m_polySmdChoice = new wxChoice( m_cardPolygonConnect, wxID_ANY, wxDefaultPosition, wxDefaultSize, connChoices );
    m_polySmdChoice->SetSelection( 0 );
    m_polySmdChoice->SetFont( smallF );
    grid->Add( m_polySmdChoice, 1, wxEXPAND );

    grid->Add( new wxStaticText( m_cardPolygonConnect, wxID_ANY, _( "通孔焊盘 TH：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    m_polyThChoice = new wxChoice( m_cardPolygonConnect, wxID_ANY, wxDefaultPosition, wxDefaultSize, connChoices );
    m_polyThChoice->SetSelection( 0 );
    m_polyThChoice->SetFont( smallF );
    grid->Add( m_polyThChoice, 1, wxEXPAND );

    grid->Add( new wxStaticText( m_cardPolygonConnect, wxID_ANY, _( "过孔 Via 连接：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    m_polyViaChoice = new wxChoice( m_cardPolygonConnect, wxID_ANY, wxDefaultPosition, wxDefaultSize, connChoices );
    m_polyViaChoice->SetSelection( 1 ); // Direct solid recommended for vias
    m_polyViaChoice->SetFont( smallF );
    grid->Add( m_polyViaChoice, 1, wxEXPAND );

    grid->Add( new wxStaticText( m_cardPolygonConnect, wxID_ANY, _( "辐条宽 / 隔离距：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxBoxSizer* dimPair = new wxBoxSizer( wxHORIZONTAL );
    m_polySpokeWidthCtrl = new wxTextCtrl( m_cardPolygonConnect, wxID_ANY, wxS( "0.254" ),
                                           wxDefaultPosition, wxSize( FromDIP( 58 ), -1 ) );
    m_polyUnitLbl1 = new wxStaticText( m_cardPolygonConnect, wxID_ANY, wxS( "mm" ) );
    m_polyUnitLbl1->SetName( wxS( "LixteenMacMuted" ) );
    wxStaticText* slash = new wxStaticText( m_cardPolygonConnect, wxID_ANY, wxS( " / " ) );
    slash->SetName( wxS( "LixteenMacMuted" ) );
    m_polyThermalGapCtrl = new wxTextCtrl( m_cardPolygonConnect, wxID_ANY, wxS( "0.254" ),
                                           wxDefaultPosition, wxSize( FromDIP( 58 ), -1 ) );
    m_polyUnitLbl2 = new wxStaticText( m_cardPolygonConnect, wxID_ANY, wxS( "mm" ) );
    m_polyUnitLbl2->SetName( wxS( "LixteenMacMuted" ) );
    dimPair->Add( m_polySpokeWidthCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );
    dimPair->Add( m_polyUnitLbl1, 0, wxALIGN_CENTER_VERTICAL );
    dimPair->Add( slash, 0, wxALIGN_CENTER_VERTICAL );
    dimPair->Add( m_polyThermalGapCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );
    dimPair->Add( m_polyUnitLbl2, 0, wxALIGN_CENTER_VERTICAL );
    grid->Add( dimPair, 1, wxEXPAND );

    formCol->Add( grid, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    wxBoxSizer* actRow = new wxBoxSizer( wxHORIZONTAL );
    wxButton* applyZonesBtn = new wxButton( m_cardPolygonConnect, wxID_ANY,
                                            _( "一键应用到当前 PCB 全部铺铜区" ),
                                            wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    applyZonesBtn->SetFont( smallF );
    actRow->Add( applyZonesBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_polyStatusLbl = new wxStaticText( m_cardPolygonConnect, wxID_ANY, wxEmptyString );
    m_polyStatusLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_polyStatusLbl->SetFont( smallF );
    actRow->Add( m_polyStatusLbl, 1, wxALIGN_CENTER_VERTICAL );
    formCol->Add( actRow, 0, wxEXPAND );

    bodyRow->Add( formCol, 1, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( bodyRow, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    m_cardPolygonConnect->SetSizer( cardSizer );
    outerPad->Insert( 1, m_cardPolygonConnect, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    auto bindPreviewChoice = [this]( wxChoice* ch )
    {
        if( !ch ) return;
        ch->Bind( wxEVT_CHOICE, [this, ch]( wxCommandEvent& )
        {
            m_polyDiagramMode = ch->GetSelection();
            updatePolygonDiagram();
        } );
        ch->Bind( wxEVT_SET_FOCUS, [this, ch]( wxFocusEvent& e )
        {
            m_polyDiagramMode = ch->GetSelection();
            updatePolygonDiagram();
            e.Skip();
        } );
    };
    bindPreviewChoice( m_polySmdChoice );
    bindPreviewChoice( m_polyThChoice );
    bindPreviewChoice( m_polyViaChoice );

    // ChangeValue during display refresh emits no wxEVT_TEXT. Capture only
    // user edits while they still refer to the previous display unit.
    m_polySpokeWidthCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& event )
    {
        parseCurrentUnitToMm( m_polySpokeWidthCtrl->GetValue(), m_polySpokeMm );
        event.Skip();
    } );
    m_polyThermalGapCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& event )
    {
        parseCurrentUnitToMm( m_polyThermalGapCtrl->GetValue(), m_polyGapMm );
        event.Skip();
    } );

    applyZonesBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        applyPolygonConnectToExistingZones();
    } );
}


void PANEL_SETUP_CONSTRAINTS::refreshPolygonControlsDisplay()
{
    const bool isImp = m_Frame && EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    const wxString u = isImp ? wxS( "mil" ) : wxS( "mm" );
    if( m_polyUnitLbl1 ) m_polyUnitLbl1->SetLabel( u );
    if( m_polyUnitLbl2 ) m_polyUnitLbl2->SetLabel( u );
    if( m_polySpokeWidthCtrl ) m_polySpokeWidthCtrl->ChangeValue( formatMmInCurrentUnit( m_polySpokeMm ) );
    if( m_polyThermalGapCtrl ) m_polyThermalGapCtrl->ChangeValue( formatMmInCurrentUnit( m_polyGapMm ) );
}


void PANEL_SETUP_CONSTRAINTS::updatePolygonDiagram()
{
    auto* diag = dynamic_cast<PolygonConnectDiagramCanvas*>( m_polygonDiagram );
    if( !diag || !m_Frame )
        return;

    const bool isImp = EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    const wxString u = isImp ? wxS( " mil" ) : wxS( " mm" );
    double spokeMm = m_polySpokeMm;
    if( m_polySpokeWidthCtrl )
        parseCurrentUnitToMm( m_polySpokeWidthCtrl->GetValue(), spokeMm );
    wxString cap = ( m_polyDiagramMode == 0 )
                   ? ( _( "辐条 " ) + formatMmInCurrentUnit( spokeMm ) + u )
                   : wxString();
    diag->SetMode( m_polyDiagramMode, cap );
}


void PANEL_SETUP_CONSTRAINTS::applyPolygonConnectToExistingZones()
{
    if( !m_Frame || !m_Frame->GetBoard() )
        return;

    double spokeMm = m_polySpokeMm;
    double gapMm   = m_polyGapMm;
    if( m_polySpokeWidthCtrl ) parseCurrentUnitToMm( m_polySpokeWidthCtrl->GetValue(), spokeMm );
    if( m_polyThermalGapCtrl ) parseCurrentUnitToMm( m_polyThermalGapCtrl->GetValue(), gapMm );
    m_polySpokeMm = std::max( 0.05, spokeMm );
    m_polyGapMm   = std::max( 0.05, gapMm );

    const int smdSel = m_polySmdChoice ? m_polySmdChoice->GetSelection() : 0;
    const int thSel  = m_polyThChoice ? m_polyThChoice->GetSelection() : 0;

    ZONE_CONNECTION zc = ZONE_CONNECTION::THERMAL;
    if( smdSel == 1 && thSel == 1 )
        zc = ZONE_CONNECTION::FULL;
    else if( smdSel == 1 && thSel == 0 )
        zc = ZONE_CONNECTION::THT_THERMAL;
    else if( smdSel == 2 && thSel == 2 )
        zc = ZONE_CONNECTION::NONE;
    else
        zc = ZONE_CONNECTION::THERMAL;

    int updated = 0;
    for( ZONE* zone : m_Frame->GetBoard()->Zones() )
    {
        if( !zone || zone->GetIsRuleArea() || !zone->IsOnCopperLayer() )
            continue;
        zone->SetPadConnection( zc );
        zone->SetThermalReliefSpokeWidth( pcbIUScale.mmToIU( m_polySpokeMm ) );
        zone->SetThermalReliefGap( pcbIUScale.mmToIU( m_polyGapMm ) );
        zone->SetNeedRefill( true );
        ++updated;
    }

    if( updated > 0 )
    {
        m_Frame->OnModify();
        if( m_polyStatusLbl )
            m_polyStatusLbl->SetLabel( wxString::Format( _( "已同步 %d 个铺铜区，确认后按 B 键重新铺铜生效" ), updated ) );
    }
    else if( m_polyStatusLbl )
    {
        m_polyStatusLbl->SetLabel( _( "当前板卡尚无铜皮铺铜区，新建铺铜将自动遵循此规则" ) );
    }
}


void PANEL_SETUP_CONSTRAINTS::loadAdManagedRulesFromDru()
{
    const double baseMm = ( m_BrdSettings && m_BrdSettings->m_MinClearance > 0 )
                          ? pcbIUScale.IUTomm( m_BrdSettings->m_MinClearance )
                          : 0.15;
    for( int r = 0; r < kMatrixCount; ++r )
        for( int c = 0; c < kMatrixCount; ++c )
            m_matrixMm[r][c] = baseMm;

    if( m_BrdSettings )
    {
        if( m_BrdSettings->m_HoleClearance > 0 )
        {
            const double hc = pcbIUScale.IUTomm( m_BrdSettings->m_HoleClearance );
            for( int c = 0; c < 6; ++c )
                m_matrixMm[6][c] = m_matrixMm[c][6] = hc;
        }
        if( m_BrdSettings->m_HoleToHoleMin > 0 )
            m_matrixMm[6][6] = pcbIUScale.IUTomm( m_BrdSettings->m_HoleToHoleMin );
        if( m_BrdSettings->m_SilkClearance > 0 )
        {
            const double sc = pcbIUScale.IUTomm( m_BrdSettings->m_SilkClearance );
            for( int c = 0; c <= 5; ++c )
                m_matrixMm[5][c] = m_matrixMm[c][5] = sc;
        }
    }

    m_matrixAdvancedMode = false;
    if( m_cbIgnoreSameFpPads ) m_cbIgnoreSameFpPads->SetValue( true );
    if( m_polySmdChoice ) m_polySmdChoice->SetSelection( 0 );
    if( m_polyThChoice )  m_polyThChoice->SetSelection( 0 );
    if( m_polyViaChoice ) m_polyViaChoice->SetSelection( 1 );
    m_polySpokeMm = 0.254;
    m_polyGapMm   = 0.254;

    if( !m_Frame || m_Frame->Prj().IsNullProject() )
        return;

    const wxString druPath = wxString( lixteen::pcb::DrcDraftPath( m_Frame->GetDesignRulesPath().ToStdWstring() ).wstring() );
    if( druPath.IsEmpty() || !wxFileName::FileExists( druPath ) )
        return;

    std::ifstream ifs( std::filesystem::path( druPath.ToStdWstring() ) );
    if( !ifs.is_open() )
        return;

    bool inBlock = false;
    std::string line;
    while( std::getline( ifs, line ) )
    {
        if( line.find( "# >>> LIXTEEN_AD_RULES_BEGIN" ) != std::string::npos )
        {
            inBlock = true;
            continue;
        }
        if( line.find( "# <<< LIXTEEN_AD_RULES_END" ) != std::string::npos )
        {
            inBlock = false;
            continue;
        }
        if( !inBlock )
            continue;

        if( line.rfind( "# @lixteen_meta ", 0 ) == 0 )
        {
            std::istringstream iss( line.substr( 16 ) );
            int adv = 0, ign = 1;
            std::string smdTok = "thermal_reliefs", thTok = "thermal_reliefs", viaTok = "solid";
            double spoke = 0.254, gap = 0.254;
            if( iss >> adv >> ign >> smdTok >> thTok >> viaTok >> spoke >> gap )
            {
                m_matrixAdvancedMode = ( adv != 0 );
                if( m_cbIgnoreSameFpPads ) m_cbIgnoreSameFpPads->SetValue( ign != 0 );
                if( m_polySmdChoice ) m_polySmdChoice->SetSelection( druTokenToPolyChoice( smdTok ) );
                if( m_polyThChoice )  m_polyThChoice->SetSelection( druTokenToPolyChoice( thTok ) );
                if( m_polyViaChoice ) m_polyViaChoice->SetSelection( druTokenToPolyChoice( viaTok ) );
                m_polySpokeMm = std::max( 0.05, spoke );
                m_polyGapMm   = std::max( 0.05, gap );
            }
        }
        else if( line.rfind( "# @lixteen_row ", 0 ) == 0 )
        {
            std::istringstream iss( line.substr( 15 ) );
            int r = -1;
            if( iss >> r && r >= 0 && r < kMatrixCount )
            {
                for( int c = 0; c <= r; ++c )
                {
                    double v = baseMm;
                    if( iss >> v )
                        m_matrixMm[r][c] = m_matrixMm[c][r] = std::max( 0.0, v );
                }
            }
        }
    }

    if( m_rbClearanceAdv && m_rbClearanceSimple )
    {
        m_rbClearanceAdv->SetValue( m_matrixAdvancedMode );
        m_rbClearanceSimple->SetValue( !m_matrixAdvancedMode );
    }
    m_polyDiagramMode = m_polySmdChoice ? m_polySmdChoice->GetSelection() : 0;
}


std::string PANEL_SETUP_CONSTRAINTS::buildAdManagedBlock()
{
    if( m_polySpokeWidthCtrl )
        parseCurrentUnitToMm( m_polySpokeWidthCtrl->GetValue(), m_polySpokeMm );
    if( m_polyThermalGapCtrl )
        parseCurrentUnitToMm( m_polyThermalGapCtrl->GetValue(), m_polyGapMm );
    m_polySpokeMm = std::max( 0.05, m_polySpokeMm );
    m_polyGapMm   = std::max( 0.05, m_polyGapMm );

    const int smdSel = m_polySmdChoice ? m_polySmdChoice->GetSelection() : 0;
    const int thSel  = m_polyThChoice ? m_polyThChoice->GetSelection() : 0;
    const int viaSel = m_polyViaChoice ? m_polyViaChoice->GetSelection() : 1;
    const bool ignSame = m_cbIgnoreSameFpPads && m_cbIgnoreSameFpPads->GetValue();

    std::ostringstream blk;
    blk << std::fixed << std::setprecision( 6 );
    blk << "\n# >>> LIXTEEN_AD_RULES_BEGIN\n";
    blk << "# @lixteen_meta " << ( m_matrixAdvancedMode ? 1 : 0 ) << " " << ( ignSame ? 1 : 0 ) << " "
        << polyChoiceToDruToken( smdSel ) << " " << polyChoiceToDruToken( thSel ) << " "
        << polyChoiceToDruToken( viaSel ) << " " << m_polySpokeMm << " " << m_polyGapMm << "\n";
    for( int r = 0; r < kMatrixCount; ++r )
    {
        blk << "# @lixteen_row " << r;
        for( int c = 0; c <= r; ++c )
            blk << " " << m_matrixMm[r][c];
        blk << "\n";
    }

    if( ignSame )
    {
        blk << "(rule \"Lixteen_IgnoreSameFootprintPads\"\n"
            << "  (severity ignore)\n"
            << "  (constraint clearance (min 0mm))\n"
            << "  (condition \"A.Type == 'Pad' && B.Type == 'Pad' && A.Reference == B.Reference && A.Reference != ''\"))\n";
    }

    // Emit copper-to-copper matrix rules in Advanced mode whenever a cell differs from global min clearance
    if( m_matrixAdvancedMode )
    {
        const double globalMm = pcbIUScale.IUTomm( m_BrdSettings ? m_BrdSettings->m_MinClearance : 0 );
        for( int r = 0; r <= 4; ++r )
        {
            for( int c = 0; c <= r; ++c )
            {
                const double valMm = m_matrixMm[r][c];
                if( valMm > 0.0 && pcbIUScale.mmToIU( valMm ) != pcbIUScale.mmToIU( globalMm ) )
                {
                    const std::string cond = ( r == c )
                        ? ( matrixItemExpr( r, "A" ) + " && " + matrixItemExpr( c, "B" ) )
                        : ( "(" + matrixItemExpr( r, "A" ) + " && " + matrixItemExpr( c, "B" )
                            + ") || (" + matrixItemExpr( c, "A" ) + " && " + matrixItemExpr( r, "B" ) + ")" );
                    blk << "(rule \"Lixteen_Clr_" << r << "_" << c << "\"\n"
                        << "  (constraint clearance (min " << valMm << "mm))\n"
                        << "  (condition \"" << cond << "\"))\n";
                }
            }
        }
    }

    // Emit Polygon Connect rules (SMD, TH, Via, Thermal Spoke & Gap)
    blk << "(rule \"Lixteen_Poly_SMD\"\n"
        << "  (constraint zone_connection " << polyChoiceToDruToken( smdSel ) << ")\n"
        << "  (condition \"A.Type == 'Pad' && A.Pad_Type == 'SMD'\"))\n";
    blk << "(rule \"Lixteen_Poly_TH\"\n"
        << "  (constraint zone_connection " << polyChoiceToDruToken( thSel ) << ")\n"
        << "  (condition \"A.Type == 'Pad' && A.Pad_Type == 'Through-hole'\"))\n";
    blk << "(rule \"Lixteen_Poly_Via\"\n"
        << "  (constraint zone_connection " << polyChoiceToDruToken( viaSel ) << ")\n"
        << "  (condition \"A.Type == 'Via'\"))\n";
    blk << "(rule \"Lixteen_Poly_ThermalSpoke\"\n"
        << "  (constraint thermal_spoke_width (opt " << m_polySpokeMm << "mm))\n"
        << "  (condition \"A.Type == 'Pad' || A.Type == 'Via'\"))\n";
    blk << "(rule \"Lixteen_Poly_ThermalGap\"\n"
        << "  (constraint thermal_relief_gap (min " << m_polyGapMm << "mm))\n"
        << "  (condition \"A.Type == 'Pad' || A.Type == 'Via'\"))\n";
    blk << "# <<< LIXTEEN_AD_RULES_END\n";

    return blk.str();
}


bool PANEL_SETUP_CONSTRAINTS::saveAdManagedRulesToDru()
{
    if( !m_Frame || m_Frame->Prj().IsNullProject() )
        return true;

    const wxString druPath = wxString( lixteen::pcb::DrcDraftPath( m_Frame->GetDesignRulesPath().ToStdWstring() ).wstring() );
    if( druPath.IsEmpty() )
        return true;

    // Opening Board Setup alone must not add thermal or ignore rules.
    const std::string block = buildAdManagedBlock();
    if( block == m_initialAdBlock )
        return true;

    std::string preserved;
    if( wxFileName::FileExists( druPath ) )
    {
        std::ifstream ifs( std::filesystem::path( druPath.ToStdWstring() ), std::ios::binary );
        if( !ifs ) return false;
        preserved.assign( std::istreambuf_iterator<char>( ifs ), std::istreambuf_iterator<char>() );
        if( ifs.bad() ) return false;
    }

    const auto updated = lixteen::pcb::UpsertManagedDruBlock( preserved,
            lixteen::pcb::kAdMatrixBeginMarker, lixteen::pcb::kAdMatrixEndMarker, block );
    if( updated == preserved ) return true;
    wxTempFile file( druPath );
    return file.IsOpened() && file.Write( updated.data(), updated.size() ) && file.Commit();
}


void PANEL_SETUP_CONSTRAINTS::buildSanityBanner()
{
    wxSizer* outerPad = m_scrolledWindow ? m_scrolledWindow->GetSizer() : nullptr;
    if( !outerPad )
        return;

    m_sanityBanner = new wxPanel( m_scrolledWindow, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_sanityBanner->SetName( wxS( "LixteenSkipTheme" ) );
    wxBoxSizer* row = new wxBoxSizer( wxHORIZONTAL );
    m_sanityText = new wxStaticText( m_sanityBanner, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    wxFont f = m_sanityText->GetFont();
    f.SetPointSize( std::max( 8, f.GetPointSize() - 1 ) );
    m_sanityText->SetFont( f );
    row->Add( m_sanityText, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );
    m_sanityBanner->SetSizer( row );
    outerPad->Insert( 2, m_sanityBanner, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );
}


void PANEL_SETUP_CONSTRAINTS::updateConstraintSanityBar()
{
    if( !m_sanityBanner || !m_sanityText )
        return;

    const int minClr    = m_minClearance.GetValue();
    const int minTrack  = m_trackMinWidth.GetValue();
    const int viaAr     = m_viaMinAnnulus.GetValue();
    const int viaDia    = m_viaMinSize.GetValue();
    const int viaDrill  = m_throughHoleMin.GetValue();
    const int uviaDia   = m_uviaMinSize.GetValue();
    const int uviaDrill = m_uviaMinDrill.GetValue();
    const int holeClr   = m_holeClearance.GetValue();

    wxString msg;
    bool     warn = false;

    if( viaDia > 0 && viaDrill > 0 && viaAr > 0 && viaDia < ( viaDrill + 2 * viaAr ) )
    {
        const double needMm = pcbIUScale.IUTomm( viaDrill + 2 * viaAr );
        msg = wxString::Format(
                _( "约束冲突：最小过孔外径 (%.3f mm) < 钻孔 + 2×焊环 (至少需 %.3f mm)，请增大过孔外径或减小焊环。" ),
                pcbIUScale.IUTomm( viaDia ), needMm );
        warn = true;
    }
    else if( viaDia > 0 && viaDrill > 0 && viaDia <= viaDrill )
    {
        msg = _( "约束冲突：最小过孔外径必须严格大于最小通孔钻孔直径，否则将无铜环焊盘。" );
        warn = true;
    }
    else if( uviaDia > 0 && uviaDrill > 0 && uviaDia <= uviaDrill )
    {
        msg = _( "约束冲突：最小微盲孔外径必须大于微盲孔钻孔直径。" );
        warn = true;
    }
    else if( holeClr > 0 && minClr > 0 && holeClr < minClr )
    {
        msg = wxString::Format(
                _( "工艺提示：孔到铜最小间距 (%.3f mm) 小于全局最小安全间距 (%.3f mm)，建议孔到铜 >= 安全间距以防绿油露铜。" ),
                pcbIUScale.IUTomm( holeClr ), pcbIUScale.IUTomm( minClr ) );
        warn = true;
    }
    else
    {
        const double effArMm = ( viaDia > viaDrill && viaDrill > 0 )
                               ? pcbIUScale.IUTomm( viaDia - viaDrill ) * 0.5
                               : pcbIUScale.IUTomm( viaAr );
        constexpr double kMmPerMil = 0.0254;
        msg = wxString::Format(
                _( "规则合理性自检正常：最小过孔单边实效焊环 %.3f mm (%.1f mil) · 最小线宽/间距 %.2f/%.2f mil" ),
                effArMm, effArMm / kMmPerMil,
                pcbIUScale.IUTomm( minTrack ) / kMmPerMil,
                pcbIUScale.IUTomm( minClr ) / kMmPerMil );
    }

    m_sanityHasWarning = warn;
    m_sanityText->SetLabel( msg );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const wxColour bg = warn ? ( pal.dark ? wxColour( 66, 44, 22 ) : wxColour( 255, 245, 225 ) )
                             : pal.accentBlueSoftBg;
    const wxColour fg = warn ? ( pal.dark ? wxColour( 253, 210, 128 ) : wxColour( 154, 86, 12 ) )
                             : pal.accentBlueSoftFg;

    m_sanityBanner->SetBackgroundColour( bg );
    m_sanityText->SetBackgroundColour( bg );
    m_sanityText->SetForegroundColour( fg );
    m_sanityBanner->Layout();
    m_sanityBanner->Refresh();
}


void PANEL_SETUP_CONSTRAINTS::ReadLiveConstraints( BOARD_DESIGN_SETTINGS& aSettings ) const
{
    aSettings.m_MinClearance = m_minClearance.GetValue();
    aSettings.m_MinConn = m_minConn.GetValue();
    aSettings.m_TrackMinWidth = m_trackMinWidth.GetValue();
    aSettings.m_ViasMinAnnularWidth = m_viaMinAnnulus.GetValue();
    aSettings.m_ViasMinSize = m_viaMinSize.GetValue();
    aSettings.m_HoleClearance = m_holeClearance.GetValue();
    aSettings.m_CopperEdgeClearance = m_edgeClearance.GetValue();
    aSettings.m_MinGrooveWidth = m_minGrooveWidth.GetValue();

    aSettings.m_MinThroughDrill = m_throughHoleMin.GetValue();
    aSettings.m_HoleToHoleMin = m_holeToHoleMin.GetValue();

    aSettings.m_MicroViasMinSize = m_uviaMinSize.GetValue();
    aSettings.m_MicroViasMinDrill = m_uviaMinDrill.GetValue();

    aSettings.m_SilkClearance = m_silkClearance.GetValue();
    aSettings.m_MinSilkTextHeight = m_minTextHeight.GetValue();
    aSettings.m_MinSilkTextThickness = m_minTextThickness.GetValue();
}


bool PANEL_SETUP_CONSTRAINTS::GetLiveSummaryConstraintsMm( double& aClearMm, double& aTrackMm,
                                                          double& aViaDiaMm, double& aViaDrillMm ) const
{
    if( !m_BrdSettings )
        return false;

    const int clr   = m_minClearance.GetValue();
    const int trk   = m_trackMinWidth.GetValue();
    const int dia   = m_viaMinSize.GetValue();
    const int drill = m_throughHoleMin.GetValue();

    aClearMm    = pcbIUScale.IUTomm( clr > 0 ? clr : m_BrdSettings->m_MinClearance );
    aTrackMm    = pcbIUScale.IUTomm( trk > 0 ? trk : m_BrdSettings->m_TrackMinWidth );
    aViaDiaMm   = pcbIUScale.IUTomm( dia > 0 ? dia : m_BrdSettings->m_ViasMinSize );
    aViaDrillMm = pcbIUScale.IUTomm( drill > 0 ? drill : m_BrdSettings->m_MinThroughDrill );
    return true;
}


void PANEL_SETUP_CONSTRAINTS::applyCleanUnitFormatting()
{
    if( !m_Frame )
        return;

    const bool isImp = EDA_UNIT_UTILS::IsImperialUnit( m_Frame->GetUserUnits() );
    if( !isImp )
        return;

    // A UNIT_BINDER reads its control on the next unit switch and on OK.
    // Never replace it with rounded display text if even one IU would change.
    for( const auto& pair : m_dualUnitHints )
    {
        wxTextCtrl* ctrl = pair.first;
        double mil = 0.0;
        if( !ctrl || !ctrl->GetValue().ToCDouble( &mil ) || !std::isfinite( mil ) || mil < 0.0 )
            continue;

        const wxString clean = wxString::Format( wxS( "%.2f" ), mil );
        double rounded = 0.0;
        if( clean.ToCDouble( &rounded ) && std::round( mil * 0.0254 * pcbIUScale.IU_PER_MM )
                == std::round( rounded * 0.0254 * pcbIUScale.IU_PER_MM ) )
        {
            wxString compact = clean;
            while( compact.EndsWith( wxS( "0" ) ) )
                compact.RemoveLast();
            if( compact.EndsWith( wxS( "." ) ) )
                compact.RemoveLast();
            if( compact != ctrl->GetValue() )
                ctrl->ChangeValue( compact );
        }
    }
}


void PANEL_SETUP_CONSTRAINTS::buildImpedanceDrcCard()
{
    wxSizer* outerPad = m_scrolledWindow ? m_scrolledWindow->GetSizer() : nullptr;
    if( !outerPad )
        return;

    m_cardImpedanceDrc = new wxPanel( m_scrolledWindow, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_cardImpedanceDrc->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* cardSizer = new wxBoxSizer( wxVERTICAL );

    wxFont baseFont = GetFont();
    wxFont titleFont = baseFont;
    titleFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallFont = baseFont;
    smallFont.SetPointSize( std::max( 8, baseFont.GetPointSize() - 1 ) );

    wxStaticText* cardTitle = new wxStaticText( m_cardImpedanceDrc, wxID_ANY,
                                                _( "受控阻抗与 DRC 误差检查" ) );
    cardTitle->SetFont( titleFont );
    cardSizer->Add( cardTitle, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );

    wxPanel* rule = new wxPanel( m_cardImpedanceDrc, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    rule->SetName( wxS( "LixteenHairline" ) );
    cardSizer->Add( rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );

    m_impDrcEnableCb = new wxCheckBox( m_cardImpedanceDrc, wxID_ANY,
                                       _( "DRC 检查时按实际走线层、实测线宽、相邻参考平面与差分开距计算特性阻抗" ) );
    m_impDrcEnableCb->SetValue( true );
    cardSizer->Add( m_impDrcEnableCb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    m_impAutoSyncCb = new wxCheckBox( m_cardImpedanceDrc, wxID_ANY,
                                      _( "从原理图更新到 PCB (ECO) 或导入外部工程时，自动按层叠反算阻抗线宽" ) );
    m_impAutoSyncCb->SetValue( true );
    cardSizer->Add( m_impAutoSyncCb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

    wxBoxSizer* tolRow = new wxBoxSizer( wxHORIZONTAL );

    wxStaticText* tolLbl = new wxStaticText( m_cardImpedanceDrc, wxID_ANY, _( "允许阻抗偏差范围：" ) );
    tolRow->Add( tolLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxArrayString tolChoices;
    tolChoices.Add( _( "高精度 (±5%)" ) );
    tolChoices.Add( _( "严苛高速 (±8%)" ) );
    tolChoices.Add( _( "行业标准 (±10% 推荐)" ) );
    tolChoices.Add( _( "宽松打样 (±15%)" ) );
    tolChoices.Add( _( "自定义误差" ) );
    m_impTolPresetChoice = new wxChoice( m_cardImpedanceDrc, wxID_ANY, wxDefaultPosition,
                                         wxSize( FromDIP( 168 ), -1 ), tolChoices );
    m_impTolPresetChoice->SetSelection( 2 );
    m_impTolPresetChoice->SetFont( smallFont );
    tolRow->Add( m_impTolPresetChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_impTolPctCtrl = new wxTextCtrl( m_cardImpedanceDrc, wxID_ANY, wxS( "10.0" ),
                                      wxDefaultPosition, wxSize( FromDIP( 58 ), -1 ) );
    m_impTolPctCtrl->SetFont( smallFont );
    tolRow->Add( m_impTolPctCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    wxStaticText* pctLbl = new wxStaticText( m_cardImpedanceDrc, wxID_ANY, wxS( "%" ) );
    pctLbl->SetName( wxS( "LixteenMacMuted" ) );
    tolRow->Add( pctLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 18 ) );

    wxStaticText* sevLbl = new wxStaticText( m_cardImpedanceDrc, wxID_ANY, _( "偏离误差时报告为：" ) );
    tolRow->Add( sevLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxArrayString sevChoices;
    sevChoices.Add( _( "错误 (Error)" ) );
    sevChoices.Add( _( "警告 (Warning)" ) );
    m_impSevChoice = new wxChoice( m_cardImpedanceDrc, wxID_ANY, wxDefaultPosition,
                                   wxSize( FromDIP( 130 ), -1 ), sevChoices );
    m_impSevChoice->SetSelection( 0 );
    m_impSevChoice->SetFont( smallFont );
    tolRow->Add( m_impSevChoice, 0, wxALIGN_CENTER_VERTICAL );

    cardSizer->Add( tolRow, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    wxStaticText* tipLbl = new wxStaticText(
            m_cardImpedanceDrc, wxID_ANY,
            _( "说明：实际检查时会根据当前走线所在铜层及相邻参考平面的真实叠层参数，核算实测 Z0 / Zdiff 是否超出允许百分比误差。" ) );
    tipLbl->SetName( wxS( "LixteenMacMuted" ) );
    tipLbl->SetFont( smallFont );
    cardSizer->Add( tipLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    m_cardImpedanceDrc->SetSizer( cardSizer );
    outerPad->Add( m_cardImpedanceDrc, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );
    m_scrolledWindow->Layout();
    m_scrolledWindow->FitInside();

    m_impTolPresetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingTolUi || !m_impTolPctCtrl || !m_impTolPresetChoice )
            return;
        static const double kVals[4] = { 5.0, 8.0, 10.0, 15.0 };
        const int sel = m_impTolPresetChoice->GetSelection();
        if( sel >= 0 && sel < 4 )
        {
            m_syncingTolUi = true;
            m_impTolPctCtrl->ChangeValue( wxString::Format( wxS( "%.1f" ), kVals[sel] ) );
            m_syncingTolUi = false;
        }
        else if( sel == 4 )
        {
            m_impTolPctCtrl->SetFocus();
        }
    } );

    m_impTolPctCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
    {
        if( !m_syncingTolUi )
            syncTolerancePresetFromText();
    } );
}


void PANEL_SETUP_CONSTRAINTS::syncTolerancePresetFromText()
{
    if( !m_impTolPctCtrl || !m_impTolPresetChoice )
        return;

    double val = 10.0;
    if( !m_impTolPctCtrl->GetValue().ToDouble( &val ) )
        return;

    int idx = 4;
    if( std::abs( val - 5.0 ) < 0.05 )
        idx = 0;
    else if( std::abs( val - 8.0 ) < 0.05 )
        idx = 1;
    else if( std::abs( val - 10.0 ) < 0.05 )
        idx = 2;
    else if( std::abs( val - 15.0 ) < 0.05 )
        idx = 3;

    m_syncingTolUi = true;
    m_impTolPresetChoice->SetSelection( idx );
    m_syncingTolUi = false;
}


void PANEL_SETUP_CONSTRAINTS::ApplyThemeColors( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal       = LixteenGetActiveUiPalette();
    const bool                aDark     = pal.dark;
    const wxColour            dlgBg     = pal.chromeBg;
    const wxColour            cardBg    = pal.cardBg;
    const wxColour            inputBg   = pal.inputBg;
    const wxColour            textMain  = pal.textPrimary;
    const wxColour            textMuted = pal.textSecondary;
    const wxColour            hairline  = pal.hairline;

    SetBackgroundColour( dlgBg );
    if( m_scrolledWindow )
    {
        m_scrolledWindow->SetBackgroundColour( dlgBg );
        applyMswConstraintsTheme( m_scrolledWindow, aDark );
    }

    std::function<void( wxWindow*, const wxColour& )> walk = [&]( wxWindow* w, const wxColour& bg )
    {
        if( !w )
            return;

        const wxString name = w->GetName();
        wxColour       curBg = bg;

        if( name == wxS( "LixteenHairline" ) )
        {
            w->SetBackgroundColour( hairline );
            return;
        }
        else if( name == wxS( "LixteenMacCard" ) )
        {
            curBg = cardBg;
            w->SetBackgroundColour( curBg );
            w->SetForegroundColour( textMain );
        }
        else if( dynamic_cast<wxTextCtrl*>( w ) || dynamic_cast<wxSpinCtrl*>( w )
                 || dynamic_cast<wxChoice*>( w ) )
        {
            w->SetBackgroundColour( inputBg );
            w->SetForegroundColour( textMain );
            applyMswConstraintsTheme( w, aDark );
            return;
        }
        else if( dynamic_cast<KI_MAC_CHECKBOX*>( w ) )
        {
            w->SetBackgroundColour( bg );
            w->SetForegroundColour( textMain );
            return;
        }
        else if( wxCheckBox* cb = dynamic_cast<wxCheckBox*>( w ) )
        {
            cb->SetBackgroundColour( bg );
            cb->SetForegroundColour( textMain );
            applyMswConstraintsTheme( cb, aDark );
            return;
        }
        else if( dynamic_cast<wxRadioButton*>( w ) )
        {
            w->SetBackgroundColour( bg );
            w->SetForegroundColour( textMain );
            applyMswConstraintsTheme( w, aDark );
            return;
        }
        else if( wxStaticText* st = dynamic_cast<wxStaticText*>( w ) )
        {
            const bool isMuted = ( name == wxS( "LixteenMacMuted" ) );
            st->SetBackgroundColour( bg );
            st->SetForegroundColour( isMuted ? textMuted : textMain );
            return;
        }
        else if( name == wxS( "LixteenSkipTheme" ) )
        {
            return;
        }

        for( wxWindow* ch : w->GetChildren() )
            walk( ch, curBg );
    };

    walk( m_scrolledWindow, dlgBg );

    if( m_clearanceGrid )
    {
        const wxColour upperBg = pal.surfaceBg;
        const wxColour hdrBg   = pal.subBarBg;
        m_clearanceGrid->SetDefaultCellBackgroundColour( inputBg );
        m_clearanceGrid->SetDefaultCellTextColour( textMain );
        m_clearanceGrid->SetLabelBackgroundColour( hdrBg );
        m_clearanceGrid->SetLabelTextColour( textMain );
        m_clearanceGrid->SetGridLineColour( hairline );
        m_clearanceGrid->SetSelectionBackground( pal.accentBlueSoftBg );
        m_clearanceGrid->SetSelectionForeground( pal.accentBlueSoftFg );
        for( int r = 0; r < kMatrixCount; ++r )
        {
            for( int c = 0; c < kMatrixCount; ++c )
            {
                m_clearanceGrid->SetCellBackgroundColour( r, c, ( c > r ) ? upperBg : inputBg );
                m_clearanceGrid->SetCellTextColour( r, c, ( c > r ) ? textMuted : textMain );
            }
        }
        m_clearanceGrid->ForceRefresh();
    }

    refreshVectorIcons( aDark );
    updateClearanceDiagram();
    updatePolygonDiagram();
    updateConstraintSanityBar();
    Refresh();
}


void PANEL_SETUP_CONSTRAINTS::UpdateDualUnitHints()
{
    if( !m_Frame )
        return;

    const EDA_UNITS units = m_Frame->GetUserUnits();

    for( const auto& pair : m_dualUnitHints )
    {
        wxTextCtrl*   ctrl = pair.first;
        wxStaticText* lbl  = pair.second;

        if( !ctrl || !lbl || !ctrl->IsShown() )
            continue;

        wxString raw = ctrl->GetValue();
        raw.Trim( true ).Trim( false );
        raw.Replace( wxT( "," ), wxT( "." ) );

        double   val = 0.0;
        wxString hint;

        if( raw.IsEmpty() )
        {
            hint = wxEmptyString;
        }
        else if( raw.EndsWith( wxT( "mil" ) ) || raw.EndsWith( wxT( "mils" ) ) )
        {
            wxString num = raw;
            num.Replace( wxT( "mils" ), wxEmptyString );
            num.Replace( wxT( "mil" ), wxEmptyString );
            num.Trim( true ).Trim( false );
            if( num.ToCDouble( &val ) )
                hint = ( val <= 0.0 ) ? _( "遵循矩阵/网络类" )
                                      : wxString::Format( wxT( "%.3f mm" ), val * 0.0254 );
        }
        else if( raw.EndsWith( wxT( "mm" ) ) )
        {
            wxString num = raw.Left( raw.Length() - 2 );
            num.Trim( true ).Trim( false );
            if( num.ToCDouble( &val ) )
                hint = ( val <= 0.0 ) ? _( "遵循矩阵/网络类" )
                                      : wxString::Format( wxT( "%.2f mil" ), val / 0.0254 );
        }
        else if( raw.ToCDouble( &val ) )
        {
            if( val <= 0.0 )
            {
                hint = _( "遵循矩阵/网络类" );
            }
            else if( units == EDA_UNITS::MILS )
            {
                hint = wxString::Format( wxT( "%.3f mm" ), val * 0.0254 );
            }
            else if( units == EDA_UNITS::INCH )
            {
                hint = wxString::Format( wxT( "%.3f mm" ), val * 25.4 );
            }
            else
            {
                hint = wxString::Format( wxT( "%.2f mil" ), val / 0.0254 );
            }
        }

        if( lbl->GetLabel() != hint )
            lbl->SetLabel( hint );
    }
}


bool PANEL_SETUP_CONSTRAINTS::TransferDataToWindow()
{
    m_stCircleToPolyWarning->SetLabel(
            wxString::Format( _( "提示：该值小于 %s 时铺铜计算可能变慢。" ),
                              m_Frame->StringFromValue( ARC_HIGH_DEF, true ) ) );

    m_useHeightForLengthCalcs->SetValue( m_BrdSettings->m_UseHeightForLengthCalcs );

    m_maxError.SetValue( m_BrdSettings->m_MaxError );

    m_allowExternalFilletsOpt->SetValue( m_BrdSettings->m_ZoneKeepExternalFillets );
    m_minResolvedSpokeCountCtrl->SetValue( m_BrdSettings->m_MinResolvedSpokes );

    m_minClearance.SetValue( m_BrdSettings->m_MinClearance );
    m_minConn.SetValue( m_BrdSettings->m_MinConn );
    m_trackMinWidth.SetValue( m_BrdSettings->m_TrackMinWidth );
    m_viaMinAnnulus.SetValue( m_BrdSettings->m_ViasMinAnnularWidth );
    m_viaMinSize.SetValue( m_BrdSettings->m_ViasMinSize );
    m_holeClearance.SetValue( m_BrdSettings->m_HoleClearance );
    m_edgeClearance.SetValue( m_BrdSettings->m_CopperEdgeClearance );
    m_minGrooveWidth.SetValue( m_BrdSettings->m_MinGrooveWidth );

    m_throughHoleMin.SetValue( m_BrdSettings->m_MinThroughDrill );
    m_holeToHoleMin.SetValue( m_BrdSettings->m_HoleToHoleMin );

    m_uviaMinSize.SetValue( m_BrdSettings->m_MicroViasMinSize );
    m_uviaMinDrill.SetValue( m_BrdSettings->m_MicroViasMinDrill );

    m_silkClearance.SetValue( m_BrdSettings->m_SilkClearance );
    m_minTextHeight.SetValue( m_BrdSettings->m_MinSilkTextHeight );
    m_minTextThickness.SetValue( m_BrdSettings->m_MinSilkTextThickness );

    if( m_Frame && !m_Frame->Prj().IsNullProject() && m_impDrcEnableCb )
    {
        lixteen::pcb::ProjectImpedanceConfig cfg;
        const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_Frame->Prj().GetProjectFullName() );
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );

        m_syncingTolUi = true;
        m_impDrcEnableCb->SetValue( cfg.drc_check_enabled );
        if( m_impAutoSyncCb )
            m_impAutoSyncCb->SetValue( cfg.auto_calc_on_import_and_eco );
        if( m_impTolPctCtrl )
            m_impTolPctCtrl->ChangeValue( wxString::Format( wxS( "%.1f" ), cfg.drc_tolerance_pct ) );
        if( m_impSevChoice )
            m_impSevChoice->SetSelection( ( cfg.drc_severity == "warning" ) ? 1 : 0 );
        m_syncingTolUi = false;
        syncTolerancePresetFromText();
    }

    loadAdManagedRulesFromDru();
    refreshClearanceMatrixDisplay();
    refreshPolygonControlsDisplay();
    m_initialAdBlock = buildAdManagedBlock();

    applyCleanUnitFormatting();
    UpdateDualUnitHints();
    updateClearanceDiagram();
    updatePolygonDiagram();
    updateConstraintSanityBar();
    if( m_onConstraintsChanged )
        m_onConstraintsChanged();
    return true;
}


bool PANEL_SETUP_CONSTRAINTS::TransferDataFromWindow()
{
    if( !m_minClearance.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_minConn.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_trackMinWidth.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_viaMinAnnulus.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_viaMinSize.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_holeClearance.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_edgeClearance.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_minGrooveWidth.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    if( !m_throughHoleMin.Validate( 2, 1000, EDA_UNITS::MILS ) )   // #107 to 1 inch
        return false;

    if( !m_holeToHoleMin.Validate( 0, 10, EDA_UNITS::INCH ) )
        return false;

    m_BrdSettings->m_UseHeightForLengthCalcs = m_useHeightForLengthCalcs->GetValue();

    m_BrdSettings->m_MaxError = KiROUND( std::clamp( static_cast<double>( m_maxError.GetValue() ),
                                            pcbIUScale.IU_PER_MM * MINIMUM_ERROR_SIZE_MM,
                                            pcbIUScale.IU_PER_MM * MAXIMUM_ERROR_SIZE_MM ) );

    m_BrdSettings->m_ZoneKeepExternalFillets = m_allowExternalFilletsOpt->GetValue();
    m_BrdSettings->m_MinResolvedSpokes = m_minResolvedSpokeCountCtrl->GetValue();

    ReadLiveConstraints( *m_BrdSettings );

    if( m_Frame && !m_Frame->Prj().IsNullProject() && m_impDrcEnableCb )
    {
        const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath(
                m_Frame->Prj().GetProjectFullName() );
        lixteen::pcb::ProjectImpedanceConfig cfg;
        lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );

        const auto original = cfg;
        cfg.drc_check_enabled = m_impDrcEnableCb->GetValue();
        if( m_impAutoSyncCb )
            cfg.auto_calc_on_import_and_eco = m_impAutoSyncCb->GetValue();
        if( m_impTolPctCtrl )
        {
            double pct = cfg.drc_tolerance_pct;
            if( m_impTolPctCtrl->GetValue().ToDouble( &pct ) )
                cfg.drc_tolerance_pct = std::clamp( pct, 1.0, 50.0 );
        }
        if( m_impSevChoice )
            cfg.drc_severity = ( m_impSevChoice->GetSelection() == 0 ) ? "error" : "warning";

        const bool changed = cfg.drc_check_enabled != original.drc_check_enabled
                             || cfg.auto_calc_on_import_and_eco != original.auto_calc_on_import_and_eco
                             || cfg.drc_tolerance_pct != original.drc_tolerance_pct
                             || cfg.drc_severity != original.drc_severity;
        if( changed && !lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, cfg ) )
            return false;
    }

    syncSharedMatrixValues();
    return saveAdManagedRulesToDru();
}


void PANEL_SETUP_CONSTRAINTS::ImportSettingsFrom( BOARD* aBoard )
{
    BOARD_DESIGN_SETTINGS* savedSettings = m_BrdSettings;

    m_BrdSettings = &aBoard->GetDesignSettings();
    TransferDataToWindow();

    m_BrdSettings = savedSettings;
}
