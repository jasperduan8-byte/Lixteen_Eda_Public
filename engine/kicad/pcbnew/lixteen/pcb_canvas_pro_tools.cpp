#include "pcb_canvas_pro_tools.h"

#include <board.h>
#include <board_commit.h>
#include <board_design_settings.h>
#include <dialog_shim.h>
#include <footprint.h>
#include <gal/graphics_abstraction_layer.h>
#include <geometry/shape_poly_set.h>
#include <lixteen/fab/smt_rotation_db.h>
#include <lixteen/pcb/copper_edit_ops.h>
#include <lixteen/pcb/panelization_engine.h>
#include <lixteen/pcb/rigid_flex_model.h>
#include <lixteen/pcb/via_stitching_ops.h>
#include <lixteen_theme_bridge.h>
#include <pad.h>
#include <pcb_base_edit_frame.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_edit_frame.h>
#include <pcb_group.h>
#include <pcb_io/pcb_io_mgr.h>
#include <wx/app.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <pcb_track.h>
#include <tool/tool_manager.h>
#include <tools/board_editor_control.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_grid_helper.h>
#include <tools/pcb_selection_tool.h>
#include <view/view.h>
#include <view/view_controls.h>
#include <view/view_group.h>
#include <zone.h>
#include <zone_filler.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/filename.h>
#include <wx/menu.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <unordered_set>
#include <vector>

namespace
{

std::unordered_set<KIID>& frozenZoneSet()
{
    static std::unordered_set<KIID> s_frozen;
    return s_frozen;
}

bool& autoReturnGndViasFlag()
{
    static bool s_flag = false;
    return s_flag;
}

std::vector<lixteen::pcb::Point2Mm> polySetMainOutlineToMm( const SHAPE_POLY_SET& aSet )
{
    std::vector<lixteen::pcb::Point2Mm> pts;
    if( aSet.OutlineCount() <= 0 )
        return pts;
    SHAPE_POLY_SET flat = aSet;
    flat.ClearArcs();
    const SHAPE_LINE_CHAIN& ch = flat.COutline( 0 );
    pts.reserve( ch.PointCount() );
    for( int i = 0; i < ch.PointCount(); ++i )
    {
        const VECTOR2I p = ch.CPoint( i );
        pts.push_back( { pcbIUScale.IUTomm( p.x ), pcbIUScale.IUTomm( p.y ) } );
    }
    return pts;
}

SHAPE_POLY_SET pointsMmToPolySet( const std::vector<lixteen::pcb::Point2Mm>& aPts )
{
    SHAPE_POLY_SET ps;
    if( aPts.size() < 3 )
        return ps;
    ps.NewOutline();
    for( const auto& p : aPts )
        ps.Append( pcbIUScale.mmToIU( p.x ), pcbIUScale.mmToIU( p.y ) );
    ps.Outline( 0 ).SetClosed( true );
    ps.Outline( 0 ).Simplify( true );
    return ps;
}

bool extractPolygonFromItem( const BOARD_ITEM* aItem, SHAPE_POLY_SET& aOutPoly )
{
    if( !aItem )
        return false;
    if( aItem->Type() == PCB_ZONE_T )
    {
        const ZONE* z = static_cast<const ZONE*>( aItem );
        if( !z->Outline() || z->Outline()->OutlineCount() <= 0 )
            return false;
        aOutPoly = *z->Outline();
        return true;
    }
    if( aItem->Type() == PCB_SHAPE_T )
    {
        const PCB_SHAPE* sh = static_cast<const PCB_SHAPE*>( aItem );
        if( sh->GetShape() == SHAPE_T::POLY )
        {
            aOutPoly = sh->GetPolyShape();
            return aOutPoly.OutlineCount() > 0;
        }
        if( sh->GetShape() == SHAPE_T::RECTANGLE )
        {
            const VECTOR2I a = sh->GetStart();
            const VECTOR2I b = sh->GetEnd();
            aOutPoly.RemoveAllContours();
            aOutPoly.NewOutline();
            aOutPoly.Append( a.x, a.y );
            aOutPoly.Append( b.x, a.y );
            aOutPoly.Append( b.x, b.y );
            aOutPoly.Append( a.x, b.y );
            aOutPoly.Outline( 0 ).SetClosed( true );
            return true;
        }
        if( sh->GetShape() == SHAPE_T::CIRCLE )
        {
            const VECTOR2I c = sh->GetCenter();
            const double   r = sh->GetRadius();
            aOutPoly.RemoveAllContours();
            aOutPoly.NewOutline();
            constexpr int kSegs = 36;
            for( int i = 0; i < kSegs; ++i )
            {
                const double th = 2.0 * M_PI * i / kSegs;
                aOutPoly.Append( c.x + KiROUND( r * std::cos( th ) ),
                                 c.y + KiROUND( r * std::sin( th ) ) );
            }
            aOutPoly.Outline( 0 ).SetClosed( true );
            return true;
        }
    }
    return false;
}

bool checkBoardPointClearForVia( BOARD* aBoard, const VECTOR2I& aPos, int aViaDiamIU,
                                 int aClearanceIU, int aTargetNetCode )
{
    if( !aBoard )
        return false;

    const int halfVia = aViaDiamIU / 2;
    const int minDist = halfVia + aClearanceIU;

    // 1. Check board outline containment if outline exists
    SHAPE_POLY_SET boardOutline;
    if( aBoard->GetBoardPolygonOutlines( boardOutline, false ) && boardOutline.OutlineCount() > 0 )
    {
        if( !boardOutline.Contains( aPos, 0 ) )
            return false;
    }

    // 2. Check existing vias (same-net too, so we don't stack vias!)
    for( const PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr ) continue;
        if( tr->Type() == PCB_VIA_T )
        {
            const PCB_VIA* v = static_cast<const PCB_VIA*>( tr );
            const int need   = halfVia + v->GetWidth() / 2 + aClearanceIU;
            if( ( v->GetPosition() - aPos ).EuclideanNorm() < need )
                return false;
        }
        else if( tr->GetNetCode() != aTargetNetCode )
        {
            const int need = halfVia + tr->GetWidth() / 2 + aClearanceIU;
            if( tr->HitTest( aPos, need ) )
                return false;
        }
    }

    // 3. Check all footprint pads (both same-net avoid via-in-pad & diff-net clearance)
    for( const FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp ) continue;
        BOX2I fbox = fp->GetBoundingBox();
        fbox.Inflate( minDist + pcbIUScale.mmToIU( 1.0 ) );
        if( !fbox.Contains( aPos ) )
            continue;
        for( const PAD* pad : fp->Pads() )
        {
            if( !pad ) continue;
            if( pad->HitTest( aPos, minDist ) )
                return false;
        }
    }

    // 4. Check rule areas / keepouts (DoNotAllowVias)
    for( const ZONE* z : aBoard->Zones() )
    {
        if( !z || !z->GetIsRuleArea() ) continue;
        if( z->GetDoNotAllowVias() && z->Outline() && z->Outline()->Contains( aPos, -1, 0 ) )
            return false;
    }

    // 5. Skip placing stitching/shielding vias inside foreign-net inner copper zones
    const LSET innerCuMask = LSET::InternalCuMask();
    for( const ZONE* z : aBoard->Zones() )
    {
        if( !z || z->GetIsRuleArea() || z->IsTeardropArea() )
            continue;
        const int zNet = z->GetNetCode();
        if( zNet <= 0 || zNet == aTargetNetCode )
            continue;
        const LSET zInner = z->GetLayerSet() & innerCuMask;
        if( !zInner.any() )
            continue;

        const int zClearance = std::max( aClearanceIU, z->GetLocalClearance().value_or( 0 ) );
        const int zMinDist   = halfVia + zClearance;
        BOX2I     zBox       = z->GetBoundingBox();
        zBox.Inflate( zMinDist );
        if( !zBox.Contains( aPos ) )
            continue;

        if( z->IsFilled() )
        {
            for( PCB_LAYER_ID lid : zInner.CuStack() )
            {
                if( z->HasFilledPolysForLayer( lid ) && z->HitTestFilledArea( lid, aPos, zMinDist ) )
                    return false;
            }
        }
        else if( z->Outline() && z->Outline()->Contains( aPos, -1, zMinDist ) )
        {
            return false;
        }
    }

    return true;
}

wxString buildStitchingViaGroupName( const wxString& aRawNetName )
{
    wxString clean;
    for( wxUniChar ch : aRawNetName )
    {
        if( ch == '/' || ch == '\\' || ch == ' ' || ch == '\t' )
            clean.Append( '_' );
        else
            clean.Append( ch );
    }
    if( clean.IsEmpty() )
        clean = wxS( "Net" );
    return wxString::Format( wxS( "LX_StitchingVias_%s" ), clean );
}

void addNphtHoleFootprint( BOARD* aBoard, const VECTOR2I& aPos, int aDrillIU, const wxString& aRef )
{
    FOOTPRINT* fp = new FOOTPRINT( aBoard );
    fp->SetPosition( aPos );
    fp->SetReference( aRef );
    fp->SetValue( wxS( "NPTH" ) );
    fp->Reference().SetVisible( false );
    fp->Value().SetVisible( false );
    fp->SetExcludedFromBOM( true );
    fp->SetExcludedFromPosFiles( true );

    PAD* pad = new PAD( fp );
    pad->SetAttribute( PAD_ATTRIB::NPTH );
    pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
    pad->SetDrillShape( PAD_DRILL_SHAPE::CIRCLE );
    pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( aDrillIU, aDrillIU ) );
    pad->SetDrillSize( VECTOR2I( aDrillIU, aDrillIU ) );
    pad->SetLayerSet( PAD::UnplatedHoleMask() );
    pad->SetPosition( aPos );
    fp->Add( pad );
    aBoard->Add( fp );
}

void addFiducialFootprint( BOARD* aBoard, const VECTOR2I& aPos, int aCuDiamIU, int aMaskDiamIU,
                           const wxString& aRef )
{
    FOOTPRINT* fp = new FOOTPRINT( aBoard );
    fp->SetPosition( aPos );
    fp->SetReference( aRef );
    fp->SetValue( wxS( "Fiducial" ) );
    fp->Reference().SetVisible( false );
    fp->Value().SetVisible( false );
    fp->SetExcludedFromBOM( true );
    fp->SetExcludedFromPosFiles( true );

    PAD* pad = new PAD( fp );
    pad->SetAttribute( PAD_ATTRIB::SMD );
    pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
    pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( aCuDiamIU, aCuDiamIU ) );
    pad->SetLocalSolderMaskMargin( std::max( 0, ( aMaskDiamIU - aCuDiamIU ) / 2 ) );
    pad->SetLayerSet( LSET( { F_Cu, F_Mask } ) );
    pad->SetPosition( aPos );
    fp->Add( pad );
    aBoard->Add( fp );
}

// Interactive live canvas polyline capture helper (click vertices, double-click / Enter finishes, Esc cancels).
bool captureInteractiveCanvasPolyline( BOARD_EDITOR_CONTROL*                aTool,
                                       PCB_EDIT_FRAME*                      aFrame,
                                       const wxString&                      aHintMsg,
                                       std::vector<lixteen::pcb::Point2Mm>& aOutPts )
{
    aOutPts.clear();
    if( !aTool || !aFrame || !aFrame->GetCanvas() )
        return false;

    KIGFX::VIEW*          view     = aFrame->GetCanvas()->GetView();
    KIGFX::VIEW_CONTROLS* controls = aFrame->GetToolManager()->GetViewControls();
    BOARD*                board    = aFrame->GetBoard();
    if( !view || !controls || !board )
        return false;

    aFrame->ShowInfoBarMsg( aHintMsg );

    KIGFX::VIEW_GROUP preview( view );
    view->Add( &preview );
    std::vector<PCB_SHAPE*> previewSegs;
    PCB_SHAPE*              rubberSeg = nullptr;

    auto clearPreview = [&]()
    {
        for( PCB_SHAPE* s : previewSegs )
        {
            preview.Remove( s );
            delete s;
        }
        previewSegs.clear();
        if( rubberSeg )
        {
            preview.Remove( rubberSeg );
            delete rubberSeg;
            rubberSeg = nullptr;
        }
        view->Update( &preview );
    };

    struct ScopeClean
    {
        KIGFX::VIEW*          v;
        KIGFX::VIEW_GROUP*    g;
        KIGFX::VIEW_CONTROLS* c;
        PCB_EDIT_FRAME*       f;
        std::function<void()> fn;
        ~ScopeClean()
        {
            fn();
            if( v && g ) v->Remove( g );
            if( c )
            {
                c->CaptureCursor( false );
                c->SetAutoPan( false );
                c->ForceCursorPosition( false );
            }
            if( f && f->GetCanvas() )
                f->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
        }
    } clean{ view, &preview, controls, aFrame, clearPreview };

    PCB_GRID_HELPER grid( aFrame->GetToolManager(), aFrame->GetMagneticItemsSettings() );
    aFrame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
    controls->ShowCursor( true );

    std::vector<VECTOR2I> ptsIU;
    bool                  finished = false;

    while( TOOL_EVENT* evt = aTool->Wait() )
    {
        LSET layers( { aFrame->GetActiveLayer() } );
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( view->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );
        VECTOR2I cur = evt->HasPosition() ? evt->Position() : controls->GetMousePosition();
        cur = grid.BestSnapAnchor( cur, layers, GRID_GRAPHICS );
        controls->ForceCursorPosition( true, cur );

        if( evt->IsCancelInteractive() || evt->IsActivate() )
        {
            break;
        }
        else if( evt->IsKeyPressed() && ( evt->KeyCode() == WXK_RETURN || evt->KeyCode() == WXK_NUMPAD_ENTER ) )
        {
            if( ptsIU.size() >= 2 )
            {
                finished = true;
                break;
            }
        }
        else if( evt->IsKeyPressed() && ( evt->KeyCode() == WXK_BACK || evt->KeyCode() == WXK_DELETE ) )
        {
            if( !ptsIU.empty() )
            {
                ptsIU.pop_back();
                if( !previewSegs.empty() )
                {
                    preview.Remove( previewSegs.back() );
                    delete previewSegs.back();
                    previewSegs.pop_back();
                    view->Update( &preview );
                }
            }
        }
        else if( evt->IsDblClick( BUT_LEFT ) || evt->IsClick( BUT_RIGHT ) )
        {
            if( !ptsIU.empty() && ( cur - ptsIU.back() ).EuclideanNorm() > pcbIUScale.mmToIU( 0.05 ) )
                ptsIU.push_back( cur );
            if( ptsIU.size() >= 2 )
            {
                finished = true;
                break;
            }
        }
        else if( evt->IsClick( BUT_LEFT ) )
        {
            if( ptsIU.empty() || ( cur - ptsIU.back() ).EuclideanNorm() > pcbIUScale.mmToIU( 0.05 ) )
            {
                if( !ptsIU.empty() )
                {
                    PCB_SHAPE* seg = new PCB_SHAPE( board );
                    seg->SetShape( SHAPE_T::SEGMENT );
                    seg->SetLayer( Dwgs_User );
                    seg->SetStroke( STROKE_PARAMS( pcbIUScale.mmToIU( 0.22 ), LINE_STYLE::SOLID ) );
                    seg->SetStart( ptsIU.back() );
                    seg->SetEnd( cur );
                    preview.Add( seg );
                    previewSegs.push_back( seg );
                }
                ptsIU.push_back( cur );
                controls->CaptureCursor( true );
                controls->SetAutoPan( true );
                view->Update( &preview );
            }
        }
        else if( evt->IsMotion() && !ptsIU.empty() )
        {
            if( !rubberSeg )
            {
                rubberSeg = new PCB_SHAPE( board );
                rubberSeg->SetShape( SHAPE_T::SEGMENT );
                rubberSeg->SetLayer( Dwgs_User );
                rubberSeg->SetStroke( STROKE_PARAMS( pcbIUScale.mmToIU( 0.18 ), LINE_STYLE::DASH ) );
                preview.Add( rubberSeg );
            }
            rubberSeg->SetStart( ptsIU.back() );
            rubberSeg->SetEnd( cur );
            view->Update( &preview, KIGFX::GEOMETRY );
        }
    }

    if( !finished || ptsIU.size() < 2 )
        return false;

    aOutPts.reserve( ptsIU.size() );
    for( const VECTOR2I& p : ptsIU )
        aOutPts.push_back( { pcbIUScale.IUTomm( p.x ), pcbIUScale.IUTomm( p.y ) } );
    return true;
}

