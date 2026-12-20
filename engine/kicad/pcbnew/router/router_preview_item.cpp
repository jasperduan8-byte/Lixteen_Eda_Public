/*
 * KiRouter - a push-and-(sometimes-)shove PCB router
 *
 * Copyright (C) 2013-2014 CERN
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * Author: Tomasz Wlostowski <tomasz.wlostowski@cern.ch>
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

#include "router_preview_item.h"

#include <algorithm>
#include <cmath>
#include <deque>

#include <board_item.h>
#include <board_connected_item.h>
#include <convert_basic_shapes_to_polygon.h>
#include <gal/color4d.h>
#include <gal/graphics_abstraction_layer.h>
#include <geometry/shape_poly_set.h>
#include <geometry/shape_rect.h>
#include <geometry/shape_simple.h>
#include <pcb_painter.h>
#include <trigo.h>

#include "pns_arc.h"
#include "pns_line.h"
#include "pns_segment.h"
#include "pns_via.h"
#include "pns_kicad_iface.h"

#include <netinfo.h>
#include <layer_ids.h>

using namespace KIGFX;

namespace
{

void buildChainCapsulePoly( const SHAPE_LINE_CHAIN& aChain, int aRadius, SHAPE_POLY_SET& aOut )
{
    aOut.RemoveAllContours();

    if( aRadius <= 0 || aChain.PointCount() == 0 )
        return;

    const int approxErr = std::max( 1000, aRadius / 20 );

    if( aChain.PointCount() == 1
        || ( aChain.PointCount() == 2 && aChain.ArcCount() == 0
             && aChain.CPoint( 0 ) == aChain.CPoint( 1 ) ) )
    {
        TransformCircleToPolygon( aOut, aChain.CPoint( 0 ), aRadius, approxErr, ERROR_OUTSIDE, 24 );
        return;
    }

    if( aChain.PointCount() == 2 && aChain.ArcCount() == 0 && !aChain.IsClosed() )
    {
        TransformOvalToPolygon( aOut, aChain.CPoint( 0 ), aChain.CPoint( 1 ), aRadius * 2,
                                approxErr, ERROR_OUTSIDE, 24 );
        return;
    }

    aOut.OffsetLineChain( aChain, aRadius, CORNER_STRATEGY::ROUND_ALL_CORNERS, approxErr, true );

    if( !aChain.IsClosed() )
    {
        SHAPE_POLY_SET endCaps;
        TransformCircleToPolygon( endCaps, aChain.CPoint( 0 ), aRadius, approxErr, ERROR_OUTSIDE,
                                  24 );

        if( aChain.CLastPoint() != aChain.CPoint( 0 ) )
        {
            TransformCircleToPolygon( endCaps, aChain.CLastPoint(), aRadius, approxErr,
                                      ERROR_OUTSIDE, 24 );
        }

        aOut.BooleanAdd( endCaps );
        aOut.Simplify();
    }
}


void drawPolyOutlineLoops( GAL* aGal, const SHAPE_POLY_SET& aPoly, const COLOR4D& aStrokeCol,
                           double aStrokeW )
{
    if( aPoly.OutlineCount() == 0 )
        return;

    aGal->SetIsFill( false );
    aGal->SetIsStroke( true );
    aGal->SetLineWidth( aStrokeW );
    aGal->SetStrokeColor( aStrokeCol );

    auto drawClosedChain = [&]( const SHAPE_LINE_CHAIN& aChain )
    {
        if( aChain.PointCount() < 2 )
            return;

        std::vector<VECTOR2D> pts;
        pts.reserve( aChain.PointCount() + 1 );

        for( int i = 0; i < aChain.PointCount(); ++i )
            pts.emplace_back( aChain.CPoint( i ) );

        pts.emplace_back( aChain.CPoint( 0 ) );
        aGal->DrawPolyline( pts );
    };

    for( int oIdx = 0; oIdx < aPoly.OutlineCount(); ++oIdx )
    {
        drawClosedChain( aPoly.COutline( oIdx ) );

        for( int hIdx = 0; hIdx < aPoly.HoleCount( oIdx ); ++hIdx )
            drawClosedChain( aPoly.CHole( oIdx, hIdx ) );
    }
}


void drawHatchedPolyInterior( GAL* aGal, const SHAPE_POLY_SET& aPoly, const COLOR4D& aBaseColor,
                              double aTraceWidthWorld, bool aIsLightBg, double aBaseDepth )
{
    if( aPoly.OutlineCount() == 0 )
        return;

    // 1. Soft translucent AD body wash
    aGal->SetLayerDepth( aBaseDepth );
    aGal->SetIsFill( true );
    aGal->SetIsStroke( false );
    aGal->SetFillColor( aBaseColor.WithAlpha( aIsLightBg ? 0.20 : 0.24 ) );
    aGal->DrawPolygon( aPoly );

    // 2. Crisp 45-degree AD diagonal cross-hatch lattice clipped to the exact merged contour
    // Advance depth ahead of the filled wash so OpenGL GL_LESS does not discard interior hatches.
    aGal->SetLayerDepth( aBaseDepth - 0.02 );
    struct Edge2D
    {
        double x0, y0, x1, y1;
    };

    std::vector<Edge2D> edges;
    auto                appendChainEdges = [&]( const SHAPE_LINE_CHAIN& aChain )
    {
        const int n = aChain.PointCount();

        if( n < 2 )
            return;

        for( int i = 0; i < n; ++i )
        {
            const VECTOR2I& p0 = aChain.CPoint( i );
            const VECTOR2I& p1 = aChain.CPoint( ( i + 1 ) % n );
            edges.push_back( { (double) p0.x, (double) p0.y, (double) p1.x, (double) p1.y } );
        }
    };

    for( int oIdx = 0; oIdx < aPoly.OutlineCount(); ++oIdx )
    {
        appendChainEdges( aPoly.COutline( oIdx ) );

        for( int hIdx = 0; hIdx < aPoly.HoleCount( oIdx ); ++hIdx )
            appendChainEdges( aPoly.CHole( oIdx, hIdx ) );
    }

    const double worldScale = std::max( 1e-9, aGal->GetWorldScale() );
    const double hairlineW  = std::max( 1.0, 1.25 / worldScale );
    const double pxSpacing  = 3.6;
    double       stepWorld  = std::max( aTraceWidthWorld * 0.24, pxSpacing / worldScale );
    stepWorld               = std::max( stepWorld, 20000.0 );

    aGal->SetIsFill( false );
    aGal->SetIsStroke( true );
    aGal->SetLineWidth( hairlineW );
    aGal->SetStrokeColor( aBaseColor.WithAlpha( aIsLightBg ? 0.72 : 0.78 ) );

    std::vector<double> hits;
    hits.reserve( 16 );

    for( int sign : { 1, -1 } )
    {
        double cMin = 1e30;
        double cMax = -1e30;

        for( const Edge2D& e : edges )
        {
            const double c0 = e.x0 + sign * e.y0;
            const double c1 = e.x1 + sign * e.y1;
            cMin = std::min( { cMin, c0, c1 } );
            cMax = std::max( { cMax, c0, c1 } );
        }

        double stepDiag = stepWorld * 1.41421356237;
        if( ( cMax - cMin ) / stepDiag > 140.0 )
            stepDiag = ( cMax - cMin ) / 140.0;

        if( stepDiag <= 1.0 )
            continue;

        const double firstC = std::floor( cMin / stepDiag ) * stepDiag + stepDiag * 0.5;

        for( double c = firstC; c < cMax; c += stepDiag )
        {
            hits.clear();

            for( const Edge2D& e : edges )
            {
                const double n0 = e.x0 + sign * e.y0;
                const double n1 = e.x1 + sign * e.y1;

                if( ( n0 <= c && n1 > c ) || ( n1 <= c && n0 > c ) )
                {
                    const double t  = ( c - n0 ) / ( n1 - n0 );
                    const double u0 = e.x0 - sign * e.y0;
                    const double u1 = e.x1 - sign * e.y1;
                    hits.push_back( u0 + t * ( u1 - u0 ) );
                }
            }

            if( hits.size() < 2 )
                continue;

            std::sort( hits.begin(), hits.end() );

            for( size_t i = 0; i + 1 < hits.size(); i += 2 )
            {
                const double uA = hits[i];
                const double uB = hits[i + 1];

                if( std::abs( uB - uA ) < hairlineW * 0.5 )
                    continue;

                const double xA = 0.5 * ( c + uA );
                const double yA = 0.5 * sign * ( c - uA );
                const double xB = 0.5 * ( c + uB );
                const double yB = 0.5 * sign * ( c - uB );
                aGal->DrawLine( VECTOR2D( xA, yA ), VECTOR2D( xB, yB ) );
            }
        }
    }

    // 3. Razor-sharp AD contour outline
    aGal->SetLayerDepth( aBaseDepth - 0.04 );
    drawPolyOutlineLoops( aGal, aPoly, aBaseColor.WithAlpha( 0.96 ), hairlineW * 1.25 );
    aGal->SetLayerDepth( aBaseDepth );
}


void drawCursorTargetReticle( GAL* aGal, const VECTOR2D& aTip, double aTraceRadius, bool aIsLightBg,
                              double aBaseDepth )
{
    const double worldScale = std::max( 1e-9, aGal->GetWorldScale() );
    const double halfLen    = std::clamp( aTraceRadius * 0.72, 5.5 / worldScale, 11.5 / worldScale );

    aGal->SetLayerDepth( aBaseDepth - 0.06 );
    aGal->SetIsFill( false );
    aGal->SetIsStroke( true );
    aGal->SetLineWidth( std::max( 1.0, 1.35 / worldScale ) );
    aGal->SetStrokeColor( aIsLightBg ? COLOR4D( 0.10, 0.68, 0.28, 0.96 )
                                     : COLOR4D( 0.44, 0.96, 0.54, 0.96 ) );
    aGal->DrawLine( aTip - VECTOR2D( halfLen, 0.0 ), aTip + VECTOR2D( halfLen, 0.0 ) );
    aGal->DrawLine( aTip - VECTOR2D( 0.0, halfLen ), aTip + VECTOR2D( 0.0, halfLen ) );
    aGal->SetLayerDepth( aBaseDepth );
}

} // namespace


ROUTER_PREVIEW_ITEM::ROUTER_PREVIEW_ITEM( const PNS::ITEM* aItem, PNS::ROUTER_IFACE* aIface,
                                          KIGFX::VIEW* aView, int aFlags ) :
        EDA_ITEM( NOT_USED ),
        m_view( aView ),
        m_iface( aIface ),
        m_shape( nullptr ),
        m_hole( nullptr ),
        m_flags( aFlags ),
        m_isViaPreview( false )
{
    BOARD_ITEM* boardItem = aItem ? aItem->BoardItem() : nullptr;

    // A PNS::SOLID for an edge-cut item must have 0 width for collision calculations, but when
    // highlighting an edge we want to show it with its true width
    if( boardItem && boardItem->IsOnLayer( Edge_Cuts ) )
    {
        m_shape = aItem->Shape( -1 )->Clone();

        switch( m_shape->Type() )
        {
        case SH_SEGMENT:    static_cast<SHAPE_SEGMENT*>( m_shape )->SetWidth( 0 );    break;
        case SH_ARC:        static_cast<SHAPE_ARC*>( m_shape )->SetWidth( 0 );        break;
        case SH_LINE_CHAIN: static_cast<SHAPE_LINE_CHAIN*>( m_shape )->SetWidth( 0 ); break;
        default:            /* remaining shapes don't have width */                   break;
        }
    }
    else if( aItem )
    {
        // TODO(JE) padstacks -- need to know the layer here
        m_shape = aItem->Shape( -1 )->Clone();

        if( aItem->HasHole() )
            m_hole = aItem->Hole()->Shape( -1 )->Clone();
    }

    m_clearance = -1;
    m_originLayer = m_layer = LAYER_SELECT_OVERLAY ;

    m_showClearance = false;

    // initialize variables, overwritten by Update( aItem ), if aItem != NULL
    m_type = PR_SHAPE;
    m_width = ( aFlags & PNS_SEMI_SOLID ) ? 1 : 0;
    m_depth = m_originDepth = aView->GetLayerOrder( m_originLayer );

    if( aItem )
        Update( aItem );
}


