/*
 * ViaLeap interactive copper clearance preview.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <map>
#include <memory>
#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <pcb_painter.h>
#include <pcb_track.h>
#include <zone.h>
#include <view/view.h>
#include <view/view_overlay.h>
#include <lixteen/pcb_canvas_pro_tools.h>


// One instance per interactive move. Never modify the zone or connectivity
// during pointer motion. The filler remains authoritative on commit.
class LIXTEEN_COPPER_PREVIEW
{
public:
    LIXTEEN_COPPER_PREVIEW( BOARD* aBoard, KIGFX::VIEW* aView ) :
            m_board( aBoard ), m_view( aView )
    {}

    LIXTEEN_COPPER_PREVIEW( const LIXTEEN_COPPER_PREVIEW& ) = delete;
    LIXTEEN_COPPER_PREVIEW& operator=( const LIXTEEN_COPPER_PREVIEW& ) = delete;

    ~LIXTEEN_COPPER_PREVIEW()
    {
        if( m_overlay )
            m_view->Remove( m_overlay.get() );
    }

    void Clear()
    {
        if( m_overlay )
        {
            m_overlay->Clear();
            m_view->Update( m_overlay.get() );
        }
    }

    void Add( BOARD_ITEM* aItem, PCB_LAYER_ID aLayer )
    {
        auto* track = dynamic_cast<PCB_TRACK*>( aItem );

        if( !track || !m_board || !m_view || !IsCopperLayer( aLayer ) || !track->IsOnLayer( aLayer )
            || !m_view->IsLayerVisible( aLayer ) || !m_view->IsLayerVisible( LAYER_ZONES )
            || !m_view->IsLayerVisible( ZONE_LAYER_FOR( aLayer ) ) )
        {
            return;
        }

        auto* settings = static_cast<KIGFX::PCB_RENDER_SETTINGS*>( m_view->GetPainter()->GetSettings() );
        auto& drc = m_board->GetDesignSettings().m_DRCEngine;

        if( !drc || !drc->RulesValid()
            || settings->m_ZoneDisplayMode != ZONE_DISPLAY_MODE::SHOW_FILLED )
        {
            return;
        }

        BOX2I bounds = track->GetBoundingBox();
        bounds.Inflate( m_board->GetMaxClearanceValue() );

        for( ZONE* zone : m_board->Zones() )
        {
            if( !zone->IsOnLayer( aLayer ) || !zone->IsFilled() || zone->GetIsRuleArea()
                || zone->IsTeardropArea() || !zone->GetBoundingBox().Intersects( bounds )
                || LixteenIsZoneFillFrozen( zone ) || !m_view->IsVisible( zone )
                || settings->GetColor( zone, aLayer ).a <= 0.0 )
            {
                continue;
            }

            // Match the zone filler's rule order, including same-net physical
            // clearances and the drill-to-copper limit for vias.
            auto gapFor = [&]( DRC_CONSTRAINT_T aType )
            {
                DRC_CONSTRAINT c = drc->EvalRules( aType, zone, track, aLayer );
                return c.IsNull() ? -1 : c.GetValue().Min();
            };

            auto* via = dynamic_cast<PCB_VIA*>( track );
            bool sameNet = zone->GetNetCode() > 0 && zone->GetNetCode() == track->GetNetCode()
                           && !( via && via->GetZoneLayerOverride( aLayer ) == ZLO_FORCE_NO_ZONE_CONNECTION );

            int gap = gapFor( PHYSICAL_CLEARANCE_CONSTRAINT );

            if( !sameNet )
                gap = std::max( gap, gapFor( CLEARANCE_CONSTRAINT ) );

            if( via )
            {
                int holeGap = gapFor( PHYSICAL_HOLE_CLEARANCE_CONSTRAINT );

                if( !sameNet )
                    holeGap = std::max( holeGap, gapFor( HOLE_CLEARANCE_CONSTRAINT ) );

                // PNS previews are not in the connectivity graph. Use the pad
                // envelope here and let the filler resolve conditional flashing.
                int drillGap = holeGap + ( via->GetDrillValue() - via->GetWidth( aLayer ) ) / 2;
                gap = std::max( gap, drillGap );
            }

            if( gap <= 0 )
                continue;

            auto fill = zone->GetFilledPolysList( aLayer );

            if( !fill || fill->IsEmpty() )
                continue;

            // Clip once per nearby window. Subsequent mouse events only touch
            // a small piece of the pour, even when it covers the whole board.
            TILE& tile = m_tiles[{ zone, aLayer }];
            BOX2I area = track->GetBoundingBox();
            area.Inflate( gap );

            if( tile.source != fill || !tile.bounds.Contains( area ) )
            {
                tile.source = fill;
                tile.bounds = area;
                tile.bounds.Inflate( pcbIUScale.mmToIU( 1.5 ) );
                SHAPE_POLY_SET window( BOX2D( tile.bounds.GetPosition(), tile.bounds.GetSize() ) );
                tile.copper.BooleanIntersection( *fill, window );
            }

            if( tile.copper.IsEmpty() )
                continue;

            SHAPE_POLY_SET ring, body;
            int error = std::max( 1, m_board->GetDesignSettings().m_MaxError );
            track->TransformShapeToPolygon( ring, aLayer, gap, error, ERROR_OUTSIDE );
            ring.BooleanIntersection( tile.copper );

            if( ring.IsEmpty() )
                continue;

            track->TransformShapeToPolygon( body, aLayer, 0, error, ERROR_OUTSIDE );
            ring.BooleanSubtract( body );

            if( ring.IsEmpty() )
                continue;

            ring.CacheTriangulation( false );
            if( !m_overlay )
                m_overlay = m_view->MakeOverlay();

            auto bg = settings->GetBackgroundColor();
            bg.a = 0.90;
            m_overlay->SetIsStroke( false );
            m_overlay->SetIsFill( true );
            m_overlay->SetFillColor( bg );
            m_overlay->Polygon( ring );
            m_view->Update( m_overlay.get() );
        }
    }

private:
    struct TILE
    {
        std::shared_ptr<const SHAPE_POLY_SET> source;
        BOX2I                                 bounds;
        SHAPE_POLY_SET                        copper;
    };

    BOARD*                                         m_board;
    KIGFX::VIEW*                                   m_view;
    std::shared_ptr<KIGFX::VIEW_OVERLAY>           m_overlay;
    std::map<std::pair<ZONE*, PCB_LAYER_ID>, TILE> m_tiles;
};