// Live 2D Panelization Preview Canvas inside Panelization Studio Dialog
class LixteenPanelPreviewCanvas : public wxPanel
{
public:
    LixteenPanelPreviewCanvas( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxSize( 440, 290 ), wxBORDER_SIMPLE )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &LixteenPanelPreviewCanvas::onPaint, this );
    }

    void SetPlan( const lixteen::pcb::PanelizationSpec& aSpec, const lixteen::pcb::PanelizationPlan& aPlan )
    {
        m_spec = aSpec;
        m_plan = aPlan;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        dc.SetBackground( wxBrush( wxColour( 15, 22, 30 ) ) );
        dc.Clear();

        if( m_plan.total_w_mm <= 1.0 || m_plan.total_h_mm <= 1.0 )
            return;

        const double pad   = 22.0;
        const double scale = std::min( ( sz.x - 2.0 * pad ) / m_plan.total_w_mm,
                                       ( sz.y - 2.0 * pad ) / m_plan.total_h_mm );
        const double ox    = 0.5 * ( sz.x - m_plan.total_w_mm * scale );
        const double oy    = 0.5 * ( sz.y - m_plan.total_h_mm * scale );

        auto toPx = [&]( double xMm, double yMm ) -> wxPoint {
            return wxPoint( static_cast<int>( std::lround( ox + xMm * scale ) ),
                            static_cast<int>( std::lround( oy + yMm * scale ) ) );
        };

        // Tooling frame / outer panel rect
        if( m_plan.rail_top_mm > 0.0 || m_plan.rail_left_mm > 0.0 )
        {
            dc.SetBrush( wxBrush( wxColour( 24, 96, 56 ) ) );
            dc.SetPen( wxPen( wxColour( 245, 158, 11 ), 2 ) );
            dc.DrawRectangle( static_cast<int>( std::lround( ox ) ),
                              static_cast<int>( std::lround( oy ) ),
                              static_cast<int>( std::lround( m_plan.total_w_mm * scale ) ),
                              static_cast<int>( std::lround( m_plan.total_h_mm * scale ) ) );
            if( m_plan.effective_gap_mm > 0.0 )
            {
                dc.SetBrush( wxBrush( wxColour( 15, 22, 30 ) ) );
                dc.SetPen( *wxTRANSPARENT_PEN );
                dc.DrawRectangle(
                        static_cast<int>( std::lround( ox + m_plan.rail_left_mm * scale ) ),
                        static_cast<int>( std::lround( oy + m_plan.rail_top_mm * scale ) ),
                        static_cast<int>( std::lround( ( m_plan.total_w_mm - m_plan.rail_left_mm - m_plan.rail_right_mm ) * scale ) ),
                        static_cast<int>( std::lround( ( m_plan.total_h_mm - m_plan.rail_top_mm - m_plan.rail_bottom_mm ) * scale ) ) );
            }
        }

        // Sub-boards
        for( size_t i = 0; i < m_plan.instances.size(); ++i )
        {
            const auto& inst = m_plan.instances[i];
            const wxPoint p0 = toPx( inst.origin_x_mm, inst.origin_y_mm );
            const int     bw = static_cast<int>( std::lround( m_spec.sub_board_w_mm * scale ) );
            const int     bh = static_cast<int>( std::lround( m_spec.sub_board_h_mm * scale ) );
            dc.SetBrush( wxBrush( wxColour( 30, 128, 72 ) ) );
            dc.SetPen( wxPen( wxColour( 245, 158, 11 ), 1 ) );
            dc.DrawRectangle( p0.x, p0.y, bw, bh );
            dc.SetTextForeground( wxColour( 236, 253, 245 ) );
            wxString lbl = wxString::Format( "#%zu%s", i + 1, inst.rotation_deg > 90.0 ? " 180°" : "" );
            dc.DrawText( lbl, p0.x + 4, p0.y + bh / 2 - 7 );
        }

        // Mouse bite tabs & drills
        for( const auto& tab : m_plan.mouse_bite_tabs )
        {
            const double tw = tab.horizontal_bridge ? tab.length_mm : tab.width_mm;
            const double th = tab.horizontal_bridge ? tab.width_mm : tab.length_mm;
            const wxPoint p0 = toPx( tab.center_x_mm - 0.5 * tw, tab.center_y_mm - 0.5 * th );
            dc.SetBrush( wxBrush( wxColour( 34, 145, 82 ) ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( p0.x, p0.y, std::max( 2, static_cast<int>( std::lround( tw * scale ) ) ),
                              std::max( 2, static_cast<int>( std::lround( th * scale ) ) ) );
            dc.SetBrush( wxBrush( wxColour( 15, 22, 30 ) ) );
            for( const auto& dh : tab.drill_holes )
                dc.DrawCircle( toPx( dh.x, dh.y ), 2 );
        }

        // V-Cut lines
        dc.SetPen( wxPen( wxColour( 56, 189, 248 ), 1, wxPENSTYLE_LONG_DASH ) );
        for( const auto& vc : m_plan.vcut_lines )
            dc.DrawLine( toPx( vc.a.x, vc.a.y ), toPx( vc.b.x, vc.b.y ) );

        // Tooling holes & fiducials
        for( const auto& h : m_plan.tooling_holes )
        {
            dc.SetBrush( wxBrush( wxColour( 15, 22, 30 ) ) );
            dc.SetPen( wxPen( wxColour( 226, 232, 240 ), 1 ) );
            dc.DrawCircle( toPx( h.pos.x, h.pos.y ), std::max( 3, static_cast<int>( std::lround( 0.5 * h.diam_mm * scale ) ) ) );
        }
        for( const auto& f : m_plan.fiducials )
        {
            const wxPoint pt = toPx( f.pos.x, f.pos.y );
            dc.SetBrush( *wxTRANSPARENT_BRUSH );
            dc.SetPen( wxPen( wxColour( 250, 204, 21 ), 1 ) );
            dc.DrawCircle( pt, std::max( 4, static_cast<int>( std::lround( 0.5 * f.mask_diam_mm * scale ) ) ) );
            dc.SetBrush( wxBrush( wxColour( 234, 179, 8 ) ) );
            dc.DrawCircle( pt, std::max( 2, static_cast<int>( std::lround( 0.5 * f.diam_mm * scale ) ) ) );
        }
    }

    lixteen::pcb::PanelizationSpec m_spec;
    lixteen::pcb::PanelizationPlan m_plan;
};

}  // namespace

bool LixteenIsZoneFillFrozen( const ZONE* aZone )
{
    if( !aZone )
        return false;
    return frozenZoneSet().count( aZone->m_Uuid ) > 0;
}

void LixteenSetZoneFillFrozen( const ZONE* aZone, bool aFrozen )
{
    if( !aZone )
        return;
    if( aFrozen )
        frozenZoneSet().insert( aZone->m_Uuid );
    else
        frozenZoneSet().erase( aZone->m_Uuid );
}

bool LixteenGetAutoReturnGndVias()
{
    return autoReturnGndViasFlag();
}

void LixteenSetAutoReturnGndVias( bool aEnable )
{
    autoReturnGndViasFlag() = aEnable;
}

// ============================================================================
// 1. Allegro-Style Copper Edit Boundary (Zone & Static Copper PCB_SHAPE)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenZoneEditBoundary( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    BOARD_ITEM*         target  = nullptr;
    if( selTool )
    {
        for( EDA_ITEM* it : selTool->GetSelection() )
        {
            if( it && ( it->Type() == PCB_ZONE_T || it->Type() == PCB_SHAPE_T ) )
            {
                target = static_cast<BOARD_ITEM*>( it );
                break;
            }
        }
    }
    if( !target )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中一块动态覆铜或静态铜皮，再执行「自由修边 (Edit Boundary)」。" ) );
        return 0;
    }

    SHAPE_POLY_SET origPoly;
    if( !extractPolygonFromItem( target, origPoly ) )
        return 0;

    std::vector<lixteen::pcb::Point2Mm> detour;
    if( !captureInteractiveCanvasPolyline(
                this, m_frame,
                _( "自由修边铜皮：在铜皮边界点起点 → 划出外扩或内切路径 → 双击/右键在边界落点完成（Esc 取消）" ),
                detour ) )
    {
        return 0;
    }

    const auto origPts = polySetMainOutlineToMm( origPoly );
    const auto res     = lixteen::pcb::ReshapePolygonByBoundaryDetour( origPts, detour, 8.0 );
    if( !res.ok )
    {
        m_frame->ShowInfoBarWarning( _( "修边路径起止点需落在原铜皮边界附近（≤ 8 mm），请重试。" ) );
        return 0;
    }

    SHAPE_POLY_SET newOutline = pointsMmToPolySet( res.polygon );
    // Preserve existing cutout holes if modifying a ZONE
    if( target->Type() == PCB_ZONE_T )
    {
        ZONE* z = static_cast<ZONE*>( target );
        for( int h = 0; h < origPoly.HoleCount( 0 ); ++h )
            newOutline.AddHole( origPoly.CHole( 0, h ), 0 );

        BOARD_COMMIT commit( this );
        commit.Modify( z );
        z->Outline()->RemoveAllContours();
        *z->Outline() = newOutline;
        z->HatchBorder();
        z->UnFill();
        commit.Push( _( "自由修边铜皮" ) );

        if( !z->GetIsRuleArea() && !LixteenIsZoneFillFrozen( z ) )
        {
            ZONE_FILLER filler( m_frame->GetBoard(), nullptr );
            filler.Fill( { z } );
        }
        if( KIGFX::VIEW* v = m_frame->GetCanvas()->GetView() )
            v->Update( z, KIGFX::GEOMETRY );
    }
    else if( target->Type() == PCB_SHAPE_T )
    {
        PCB_SHAPE* sh = static_cast<PCB_SHAPE*>( target );
        BOARD_COMMIT commit( this );
        commit.Modify( sh );
        sh->SetShape( SHAPE_T::POLY );
        sh->SetPolyShape( newOutline );
        commit.Push( _( "自由修边静态铜皮" ) );
        if( KIGFX::VIEW* v = m_frame->GetCanvas()->GetView() )
            v->Update( sh, KIGFX::GEOMETRY );
    }

    m_frame->ShowInfoBarMsg( res.is_extension ? _( "已完成铜皮边界外扩融合。" ) : _( "已完成铜皮边界内切裁剪。" ) );
    return 0;
}

// ============================================================================
// 2. AD-Style Slice Polygon Pour (One-Stroke Split into 2+ Independent Pours)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenZoneSlice( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    BOARD_ITEM*         target  = nullptr;
    if( selTool )
    {
        for( EDA_ITEM* it : selTool->GetSelection() )
        {
            if( it && ( it->Type() == PCB_ZONE_T || it->Type() == PCB_SHAPE_T ) )
            {
                target = static_cast<BOARD_ITEM*>( it );
                break;
            }
        }
    }
    if( !target )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中一块动态或静态铜皮，再执行「一刀切分铜皮 (Slice)」。" ) );
        return 0;
    }

    SHAPE_POLY_SET origPoly;
    if( !extractPolygonFromItem( target, origPoly ) )
        return 0;

    std::vector<lixteen::pcb::Point2Mm> cutLine;
    if( !captureInteractiveCanvasPolyline(
                this, m_frame,
                _( "一刀切分铜皮：跨越铜皮画切分线，双击/右键完成切分（默认割缝 0.50 mm，Esc 取消）" ),
                cutLine ) )
    {
        return 0;
    }

    const auto ribbonPts = lixteen::pcb::BuildSliceCutRibbon( cutLine, 0.50, 2.0 );
    if( ribbonPts.size() < 3 )
        return 0;

    SHAPE_POLY_SET result = origPoly;
    result.ClearArcs();
    SHAPE_POLY_SET ribbon = pointsMmToPolySet( ribbonPts );
    result.BooleanSubtract( ribbon );

    if( result.OutlineCount() < 1 )
        return 0;

    BOARD_COMMIT       commit( this );
    std::vector<ZONE*> newZones;
    if( target->Type() == PCB_ZONE_T )
    {
        ZONE* origZone = static_cast<ZONE*>( target );
        for( int oi = 0; oi < result.OutlineCount(); ++oi )
        {
            SHAPE_POLY_SET* subOut = new SHAPE_POLY_SET();
            subOut->AddOutline( result.Outline( oi ) );
            for( int hi = 0; hi < result.HoleCount( oi ); ++hi )
                subOut->AddHole( result.CHole( oi, hi ), 0 );
            ZONE* nz = new ZONE( *origZone );
            nz->ResetUuidDirect();
            nz->SetOutline( subOut );
            nz->HatchBorder();
            nz->UnFill();
            commit.Add( nz );
            newZones.push_back( nz );
        }
        commit.Remove( origZone );
        commit.Push( _( "一刀切分动态铜皮" ) );

        if( !origZone->GetIsRuleArea() && !newZones.empty() )
        {
            ZONE_FILLER filler( m_frame->GetBoard(), nullptr );
            filler.Fill( newZones );
        }
    }
    else
    {
        PCB_SHAPE* origShape = static_cast<PCB_SHAPE*>( target );
        for( int oi = 0; oi < result.OutlineCount(); ++oi )
        {
            SHAPE_POLY_SET subOut;
            subOut.AddOutline( result.Outline( oi ) );
            PCB_SHAPE* ns = new PCB_SHAPE( *origShape );
            ns->ResetUuidDirect();
            ns->SetShape( SHAPE_T::POLY );
            ns->SetPolyShape( subOut );
            commit.Add( ns );
        }
        commit.Remove( origShape );
        commit.Push( _( "一刀切分静态铜皮" ) );
    }

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    m_frame->ShowInfoBarMsg( wxString::Format( _( "已将铜皮切分为 %d 块独立区域。" ), result.OutlineCount() ) );
    return 0;
}