ROUTER_PREVIEW_ITEM::ROUTER_PREVIEW_ITEM( const SHAPE& aShape, PNS::ROUTER_IFACE* aIface,
                                          KIGFX::VIEW* aView ) :
        EDA_ITEM( NOT_USED ),
        m_view( aView ),
        m_iface( aIface ),
        m_flags( 0 ),
        m_isViaPreview( false )
{
    m_shape = aShape.Clone();
    m_hole = nullptr;

    m_clearance = -1;
    m_originLayer = m_layer = LAYER_SELECT_OVERLAY;

    m_showClearance = false;

    // initialize variables, overwritten by Update( aItem ), if aItem != NULL
    m_type = PR_SHAPE;
    m_width = 0;
    m_depth = m_originDepth = aView->GetLayerOrder( m_originLayer );
}


ROUTER_PREVIEW_ITEM::~ROUTER_PREVIEW_ITEM()
{
    delete m_shape;
    delete m_hole;
}


void ROUTER_PREVIEW_ITEM::Update( const PNS::ITEM* aItem )
{
    m_originLayer = m_iface->GetBoardLayerFromPNSLayer( aItem->Layers().Start() );
    m_isViaPreview = false;

    if( const PNS::LINE* l = dyn_cast<const PNS::LINE*>( aItem ) )
    {
        if( !l->SegmentCount() )
            return;
    }
    else if( const PNS::VIA* v = dyn_cast<const PNS::VIA*>( aItem ) )
    {
        if( v->IsVirtual() )
            return;
    }

    if( m_originLayer < 0 )
        m_originLayer = 0;

    m_layer = m_originLayer;
    m_color = getLayerColor( m_originLayer, aItem );
    m_color.a = ( m_flags & PNS_HEAD_TRACE ) ? 0.94 : 0.86;
    m_depth = m_originDepth - ( ( aItem->Layers().Start() + 1 ) * LayerDepthFactor );

    switch( aItem->Kind() )
    {
    case PNS::ITEM::LINE_T:
        m_type  = PR_SHAPE;
        m_width = static_cast<const PNS::LINE*>( aItem )->Width();
        break;

    case PNS::ITEM::ARC_T:
        m_type = PR_SHAPE;
        m_width = static_cast<const PNS::ARC*>( aItem )->Width();
        break;

    case PNS::ITEM::SEGMENT_T:
        m_type  = PR_SHAPE;
        m_width = static_cast<const PNS::SEGMENT*>( aItem )->Width();
        break;

    case PNS::ITEM::VIA_T:
    {
        m_originLayer = m_layer = LAYER_VIAS;
        m_type = PR_SHAPE;
        m_width = 0;
        m_isViaPreview = true;
        // AD-style warm golden copper annulus for live via preview
        m_color = COLOR4D( 0.88, 0.68, 0.18, 0.96 );
        m_depth = m_originDepth - ( static_cast<double>( PCB_LAYER_ID_COUNT ) * LayerDepthFactor );

        delete m_shape;
        m_shape = nullptr;

        auto via = static_cast<const PNS::VIA*>( aItem );
        int shapeLayer = -1;
        int largestDiameter = 0;

        for( int layer : via->UniqueShapeLayers() )
        {
            if( via->Diameter( layer ) > largestDiameter )
            {
                largestDiameter = via->Diameter( layer );
                shapeLayer = layer;
            }
        }

        if( aItem->Shape( shapeLayer ) )
            m_shape = aItem->Shape( shapeLayer )->Clone();

        delete m_hole;
        m_hole = nullptr;

        if( aItem->HasHole() )
            m_hole = aItem->Hole()->Shape( -1 )->Clone();

        break;
    }

    case PNS::ITEM::SOLID_T:
        m_type = PR_SHAPE;
        break;

    default:
        break;
    }

    if( aItem->Marker() & PNS::MK_VIOLATION )
        m_flags |= PNS_COLLISION;

    if( ( m_flags & PNS_COLLISION ) && !m_isViaPreview )
        m_color = m_color.Mix( COLOR4D( 1.0, 0.28, 0.22, 1.0 ), 0.45 );

    if( m_flags & PNS_HOVER_ITEM )
        m_color = m_color.WithAlpha( 1.0 );
}


const BOX2I ROUTER_PREVIEW_ITEM::ViewBBox() const
{
    BOX2I bbox;

    switch( m_type )
    {
    case PR_SHAPE:
        if( m_shape )
        {
            bbox = m_shape->BBox();
            bbox.Inflate( m_width / 2 );
        }

        if( m_hole )
            bbox.Merge( m_hole->BBox() );

        return bbox;

    case PR_POINT:
        bbox = BOX2I ( m_pos - VECTOR2I( 100000, 100000 ), VECTOR2I( 200000, 200000 ) );
        return bbox;

    default:
        break;
    }

    return bbox;
}


void ROUTER_PREVIEW_ITEM::drawLineChain( const SHAPE_LINE_CHAIN_BASE* aL, KIGFX::GAL* gal ) const
{
    wxCHECK( aL, /* void */ );

    gal->SetIsFill( false );

    for( int s = 0; s < (int) aL->GetSegmentCount(); s++ )
    {
        SEG seg = aL->GetSegment( s );

        if( seg.A == seg.B )
        {
            gal->SetIsFill( true );
            gal->SetIsStroke( false );
            gal->DrawCircle( seg.A, gal->GetLineWidth() / 2 );
            gal->SetIsFill( false );
            gal->SetIsStroke( true );
        }
        else
        {
            gal->DrawLine( seg.A, seg.B );
        }
    }

    const SHAPE_LINE_CHAIN* lineChain = dynamic_cast<const SHAPE_LINE_CHAIN*>( aL );

    for( size_t s = 0; lineChain && s < lineChain->ArcCount(); s++ )
    {
        const SHAPE_ARC& arc = lineChain->CArcs()[s];
        EDA_ANGLE        start_angle = arc.GetStartAngle();
        EDA_ANGLE        angle = arc.GetCentralAngle();

        gal->DrawArc( arc.GetCenter(), arc.GetRadius(), start_angle, angle);
    }

    if( aL->IsClosed() )
        gal->DrawLine( aL->GetSegment( -1 ).B, aL->GetSegment( 0 ).A );
}