// ============================================================================
// 3. One-Click Dynamic ZONE <-> Static Solid Region PCB_SHAPE Conversion
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenZoneConvertDynamicStatic( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    BOARD_ITEM*         target  = nullptr;
    if( selTool )
    {
        for( EDA_ITEM* it : selTool->GetSelection() )
        {
            if( it && ( it->Type() == PCB_ZONE_T || it->Type() == PCB_SHAPE_T ) )
            {
                target = static_cast<BOARD_ITEM*>( it );
                break;
            }
        }
    }
    if( !target )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中一块动态覆铜或铜层静态实心铜皮再执行互转。" ) );
        return 0;
    }

    BOARD*       brd = m_frame->GetBoard();
    BOARD_COMMIT commit( this );

    if( target->Type() == PCB_ZONE_T )
    {
        ZONE* z = static_cast<ZONE*>( target );
        if( z->GetIsRuleArea() )
        {
            m_frame->ShowInfoBarWarning( _( "规则/禁布区不能直接转为静态实心铜皮。" ) );
            return 0;
        }
        PCB_LAYER_ID lyr = z->GetFirstLayer();
        if( !IsCopperLayer( lyr ) )
            lyr = F_Cu;

        PCB_SHAPE* poly = new PCB_SHAPE( brd );
        poly->SetShape( SHAPE_T::POLY );
        poly->SetLayer( lyr );
        poly->SetFilled( true );
        poly->SetNetCode( z->GetNetCode() );
        poly->SetStroke( STROKE_PARAMS( brd->GetDesignSettings().GetLineThickness( lyr ), LINE_STYLE::SOLID ) );
        poly->SetPolyShape( *z->Outline() );

        commit.Add( poly );
        commit.Remove( z );
        commit.Push( _( "动态铜皮转为静态实心铜皮" ) );
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_toolMgr->RunAction<EDA_ITEM*>( ACTIONS::selectItem, poly );
        m_frame->ShowInfoBarMsg( _( "已将动态覆铜转换为静态实心铜皮 (Solid Region)。" ) );
    }
    else
    {
        PCB_SHAPE* sh = static_cast<PCB_SHAPE*>( target );
        SHAPE_POLY_SET poly;
        if( !extractPolygonFromItem( sh, poly ) )
            return 0;

        PCB_LAYER_ID lyr = sh->GetLayer();
        if( !IsCopperLayer( lyr ) )
            lyr = F_Cu;

        ZONE* nz = new ZONE( brd );
        ZONE_SETTINGS zs = brd->GetDesignSettings().GetDefaultZoneSettings();
        zs.m_Layers.reset().set( lyr );
        zs.m_Netcode = sh->GetNetCode();
        zs.ExportSetting( *nz );
        *nz->Outline() = poly;
        nz->HatchBorder();

        commit.Add( nz );
        commit.Remove( sh );
        commit.Push( _( "静态铜皮转为动态覆铜" ) );

        ZONE_FILLER filler( brd, nullptr );
        filler.Fill( { nz } );
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_toolMgr->RunAction<EDA_ITEM*>( ACTIONS::selectItem, nz );
        m_frame->ShowInfoBarMsg( _( "已将静态实心铜皮转换为动态覆铜并完成局部灌注。" ) );
    }

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    return 0;
}

// ============================================================================
// 4. Freeze / Unfreeze Dynamic Zone Fill (Skip on Global 'B' Refill)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenZoneToggleFreezeFill( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool )
        return 0;

    int  toggled = 0;
    bool lastState = false;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( it && it->Type() == PCB_ZONE_T )
        {
            ZONE* z = static_cast<ZONE*>( it );
            lastState = !LixteenIsZoneFillFrozen( z );
            LixteenSetZoneFillFrozen( z, lastState );
            ++toggled;
        }
    }
    if( toggled == 0 )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中至少一块动态覆铜再切换冻结状态。" ) );
        return 0;
    }
    m_frame->ShowInfoBarMsg( lastState
                                 ? wxString::Format( _( "已冻结 %d 块铜皮填充：全板按 B 重铺时将自动跳过。" ), toggled )
                                 : wxString::Format( _( "已解除 %d 块铜皮填充冻结：按 B 将正常重铺。" ), toggled ) );
    return 0;
}

// ============================================================================
// 5. Unified Zone / Static Copper Boolean Subtract (2nd Selected Cuts 1st)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenZoneBooleanSubtract( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool )
        return 0;

    std::vector<BOARD_ITEM*> targets;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( it && ( it->Type() == PCB_ZONE_T || it->Type() == PCB_SHAPE_T ) )
            targets.push_back( static_cast<BOARD_ITEM*>( it ) );
    }
    if( targets.size() < 2 )
    {
        m_frame->ShowInfoBarWarning( _( "请先同时选中两块铜皮/图形（用第 2 块减去第 1 块）。" ) );
        return 0;
    }

    SHAPE_POLY_SET polyA, polyB;
    if( !extractPolygonFromItem( targets[0], polyA ) || !extractPolygonFromItem( targets[1], polyB ) )
        return 0;

    polyA.ClearArcs();
    polyB.ClearArcs();
    polyA.BooleanSubtract( polyB );
    if( polyA.OutlineCount() <= 0 )
    {
        m_frame->ShowInfoBarWarning( _( "布尔相减后无剩余区域，已取消操作。" ) );
        return 0;
    }

    BOARD_COMMIT commit( this );
    if( targets[0]->Type() == PCB_ZONE_T )
    {
        ZONE* z = static_cast<ZONE*>( targets[0] );
        commit.Modify( z );
        *z->Outline() = polyA;
        z->HatchBorder();
        z->UnFill();
        commit.Remove( targets[1] );
        commit.Push( _( "铜皮布尔相减" ) );
        if( !z->GetIsRuleArea() && !LixteenIsZoneFillFrozen( z ) )
        {
            ZONE_FILLER filler( m_frame->GetBoard(), nullptr );
            filler.Fill( { z } );
        }
    }
    else
    {
        PCB_SHAPE* sh = static_cast<PCB_SHAPE*>( targets[0] );
        commit.Modify( sh );
        sh->SetShape( SHAPE_T::POLY );
        sh->SetPolyShape( polyA );
        commit.Remove( targets[1] );
        commit.Push( _( "铜皮布尔相减" ) );
    }

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    m_frame->ShowInfoBarMsg( _( "已完成铜皮布尔相减。" ) );
    return 0;
}