void ROUTER_PREVIEW_ITEM::drawShape( const SHAPE* aShape, KIGFX::GAL* gal ) const
{
    bool holeDrawn = false;
    bool showClearance = m_showClearance;

    // Always show clearance when we're in collision, even if the preference is off
    if( ( m_flags & PNS_COLLISION ) > 0 )
        showClearance = true;

    const auto*   settings   = static_cast<PCB_RENDER_SETTINGS*>( m_view->GetPainter()->GetSettings() );
    const bool    isLightBg  = settings && settings->GetBackgroundColor().GetBrightness() >= 0.45;
    const bool    isHead     = ( m_flags & PNS_HEAD_TRACE ) != 0;
    const bool    isCollision = ( m_flags & PNS_COLLISION ) != 0;
    const double  worldScale = std::max( 1e-9, gal->GetWorldScale() );
    const double  hairlineW  = std::max( 1.0, 1.15 / worldScale );
    const COLOR4D clrOutlineCol = isCollision
                                      ? COLOR4D( 1.0, 0.26, 0.20, 0.90 )
                                      : ( isLightBg ? COLOR4D( 0.24, 0.48, 0.78, 0.50 )
                                                    : COLOR4D( 0.48, 0.72, 0.96, 0.52 ) );

    auto drawTraceChain = [&]( const SHAPE_LINE_CHAIN& aChain, int aWidth )
    {
        const int halfW = std::max( 1, aWidth / 2 );

        if( showClearance && m_clearance > 0 )
        {
            SHAPE_POLY_SET clrPoly;
            buildChainCapsulePoly( aChain, halfW + m_clearance, clrPoly );

            if( isCollision && clrPoly.OutlineCount() > 0 )
            {
                gal->SetIsFill( true );
                gal->SetIsStroke( false );
                gal->SetFillColor( COLOR4D( 1.0, 0.26, 0.20, 0.11 ) );
                gal->DrawPolygon( clrPoly );
            }

            drawPolyOutlineLoops( gal, clrPoly, clrOutlineCol, hairlineW );
        }

        gal->SetLayerDepth( m_depth );

        if( isHead && aWidth > 0 && aChain.PointCount() >= 2 )
        {
            SHAPE_POLY_SET tracePoly;
            buildChainCapsulePoly( aChain, halfW, tracePoly );

            if( tracePoly.OutlineCount() > 0 )
            {
                drawHatchedPolyInterior( gal, tracePoly, m_color, (double) aWidth, isLightBg, m_depth );
                drawCursorTargetReticle( gal, VECTOR2D( aChain.CLastPoint() ), (double) halfW,
                                         isLightBg, m_depth );
                return;
            }
        }

        gal->SetLineWidth( aWidth );
        gal->SetStrokeColor( m_color );
        gal->SetFillColor( m_color );
        drawLineChain( &aChain, gal );
    };

    switch( aShape->Type() )
    {
    case SH_POLY_SET_TRIANGLE:
    {
        const SHAPE_LINE_CHAIN_BASE* l = (const SHAPE_LINE_CHAIN_BASE*) aShape;

        if( showClearance && m_clearance > 0 )
        {
            gal->SetStrokeColor( clrOutlineCol );
            gal->SetFillColor( clrOutlineCol.WithAlpha( 0.0 ) );
            gal->SetLineWidth( m_width + 2 * m_clearance );
            drawLineChain( l, gal );
        }

        gal->SetLayerDepth( m_depth );
        gal->SetLineWidth( m_width );
        gal->SetStrokeColor( m_color );
        gal->SetFillColor( m_color );
        drawLineChain( l, gal );
        break;
    }

    case SH_LINE_CHAIN:
    {
        const SHAPE_LINE_CHAIN* l = (const SHAPE_LINE_CHAIN*) aShape;
        drawTraceChain( *l, m_width );
        break;
    }

    case SH_SEGMENT:
    {
        const SHAPE_SEGMENT* s = (const SHAPE_SEGMENT*) aShape;
        SHAPE_LINE_CHAIN     chain;
        chain.Append( s->GetSeg().A );
        chain.Append( s->GetSeg().B );
        drawTraceChain( chain, s->GetWidth() );
        break;
    }

    case SH_CIRCLE:
    {
        const SHAPE_CIRCLE* c = static_cast<const SHAPE_CIRCLE*>( aShape );

        if( showClearance && m_clearance > 0 )
        {
            if( isCollision )
            {
                gal->SetIsFill( true );
                gal->SetIsStroke( false );
                gal->SetFillColor( COLOR4D( 1.0, 0.26, 0.20, 0.11 ) );
                gal->DrawCircle( c->GetCenter(), c->GetRadius() + m_clearance );
            }

            gal->SetIsFill( false );
            gal->SetIsStroke( true );
            gal->SetLineWidth( hairlineW );
            gal->SetStrokeColor( clrOutlineCol );
            gal->DrawCircle( c->GetCenter(), c->GetRadius() + m_clearance );
        }

        gal->SetLayerDepth( m_depth );

        if( m_isViaPreview && m_hole && dynamic_cast<SHAPE_CIRCLE*>( m_hole ) )
        {
            const SHAPE_CIRCLE* h = static_cast<const SHAPE_CIRCLE*>( m_hole );

            // 1. Rich AD-style golden copper via pad
            gal->SetIsFill( true );
            gal->SetIsStroke( false );
            gal->SetFillColor( m_color );
            gal->DrawCircle( c->GetCenter(), c->GetRadius() );

            // 2. Crisp beveled rim on via pad edge
            gal->SetLayerDepth( m_depth - 0.02 );
            gal->SetIsFill( false );
            gal->SetIsStroke( true );
            gal->SetLineWidth( hairlineW );
            gal->SetStrokeColor( m_color.Brightened( 0.28 ).WithAlpha( 0.96 ) );
            gal->DrawCircle( c->GetCenter(), c->GetRadius() );

            // 3. Dark drill bore + subtle rim (step ahead of copper fill under GL_LESS)
            gal->SetLayerDepth( m_depth - 0.04 );
            gal->SetIsFill( true );
            gal->SetIsStroke( false );
            gal->SetFillColor( isLightBg ? COLOR4D( 0.18, 0.20, 0.24, 0.98 )
                                         : COLOR4D( 0.08, 0.10, 0.13, 0.98 ) );
            gal->DrawCircle( c->GetCenter(), h->GetRadius() );

            gal->SetLayerDepth( m_depth - 0.06 );
            gal->SetIsFill( false );
            gal->SetIsStroke( true );
            gal->SetLineWidth( hairlineW );
            gal->SetStrokeColor( m_color.Darkened( 0.35 ).WithAlpha( 0.85 ) );
            gal->DrawCircle( c->GetCenter(), h->GetRadius() );
            gal->SetLayerDepth( m_depth );

            holeDrawn = true;
        }
        else if( m_hole && dynamic_cast<SHAPE_CIRCLE*>( m_hole ) )
        {
            const SHAPE_CIRCLE* h = static_cast<const SHAPE_CIRCLE*>( m_hole );
            int                 halfWidth = m_width / 2;

            gal->SetIsStroke( true );
            gal->SetIsFill( false );
            gal->SetStrokeColor( m_color );
            gal->SetLineWidth( halfWidth + c->GetRadius() - h->GetRadius() );
            gal->DrawCircle( c->GetCenter(), ( halfWidth + c->GetRadius() + h->GetRadius() ) / 2 );

            holeDrawn = true;
        }
        else
        {
            gal->SetStrokeColor( m_color );
            gal->SetIsStroke( m_width ? true : false );
            gal->SetLineWidth( m_width );
            gal->SetFillColor( m_color );
            gal->DrawCircle( c->GetCenter(), c->GetRadius() );
        }

        break;
    }

    case SH_RECT:
    {
        const SHAPE_RECT* r = (const SHAPE_RECT*) aShape;
        gal->SetFillColor( m_color );

        if( showClearance && m_clearance > 0 )
        {
            VECTOR2I p0( r->GetPosition() ), s( r->GetSize() );
            gal->SetIsStroke( true );
            gal->SetLineWidth( 2 * m_clearance );
            gal->DrawLine( p0, VECTOR2I( p0.x + s.x, p0.y ) );
            gal->DrawLine( p0, VECTOR2I( p0.x, p0.y + s.y ) );
            gal->DrawLine( p0 + s , VECTOR2I( p0.x + s.x, p0.y ) );
            gal->DrawLine( p0 + s, VECTOR2I( p0.x, p0.y + s.y ) );
        }

        gal->SetLayerDepth( m_depth );
        gal->SetIsStroke( m_width ? true : false );
        gal->SetLineWidth( m_width);
        gal->SetStrokeColor( m_color );
        gal->DrawRectangle( r->GetPosition(), r->GetPosition() + r->GetSize() );

        break;
    }

    case SH_SIMPLE:
    {
        const SHAPE_SIMPLE*  c = (const SHAPE_SIMPLE*) aShape;
        std::deque<VECTOR2D> polygon = std::deque<VECTOR2D>();

        for( int i = 0; i < c->PointCount(); i++ )
        {
            polygon.push_back( c->CDPoint( i ) );
        }

        gal->SetFillColor( m_color );

        if( showClearance && m_clearance > 0 )
        {
            gal->SetIsStroke( true );
            gal->SetLineWidth( 2 * m_clearance );

            // need the implicit last segment to be explicit for DrawPolyline
            polygon.push_back( c->CDPoint( 0 ) );
            gal->DrawPolyline( polygon );
        }

        gal->SetLayerDepth( m_depth );
        gal->SetIsStroke( m_width ? true : false );
        gal->SetLineWidth( m_width );
        gal->SetStrokeColor( m_color );
        gal->DrawPolygon( polygon );
        break;
    }

    case SH_ARC:
    {
        const SHAPE_ARC* arc = static_cast<const SHAPE_ARC*>( aShape );
        const int        w   = arc->GetWidth();
        SHAPE_LINE_CHAIN arcChain;
        ConvertArcToPolyline( arcChain, arc->GetCenter(), arc->GetRadius(), arc->GetStartAngle(),
                              arc->GetCentralAngle(), std::max( 1000, w / 16 ), ERROR_OUTSIDE );
        drawTraceChain( arcChain, w );
        break;
    }

    case SH_COMPOUND:
        wxFAIL_MSG( wxT( "Router preview item: nested compound shapes not supported" ) );
        break;

    case SH_POLY_SET:
        wxFAIL_MSG( wxT( "Router preview item: SHAPE_POLY_SET not supported" ) );
        break;

    case SH_NULL:
        break;
    }

    if( m_hole && !holeDrawn )
    {
        gal->SetLayerDepth( m_depth );
        gal->SetIsStroke( true );
        gal->SetIsFill( false );
        gal->SetStrokeColor( m_color );
        gal->SetLineWidth( 1 );

        SHAPE_CIRCLE*  circle = dynamic_cast<SHAPE_CIRCLE*>( m_hole );
        SHAPE_SEGMENT* slot = dynamic_cast<SHAPE_SEGMENT*>( m_hole );

        if( circle )
            gal->DrawCircle( circle->GetCenter(), circle->GetRadius() );
        else if( slot )
            gal->DrawSegment( slot->GetSeg().A, slot->GetSeg().B, slot->GetWidth() );
    }
}


void ROUTER_PREVIEW_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    GAL* gal = aView->GetGAL();
    //col.Brighten(0.7);

    if( m_type == PR_SHAPE )
    {
        if( !m_shape )
            return;

        // N.B. The order of draw here is important
        // Cairo doesn't current support z-ordering, so we need
        // to draw the clearance first to ensure it is in the background
        gal->SetLayerDepth( m_originDepth );

        // Clean AD-style subtle translucent clearance boundary (never an opaque milky slab!)
        const bool isCollision = ( m_flags & PNS_COLLISION ) > 0;
        const auto* settings = static_cast<PCB_RENDER_SETTINGS*>( aView->GetPainter()->GetSettings() );
        const bool  isLightBg = settings && settings->GetBackgroundColor().GetBrightness() >= 0.45;
        const COLOR4D clrCol = isCollision
                                   ? COLOR4D( 1.0, 0.26, 0.20, 0.85 )
                                   : ( isLightBg ? COLOR4D( 0.24, 0.48, 0.78, 0.48 )
                                                 : COLOR4D( 0.48, 0.72, 0.96, 0.50 ) );
        gal->SetStrokeColor( clrCol );
        gal->SetFillColor( clrCol.WithAlpha( isCollision ? 0.14 : 0.0 ) );
        gal->SetIsStroke( m_width ? true : false );
        gal->SetIsFill( false );

        // Semi-solids (ie: rule areas) which are not in collision are sketched (ie: outline only)
        if( ( m_flags & PNS_SEMI_SOLID ) > 0 && ( m_flags & PNS_COLLISION ) == 0 )
            gal->SetIsFill( false );

        if( m_shape->HasIndexableSubshapes() )
        {
            std::vector<const SHAPE*> subshapes;
            m_shape->GetIndexableSubshapes( subshapes );

            for( const SHAPE* shape : subshapes )
                drawShape( shape, gal );
        }
        else
        {
            drawShape( m_shape, gal );
        }
    }
}