// ============================================================================
// 6. Area Via Stitching Dialog & Auto-DRC-Avoid Generator
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenViaStitching( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    BOARD* brd = m_frame->GetBoard();
    ZONE*  selZone = nullptr;
    if( PCB_SELECTION_TOOL* st = m_toolMgr->GetTool<PCB_SELECTION_TOOL>() )
    {
        for( EDA_ITEM* it : st->GetSelection() )
        {
            if( it && it->Type() == PCB_ZONE_T && !static_cast<ZONE*>( it )->GetIsRuleArea() )
            {
                selZone = static_cast<ZONE*>( it );
                break;
            }
        }
    }

    DIALOG_SHIM dlg( m_frame, wxID_ANY, _( "区域缝合过孔阵列 (Via Stitching)" ),
                     wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* grid = new wxFlexGridSizer( 2, 8, 10 );
    grid->AddGrowableCol( 1, 1 );

    // Nets list
    std::vector<int> netCodes;
    wxArrayString    netNames;
    int              defaultNetIdx = 0;
    for( const auto& kv : brd->GetNetInfo().NetsByNetcode() )
    {
        if( !kv.second || kv.second->GetNetCode() <= 0 ) continue;
        netCodes.push_back( kv.second->GetNetCode() );
        netNames.Add( kv.second->GetShortNetname() );
        if( ( selZone && kv.second->GetNetCode() == selZone->GetNetCode() ) ||
            ( !selZone && kv.second->GetShortNetname().CmpNoCase( wxS( "GND" ) ) == 0 ) )
            defaultNetIdx = static_cast<int>( netCodes.size() ) - 1;
    }
    if( netCodes.empty() )
    {
        m_frame->ShowInfoBarWarning( _( "当前板卡无可用网络，无法生成缝合过孔。" ) );
        return 0;
    }

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "目标缝合网络：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* chNet = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, netNames );
    chNet->SetSelection( defaultNetIdx );
    grid->Add( chNet, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "缝合范围：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString scopeChoices;
    scopeChoices.Add( selZone ? _( "仅当前选中覆铜区域内" ) : _( "全板有效板框内" ) );
    if( selZone )
        scopeChoices.Add( _( "全板有效板框内" ) );
    auto* chScope = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, scopeChoices );
    chScope->SetSelection( 0 );
    grid->Add( chScope, 1, wxEXPAND );

    auto addDouble = [&]( const wxString& lbl, const wxString& defVal ) -> wxTextCtrl* {
        grid->Add( new wxStaticText( &dlg, wxID_ANY, lbl ), 0, wxALIGN_CENTER_VERTICAL );
        auto* tc = new wxTextCtrl( &dlg, wxID_ANY, defVal );
        grid->Add( tc, 1, wxEXPAND );
        return tc;
    };

    wxTextCtrl* tcPitchX = addDouble( _( "横向间距 Pitch X (mm)：" ), wxS( "3.0" ) );
    wxTextCtrl* tcPitchY = addDouble( _( "纵向间距 Pitch Y (mm)：" ), wxS( "3.0" ) );
    wxTextCtrl* tcInset  = addDouble( _( "距边缘内缩 Inset (mm)：" ), wxS( "1.0" ) );
    wxTextCtrl* tcDiam   = addDouble( _( "过孔外径 (mm)：" ), wxS( "0.50" ) );
    wxTextCtrl* tcDrill  = addDouble( _( "过孔钻孔 (mm)：" ), wxS( "0.30" ) );
    wxTextCtrl* tcClr    = addDouble( _( "自动避让安全间距 (mm)：" ), wxS( "0.28" ) );

    auto* chkStagger = new wxCheckBox( &dlg, wxID_ANY, _( "交错蜂窝排布（Staggered，更优屏蔽效果）" ) );
    chkStagger->SetValue( true );

    root->Add( grid, 1, wxEXPAND | wxALL, 12 );
    root->Add( chkStagger, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12 );
    root->Add( dlg.CreateStdDialogButtonSizer( wxOK | wxCANCEL ), 0, wxEXPAND | wxALL, 10 );
    dlg.SetSizerAndFit( root );
    LixteenApplyRecursiveDialogTheme( &dlg, false );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    const int netCode = netCodes[static_cast<size_t>( std::max( 0, chNet->GetSelection() ) )];
    const bool useSelZone = ( selZone != nullptr && chScope->GetSelection() == 0 );
    double px = 3.0, py = 3.0, inset = 1.0, vd = 0.50, vh = 0.30, clr = 0.28;
    tcPitchX->GetValue().ToCDouble( &px );
    tcPitchY->GetValue().ToCDouble( &py );
    tcInset->GetValue().ToCDouble( &inset );
    tcDiam->GetValue().ToCDouble( &vd );
    tcDrill->GetValue().ToCDouble( &vh );
    tcClr->GetValue().ToCDouble( &clr );

    BOX2I bbox = useSelZone ? selZone->GetBoundingBox() : brd->GetBoardEdgesBoundingBox();
    if( bbox.GetWidth() <= 0 || bbox.GetHeight() <= 0 )
        bbox = brd->ComputeBoundingBox();

    lixteen::pcb::ViaStitchAreaParams params;
    params.min_x_mm      = pcbIUScale.IUTomm( bbox.GetLeft() );
    params.min_y_mm      = pcbIUScale.IUTomm( bbox.GetTop() );
    params.max_x_mm      = pcbIUScale.IUTomm( bbox.GetRight() );
    params.max_y_mm      = pcbIUScale.IUTomm( bbox.GetBottom() );
    params.pitch_x_mm    = std::clamp( px, 0.5, 50.0 );
    params.pitch_y_mm    = std::clamp( py, 0.5, 50.0 );
    params.edge_inset_mm = std::clamp( inset, 0.0, 20.0 );
    params.staggered     = chkStagger->GetValue();

    const int vdIU  = pcbIUScale.mmToIU( std::clamp( vd, 0.15, 5.0 ) );
    const int vhIU  = pcbIUScale.mmToIU( std::clamp( vh, 0.10, std::max( 0.10, vd - 0.08 ) ) );
    const int clrIU = pcbIUScale.mmToIU( std::clamp( clr, 0.10, 5.0 ) );

    const auto planned = lixteen::pcb::PlanAreaViaStitching( params, [&]( double xMm, double yMm ) -> bool
    {
        const VECTOR2I pt( pcbIUScale.mmToIU( xMm ), pcbIUScale.mmToIU( yMm ) );
        if( useSelZone && selZone->Outline() && !selZone->Outline()->Contains( pt, 0 ) )
            return false;
        return checkBoardPointClearForVia( brd, pt, vdIU, clrIU, netCode );
    } );

    if( planned.empty() )
    {
        m_frame->ShowInfoBarWarning( _( "区域内未找到满足安全间距的缝合过孔位置（可调小间距或内缩值）。" ) );
        return 0;
    }

    BOARD_COMMIT commit( this );
    PCB_GROUP*   viaGroup = new PCB_GROUP( brd );
    const wxString groupName = buildStitchingViaGroupName( chNet->GetStringSelection() );
    viaGroup->SetName( groupName );
    commit.Add( viaGroup );
    for( const auto& p : planned )
    {
        PCB_VIA* via = new PCB_VIA( brd );
        via->SetViaType( VIATYPE::THROUGH );
        via->SetLayerPair( F_Cu, B_Cu );
        via->SetPosition( VECTOR2I( pcbIUScale.mmToIU( p.x ), pcbIUScale.mmToIU( p.y ) ) );
        via->SetWidth( PADSTACK::ALL_LAYERS, vdIU );
        via->SetDrill( vhIU );
        via->SetNetCode( netCode );
        via->SetIsFree( true );
        commit.Add( via );
        viaGroup->AddItem( via );
    }
    commit.Push( _( "区域缝合过孔阵列" ) );
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    m_frame->ShowInfoBarMsg( wxString::Format(
            _( "已自动避让 DRC 与异网内层铜皮生成 %zu 枚缝合过孔，并归组为 %s（支持整组移动/删除与 Ctrl+Z 撤销）。" ),
            planned.size(), groupName ) );
    return 0;
}

// ============================================================================
// 7. Trace / Board-Edge Via Shielding (Via Fence)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenViaShielding( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    BOARD* brd = m_frame->GetBoard();
    std::vector<std::vector<lixteen::pcb::Point2Mm>> selectedTracePolys;
    if( PCB_SELECTION_TOOL* st = m_toolMgr->GetTool<PCB_SELECTION_TOOL>() )
    {
        for( EDA_ITEM* it : st->GetSelection() )
        {
            if( it && it->Type() == PCB_TRACE_T )
            {
                const PCB_TRACK* tr = static_cast<const PCB_TRACK*>( it );
                selectedTracePolys.push_back( {
                    { pcbIUScale.IUTomm( tr->GetStart().x ), pcbIUScale.IUTomm( tr->GetStart().y ) },
                    { pcbIUScale.IUTomm( tr->GetEnd().x ), pcbIUScale.IUTomm( tr->GetEnd().y ) }
                } );
            }
        }
    }

    DIALOG_SHIM dlg( m_frame, wxID_ANY, _( "沿走线 / 板边屏蔽地孔 (Via Shielding / Fence)" ),
                     wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* grid = new wxFlexGridSizer( 2, 8, 10 );
    grid->AddGrowableCol( 1, 1 );

    std::vector<int> netCodes;
    wxArrayString    netNames;
    int              gndIdx = 0;
    for( const auto& kv : brd->GetNetInfo().NetsByNetcode() )
    {
        if( !kv.second || kv.second->GetNetCode() <= 0 ) continue;
        netCodes.push_back( kv.second->GetNetCode() );
        netNames.Add( kv.second->GetShortNetname() );
        if( kv.second->GetShortNetname().CmpNoCase( wxS( "GND" ) ) == 0 )
            gndIdx = static_cast<int>( netCodes.size() ) - 1;
    }
    if( netCodes.empty() )
        return 0;

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "屏蔽地孔网络：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* chNet = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, netNames );
    chNet->SetSelection( gndIdx );
    grid->Add( chNet, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "屏蔽路径来源：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString srcChoices;
    if( !selectedTracePolys.empty() )
        srcChoices.Add( wxString::Format( _( "当前选中的 %zu 段走线/差分对" ), selectedTracePolys.size() ) );
    srcChoices.Add( _( "沿整板 Edge.Cuts 板框四周（板边屏蔽墙）" ) );
    auto* chSrc = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, srcChoices );
    chSrc->SetSelection( 0 );
    grid->Add( chSrc, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "布置侧边：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString sideChoices;
    sideChoices.Add( _( "走线双侧伴随" ) );
    sideChoices.Add( _( "仅左侧 / 板内侧" ) );
    sideChoices.Add( _( "仅右侧" ) );
    auto* chSide = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, sideChoices );
    chSide->SetSelection( 0 );
    grid->Add( chSide, 1, wxEXPAND );

    auto addDouble = [&]( const wxString& lbl, const wxString& defVal ) -> wxTextCtrl* {
        grid->Add( new wxStaticText( &dlg, wxID_ANY, lbl ), 0, wxALIGN_CENTER_VERTICAL );
        auto* tc = new wxTextCtrl( &dlg, wxID_ANY, defVal );
        grid->Add( tc, 1, wxEXPAND );
        return tc;
    };

    wxTextCtrl* tcOffset = addDouble( _( "距走线中心/板边偏距 (mm)：" ), wxS( "1.0" ) );
    wxTextCtrl* tcPitch  = addDouble( _( "沿线孔距 Pitch (mm)：" ), wxS( "2.0" ) );
    wxTextCtrl* tcDiam   = addDouble( _( "过孔外径 (mm)：" ), wxS( "0.50" ) );
    wxTextCtrl* tcDrill  = addDouble( _( "过孔钻孔 (mm)：" ), wxS( "0.30" ) );

    auto* chkStagger = new wxCheckBox( &dlg, wxID_ANY, _( "左右两侧交错半步距排布（更优 RF 隔离）" ) );
    chkStagger->SetValue( true );

    root->Add( grid, 1, wxEXPAND | wxALL, 12 );
    root->Add( chkStagger, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12 );
    root->Add( dlg.CreateStdDialogButtonSizer( wxOK | wxCANCEL ), 0, wxEXPAND | wxALL, 10 );
    dlg.SetSizerAndFit( root );
    LixteenApplyRecursiveDialogTheme( &dlg, false );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    const bool useBoardEdge = selectedTracePolys.empty() || ( chSrc->GetSelection() == 1 );
    std::vector<std::vector<lixteen::pcb::Point2Mm>> polys = selectedTracePolys;
    if( useBoardEdge )
    {
        polys.clear();
        SHAPE_POLY_SET edgePoly;
        if( brd->GetBoardPolygonOutlines( edgePoly, false ) && edgePoly.OutlineCount() > 0 )
        {
            auto pts = polySetMainOutlineToMm( edgePoly );
            if( pts.size() >= 3 )
            {
                pts.push_back( pts.front() );
                polys.push_back( std::move( pts ) );
            }
        }
    }
    if( polys.empty() )
    {
        m_frame->ShowInfoBarWarning( _( "未检测到选中走线或有效闭合板框。" ) );
        return 0;
    }

    double off = 1.0, pitch = 2.0, vd = 0.50, vh = 0.30;
    tcOffset->GetValue().ToCDouble( &off );
    tcPitch->GetValue().ToCDouble( &pitch );
    tcDiam->GetValue().ToCDouble( &vd );
    tcDrill->GetValue().ToCDouble( &vh );

    const int netCode = netCodes[static_cast<size_t>( std::max( 0, chNet->GetSelection() ) )];
    const int vdIU    = pcbIUScale.mmToIU( std::clamp( vd, 0.15, 5.0 ) );
    const int vhIU    = pcbIUScale.mmToIU( std::clamp( vh, 0.10, std::max( 0.10, vd - 0.08 ) ) );
    const int clrIU   = pcbIUScale.mmToIU( 0.22 );

    lixteen::pcb::ViaShieldFenceParams fp;
    fp.offset_mm        = std::clamp( off, 0.3, 15.0 );
    fp.pitch_mm         = std::clamp( pitch, 0.5, 30.0 );
    fp.stagger_opposite = chkStagger->GetValue();
    fp.side_mode        = useBoardEdge ? lixteen::pcb::ViaShieldSideMode::BothSides
                                       : static_cast<lixteen::pcb::ViaShieldSideMode>( chSide->GetSelection() );

    const auto planned = lixteen::pcb::PlanViaShieldingFence( polys, fp, [&]( double xMm, double yMm ) -> bool
    {
        const VECTOR2I pt( pcbIUScale.mmToIU( xMm ), pcbIUScale.mmToIU( yMm ) );
        return checkBoardPointClearForVia( brd, pt, vdIU, clrIU, netCode );
    } );

    if( planned.empty() )
    {
        m_frame->ShowInfoBarWarning( _( "沿路径未找到满足安全间距的屏蔽过孔位置。" ) );
        return 0;
    }

    BOARD_COMMIT commit( this );
    PCB_GROUP*   viaGroup = new PCB_GROUP( brd );
    const wxString groupName = buildStitchingViaGroupName( chNet->GetStringSelection() );
    viaGroup->SetName( groupName );
    commit.Add( viaGroup );
    for( const auto& p : planned )
    {
        PCB_VIA* via = new PCB_VIA( brd );
        via->SetViaType( VIATYPE::THROUGH );
        via->SetLayerPair( F_Cu, B_Cu );
        via->SetPosition( VECTOR2I( pcbIUScale.mmToIU( p.x ), pcbIUScale.mmToIU( p.y ) ) );
        via->SetWidth( PADSTACK::ALL_LAYERS, vdIU );
        via->SetDrill( vhIU );
        via->SetNetCode( netCode );
        via->SetIsFree( true );
        commit.Add( via );
        viaGroup->AddItem( via );
    }
    commit.Push( _( "屏蔽地孔阵列 (Via Fence)" ) );
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    m_frame->ShowInfoBarMsg( wxString::Format(
            _( "已生成 %zu 枚屏蔽地孔并归组为 %s（支持整组选择/删除与 Ctrl+Z 撤销）。" ),
            planned.size(), groupName ) );
    return 0;
}

// ============================================================================
// 8. Parametric Milled Slot (NPTH Edge.Cuts) & Plated Slot Pad (PTH)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenPlaceSlot( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    BOARD* brd = m_frame->GetBoard();
    const BOX2I b = brd->GetBoardEdgesBoundingBox();
    const VECTOR2I defCenter = ( b.GetWidth() > 0 && b.GetHeight() > 0 ) ? b.Centre() : VECTOR2I( pcbIUScale.mmToIU( 100 ), pcbIUScale.mmToIU( 100 ) );

    DIALOG_SHIM dlg( m_frame, wxID_ANY, _( "放置参数化挖槽 / 槽孔 (Slot)" ),
                     wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* grid = new wxFlexGridSizer( 2, 8, 10 );
    grid->AddGrowableCol( 1, 1 );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "挖槽类型：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString slotKinds;
    slotKinds.Add( _( "NPTH 非金属化长圆铣槽（闭合 Edge.Cuts 跑道形 / 高压隔离槽）" ) );
    slotKinds.Add( _( "PTH 金属化槽孔焊盘（USB-C 屏蔽脚 / 电源大槽孔）" ) );
    auto* chKind = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, slotKinds );
    chKind->SetSelection( 0 );
    grid->Add( chKind, 1, wxEXPAND );

    auto addDouble = [&]( const wxString& lbl, const wxString& defVal ) -> wxTextCtrl* {
        grid->Add( new wxStaticText( &dlg, wxID_ANY, lbl ), 0, wxALIGN_CENTER_VERTICAL );
        auto* tc = new wxTextCtrl( &dlg, wxID_ANY, defVal );
        grid->Add( tc, 1, wxEXPAND );
        return tc;
    };

    wxTextCtrl* tcLen   = addDouble( _( "槽总长度 Length (mm)：" ), wxS( "6.0" ) );
    wxTextCtrl* tcWid   = addDouble( _( "槽宽度 Width (mm)：" ), wxS( "1.5" ) );
    wxTextCtrl* tcAng   = addDouble( _( "旋转角度 Angle (°)：" ), wxS( "0.0" ) );
    wxTextCtrl* tcCx    = addDouble( _( "中心 X 坐标 (mm)：" ), wxString::Format( "%.2f", pcbIUScale.IUTomm( defCenter.x ) ) );
    wxTextCtrl* tcCy    = addDouble( _( "中心 Y 坐标 (mm)：" ), wxString::Format( "%.2f", pcbIUScale.IUTomm( defCenter.y ) ) );
    wxTextCtrl* tcRing  = addDouble( _( "PTH 焊环宽 (mm，仅金属化槽)：" ), wxS( "0.40" ) );

    std::vector<int> netCodes = { 0 };
    wxArrayString    netNames;
    netNames.Add( _( "<无网络>" ) );
    int gndIdx = 0;
    for( const auto& kv : brd->GetNetInfo().NetsByNetcode() )
    {
        if( !kv.second || kv.second->GetNetCode() <= 0 ) continue;
        netCodes.push_back( kv.second->GetNetCode() );
        netNames.Add( kv.second->GetShortNetname() );
        if( kv.second->GetShortNetname().CmpNoCase( wxS( "GND" ) ) == 0 )
            gndIdx = static_cast<int>( netCodes.size() ) - 1;
    }
    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "PTH 关联网络：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* chNet = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, netNames );
    chNet->SetSelection( gndIdx );
    grid->Add( chNet, 1, wxEXPAND );

    root->Add( grid, 1, wxEXPAND | wxALL, 12 );
    root->Add( dlg.CreateStdDialogButtonSizer( wxOK | wxCANCEL ), 0, wxEXPAND | wxALL, 10 );
    dlg.SetSizerAndFit( root );
    LixteenApplyRecursiveDialogTheme( &dlg, false );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    double len = 6.0, wid = 1.5, ang = 0.0, cx = 0.0, cy = 0.0, ring = 0.4;
    tcLen->GetValue().ToCDouble( &len );
    tcWid->GetValue().ToCDouble( &wid );
    tcAng->GetValue().ToCDouble( &ang );
    tcCx->GetValue().ToCDouble( &cx );
    tcCy->GetValue().ToCDouble( &cy );
    tcRing->GetValue().ToCDouble( &ring );

    len  = std::clamp( len, 0.5, 200.0 );
    wid  = std::clamp( wid, 0.3, std::min( 50.0, len ) );
    ring = std::clamp( ring, 0.15, 3.0 );

    BOARD_COMMIT commit( this );
    if( chKind->GetSelection() == 0 )
    {
        const auto pts = lixteen::pcb::GenerateMilledSlotOutline( cx, cy, len, wid, ang, 16 );
        PCB_SHAPE* slotPoly = new PCB_SHAPE( brd );
        slotPoly->SetShape( SHAPE_T::POLY );
        slotPoly->SetLayer( Edge_Cuts );
        slotPoly->SetFilled( false );
        slotPoly->SetStroke( STROKE_PARAMS( brd->GetDesignSettings().GetLineThickness( Edge_Cuts ), LINE_STYLE::SOLID ) );
        slotPoly->SetPolyShape( pointsMmToPolySet( pts ) );
        commit.Add( slotPoly );
        commit.Push( _( "放置 NPTH 参数化铣槽" ) );
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_toolMgr->RunAction<EDA_ITEM*>( ACTIONS::selectItem, slotPoly );
        m_frame->ShowInfoBarMsg( wxString::Format( _( "已在 Edge.Cuts 生成合规闭合 NPTH 铣槽 (%.2f × %.2f mm)。" ), len, wid ) );
    }
    else
    {
        const VECTOR2I pos( pcbIUScale.mmToIU( cx ), pcbIUScale.mmToIU( cy ) );
        FOOTPRINT* fp = new FOOTPRINT( brd );
        fp->SetPosition( pos );
        fp->SetReference( wxS( "SLOT" ) );
        fp->SetValue( wxString::Format( "PTH_Slot_%.1fx%.1f", len, wid ) );
        fp->Reference().SetVisible( false );
        fp->Value().SetVisible( false );
        fp->SetExcludedFromBOM( true );
        fp->SetExcludedFromPosFiles( true );

        PAD* pad = new PAD( fp );
        pad->SetAttribute( PAD_ATTRIB::PTH );
        pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::OVAL );
        pad->SetDrillShape( PAD_DRILL_SHAPE::OBLONG );
        pad->SetDrillSize( VECTOR2I( pcbIUScale.mmToIU( len ), pcbIUScale.mmToIU( wid ) ) );
        pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( len + 2.0 * ring ), pcbIUScale.mmToIU( wid + 2.0 * ring ) ) );
        pad->SetLayerSet( PAD::PTHMask() );
        pad->SetPosition( pos );
        pad->SetOrientation( EDA_ANGLE( ang, DEGREES_T ) );
        const int nc = netCodes[static_cast<size_t>( std::max( 0, chNet->GetSelection() ) )];
        if( nc > 0 )
            pad->SetNetCode( nc );
        fp->Add( pad );
        commit.Add( fp );
        commit.Push( _( "放置 PTH 金属化槽孔" ) );
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_toolMgr->RunAction<EDA_ITEM*>( ACTIONS::selectItem, fp );
        m_frame->ShowInfoBarMsg( wxString::Format( _( "已放置 PTH 金属化槽孔 (%.2f × %.2f mm)。" ), len, wid ) );
    }

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    return 0;
}

// ============================================================================
// 9. Parametric Board Outline & Non-Destructive Board Corner Chamfer / Fillet
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenBoardOutlineWizard( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    BOARD* brd = m_frame->GetBoard();
    BOX2I  curBox = brd->GetBoardEdgesBoundingBox();
    double defW = 80.0, defH = 50.0, defCx = 100.0, defCy = 100.0;
    if( curBox.GetWidth() > 0 && curBox.GetHeight() > 0 )
    {
        defW  = pcbIUScale.IUTomm( curBox.GetWidth() );
        defH  = pcbIUScale.IUTomm( curBox.GetHeight() );
        defCx = pcbIUScale.IUTomm( curBox.Centre().x );
        defCy = pcbIUScale.IUTomm( curBox.Centre().y );
    }

    DIALOG_SHIM dlg( m_frame, wxID_ANY, _( "参数化板框向导与 PCB 一键倒角 (Outline & Chamfer)" ),
                     wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* grid = new wxFlexGridSizer( 2, 8, 10 );
    grid->AddGrowableCol( 1, 1 );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "操作模式：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString modes;
    modes.Add( _( "对现有 Edge.Cuts 板框一键整体倒角（圆角 / 斜角）" ) );
    modes.Add( _( "参数化生成标准矩形板框（W × H + 四角倒角）" ) );
    modes.Add( _( "按当前选中器件/图形包围盒自动生成板框（+外扩边距）" ) );
    auto* chMode = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, modes );
    chMode->SetSelection( ( curBox.GetWidth() > 0 ) ? 0 : 1 );
    grid->Add( chMode, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "拐角样式：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString cStyles;
    cStyles.Add( _( "直角 (Square)" ) );
    cStyles.Add( _( "圆角 (Fillet R)" ) );
    cStyles.Add( _( "45° 等距斜角 (Chamfer)" ) );
    cStyles.Add( _( "不等距斜角 (Chamfer Dx × Dy)" ) );
    auto* chStyle = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, cStyles );
    chStyle->SetSelection( 1 );
    grid->Add( chStyle, 1, wxEXPAND );

    auto addDouble = [&]( const wxString& lbl, const wxString& defVal ) -> wxTextCtrl* {
        grid->Add( new wxStaticText( &dlg, wxID_ANY, lbl ), 0, wxALIGN_CENTER_VERTICAL );
        auto* tc = new wxTextCtrl( &dlg, wxID_ANY, defVal );
        grid->Add( tc, 1, wxEXPAND );
        return tc;
    };

    wxTextCtrl* tcR   = addDouble( _( "圆角半径 R / 斜角 Dx (mm)：" ), wxS( "3.0" ) );
    wxTextCtrl* tcDy  = addDouble( _( "不等距斜角 Dy (mm，仅不等距)：" ), wxS( "1.5" ) );
    wxTextCtrl* tcW   = addDouble( _( "板框宽度 W (mm，参数化模式)：" ), wxString::Format( "%.2f", defW ) );
    wxTextCtrl* tcH   = addDouble( _( "板框高度 H (mm，参数化模式)：" ), wxString::Format( "%.2f", defH ) );
    wxTextCtrl* tcCx  = addDouble( _( "中心 X (mm)：" ), wxString::Format( "%.2f", defCx ) );
    wxTextCtrl* tcCy  = addDouble( _( "中心 Y (mm)：" ), wxString::Format( "%.2f", defCy ) );
    wxTextCtrl* tcPad = addDouble( _( "选区外扩边距 Margin (mm)：" ), wxS( "3.0" ) );

    auto* chkReplace = new wxCheckBox( &dlg, wxID_ANY, _( "替换现有 Edge.Cuts 外轮廓（保留撤销历史）" ) );
    chkReplace->SetValue( true );

    root->Add( grid, 1, wxEXPAND | wxALL, 12 );
    root->Add( chkReplace, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12 );
    root->Add( dlg.CreateStdDialogButtonSizer( wxOK | wxCANCEL ), 0, wxEXPAND | wxALL, 10 );
    dlg.SetSizerAndFit( root );
    LixteenApplyRecursiveDialogTheme( &dlg, false );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    double r = 3.0, dy = 1.5, w = defW, h = defH, cx = defCx, cy = defCy, margin = 3.0;
    tcR->GetValue().ToCDouble( &r );
    tcDy->GetValue().ToCDouble( &dy );
    tcW->GetValue().ToCDouble( &w );
    tcH->GetValue().ToCDouble( &h );
    tcCx->GetValue().ToCDouble( &cx );
    tcCy->GetValue().ToCDouble( &cy );
    tcPad->GetValue().ToCDouble( &margin );

    const auto style = static_cast<lixteen::pcb::OutlineCornerStyle>( std::clamp( chStyle->GetSelection(), 0, 3 ) );
    std::vector<lixteen::pcb::Point2Mm> newPts;

    if( chMode->GetSelection() == 0 )
    {
        SHAPE_POLY_SET edgePoly;
        if( !brd->GetBoardPolygonOutlines( edgePoly, false ) || edgePoly.OutlineCount() <= 0 )
        {
            m_frame->ShowInfoBarWarning( _( "当前板卡无闭合 Edge.Cuts 板框，请改用「参数化生成标准矩形板框」。" ) );
            return 0;
        }
        const auto curPts = polySetMainOutlineToMm( edgePoly );
        newPts = lixteen::pcb::ApplyCornerChamferOrFillet( curPts, style, r, dy, 10 );
    }
    else if( chMode->GetSelection() == 2 )
    {
        BOX2I selBox;
        bool  hasSel = false;
        if( PCB_SELECTION_TOOL* st = m_toolMgr->GetTool<PCB_SELECTION_TOOL>() )
        {
            for( EDA_ITEM* it : st->GetSelection() )
            {
                if( !it ) continue;
                const BOX2I ib = it->GetBoundingBox();
                selBox = hasSel ? selBox.Merge( ib ) : ib;
                hasSel = true;
            }
        }
        if( !hasSel )
        {
            for( const FOOTPRINT* fp : brd->Footprints() )
            {
                if( !fp ) continue;
                const BOX2I ib = fp->GetBoundingBox();
                selBox = hasSel ? selBox.Merge( ib ) : ib;
                hasSel = true;
            }
        }
        if( !hasSel )
        {
            m_frame->ShowInfoBarWarning( _( "未找到选中对象或元器件用于计算包围盒。" ) );
            return 0;
        }
        const double sw = pcbIUScale.IUTomm( selBox.GetWidth() ) + 2.0 * std::max( 0.0, margin );
        const double sh = pcbIUScale.IUTomm( selBox.GetHeight() ) + 2.0 * std::max( 0.0, margin );
        newPts = lixteen::pcb::GenerateParametricBoardOutline(
                pcbIUScale.IUTomm( selBox.Centre().x ), pcbIUScale.IUTomm( selBox.Centre().y ),
                sw, sh, style, r, dy, 12 );
    }
    else
    {
        newPts = lixteen::pcb::GenerateParametricBoardOutline( cx, cy, w, h, style, r, dy, 12 );
    }

    if( newPts.size() < 3 )
        return 0;

    BOARD_COMMIT commit( this );
    if( chkReplace->GetValue() )
    {
        std::vector<BOARD_ITEM*> toRemove;
        for( BOARD_ITEM* dr : brd->Drawings() )
        {
            if( dr && dr->GetLayer() == Edge_Cuts )
                toRemove.push_back( dr );
        }
        for( BOARD_ITEM* it : toRemove )
            commit.Remove( it );
    }

    PCB_SHAPE* poly = new PCB_SHAPE( brd );
    poly->SetShape( SHAPE_T::POLY );
    poly->SetLayer( Edge_Cuts );
    poly->SetFilled( false );
    poly->SetStroke( STROKE_PARAMS( brd->GetDesignSettings().GetLineThickness( Edge_Cuts ), LINE_STYLE::SOLID ) );
    poly->SetPolyShape( pointsMmToPolySet( newPts ) );
    commit.Add( poly );
    commit.Push( _( "参数化板框与倒角" ) );

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    m_frame->ShowInfoBarMsg( _( "已生成闭合 Edge.Cuts 板框并完成倒角（支持整框编辑与 Ctrl+Z 撤销）。" ) );
    return 0;
}

// ============================================================================
// 10. Placement Ergonomics: Rotate Individually, Pack in Grid, Quick Align Bar
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenRotateIndividually( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool || selTool->GetSelection().Empty() )
        return 0;

    BOARD_COMMIT commit( this );
    int          cnt = 0;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( !it ) continue;
        BOARD_ITEM* bi = static_cast<BOARD_ITEM*>( it );
        commit.Modify( bi );
        bi->Rotate( bi->GetPosition(), EDA_ANGLE( -90.0, DEGREES_T ) );
        ++cnt;
    }
    if( cnt > 0 )
    {
        commit.Push( _( "原地独立旋转 90°" ) );
        if( m_frame->GetCanvas() )
            m_frame->GetCanvas()->Refresh();
        m_frame->ShowInfoBarMsg( wxString::Format( _( "已将 %d 个对象绕各自中心原地旋转 90°。" ), cnt ) );
    }
    return 0;
}

int BOARD_EDITOR_CONTROL::LixteenPackSelectionRect( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool )
        return 0;

    std::vector<FOOTPRINT*> fps;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( it && it->Type() == PCB_FOOTPRINT_T )
            fps.push_back( static_cast<FOOTPRINT*>( it ) );
    }
    if( fps.size() < 2 )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中至少 2 个器件（可先在原理图框选后切回 PCB），再一键矩形聚拢排布。" ) );
        return 0;
    }

    // Sort by reference designator naturally for tidy layout (e.g. C1, C2, C10, R1, U1)
    std::sort( fps.begin(), fps.end(), []( const FOOTPRINT* a, const FOOTPRINT* b ) {
        const wxScopedCharBuffer ua = a->GetReference().ToUTF8();
        const wxScopedCharBuffer ub = b->GetReference().ToUTF8();
        const std::string_view   sa( ua.data() ? ua.data() : "", ua.length() );
        const std::string_view   sb( ub.data() ? ub.data() : "", ub.length() );
        return lixteen::pcb::CompareReferenceDesignatorNatural( sa, sb );
    } );

    VECTOR2I anchor( 0, 0 );
    for( const FOOTPRINT* fp : fps )
        anchor += fp->GetPosition();
    anchor.x /= static_cast<int>( fps.size() );
    anchor.y /= static_cast<int>( fps.size() );

    const int cols   = std::max( 1, static_cast<int>( std::ceil( std::sqrt( static_cast<double>( fps.size() ) ) ) ) );
    const int gapIU  = pcbIUScale.mmToIU( 1.2 );

    BOARD_COMMIT commit( this );
    int          curX   = anchor.x;
    int          curY   = anchor.y;
    int          rowH   = 0;
    int          colIdx = 0;

    for( FOOTPRINT* fp : fps )
    {
        const BOX2I    bb  = fp->GetBoundingBox();
        const VECTOR2I off = fp->GetPosition() - bb.GetOrigin();
        const VECTOR2I targetPos( curX + off.x, curY + off.y );
        commit.Modify( fp );
        fp->Move( targetPos - fp->GetPosition() );

        curX += static_cast<int>( bb.GetWidth() ) + gapIU;
        rowH = std::max( rowH, static_cast<int>( bb.GetHeight() ) );
        if( ++colIdx >= cols )
        {
            colIdx = 0;
            curX   = anchor.x;
            curY += rowH + gapIU;
            rowH = 0;
        }
    }

    commit.Push( _( "一键矩形聚拢排布器件" ) );
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
    m_frame->ShowInfoBarMsg( wxString::Format( _( "已将 %zu 个选中器件整齐聚拢排布（支持 Ctrl+Z 撤销）。" ), fps.size() ) );
    return 0;
}