const COLOR4D ROUTER_PREVIEW_ITEM::getLayerColor( int aLayer, const PNS::ITEM* aItem ) const
{
    auto settings = static_cast<PCB_RENDER_SETTINGS*>( m_view->GetPainter()->GetSettings() );

    COLOR4D color = settings->GetLayerColor( aLayer );

    if( aItem && aItem->Net() && settings->GetNetColorMode() == NET_COLOR_MODE::ALL && IsCopperLayer( aLayer ) )
    {
        NETINFO_ITEM* ni = static_cast<NETINFO_ITEM*>( aItem->Net() );

        auto ii = settings->GetNetColorMap().find( ni->GetNetCode() );

        if( ii != settings->GetNetColorMap().end() && ii->second != COLOR4D::UNSPECIFIED )
        {
            color = ii->second;
        }
        else
        {
            NETCLASS* nc = ni->GetNetClass();

            if( nc && nc->HasPcbColor() )
                color = nc->GetPcbColor();
        }
    }

    if( m_flags & PNS_HEAD_TRACE )
    {
        const bool isLightBg = settings->GetBackgroundColor().GetBrightness() >= 0.45;
        return isLightBg ? color.Darkened( 0.06 ) : color.Brightened( 0.12 );
    }
    else if( m_flags & PNS_HOVER_ITEM )
        return color.Brightened( 0.5 );

    return color;
}