int BOARD_EDITOR_CONTROL::LixteenAlignQuickBar( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetCanvas() )
        return 0;

    wxMenu pop;
    pop.Append( 1, _( "左对齐 (Align Left)" ) );
    pop.Append( 2, _( "右对齐 (Align Right)" ) );
    pop.Append( 3, _( "顶对齐 (Align Top)" ) );
    pop.Append( 4, _( "底对齐 (Align Bottom)" ) );
    pop.Append( 5, _( "水平居中对齐 (Center X)" ) );
    pop.Append( 6, _( "垂直居中对齐 (Center Y)" ) );
    pop.AppendSeparator();
    pop.Append( 7, _( "水平等距分布 (Distribute H)" ) );
    pop.Append( 8, _( "垂直等距分布 (Distribute V)" ) );
    pop.AppendSeparator();
    pop.Append( 9, _( "原地各自旋转 90° (Alt+R)" ) );
    pop.Append( 10, _( "一键矩形聚拢排布选中器件" ) );
    pop.Append( 11, _( "按位号逐个连续摆放选中器件 (Sequential Place, Esc 退出)" ) );

    int chosen = wxID_NONE;
    pop.Bind( wxEVT_MENU, [&]( wxCommandEvent& ce ) { chosen = ce.GetId(); } );
    m_frame->GetCanvas()->PopupMenu( &pop );

    switch( chosen )
    {
    case 1:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignLeft" ); break;
    case 2:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignRight" ); break;
    case 3:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignTop" ); break;
    case 4:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignBottom" ); break;
    case 5:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignCenterX" ); break;
    case 6:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.alignCenterY" ); break;
    case 7:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.distributeHorizontallyCenters" ); break;
    case 8:  m_toolMgr->RunAction( "pcbnew.AlignAndDistribute.distributeVerticallyCenters" ); break;
    case 9:  m_toolMgr->RunAction( PCB_ACTIONS::lixteenRotateIndividually ); break;
    case 10: m_toolMgr->RunAction( PCB_ACTIONS::lixteenPackSelectionRect ); break;
    case 11:
        if( PCB_EDIT_FRAME* pcbFrame = dynamic_cast<PCB_EDIT_FRAME*>( m_frame ) )
        {
            extern bool LixteenStartSequentialPlaceSelected( PCB_EDIT_FRAME* aFrame );
            pcbFrame->CallAfter( [pcbFrame]() { LixteenStartSequentialPlaceSelected( pcbFrame ); } );
        }
        break;
    default: break;
    }
    return 0;
}

// ============================================================================
// 11. P2 High-Speed Gloss Selected Traces (Ctrl+Alt+G)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenGlossSelected( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;
    PCB_SELECTION_TOOL* selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool )
        return 0;

    std::vector<PCB_TRACK*> tracks;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( it && it->Type() == PCB_TRACE_T )
            tracks.push_back( static_cast<PCB_TRACK*>( it ) );
    }
    if( tracks.size() < 2 )
    {
        m_frame->ShowInfoBarWarning( _( "请先选中至少 2 段连续走线再执行一键光滑整理 (Gloss)。" ) );
        return 0;
    }

    BOARD_COMMIT commit( this );
    int          mergedCount = 0;
    std::unordered_set<PCB_TRACK*> removed;

    for( size_t i = 0; i < tracks.size(); ++i )
    {
        PCB_TRACK* a = tracks[i];
        if( !a || removed.count( a ) ) continue;
        // Remove near-zero degenerate stubs
        if( a->GetLength() < pcbIUScale.mmToIU( 0.01 ) )
        {
            commit.Remove( a );
            removed.insert( a );
            ++mergedCount;
            continue;
        }
        for( size_t j = i + 1; j < tracks.size(); ++j )
        {
            PCB_TRACK* b = tracks[j];
            if( !b || removed.count( b ) ) continue;
            if( a->GetLayer() != b->GetLayer() || a->GetNetCode() != b->GetNetCode() || a->GetWidth() != b->GetWidth() )
                continue;

            VECTOR2I a0 = a->GetStart(), a1 = a->GetEnd();
            VECTOR2I b0 = b->GetStart(), b1 = b->GetEnd();
            bool     joined = false;
            VECTOR2I new0, new1, mid;
            if( a1 == b0 )      { joined = true; new0 = a0; mid = a1; new1 = b1; }
            else if( a1 == b1 ) { joined = true; new0 = a0; mid = a1; new1 = b0; }
            else if( a0 == b0 ) { joined = true; new0 = a1; mid = a0; new1 = b1; }
            else if( a0 == b1 ) { joined = true; new0 = a1; mid = a0; new1 = b0; }

            if( !joined ) continue;
            const VECTOR2D u( mid.x - new0.x, mid.y - new0.y );
            const VECTOR2D v( new1.x - mid.x, new1.y - mid.y );
            const double   lu = u.EuclideanNorm(), lv = v.EuclideanNorm();
            if( lu < 1.0 || lv < 1.0 ) continue;
            const double sinAng = std::fabs( u.x * v.y - u.y * v.x ) / ( lu * lv );
            const double cosAng = ( u.x * v.x + u.y * v.y ) / ( lu * lv );
            if( sinAng < 1e-3 && cosAng > 0.999 )
            {
                commit.Modify( a );
                a->SetStart( new0 );
                a->SetEnd( new1 );
                commit.Remove( b );
                removed.insert( b );
                ++mergedCount;
            }
        }
    }

    if( mergedCount > 0 )
    {
        commit.Push( _( "一键光滑合并共线走线 (Gloss)" ) );
        if( m_frame->GetCanvas() )
            m_frame->GetCanvas()->Refresh();
        m_frame->ShowInfoBarMsg( wxString::Format( _( "走线光滑整理完成：合并/清理 %d 段冗余共线折点。" ), mergedCount ) );
    }
    else
    {
        m_frame->ShowInfoBarMsg( _( "选中走线已足够平滑，无需冗余合并。" ) );
    }
    return 0;
}

// ============================================================================
// 12. P2 Lixteen Smart Panelization Studio (Live 2D Preview + Non-Destructive _panel.kicad_pcb)
// ============================================================================
int BOARD_EDITOR_CONTROL::LixteenPanelizeBoard( const TOOL_EVENT& )
{
    if( !m_frame || !m_frame->GetBoard() )
        return 0;

    BOARD* brd = m_frame->GetBoard();
    BOX2I  bb  = brd->GetBoardEdgesBoundingBox();
    if( bb.GetWidth() <= 0 || bb.GetHeight() <= 0 )
        bb = brd->ComputeBoundingBox();
    if( bb.GetWidth() <= 0 || bb.GetHeight() <= 0 )
    {
        m_frame->ShowInfoBarWarning( _( "请先绘制闭合板框（Edge.Cuts）后再打开智能拼板工作台。" ) );
        return 0;
    }

    const std::filesystem::path srcPath( brd->GetFileName().ToStdWstring() );
    lixteen::pcb::PanelizationSpec spec;
    if( !srcPath.empty() )
        lixteen::pcb::LoadPanelizationSpec( srcPath, spec );
    spec.sub_board_w_mm = pcbIUScale.IUTomm( bb.GetWidth() );
    spec.sub_board_h_mm = pcbIUScale.IUTomm( bb.GetHeight() );

    DIALOG_SHIM dlg( m_frame, wxID_ANY, _( "Lixteen 智能拼板工作台 (Panelization Studio)" ),
                     wxDefaultPosition, wxSize( 820, 470 ), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER );
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* body = new wxBoxSizer( wxHORIZONTAL );

    // Left: live 2D panel preview + summary label
    auto* leftCol = new wxBoxSizer( wxVERTICAL );
    auto* preview = new LixteenPanelPreviewCanvas( &dlg );
    auto* lblDim  = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    leftCol->Add( preview, 1, wxEXPAND | wxBOTTOM, 6 );
    leftCol->Add( lblDim, 0, wxEXPAND );
    body->Add( leftCol, 3, wxEXPAND | wxALL, 10 );

    // Right: parameters
    auto* rightCol = new wxBoxSizer( wxVERTICAL );
    auto* grid     = new wxFlexGridSizer( 2, 7, 8 );
    grid->AddGrowableCol( 1, 1 );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "列数 (Cols X)：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* spCols = new wxSpinCtrl( &dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 12, spec.cols );
    grid->Add( spCols, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "行数 (Rows Y)：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* spRows = new wxSpinCtrl( &dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 12, spec.rows );
    grid->Add( spRows, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "分板工艺：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString brkCh;
    brkCh.Add( _( "V-Cut (V 割零间距)" ) );
    brkCh.Add( _( "邮票孔桥连 (Mouse Bites)" ) );
    brkCh.Add( _( "混合 (横向 V 割 + 纵向邮票孔)" ) );
    auto* chBreak = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, brkCh );
    chBreak->SetSelection( static_cast<int>( spec.breakaway_mode ) );
    grid->Add( chBreak, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "邮票孔槽距 (mm)：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* tcGap = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( "%.1f", spec.gap_mm ) );
    grid->Add( tcGap, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "工艺边：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    wxArrayString railCh;
    railCh.Add( _( "无工艺边" ) );
    railCh.Add( _( "上下双边工艺边" ) );
    railCh.Add( _( "左右双边工艺边" ) );
    railCh.Add( _( "四边全包围工艺边" ) );
    auto* chRail = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, railCh );
    chRail->SetSelection( static_cast<int>( spec.rail_mode ) );
    grid->Add( chRail, 1, wxEXPAND );

    grid->Add( new wxStaticText( &dlg, wxID_ANY, _( "工艺边宽度 (mm)：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    auto* tcRailW = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( "%.1f", spec.rail_width_mm ) );
    grid->Add( tcRailW, 1, wxEXPAND );

    rightCol->Add( grid, 0, wxEXPAND | wxBOTTOM, 8 );

    auto* chkHoles = new wxCheckBox( &dlg, wxID_ANY, _( "自动 4× Ø2.0mm NPTH 定位孔" ) );
    chkHoles->SetValue( spec.add_tooling_holes );
    auto* chkFid   = new wxCheckBox( &dlg, wxID_ANY, _( "自动 3× 非对称全局 Mark 点 (Ø1.0/2.0mm)" ) );
    chkFid->SetValue( spec.add_fiducials );
    auto* chkFlip  = new wxCheckBox( &dlg, wxID_ANY, _( "交错 180° 拼板（省料 / 阴阳板）" ) );
    chkFlip->SetValue( spec.rotate_alternate_180 );

    rightCol->Add( chkHoles, 0, wxBOTTOM, 5 );
    rightCol->Add( chkFid, 0, wxBOTTOM, 5 );
    rightCol->Add( chkFlip, 0, wxBOTTOM, 10 );

    body->Add( rightCol, 2, wxEXPAND | wxALL, 10 );
    root->Add( body, 1, wxEXPAND );

    auto* btnRow = new wxBoxSizer( wxHORIZONTAL );
    btnRow->AddStretchSpacer( 1 );
    auto* btnCancel = new wxButton( &dlg, wxID_CANCEL, _( "取消" ) );
    auto* btnGen    = new wxButton( &dlg, wxID_OK, _( "生成关联拼板文件 (_panel.kicad_pcb)" ) );
    btnGen->SetDefault();
    btnRow->Add( btnCancel, 0, wxRIGHT, 8 );
    btnRow->Add( btnGen, 0 );
    root->Add( btnRow, 0, wxEXPAND | wxALL, 10 );

    auto refreshPreview = [&]()
    {
        spec.cols                 = spCols->GetValue();
        spec.rows                 = spRows->GetValue();
        spec.breakaway_mode       = static_cast<lixteen::pcb::PanelBreakawayMode>( chBreak->GetSelection() );
        spec.rail_mode            = static_cast<lixteen::pcb::PanelRailMode>( chRail->GetSelection() );
        spec.add_tooling_holes    = chkHoles->GetValue();
        spec.add_fiducials        = chkFid->GetValue();
        spec.rotate_alternate_180 = chkFlip->GetValue();
        tcGap->GetValue().ToCDouble( &spec.gap_mm );
        tcRailW->GetValue().ToCDouble( &spec.rail_width_mm );
        const auto plan = lixteen::pcb::BuildPanelizationPlan( spec );
        preview->SetPlan( spec, plan );
        lblDim->SetLabel( wxString::Format(
                _( "拼板总尺寸：%.1f × %.1f mm（%zu 联） · V-Cut %zu 条 · 邮票孔桥 %zu 处 · 定位孔 %zu · Mark点 %zu" ),
                plan.total_w_mm, plan.total_h_mm, plan.instances.size(),
                plan.vcut_lines.size(), plan.mouse_bite_tabs.size(),
                plan.tooling_holes.size(), plan.fiducials.size() ) );
    };

    spCols->Bind( wxEVT_SPINCTRL, [&]( wxSpinEvent& ) { refreshPreview(); } );
    spRows->Bind( wxEVT_SPINCTRL, [&]( wxSpinEvent& ) { refreshPreview(); } );
    chBreak->Bind( wxEVT_CHOICE, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chRail->Bind( wxEVT_CHOICE, [&]( wxCommandEvent& ) { refreshPreview(); } );
    tcGap->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { refreshPreview(); } );
    tcRailW->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chkHoles->Bind( wxEVT_CHECKBOX, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chkFid->Bind( wxEVT_CHECKBOX, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chkFlip->Bind( wxEVT_CHECKBOX, [&]( wxCommandEvent& ) { refreshPreview(); } );

    refreshPreview();
    dlg.SetSizer( root );
    LixteenApplyRecursiveDialogTheme( &dlg, false );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    refreshPreview();
    if( !srcPath.empty() )
        lixteen::pcb::SavePanelizationSpec( srcPath, spec );

    const auto plan = lixteen::pcb::BuildPanelizationPlan( spec );

    // Build non-destructive panel .kicad_pcb by cloning source board contents per instance!
    std::unique_ptr<BOARD> panelBrd = std::make_unique<BOARD>();
    panelBrd->SetDesignSettings( brd->GetDesignSettings() );
    panelBrd->SetEnabledLayers( brd->GetEnabledLayers() );
    panelBrd->SetCopperLayerCount( brd->GetCopperLayerCount() );
    for( const auto& kv : brd->GetNetInfo().NetsByNetcode() )
    {
        if( kv.second && kv.second->GetNetCode() > 0 )
            panelBrd->Add( new NETINFO_ITEM( panelBrd.get(), kv.second->GetNetname(), kv.second->GetNetCode() ) );
    }

    const VECTOR2I srcOrigin = bb.GetOrigin();
    const VECTOR2I srcCenter = bb.Centre();
    const VECTOR2I panelOrigin( pcbIUScale.mmToIU( 20.0 ), pcbIUScale.mmToIU( 20.0 ) );

    auto transformItem = [&]( BOARD_ITEM* item, const lixteen::pcb::PanelSubBoardInstance& inst )
    {
        if( inst.rotation_deg > 90.0 )
            item->Rotate( srcCenter, EDA_ANGLE( 180.0, DEGREES_T ) );
        const VECTOR2I targetTopLeft( panelOrigin.x + pcbIUScale.mmToIU( inst.origin_x_mm ),
                                      panelOrigin.y + pcbIUScale.mmToIU( inst.origin_y_mm ) );
        item->Move( targetTopLeft - srcOrigin );
    };

    const bool                                          hasMouseBiteTabs = !plan.mouse_bite_tabs.empty();
    const bool                                          multiInstance    = plan.instances.size() > 1;
    std::vector<lixteen::fab::PanelOutlineSegmentMm>    subBoardEdgeSegs;
    int                                                 edgeStrokeIu     = pcbIUScale.mmToIU( 0.15 );

    for( std::size_t instIdx = 0; instIdx < plan.instances.size(); ++instIdx )
    {
        const auto& inst = plan.instances[instIdx];
        for( const FOOTPRINT* fp : brd->Footprints() )
        {
            if( !fp ) continue;
            FOOTPRINT* cl = static_cast<FOOTPRINT*>( fp->Clone() );
            cl->ResetUuidDirect();
            transformItem( cl, inst );

            // Assign unique panel reference designators (R1_B1..R1_BN) to eliminate BOM/CPL collisions
            // while preserving the compact original "R1" silkscreen text on the physical board!
            if( multiInstance )
            {
                const wxString origRef = cl->GetReference();
                if( !origRef.IsEmpty() && !origRef.StartsWith( wxS( "#" ) ) )
                {
                    PCB_FIELD& refFld = cl->Reference();
                    if( refFld.IsVisible()
                        && ( refFld.GetLayer() == F_SilkS || refFld.GetLayer() == B_SilkS ) )
                    {
                        PCB_TEXT* silkRef = new PCB_TEXT( panelBrd.get() );
                        silkRef->SetText( origRef );
                        silkRef->SetLayer( refFld.GetLayer() );
                        silkRef->SetPosition( refFld.GetPosition() );
                        silkRef->SetTextSize( refFld.GetTextSize() );
                        silkRef->SetTextThickness( refFld.GetTextThickness() );
                        silkRef->SetTextAngle( refFld.GetTextAngle() );
                        silkRef->SetHorizJustify( refFld.GetHorizJustify() );
                        silkRef->SetVertJustify( refFld.GetVertJustify() );
                        silkRef->SetMirrored( refFld.IsMirrored() );
                        silkRef->SetBold( refFld.IsBold() );
                        silkRef->SetItalic( refFld.IsItalic() );
                        silkRef->SetFont( refFld.GetFont() );
                        panelBrd->Add( silkRef );
                        refFld.SetVisible( false );
                    }
                    cl->SetReference( origRef + wxString::Format( wxS( "_B%zu" ), instIdx + 1 ) );
                }
            }

            panelBrd->Add( cl );
        }
        for( const PCB_TRACK* tr : brd->Tracks() )
        {
            if( !tr ) continue;
            PCB_TRACK* cl = static_cast<PCB_TRACK*>( tr->Clone() );
            cl->ResetUuidDirect();
            transformItem( cl, inst );
            panelBrd->Add( cl );
        }
        for( const ZONE* z : brd->Zones() )
        {
            if( !z ) continue;
            ZONE* cl = static_cast<ZONE*>( z->Clone() );
            cl->ResetUuidDirect();
            transformItem( cl, inst );
            panelBrd->Add( cl );
        }
        for( const BOARD_ITEM* dr : brd->Drawings() )
        {
            if( !dr ) continue;
            BOARD_ITEM* cl = static_cast<BOARD_ITEM*>( dr->Clone() );
            cl->ResetUuidDirect();
            transformItem( cl, inst );

            if( hasMouseBiteTabs && cl->GetLayer() == Edge_Cuts && cl->Type() == PCB_SHAPE_T )
            {
                auto* sh = static_cast<PCB_SHAPE*>( cl );
                if( sh->GetWidth() > 0 )
                    edgeStrokeIu = sh->GetWidth();

                const SHAPE_T st = sh->GetShape();
                if( st == SHAPE_T::SEGMENT )
                {
                    const VECTOR2I p0 = sh->GetStart();
                    const VECTOR2I p1 = sh->GetEnd();
                    subBoardEdgeSegs.push_back( {
                        pcbIUScale.IUTomm( p0.x ), pcbIUScale.IUTomm( p0.y ),
                        pcbIUScale.IUTomm( p1.x ), pcbIUScale.IUTomm( p1.y )
                    } );
                    delete cl;
                    continue;
                }
                else if( st == SHAPE_T::RECTANGLE )
                {
                    const std::vector<VECTOR2I> corners = sh->GetRectCorners();
                    if( corners.size() == 4 )
                    {
                        for( std::size_t k = 0; k < 4; ++k )
                        {
                            const VECTOR2I p0 = corners[k];
                            const VECTOR2I p1 = corners[( k + 1 ) % 4];
                            subBoardEdgeSegs.push_back( {
                                pcbIUScale.IUTomm( p0.x ), pcbIUScale.IUTomm( p0.y ),
                                pcbIUScale.IUTomm( p1.x ), pcbIUScale.IUTomm( p1.y )
                            } );
                        }
                        delete cl;
                        continue;
                    }
                }
                else if( st == SHAPE_T::POLY )
                {
                    SHAPE_POLY_SET flat = sh->GetPolyShape();
                    flat.ClearArcs();
                    if( flat.OutlineCount() > 0 )
                    {
                        for( int oi = 0; oi < flat.OutlineCount(); ++oi )
                        {
                            const SHAPE_LINE_CHAIN& ch = flat.COutline( oi );
                            const int nPts = ch.PointCount();
                            const int nSeg = ch.IsClosed() ? nPts : std::max( 0, nPts - 1 );
                            for( int si = 0; si < nSeg; ++si )
                            {
                                const VECTOR2I p0 = ch.CPoint( si );
                                const VECTOR2I p1 = ch.CPoint( ( si + 1 ) % nPts );
                                subBoardEdgeSegs.push_back( {
                                    pcbIUScale.IUTomm( p0.x ), pcbIUScale.IUTomm( p0.y ),
                                    pcbIUScale.IUTomm( p1.x ), pcbIUScale.IUTomm( p1.y )
                                } );
                            }
                        }
                        delete cl;
                        continue;
                    }
                }
            }

            panelBrd->Add( cl );
        }
    }

    // Split sub-board Edge.Cuts segments across Mouse-Bite breakaway tab openings and emit bridge side-walls
    if( hasMouseBiteTabs && !subBoardEdgeSegs.empty() )
    {
        const double oxMm = pcbIUScale.IUTomm( panelOrigin.x );
        const double oyMm = pcbIUScale.IUTomm( panelOrigin.y );
        std::vector<lixteen::fab::PanelMouseBiteBridgeMm> bridges;
        bridges.reserve( plan.mouse_bite_tabs.size() );
        for( const auto& tab : plan.mouse_bite_tabs )
        {
            lixteen::fab::PanelMouseBiteBridgeMm br;
            br.center_x_mm       = oxMm + tab.center_x_mm;
            br.center_y_mm       = oyMm + tab.center_y_mm;
            br.tab_width_mm      = tab.width_mm;
            br.bridge_length_mm  = tab.length_mm;
            br.horizontal_bridge = tab.horizontal_bridge;
            bridges.push_back( br );
        }

        const auto splitRes = lixteen::fab::SplitPanelOutlineForMouseBiteTabs( subBoardEdgeSegs, bridges, 0.15 );
        auto addEdgeSeg = [&]( const lixteen::fab::PanelOutlineSegmentMm& s )
        {
            PCB_SHAPE* seg = new PCB_SHAPE( panelBrd.get() );
            seg->SetShape( SHAPE_T::SEGMENT );
            seg->SetLayer( Edge_Cuts );
            seg->SetFilled( false );
            seg->SetStroke( STROKE_PARAMS( edgeStrokeIu, LINE_STYLE::SOLID ) );
            seg->SetStart( VECTOR2I( pcbIUScale.mmToIU( s.x1 ), pcbIUScale.mmToIU( s.y1 ) ) );
            seg->SetEnd( VECTOR2I( pcbIUScale.mmToIU( s.x2 ), pcbIUScale.mmToIU( s.y2 ) ) );
            panelBrd->Add( seg );
        };
        for( const auto& s : splitRes.trimmed_board_segments )
            addEdgeSeg( s );
        for( const auto& s : splitRes.bridge_sidewall_segments )
            addEdgeSeg( s );
    }

    // Outer panel frame on Edge_Cuts when rails exist
    if( plan.rail_top_mm > 0.0 || plan.rail_left_mm > 0.0 )
    {
        PCB_SHAPE* outer = new PCB_SHAPE( panelBrd.get() );
        outer->SetShape( SHAPE_T::RECTANGLE );
        outer->SetLayer( Edge_Cuts );
        outer->SetFilled( false );
        outer->SetStroke( STROKE_PARAMS( pcbIUScale.mmToIU( 0.15 ), LINE_STYLE::SOLID ) );
        outer->SetStart( panelOrigin );
        outer->SetEnd( VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( plan.total_w_mm ),
                                 panelOrigin.y + pcbIUScale.mmToIU( plan.total_h_mm ) ) );
        panelBrd->Add( outer );
    }

    // V-Cut lines on Cmts_User with "V-CUT" callout text (ensure Cmts_User is enabled for Gerber export)
    if( !plan.vcut_lines.empty() )
    {
        LSET en = panelBrd->GetEnabledLayers();
        en.set( Cmts_User );
        panelBrd->SetEnabledLayers( en );
    }
    for( const auto& vc : plan.vcut_lines )
    {
        PCB_SHAPE* ln = new PCB_SHAPE( panelBrd.get() );
        ln->SetShape( SHAPE_T::SEGMENT );
        ln->SetLayer( Cmts_User );
        ln->SetStroke( STROKE_PARAMS( pcbIUScale.mmToIU( 0.20 ), LINE_STYLE::DASH ) );
        ln->SetStart( VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( vc.a.x ), panelOrigin.y + pcbIUScale.mmToIU( vc.a.y ) ) );
        ln->SetEnd( VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( vc.b.x ), panelOrigin.y + pcbIUScale.mmToIU( vc.b.y ) ) );
        panelBrd->Add( ln );

        PCB_TEXT* lbl = new PCB_TEXT( panelBrd.get() );
        lbl->SetText( wxS( "V-CUT" ) );
        lbl->SetLayer( Cmts_User );
        lbl->SetPosition( VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( vc.a.x + 1.5 ),
                                    panelOrigin.y + pcbIUScale.mmToIU( vc.a.y + 1.5 ) ) );
        panelBrd->Add( lbl );
    }

    // Mouse bite stamp holes (NPTH drill rows)
    int mbIdx = 1;
    for( const auto& tab : plan.mouse_bite_tabs )
    {
        for( const auto& dh : tab.drill_holes )
        {
            addNphtHoleFootprint( panelBrd.get(),
                                  VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( dh.x ),
                                            panelOrigin.y + pcbIUScale.mmToIU( dh.y ) ),
                                  pcbIUScale.mmToIU( spec.mouse_bite_hole_diam_mm ),
                                  wxString::Format( "MB%d", mbIdx++ ) );
        }
    }

    // 4x Tooling holes & 3x Asymmetric Global Fiducials
    int thIdx = 1;
    for( const auto& h : plan.tooling_holes )
    {
        addNphtHoleFootprint( panelBrd.get(),
                              VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( h.pos.x ),
                                        panelOrigin.y + pcbIUScale.mmToIU( h.pos.y ) ),
                              pcbIUScale.mmToIU( h.diam_mm ),
                              wxString::Format( "TH%d", thIdx++ ) );
    }
    int fidIdx = 1;
    for( const auto& f : plan.fiducials )
    {
        addFiducialFootprint( panelBrd.get(),
                              VECTOR2I( panelOrigin.x + pcbIUScale.mmToIU( f.pos.x ),
                                        panelOrigin.y + pcbIUScale.mmToIU( f.pos.y ) ),
                              pcbIUScale.mmToIU( f.diam_mm ),
                              pcbIUScale.mmToIU( f.mask_diam_mm ),
                              wxString::Format( "FID%d", fidIdx++ ) );
    }

    // Refill all copper zones on panelBrd so rotated instances & stamp-hole NPTH clearances are clean!
    panelBrd->BuildConnectivity();
    if( !panelBrd->Zones().empty() )
    {
        std::vector<ZONE*> allPanelZones( panelBrd->Zones().begin(), panelBrd->Zones().end() );
        ZONE_FILLER        panelFiller( panelBrd.get(), nullptr );
        panelFiller.Fill( allPanelZones, false, nullptr );
        panelBrd->BuildConnectivity();
    }

    wxFileName outFn( brd->GetFileName() );
    if( !outFn.IsOk() || outFn.GetName().IsEmpty() )
        outFn = wxFileName( wxGetCwd(), wxS( "untitled_panel.kicad_pcb" ) );
    else
        outFn.SetName( outFn.GetName() + wxS( "_panel" ) );

    try
    {
        PCB_IO_MGR::Save( PCB_IO_MGR::KICAD_SEXP, outFn.GetFullPath(), panelBrd.get() );
        m_frame->ShowInfoBarMsg( wxString::Format(
                _( "拼板已非破坏性生成：%s（%.1f × %.1f mm，%zu 联，源板未改动）。" ),
                outFn.GetFullName(), plan.total_w_mm, plan.total_h_mm, plan.instances.size() ) );
    }
    catch( const std::exception& ex )
    {
        m_frame->ShowInfoBarError( wxString::Format( _( "导出拼板文件失败：%s" ), wxString::FromUTF8( ex.what() ) ) );
    }

    return 0;
}

// ============================================================================
// 13. Split-Screen / Cross-Probed Sequential Component Placement
// ============================================================================
namespace
{

class LixteenSequentialPlacer final : public wxEvtHandler
{
public:
    struct ItemState
    {
        FOOTPRINT*   fp          = nullptr;
        VECTOR2I     origPos     = { 0, 0 };
        EDA_ANGLE    origOrient  = ANGLE_0;
        PCB_LAYER_ID origLayer   = F_Cu;
        VECTOR2I     placedPos   = { 0, 0 };
        EDA_ANGLE    placedOrient = ANGLE_0;
        PCB_LAYER_ID placedLayer = F_Cu;
        bool         wasPlaced   = false;
    };

    static LixteenSequentialPlacer*& ActiveInstance()
    {
        static LixteenSequentialPlacer* s_active = nullptr;
        return s_active;
    }

    LixteenSequentialPlacer( PCB_EDIT_FRAME* aFrame, std::vector<FOOTPRINT*> aFootprints )
        : m_frame( aFrame ),
          m_canvas( aFrame ? aFrame->GetCanvas() : nullptr )
    {
        m_items.reserve( aFootprints.size() );
        for( FOOTPRINT* fp : aFootprints )
        {
            if( !fp )
                continue;
            ItemState st;
            st.fp         = fp;
            st.origPos    = fp->GetPosition();
            st.origOrient = fp->GetOrientation();
            st.origLayer  = ( fp->GetLayer() == B_Cu ) ? B_Cu : F_Cu;
            m_items.push_back( st );
        }
    }

    bool Start()
    {
        if( !m_frame || !m_canvas || m_items.empty() )
            return false;

        m_active = true;
        ActiveInstance() = this;

        m_canvas->Bind( wxEVT_MOTION, &LixteenSequentialPlacer::onMouseMotion, this );
        m_canvas->Bind( wxEVT_LEFT_DOWN, &LixteenSequentialPlacer::onLeftDown, this );
        m_canvas->Bind( wxEVT_LEFT_UP, &LixteenSequentialPlacer::onLeftUp, this );
        m_canvas->Bind( wxEVT_RIGHT_DOWN, &LixteenSequentialPlacer::onRightDown, this );
        m_canvas->Bind( wxEVT_DESTROY, &LixteenSequentialPlacer::onCanvasDestroy, this );
        m_frame->Bind( wxEVT_CHAR_HOOK, &LixteenSequentialPlacer::onCharHook, this );

        m_canvas->SetFocus();
        snapCurrentToCursor();
        showCurrentPrompt();
        return true;
    }

    void CancelAndCleanup( bool aSilent = false )
    {
        finishSession( /* aCancelled */ true, aSilent );
    }

private:
    VECTOR2I currentCursorWorldPos() const
    {
        if( m_canvas && m_canvas->GetViewControls() )
        {
            const VECTOR2D cp = m_canvas->GetViewControls()->GetCursorPosition();
            return VECTOR2I( KiROUND( cp.x ), KiROUND( cp.y ) );
        }
        return m_items[m_index].fp->GetPosition();
    }

    void refreshFootprintOnCanvas( FOOTPRINT* aFp )
    {
        if( !m_canvas || !aFp )
            return;
        if( KIGFX::VIEW* view = m_canvas->GetView() )
            view->Update( aFp );
        m_canvas->RedrawRatsnest();
        m_canvas->Refresh();
    }

    void restoreFootprintToInitial( const ItemState& aSt )
    {
        if( !aSt.fp )
            return;
        const PCB_LAYER_ID curLayer = ( aSt.fp->GetLayer() == B_Cu ) ? B_Cu : F_Cu;
        if( curLayer != aSt.origLayer )
            aSt.fp->SetLayerAndFlip( aSt.origLayer );
        aSt.fp->SetOrientation( aSt.origOrient );
        aSt.fp->SetPosition( aSt.origPos );
    }

    void snapCurrentToCursor()
    {
        if( !m_active || m_index >= m_items.size() )
            return;
        FOOTPRINT* fp = m_items[m_index].fp;
        if( !fp )
            return;
        fp->SetPosition( currentCursorWorldPos() );
        refreshFootprintOnCanvas( fp );
    }

    void showCurrentPrompt()
    {
        if( !m_frame || !m_active || m_index >= m_items.size() )
            return;
        FOOTPRINT* fp = m_items[m_index].fp;
        if( !fp )
            return;
        m_frame->ShowInfoBarMsg( wxString::Format(
                _( "连续摆放 [%zu/%zu]：%s (%s) — 左键放置 | R 旋转90° | F 翻面 | Space 跳过 | Esc 结束" ),
                m_index + 1, m_items.size(), fp->GetReference(), fp->GetValue() ) );
    }

    void onMouseMotion( wxMouseEvent& aEvt )
    {
        aEvt.Skip();
        if( !m_active || m_index >= m_items.size() )
            return;

        // Let VIEW_CONTROLS update snapped cursor coordinates first, or compute directly
        wxWindow* win = m_canvas;
        if( win )
        {
            FOOTPRINT* fp = m_items[m_index].fp;
            if( fp )
            {
                fp->SetPosition( currentCursorWorldPos() );
                if( KIGFX::VIEW* view = m_canvas->GetView() )
                    view->Update( fp );
                m_canvas->RedrawRatsnest();
                m_canvas->Refresh();
            }
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        if( !m_active || m_index >= m_items.size() )
        {
            aEvt.Skip();
            return;
        }

        ItemState& st = m_items[m_index];
        if( st.fp )
        {
            st.fp->SetPosition( currentCursorWorldPos() );
            st.placedPos    = st.fp->GetPosition();
            st.placedOrient = st.fp->GetOrientation();
            st.placedLayer  = ( st.fp->GetLayer() == B_Cu ) ? B_Cu : F_Cu;
            st.wasPlaced    = true;
            if( KIGFX::VIEW* view = m_canvas->GetView() )
                view->Update( st.fp );
        }

        ++m_index;
        m_consumeNextLeftUp = true;

        if( m_index >= m_items.size() )
        {
            finishSession( /* aCancelled */ false, /* aSilent */ false );
            return;
        }

        snapCurrentToCursor();
        showCurrentPrompt();
    }

    void onLeftUp( wxMouseEvent& aEvt )
    {
        if( m_consumeNextLeftUp )
        {
            m_consumeNextLeftUp = false;
            return;
        }
        aEvt.Skip();
    }

    void onRightDown( wxMouseEvent& aEvt )
    {
        if( !m_active )
        {
            aEvt.Skip();
            return;
        }
        finishSession( /* aCancelled */ true, /* aSilent */ false );
    }

    void onCharHook( wxKeyEvent& aEvt )
    {
        if( !m_active || m_index >= m_items.size() )
        {
            aEvt.Skip();
            return;
        }

        const int key = aEvt.GetKeyCode();
        if( key == WXK_ESCAPE )
        {
            finishSession( /* aCancelled */ true, /* aSilent */ false );
            return;
        }

        if( aEvt.ControlDown() || aEvt.AltDown() )
        {
            aEvt.Skip();
            return;
        }

        ItemState& st = m_items[m_index];
        if( !st.fp )
        {
            aEvt.Skip();
            return;
        }

        if( key == 'R' || key == 'r' )
        {
            st.fp->Rotate( st.fp->GetPosition(), EDA_ANGLE( -90.0, DEGREES_T ) );
            refreshFootprintOnCanvas( st.fp );
            return;
        }
        if( key == 'F' || key == 'f' )
        {
            const PCB_LAYER_ID nextSide = ( st.fp->GetLayer() == B_Cu ) ? F_Cu : B_Cu;
            st.fp->SetLayerAndFlip( nextSide );
            refreshFootprintOnCanvas( st.fp );
            return;
        }
        if( key == WXK_SPACE )
        {
            restoreFootprintToInitial( st );
            if( KIGFX::VIEW* view = m_canvas->GetView() )
                view->Update( st.fp );
            ++m_index;
            if( m_index >= m_items.size() )
            {
                finishSession( /* aCancelled */ false, /* aSilent */ false );
                return;
            }
            snapCurrentToCursor();
            showCurrentPrompt();
            return;
        }

        aEvt.Skip();
    }

    void onCanvasDestroy( wxWindowDestroyEvent& aEvt )
    {
        aEvt.Skip();
        if( aEvt.GetEventObject() == m_canvas )
        {
            m_active = false;
            if( ActiveInstance() == this )
                ActiveInstance() = nullptr;
            m_canvas = nullptr;
            m_frame  = nullptr;
            scheduleSelfDelete();
        }
    }

    void unbindHandlers()
    {
        if( m_canvas )
        {
            m_canvas->Unbind( wxEVT_MOTION, &LixteenSequentialPlacer::onMouseMotion, this );
            m_canvas->Unbind( wxEVT_LEFT_DOWN, &LixteenSequentialPlacer::onLeftDown, this );
            m_canvas->Unbind( wxEVT_LEFT_UP, &LixteenSequentialPlacer::onLeftUp, this );
            m_canvas->Unbind( wxEVT_RIGHT_DOWN, &LixteenSequentialPlacer::onRightDown, this );
            m_canvas->Unbind( wxEVT_DESTROY, &LixteenSequentialPlacer::onCanvasDestroy, this );
        }
        if( m_frame )
        {
            m_frame->Unbind( wxEVT_CHAR_HOOK, &LixteenSequentialPlacer::onCharHook, this );
        }
    }

    void scheduleSelfDelete()
    {
        if( m_deleteScheduled )
            return;
        m_deleteScheduled = true;
        if( wxTheApp )
        {
            wxTheApp->CallAfter( [this]() { delete this; } );
        }
    }

    void finishSession( bool aCancelled, bool aSilent )
    {
        if( !m_active )
            return;
        m_active = false;
        if( ActiveInstance() == this )
            ActiveInstance() = nullptr;

        unbindHandlers();

        // Restore all footprints to their pre-session snapshot first so BOARD_COMMIT captures
        // exact original undo states for placed footprints and unplaced ones revert cleanly.
        std::size_t placedCount = 0;
        for( const ItemState& st : m_items )
        {
            restoreFootprintToInitial( st );
            if( st.wasPlaced )
                ++placedCount;
        }

        if( m_frame && m_frame->GetBoard() && placedCount > 0 )
        {
            BOARD_COMMIT commit( m_frame );
            for( const ItemState& st : m_items )
            {
                if( !st.wasPlaced || !st.fp )
                    continue;
                commit.Modify( st.fp );
                if( ( ( st.fp->GetLayer() == B_Cu ) ? B_Cu : F_Cu ) != st.placedLayer )
                    st.fp->SetLayerAndFlip( st.placedLayer );
                st.fp->SetOrientation( st.placedOrient );
                st.fp->SetPosition( st.placedPos );
            }
            commit.Push( _( "按位号逐个连续摆放器件" ) );
        }

        if( m_canvas )
        {
            if( KIGFX::VIEW* view = m_canvas->GetView() )
            {
                for( const ItemState& st : m_items )
                {
                    if( st.fp )
                        view->Update( st.fp );
                }
            }
            m_canvas->RedrawRatsnest();
            m_canvas->Refresh();
        }

        if( m_frame && !aSilent )
        {
            if( placedCount > 0 )
            {
                m_frame->ShowInfoBarMsg( wxString::Format(
                        aCancelled
                            ? _( "已退出连续摆放：成功放置 %zu / %zu 个器件（支持 Ctrl+Z 撤销）。" )
                            : _( "已完成全部 %zu 个器件按位号连续摆放（支持 Ctrl+Z 撤销）。" ),
                        placedCount, m_items.size() ) );
            }
            else
            {
                m_frame->ShowInfoBarMsg( _( "已取消连续摆放，器件保持原位。" ) );
            }
        }

        scheduleSelfDelete();
    }

    PCB_EDIT_FRAME*        m_frame             = nullptr;
    PCB_DRAW_PANEL_GAL*    m_canvas            = nullptr;
    std::vector<ItemState> m_items;
    std::size_t            m_index             = 0;
    bool                   m_active            = false;
    bool                   m_consumeNextLeftUp = false;
    bool                   m_deleteScheduled   = false;
};

} // namespace

bool LixteenStartSequentialPlaceSelected( PCB_EDIT_FRAME* aFrame )
{
    if( !aFrame || !aFrame->GetBoard() || !aFrame->GetCanvas() )
        return false;

    if( LixteenSequentialPlacer* prev = LixteenSequentialPlacer::ActiveInstance() )
        prev->CancelAndCleanup( /* aSilent */ true );

    TOOL_MANAGER*       tm      = aFrame->GetToolManager();
    PCB_SELECTION_TOOL* selTool = tm ? tm->GetTool<PCB_SELECTION_TOOL>() : nullptr;
    if( !selTool )
        return false;

    std::vector<FOOTPRINT*> fps;
    int                     lockedSkipped = 0;
    for( EDA_ITEM* it : selTool->GetSelection() )
    {
        if( !it || it->Type() != PCB_FOOTPRINT_T )
            continue;
        FOOTPRINT* fp = static_cast<FOOTPRINT*>( it );
        if( fp->IsLocked() )
        {
            ++lockedSkipped;
            continue;
        }
        fps.push_back( fp );
    }

    if( fps.empty() )
    {
        if( lockedSkipped > 0 )
        {
            aFrame->ShowInfoBarWarning( _( "当前选中的器件均处于锁定状态，请解锁后再执行连续摆放。" ) );
        }
        else
        {
            aFrame->ShowInfoBarWarning(
                    _( "请先在原理图（分屏交叉探针）或 PCB 中选中需要摆放的器件，再启动逐个连续摆放。" ) );
        }
        return false;
    }

    std::sort( fps.begin(), fps.end(), []( const FOOTPRINT* a, const FOOTPRINT* b ) {
        const wxScopedCharBuffer ua = a->GetReference().ToUTF8();
        const wxScopedCharBuffer ub = b->GetReference().ToUTF8();
        const std::string_view   sa( ua.data() ? ua.data() : "", ua.length() );
        const std::string_view   sb( ub.data() ? ub.data() : "", ub.length() );
        return lixteen::pcb::CompareReferenceDesignatorNatural( sa, sb );
    } );

    tm->RunAction( ACTIONS::selectionClear );

    auto* placer = new LixteenSequentialPlacer( aFrame, std::move( fps ) );
    if( !placer->Start() )
    {
        delete placer;
        return false;
    }
    return true;
}
