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

#include <preview_items/ruler_item.h>
#include <preview_items/preview_utils.h>
#include <lixteen_snap_runtime.h>
#include <base_units.h>
#include <gal/graphics_abstraction_layer.h>
#include <layer_ids.h>
#include <gal/painter.h>
#include <view/view.h>
#include <trigo.h>

#include <algorithm>
#include <cmath>
#include <deque>

LIXTEEN_MEASURE_RUNTIME& LixteenGetMeasureRuntime()
{
    static LIXTEEN_MEASURE_RUNTIME s_runtime;
    return s_runtime;
}


void LixteenSyncMeasureSnapFromGlobal()
{
    const auto     cfg = LixteenGetSnapConfig();
    const uint64_t ver = LixteenGetSnapConfigVersion();
    auto&          rt  = LixteenGetMeasureRuntime();
    auto&          opt = rt.snap;
    const bool     on  = cfg.master_enabled;

    opt.padCenter        = on && cfg.pcb.pad_center;
    opt.viaCenter        = on && cfg.pcb.hole_center;
    opt.fpCenter         = on && cfg.pcb.comp_center;
    opt.vertex           = on && cfg.pcb.seg_end;
    opt.midpoint         = on && cfg.pcb.seg_mid;
    opt.arcCenter        = on && cfg.pcb.arc_center;
    opt.grid             = cfg.pcb.grid_snap;
    rt.syncedSnapVersion = ver;
    ++rt.version;
}


void LixteenSyncMeasureSnapIfStale()
{
    const uint64_t ver = LixteenGetSnapConfigVersion();
    if( LixteenGetMeasureRuntime().syncedSnapVersion != ver )
        LixteenSyncMeasureSnapFromGlobal();
}


void LixteenSyncGlobalFromMeasureSnap()
{
    auto&       rt  = LixteenGetMeasureRuntime();
    const auto& opt = rt.snap;
    auto        cfg = LixteenGetSnapConfig();

    cfg.pcb.pad_center  = opt.padCenter;
    cfg.pcb.hole_center = opt.viaCenter;
    cfg.pcb.comp_center = opt.fpCenter;
    cfg.pcb.seg_end     = opt.vertex;
    cfg.pcb.seg_mid     = opt.midpoint;
    cfg.pcb.arc_center  = opt.arcCenter;
    cfg.pcb.grid_snap   = opt.grid;
    if( cfg.sync_sch_pcb )
        lixteen::contracts::SyncSnapProfileCommonFields( cfg.pcb, cfg.sch );

    LixteenSetSnapConfig( cfg );
    rt.syncedSnapVersion = LixteenGetSnapConfigVersion();
}


void LixteenRequestClearMeasurements()
{
    auto& rt = LixteenGetMeasureRuntime();
    rt.history.clear();
    rt.current        = LIXTEEN_MEASURE_RECORD{};
    rt.selectedId     = 0;
    rt.hasValue       = false;
    rt.measuring      = false;
    rt.hoverSnapped   = false;
    rt.hoverSnapLabel.clear();
    rt.hoverSnapKind.clear();
    ++rt.clearNonce;
    ++rt.version;
}


bool LixteenDeleteMeasurement( uint64_t aId )
{
    auto& rt = LixteenGetMeasureRuntime();
    auto  it = std::find_if( rt.history.begin(), rt.history.end(),
                             [aId]( const LIXTEEN_MEASURE_RECORD& r ) { return r.id == aId; } );
    if( it == rt.history.end() )
        return false;

    rt.history.erase( it );

    if( rt.selectedId == aId )
        rt.selectedId = rt.history.empty() ? 0 : rt.history.back().id;

    if( rt.history.empty() )
    {
        rt.current  = LIXTEEN_MEASURE_RECORD{};
        rt.hasValue = false;
    }
    else
    {
        auto selIt = std::find_if( rt.history.begin(), rt.history.end(),
                                   [&]( const LIXTEEN_MEASURE_RECORD& r ) { return r.id == rt.selectedId; } );
        rt.current  = ( selIt != rt.history.end() ) ? *selIt : rt.history.back();
        rt.hasValue = true;
    }

    ++rt.version;
    return true;
}


bool LixteenSelectMeasurement( uint64_t aId )
{
    auto& rt = LixteenGetMeasureRuntime();
    if( aId == 0 )
    {
        if( rt.selectedId != 0 )
        {
            rt.selectedId = 0;
            ++rt.version;
            return true;
        }
        return false;
    }

    auto it = std::find_if( rt.history.begin(), rt.history.end(),
                            [aId]( const LIXTEEN_MEASURE_RECORD& r ) { return r.id == aId; } );
    if( it == rt.history.end() )
        return false;

    rt.selectedId = aId;
    rt.current    = *it;
    rt.hasValue   = true;
    ++rt.version;
    return true;
}


LIXTEEN_MEASURE_DISPLAY_MODE LixteenCycleMeasurementDisplayMode( uint64_t aTargetId )
{
    auto& rt = LixteenGetMeasureRuntime();
    auto  nextOf = []( LIXTEEN_MEASURE_DISPLAY_MODE aCur ) -> LIXTEEN_MEASURE_DISPLAY_MODE
    {
        const int next = ( static_cast<int>( aCur ) + 1 ) % 4;
        return static_cast<LIXTEEN_MEASURE_DISPLAY_MODE>( next );
    };

    const uint64_t target = ( aTargetId != 0 ) ? aTargetId : rt.selectedId;
    if( target != 0 )
    {
        for( auto& rec : rt.history )
        {
            if( rec.id == target )
            {
                rec.displayMode       = nextOf( rec.displayMode );
                rt.defaultDisplayMode = rec.displayMode;
                if( rt.current.id == rec.id )
                    rt.current.displayMode = rec.displayMode;
                ++rt.version;
                return rec.displayMode;
            }
        }
    }

    rt.defaultDisplayMode = nextOf( rt.defaultDisplayMode );
    rt.current.displayMode = rt.defaultDisplayMode;
    ++rt.version;
    return rt.defaultDisplayMode;
}


void LixteenSetMeasurementDisplayMode( LIXTEEN_MEASURE_DISPLAY_MODE aMode, uint64_t aTargetId )
{
    auto&          rt     = LixteenGetMeasureRuntime();
    const uint64_t target = ( aTargetId != 0 ) ? aTargetId : rt.selectedId;
    rt.defaultDisplayMode = aMode;

    if( target != 0 )
    {
        for( auto& rec : rt.history )
        {
            if( rec.id == target )
            {
                rec.displayMode = aMode;
                if( rt.current.id == rec.id )
                    rt.current.displayMode = aMode;
                break;
            }
        }
    }
    else if( !rt.history.empty() )
    {
        rt.history.back().displayMode = aMode;
    }

    rt.current.displayMode = aMode;
    ++rt.version;
}


std::string LixteenMeasureModeToString( LIXTEEN_MEASURE_DISPLAY_MODE aMode )
{
    switch( aMode )
    {
    case LIXTEEN_MEASURE_DISPLAY_MODE::DIAGONAL:     return "diag";
    case LIXTEEN_MEASURE_DISPLAY_MODE::HORIZONTAL_X: return "x";
    case LIXTEEN_MEASURE_DISPLAY_MODE::VERTICAL_Y:   return "y";
    case LIXTEEN_MEASURE_DISPLAY_MODE::ALL:
    default:                                         return "all";
    }
}


LIXTEEN_MEASURE_DISPLAY_MODE LixteenMeasureModeFromString( const std::string& aModeStr )
{
    if( aModeStr == "diag" || aModeStr == "d" )
        return LIXTEEN_MEASURE_DISPLAY_MODE::DIAGONAL;
    if( aModeStr == "x" || aModeStr == "horizontal" )
        return LIXTEEN_MEASURE_DISPLAY_MODE::HORIZONTAL_X;
    if( aModeStr == "y" || aModeStr == "vertical" )
        return LIXTEEN_MEASURE_DISPLAY_MODE::VERTICAL_Y;
    return LIXTEEN_MEASURE_DISPLAY_MODE::ALL;
}


bool LixteenHitTestMeasurement( const VECTOR2I& aWorldPos, int aLineTolIU,
                                uint64_t& aOutId, std::string& aOutAxis, bool aPillsOnly )
{
    const auto& rt = LixteenGetMeasureRuntime();

    // 1. Always prioritize pill badges (reverse order = newest / topmost first)
    for( auto it = rt.history.rbegin(); it != rt.history.rend(); ++it )
    {
        if( it->hasXPill && it->xPillBox.Contains( aWorldPos ) )
        {
            aOutId   = it->id;
            aOutAxis = "x";
            return true;
        }
        if( it->hasYPill && it->yPillBox.Contains( aWorldPos ) )
        {
            aOutId   = it->id;
            aOutAxis = "y";
            return true;
        }
        if( it->hasDiagPill && it->diagPillBox.Contains( aWorldPos ) )
        {
            aOutId   = it->id;
            aOutAxis = "d";
            return true;
        }
    }

    if( aPillsOnly )
        return false;

    // 2. Fallback: point-to-segment distance against diagonal, horizontal, and vertical legs
    auto distToSeg = []( const VECTOR2D& p, const VECTOR2D& a, const VECTOR2D& b ) -> double
    {
        const VECTOR2D ab = b - a;
        const double   l2 = ab.x * ab.x + ab.y * ab.y;
        if( l2 <= 1e-6 )
            return ( p - a ).EuclideanNorm();
        const double t = std::clamp( ( ( p.x - a.x ) * ab.x + ( p.y - a.y ) * ab.y ) / l2, 0.0, 1.0 );
        const VECTOR2D proj( a.x + t * ab.x, a.y + t * ab.y );
        return ( p - proj ).EuclideanNorm();
    };

    const VECTOR2D wp( aWorldPos );
    const double   tol    = std::max( 1.0, static_cast<double>( aLineTolIU ) );
    double         bestD  = tol;
    uint64_t       bestId = 0;

    for( auto it = rt.history.rbegin(); it != rt.history.rend(); ++it )
    {
        const VECTOR2D p1( it->startIU );
        const VECTOR2D p2( it->endIU );
        const VECTOR2D corner( p2.x, p1.y );

        const double dDiag = distToSeg( wp, p1, p2 );
        const double dX    = distToSeg( wp, p1, corner );
        const double dY    = distToSeg( wp, corner, p2 );
        const double dMin  = std::min( { dDiag, dX, dY } );
        if( dMin <= bestD )
        {
            bestD  = dMin;
            bestId = it->id;
        }
    }

    if( bestId != 0 )
    {
        aOutId   = bestId;
        aOutAxis = "line";
        return true;
    }

    return false;
}

using namespace KIGFX::PREVIEW;

static const double maxTickDensity = 10.0;       // min pixels between tick marks
static const double midTickLengthFactor = 1.5;
static const double majorTickLengthFactor = 2.5;


/*
 * It would be nice to know why Cairo seems to have an opposite layer order from GAL, but
 * only when drawing RULER_ITEMs (the TWO_POINT_ASSISTANT and ARC_ASSISTANT are immune from
 * this issue).
 *
 * Until then, this egregious hack...
 */
static int getShadowLayer( KIGFX::GAL* aGal )
{
    if( aGal->IsCairoEngine() )
        return LAYER_SELECT_OVERLAY;
    else
        return LAYER_GP_OVERLAY;
}


static double getTickLineWidth( const TEXT_DIMS& textDims, bool aDrawingDropShadows )
{
    double width = textDims.StrokeWidth * 0.8;

    if( aDrawingDropShadows )
        width += textDims.ShadowWidth;

    return width;
}


/**
 * Description of a "tick format" for a scale factor - how many ticks there are
 * between medium/major ticks and how each scale relates to the last one
 */
struct TICK_FORMAT
{
    double divisionBase;    ///< multiple from the last scale
    int majorStep;          ///< ticks between major ticks
    int midStep;            ///< ticks between medium ticks (0 if no medium ticks)
};


static TICK_FORMAT getTickFormatForScale( double aScale, double& aTickSpace, EDA_UNITS aUnits )
{
    // simple 1/2/5 scales per decade
    static std::vector<TICK_FORMAT> tickFormats =
    {
        { 2,    10,     5 },    // |....:....|
        { 2,     5,     0 },    // |....|
        { 2.5,   2,     0 },    // |.|.|
    };

    // could start at a set number of MM, but that's not available in common
    aTickSpace = 1;

    // Convert to a round (mod-10) number of mils for imperial units
    if( EDA_UNIT_UTILS::IsImperialUnit( aUnits ) )
        aTickSpace *= 2.54;

    int tickFormat = 0;

    while( true )
    {
        const auto pixelSpace = aTickSpace * aScale;

        if( pixelSpace >= maxTickDensity )
            break;

        tickFormat = ( tickFormat + 1 ) % tickFormats.size();
        aTickSpace *= tickFormats[tickFormat].divisionBase;
    }

    return tickFormats[tickFormat];
}


/**
 * Draw labeled ticks on a line. Ticks are spaced according to a
 * maximum density. Minor ticks are not labeled.
 *
 * @param aGal the GAL to draw on
 * @param aOrigin start of line to draw ticks on
 * @param aLine line vector
 * @param aMinorTickLen length of minor ticks in IU
 */
void drawTicksAlongLine( KIGFX::VIEW* aView, const VECTOR2D& aOrigin, const VECTOR2D& aLine,
                         double aMinorTickLen, const EDA_IU_SCALE& aIuScale, EDA_UNITS aUnits,
                         bool aDrawingDropShadows )
{
    KIGFX::GAL*   gal = aView->GetGAL();
    KIFONT::FONT* font = KIFONT::FONT::GetFont();
    double        tickSpace;
    TICK_FORMAT   tickFormat = getTickFormatForScale( gal->GetWorldScale(), tickSpace, aUnits );
    double        majorTickLen = aMinorTickLen * ( majorTickLengthFactor + 1 );
    VECTOR2D      tickLine = aLine;

    RotatePoint( tickLine, ANGLE_90 );

    // number of ticks in whole ruler
    int           numTicks = (int) std::ceil( aLine.EuclideanNorm() / tickSpace );

    // work out which way up the tick labels go
    TEXT_DIMS     labelDims = GetConstantGlyphHeight( gal, -1 );
    EDA_ANGLE     labelAngle = - EDA_ANGLE( tickLine );
    VECTOR2I      labelOffset = tickLine.Resize( majorTickLen );

    // text is left (or right) aligned, so shadow text need a small offset to be draw
    // around the basic text
    int shadowXoffset = 0;

    if( aDrawingDropShadows )
    {
        labelDims.StrokeWidth += 2 * labelDims.ShadowWidth;
        shadowXoffset = labelDims.ShadowWidth;

        // Due to the fact a shadow text is drawn left or right aligned,
        // it needs an offset = shadowXoffset to be drawn at the same place as normal text
        // But for some reason we need to slightly modify this offset
        // for a better look for KiCad font (better alignment of shadow shape)
        const float adjust = 1.2f;      // Value chosen after tests
        shadowXoffset *= adjust;
    }

    if( aView->IsMirroredX() )
    {
        labelOffset = -labelOffset;
        shadowXoffset = -shadowXoffset;
    }

    TEXT_ATTRIBUTES labelAttrs;
    labelAttrs.m_Size = labelDims.GlyphSize;
    labelAttrs.m_StrokeWidth = labelDims.StrokeWidth;
    labelAttrs.m_Mirrored = aView->IsMirroredX();   // Prevent text mirrored when view is mirrored

    if( EDA_ANGLE( aLine ) > ANGLE_0 )
    {
        labelAttrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;
        labelAttrs.m_Angle = labelAngle;

        // Adjust the text position of the shadow shape:
        labelOffset.x -= shadowXoffset * labelAttrs.m_Angle.Cos();;
        labelOffset.y += shadowXoffset * labelAttrs.m_Angle.Sin();;
    }
    else
    {
        labelAttrs.m_Halign = GR_TEXT_H_ALIGN_RIGHT;
        labelAttrs.m_Angle = labelAngle + ANGLE_180;

        // Adjust the text position of the shadow shape:
        labelOffset.x += shadowXoffset * labelAttrs.m_Angle.Cos();;
        labelOffset.y -= shadowXoffset * labelAttrs.m_Angle.Sin();;
    }

    BOX2D viewportD = aView->GetViewport();
    BOX2I viewport( VECTOR2I( viewportD.GetPosition() ), VECTOR2I( viewportD.GetSize() ) );

    viewport.Inflate( majorTickLen * 2 );   // Doesn't have to be accurate, just big enough not
                                            // to exclude anything that should be partially drawn

    int isign = aView->IsMirroredX() ? -1 : 1;

    for( int i = 0; i < numTicks; ++i )
    {
        const VECTOR2D tickPos = aOrigin + aLine.Resize( tickSpace * i );

        if( !viewport.Contains( tickPos ) )
            continue;

        double length = aMinorTickLen;
        bool   drawLabel = false;

        if( i % tickFormat.majorStep == 0 )
        {
            drawLabel = true;
            length *= majorTickLengthFactor;
        }
        else if( tickFormat.midStep && i % tickFormat.midStep == 0 )
        {
            drawLabel = true;
            length *= midTickLengthFactor;
        }

        gal->SetLineWidth( labelAttrs.m_StrokeWidth / 2 );
        gal->DrawLine( tickPos, tickPos + tickLine.Resize( length*isign ) );

        if( drawLabel )
        {
            wxString label = DimensionLabel( "", tickSpace * i, aIuScale, aUnits, false );
            font->Draw( gal, label, tickPos + labelOffset, labelAttrs, KIFONT::METRICS::Default() );
        }
    }
}


/**
 * Draw simple ticks on the back of a line such that the line is
 * divided into n parts.
 *
 * @param aGal the GAL to draw on
 * @param aOrigin start of line to draw ticks on
 * @param aLine line vector
 * @param aTickLen length of ticks in IU
 * @param aNumDivisions number of parts to divide the line into
 */
void drawBacksideTicks( KIGFX::VIEW* aView, const VECTOR2D& aOrigin, const VECTOR2D& aLine,
                        double aTickLen, int aNumDivisions, bool aDrawingDropShadows )
{
    KIGFX::GAL*  gal = aView->GetGAL();
    TEXT_DIMS    textDims = GetConstantGlyphHeight( gal, -1 );
    const double backTickSpace = aLine.EuclideanNorm() / aNumDivisions;
    VECTOR2D     backTickVec = aLine;
    int isign                = aView->IsMirroredX() ? -1 : 1;

    RotatePoint( backTickVec, -ANGLE_90 );
    backTickVec = backTickVec.Resize( aTickLen * isign );

    BOX2D viewportD = aView->GetViewport();
    BOX2I viewport( VECTOR2I( viewportD.GetPosition() ), VECTOR2I( viewportD.GetSize() ) );

    viewport.Inflate( aTickLen * 4 );   // Doesn't have to be accurate, just big enough not to
                                        // exclude anything that should be partially drawn

    for( int i = 0; i < aNumDivisions + 1; ++i )
    {
        const VECTOR2D backTickPos = aOrigin + aLine.Resize( backTickSpace * i );

        if( !viewport.Contains( backTickPos ) )
            continue;

        gal->SetLineWidth( getTickLineWidth( textDims, aDrawingDropShadows ) );
        gal->DrawLine( backTickPos, backTickPos + backTickVec );
    }
}


RULER_ITEM::RULER_ITEM( const TWO_POINT_GEOMETRY_MANAGER& aGeomMgr, const EDA_IU_SCALE& aIuScale,
                        EDA_UNITS userUnits, bool aFlipX, bool aFlipY )
        : EDA_ITEM( NOT_USED ), // Never added to anything - just a preview
          m_geomMgr( aGeomMgr ),
          m_userUnits( userUnits ),
          m_iuScale( aIuScale ),
          m_flipX( aFlipX ),
          m_flipY( aFlipY )
{
}


const BOX2I RULER_ITEM::ViewBBox() const
{
    BOX2I tmp;

    if( m_adCleanStyle )
    {
        const auto& rt = LixteenGetMeasureRuntime();
        if( ( m_drawHistory && !rt.history.empty() ) || rt.hoverSnapped
            || ( m_activeSegmentVisible && m_geomMgr.GetOrigin() != m_geomMgr.GetEnd() ) )
        {
            tmp.SetMaximum();
        }
        return tmp;
    }

    if( m_geomMgr.GetOrigin() == m_geomMgr.GetEnd() )
        return tmp;

    // this is an edit-time artefact; no reason to try and be smart with the bounding box
    // (besides, we can't tell the text extents without a view to know what the scale is)
    tmp.SetMaximum();
    return tmp;
}


std::vector<int> RULER_ITEM::ViewGetLayers() const
{
    std::vector<int> layers{ LAYER_SELECT_OVERLAY, LAYER_GP_OVERLAY };
    return layers;
}


void RULER_ITEM::drawSnapReticle( KIGFX::VIEW* aView, const VECTOR2D& aPos, const std::string& aKind ) const
{
    KIGFX::GAL* gal = aView->GetGAL();
    const double invScale = 1.0 / std::max( 1e-9, gal->GetWorldScale() );
    const double r = 8.0 * invScale;
    const double lineW = 1.8 * invScale;

    COLOR4D reticleCol( 0.22, 0.94, 0.56, 0.98 ); // Crisp emerald/mint snap target
    if( aKind == "pad" )
        reticleCol = COLOR4D( 1.0, 0.84, 0.14, 0.98 ); // Bright gold for pad center
    else if( aKind == "via" )
        reticleCol = COLOR4D( 0.22, 0.85, 1.0, 0.98 ); // Bright cyan for via center
    else if( aKind == "fp" )
        reticleCol = COLOR4D( 0.78, 0.52, 1.0, 0.98 ); // Crisp violet for footprint center
    else if( aKind == "arc" )
        reticleCol = COLOR4D( 1.0, 0.56, 0.22, 0.98 ); // Bright orange for arc center

    gal->SetIsFill( false );
    gal->SetIsStroke( true );
    gal->SetLineWidth( lineW );
    gal->SetStrokeColor( reticleCol );

    // Diamond + center crosshair (Allegro/AD target lock style)
    std::deque<VECTOR2D> diamond = {
        VECTOR2D( aPos.x, aPos.y - r ),
        VECTOR2D( aPos.x + r, aPos.y ),
        VECTOR2D( aPos.x, aPos.y + r ),
        VECTOR2D( aPos.x - r, aPos.y ),
        VECTOR2D( aPos.x, aPos.y - r )
    };
    gal->DrawPolyline( diamond );
    gal->DrawCircle( aPos, r * 0.45 );

    const double arm = r * 1.45;
    gal->SetLineWidth( 1.2 * invScale );
    gal->DrawLine( VECTOR2D( aPos.x - arm, aPos.y ), VECTOR2D( aPos.x - r * 0.6, aPos.y ) );
    gal->DrawLine( VECTOR2D( aPos.x + r * 0.6, aPos.y ), VECTOR2D( aPos.x + arm, aPos.y ) );
    gal->DrawLine( VECTOR2D( aPos.x, aPos.y - arm ), VECTOR2D( aPos.x, aPos.y - r * 0.6 ) );
    gal->DrawLine( VECTOR2D( aPos.x, aPos.y + r * 0.6 ), VECTOR2D( aPos.x, aPos.y + arm ) );
}


void RULER_ITEM::DrawAdCleanMeasurement( KIGFX::VIEW* aView, const EDA_IU_SCALE& aIuScale,
                                         EDA_UNITS aUserUnits, const VECTOR2D& aOrigin,
                                         const VECTOR2D& aEnd, LIXTEEN_MEASURE_DISPLAY_MODE aMode,
                                         bool aIsLive, bool aIsSelected,
                                         LIXTEEN_MEASURE_RECORD* aOutHitRec )
{
    KIGFX::GAL* gal = aView->GetGAL();
    if( !gal )
        return;

    if( aOutHitRec )
    {
        aOutHitRec->hasDiagPill = false;
        aOutHitRec->hasXPill    = false;
        aOutHitRec->hasYPill    = false;
    }

    const VECTOR2D delta    = aEnd - aOrigin;
    const double   len      = delta.EuclideanNorm();
    const double   scale    = std::max( 1e-9, gal->GetWorldScale() );
    const double   invScale = 1.0 / scale;
    const double   baseDepth = gal->GetMinDepth();

    const double dxAbs = std::abs( delta.x );
    const double dyAbs = std::abs( delta.y );
    const double epsIU = aIuScale.mmToIU( 0.0005 );
    const bool   hasX  = ( dxAbs > epsIU );
    const bool   hasY  = ( dyAbs > epsIU );

    const bool focusD = ( aMode == LIXTEEN_MEASURE_DISPLAY_MODE::ALL
                          || aMode == LIXTEEN_MEASURE_DISPLAY_MODE::DIAGONAL );
    const bool focusX = ( aMode == LIXTEEN_MEASURE_DISPLAY_MODE::ALL
                          || aMode == LIXTEEN_MEASURE_DISPLAY_MODE::HORIZONTAL_X );
    const bool focusY = ( aMode == LIXTEEN_MEASURE_DISPLAY_MODE::ALL
                          || aMode == LIXTEEN_MEASURE_DISPLAY_MODE::VERTICAL_Y );

    auto drawDashedLine = [&]( const VECTOR2D& aP1, const VECTOR2D& aP2,
                               double aDashPx, double aGapPx )
    {
        const VECTOR2D v   = aP2 - aP1;
        const double   seg = v.EuclideanNorm();
        if( seg <= 1e-3 )
            return;

        const double dashW = aDashPx * invScale;
        const double gapW  = aGapPx * invScale;
        const double step  = dashW + gapW;
        if( step <= 1e-6 || ( seg / step ) > 320.0 )
        {
            gal->DrawLine( aP1, aP2 );
            return;
        }

        const VECTOR2D dir = v / seg;
        for( double d = 0.0; d < seg; d += step )
        {
            const double d2 = std::min( seg, d + dashW );
            gal->DrawLine( aP1 + dir * d, aP1 + dir * d2 );
        }
    };

    const VECTOR2D corner( aEnd.x, aOrigin.y );

    // 1. Coordinate Guide Lines & Main Diagonal (baseDepth + 4.0)
    // Non-focused coordinate lines stay clearly visible in soft muted translucent colors!
    gal->SetIsFill( false );
    gal->SetIsStroke( true );

    if( hasX )
    {
        gal->SetLayerDepth( baseDepth + 4.0 );
        gal->SetLineWidth( ( focusX ? ( aIsSelected ? 2.4 : 1.9 ) : 1.3 ) * invScale );
        gal->SetStrokeColor( COLOR4D( 0.22, 0.74, 0.97, focusX ? 0.96 : 0.42 ) );
        drawDashedLine( aOrigin, corner, focusX ? 7.0 : 5.0, 4.0 );
    }

    if( hasY )
    {
        gal->SetLayerDepth( baseDepth + 4.0 );
        gal->SetLineWidth( ( focusY ? ( aIsSelected ? 2.4 : 1.9 ) : 1.3 ) * invScale );
        gal->SetStrokeColor( COLOR4D( 0.20, 0.83, 0.60, focusY ? 0.96 : 0.42 ) );
        drawDashedLine( corner, aEnd, focusY ? 7.0 : 5.0, 4.0 );
    }

    // Crisp right-angle corner symbol when both X and Y legs are present
    if( hasX && hasY )
    {
        const double sq = std::min( { 9.0 * invScale, dxAbs * 0.35, dyAbs * 0.35 } );
        if( sq > 2.0 * invScale )
        {
            const double sx = ( aOrigin.x < corner.x ) ? -sq : sq;
            const double sy = ( aEnd.y < corner.y ) ? -sq : sq;
            gal->SetLayerDepth( baseDepth + 4.0 );
            gal->SetLineWidth( 1.2 * invScale );
            gal->SetStrokeColor( COLOR4D( 0.68, 0.75, 0.84, ( focusX || focusY ) ? 0.78 : 0.40 ) );
            std::deque<VECTOR2D> sqPts = {
                VECTOR2D( corner.x + sx, corner.y ),
                VECTOR2D( corner.x + sx, corner.y + sy ),
                VECTOR2D( corner.x,      corner.y + sy ),
            };
            gal->DrawPolyline( sqPts );
        }
    }

    // Main diagonal line (vivid gold when focused, soft muted dashed gold when X/Y focused)
    if( len > epsIU )
    {
        if( aIsSelected && focusD )
        {
            gal->SetLayerDepth( baseDepth + 4.5 );
            gal->SetLineWidth( 6.0 * invScale );
            gal->SetStrokeColor( COLOR4D( 0.99, 0.80, 0.18, 0.32 ) );
            gal->DrawLine( aOrigin, aEnd );
        }

        gal->SetLayerDepth( baseDepth + 3.8 );
        gal->SetLineWidth( ( focusD ? ( aIsSelected ? 2.6 : 2.1 ) : 1.3 ) * invScale );
        gal->SetStrokeColor( focusD ? ( aIsSelected ? COLOR4D( 1.00, 0.90, 0.28, 0.99 )
                                                    : COLOR4D( 0.99, 0.76, 0.16, 0.97 ) )
                                    : COLOR4D( 0.99, 0.76, 0.16, 0.38 ) );
        if( focusD )
            gal->DrawLine( aOrigin, aEnd );
        else
            drawDashedLine( aOrigin, aEnd, 5.0, 4.0 );
    }

    // 2. Endpoint Anchor Markers (baseDepth + 3.0)
    // Origin ① (fixed reference: cool silver-cyan), End ② (auto-movable target: vivid violet/gold)
    auto drawEndAnchor = [&]( const VECTOR2D& aPt, const COLOR4D& aRingCol, double aRadiusPx )
    {
        const double r = aRadiusPx * invScale;
        const double cross = ( aRadiusPx + 2.5 ) * invScale;
        gal->SetLayerDepth( baseDepth + 3.2 );
        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( COLOR4D( 0.06, 0.09, 0.15, 0.94 ) );
        gal->DrawCircle( aPt, r );

        gal->SetLayerDepth( baseDepth + 3.0 );
        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetLineWidth( 1.8 * invScale );
        gal->SetStrokeColor( aRingCol );
        gal->DrawCircle( aPt, r );
        gal->SetLineWidth( 1.1 * invScale );
        gal->DrawLine( VECTOR2D( aPt.x - cross, aPt.y ), VECTOR2D( aPt.x - r, aPt.y ) );
        gal->DrawLine( VECTOR2D( aPt.x + r, aPt.y ), VECTOR2D( aPt.x + cross, aPt.y ) );
        gal->DrawLine( VECTOR2D( aPt.x, aPt.y - cross ), VECTOR2D( aPt.x, aPt.y - r ) );
        gal->DrawLine( VECTOR2D( aPt.x, aPt.y + r ), VECTOR2D( aPt.x, aPt.y + cross ) );
    };

    drawEndAnchor( aOrigin, aIsSelected ? COLOR4D( 0.90, 0.95, 1.00, 0.98 ) : COLOR4D( 0.62, 0.72, 0.84, 0.95 ),
                   aIsSelected ? 5.5 : 4.2 );
    drawEndAnchor( aEnd, aIsSelected ? COLOR4D( 0.82, 0.56, 1.00, 0.99 ) : COLOR4D( 0.76, 0.52, 0.99, 0.96 ),
                   aIsSelected ? 6.0 : 4.5 );

    if( len <= epsIU )
        return;

    // 3. High-Contrast Layered Pills (GL_LESS depth-safe: Fill @ +2.0, Border @ +1.0, Text @ +0.2)
    auto formatCleanVal = [&]( double aValIU ) -> wxString
    {
        if( EDA_UNIT_UTILS::IsImperialUnit( aUserUnits ) )
        {
            const double mil = EDA_UNIT_UTILS::UI::ToUserUnit( aIuScale, EDA_UNITS::MILS, aValIU );
            wxString s = wxString::Format( "%.2f", mil );
            while( s.Contains( '.' ) && s.EndsWith( '0' ) ) s.RemoveLast();
            if( s.EndsWith( '.' ) ) s.RemoveLast();
            return s + wxS( " mil" );
        }
        else
        {
            const double mm = EDA_UNIT_UTILS::UI::ToUserUnit( aIuScale, EDA_UNITS::MM, aValIU );
            wxString s = wxString::Format( "%.3f", mm );
            while( s.Contains( '.' ) && s.EndsWith( '0' ) ) s.RemoveLast();
            if( s.EndsWith( '.' ) ) s.RemoveLast();
            return s + wxS( " mm" );
        }
    };

    KIFONT::FONT* font = KIFONT::FONT::GetFont();
    TEXT_DIMS     dims = GetConstantGlyphHeight( gal, -1 );

    auto drawPill = [&]( const VECTOR2D& aCenter, const wxString& aText,
                         const COLOR4D& aAccentCol, const COLOR4D& aTextCol,
                         bool aFocused, BOX2I* aOutBox, bool* aOutHasBox )
    {
        TEXT_ATTRIBUTES attrs;
        const double    textScale = aFocused ? 1.0 : 0.88;
        attrs.m_Size        = VECTOR2I( KiROUND( dims.GlyphSize.x * textScale ),
                                        KiROUND( dims.GlyphSize.y * textScale ) );
        attrs.m_StrokeWidth = std::max<int>( 1, KiROUND( attrs.m_Size.y * ( aFocused ? 0.18 : 0.14 ) ) );
        attrs.m_Halign      = GR_TEXT_H_ALIGN_CENTER;
        attrs.m_Valign      = GR_TEXT_V_ALIGN_CENTER;
        attrs.m_Mirrored    = aView->IsMirroredX();

        const VECTOR2I ext = font->StringBoundaryLimits( aText, attrs.m_Size, attrs.m_StrokeWidth,
                                                         false, false, KIFONT::METRICS::Default() );
        const double padX  = ( aFocused ? 7.0 : 5.5 ) * invScale;
        const double padY  = ( aFocused ? 4.5 : 3.5 ) * invScale;
        const double halfW = ext.x * 0.5 + padX;
        const double halfH = ext.y * 0.5 + padY;

        const VECTOR2D tl( aCenter.x - halfW, aCenter.y - halfH );
        const VECTOR2D br( aCenter.x + halfW, aCenter.y + halfH );

        const double alphaMult = aFocused ? 1.0 : 0.52;
        const COLOR4D bgCol    = ( aIsSelected && aFocused )
                                         ? COLOR4D( 0.08, 0.16, 0.28, 0.96 )
                                         : COLOR4D( 0.06, 0.09, 0.14, 0.92 * alphaMult );
        const COLOR4D bdrCol   = ( aIsSelected && aFocused )
                                         ? COLOR4D( 1.00, 0.84, 0.22, 0.98 )
                                         : COLOR4D( aAccentCol.r, aAccentCol.g, aAccentCol.b, 0.94 * alphaMult );
        const COLOR4D txtCol( aTextCol.r, aTextCol.g, aTextCol.b, std::min( 1.0, aTextCol.a * ( aFocused ? 1.0 : 0.62 ) ) );

        // Fill strictly BEHIND border and text (baseDepth + 2.0 > +1.0 > +0.2)
        gal->SetLayerDepth( baseDepth + ( aFocused ? 2.0 : 2.6 ) );
        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( bgCol );
        gal->DrawRectangle( tl, br );

        // Crisp border
        gal->SetLayerDepth( baseDepth + ( aFocused ? 1.0 : 1.8 ) );
        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetLineWidth( ( aIsSelected && aFocused ? 2.0 : 1.2 ) * invScale );
        gal->SetStrokeColor( bdrCol );
        gal->DrawRectangle( tl, br );

        // Crisp text strictly IN FRONT of fill & border so GL_LESS never occludes it!
        gal->SetLayerDepth( baseDepth + ( aFocused ? 0.2 : 1.2 ) );
        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetStrokeColor( txtCol );
        font->Draw( gal, aText, aCenter, attrs, KIFONT::METRICS::Default() );

        if( aOutBox && aOutHasBox )
        {
            const double hitPad = 4.0 * invScale;
            *aOutBox = BOX2I( VECTOR2I( KiROUND( tl.x - hitPad ), KiROUND( tl.y - hitPad ) ),
                              VECTOR2I( KiROUND( ( halfW + hitPad ) * 2.0 ),
                                        KiROUND( ( halfH + hitPad ) * 2.0 ) ) );
            *aOutHasBox = true;
        }
    };

    const bool pureX = ( hasX && !hasY );
    const bool pureY = ( !hasX && hasY );

    // Horizontal X pill
    if( hasX || focusX )
    {
        VECTOR2D posX( ( aOrigin.x + corner.x ) * 0.5, corner.y );
        const double offY = 16.0 * invScale;
        if( pureX )
            posX.y -= offY;
        else
            posX.y += ( aEnd.y < corner.y ) ? offY : -offY;

        drawPill( posX, wxS( "X: " ) + formatCleanVal( dxAbs ),
                  COLOR4D( 0.22, 0.74, 0.97, 1.0 ), COLOR4D( 0.52, 0.86, 1.00, 1.0 ),
                  focusX,
                  aOutHitRec ? &aOutHitRec->xPillBox : nullptr,
                  aOutHitRec ? &aOutHitRec->hasXPill : nullptr );
    }

    // Vertical Y pill
    if( hasY || focusY )
    {
        VECTOR2D posY( corner.x, ( corner.y + aEnd.y ) * 0.5 );
        const double offX = 48.0 * invScale;
        if( pureY )
            posY.x += offX;
        else
            posY.x += ( aOrigin.x < corner.x ) ? offX : -offX;

        drawPill( posY, wxS( "Y: " ) + formatCleanVal( dyAbs ),
                  COLOR4D( 0.20, 0.83, 0.60, 1.0 ), COLOR4D( 0.48, 0.94, 0.74, 1.0 ),
                  focusY,
                  aOutHitRec ? &aOutHitRec->yPillBox : nullptr,
                  aOutHitRec ? &aOutHitRec->hasYPill : nullptr );
    }

    // Diagonal D pill (skip duplicate when purely horizontal/vertical AND mode is ALL)
    if( ( !pureX && !pureY ) || ( aMode == LIXTEEN_MEASURE_DISPLAY_MODE::DIAGONAL ) )
    {
        VECTOR2D posD = ( aOrigin + aEnd ) * 0.5;
        if( hasX && hasY )
        {
            // Offset slightly away from triangle interior so D never overlaps X or Y
            posD.x += ( aOrigin.x < corner.x ) ? ( -24.0 * invScale ) : ( 24.0 * invScale );
            posD.y += ( aEnd.y < corner.y ) ? ( -14.0 * invScale ) : ( 14.0 * invScale );
        }
        else if( pureX )
        {
            posD.y += 18.0 * invScale;
        }
        else if( pureY )
        {
            posD.x -= 48.0 * invScale;
        }

        drawPill( posD, wxS( "D: " ) + formatCleanVal( len ),
                  COLOR4D( 0.99, 0.76, 0.16, 1.0 ), COLOR4D( 1.00, 0.94, 0.58, 1.0 ),
                  focusD,
                  aOutHitRec ? &aOutHitRec->diagPillBox : nullptr,
                  aOutHitRec ? &aOutHitRec->hasDiagPill : nullptr );
    }
}


void RULER_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    KIGFX::GAL*      gal = aView->GetGAL();
    RENDER_SETTINGS* rs = aView->GetPainter()->GetSettings();
    bool             drawingDropShadows = ( aLayer == getShadowLayer( gal ) );

    GAL_SCOPED_ATTRS scopedAttrs( *gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
    gal->SetLayerDepth( gal->GetMinDepth() );

    if( m_adCleanStyle )
    {
        // Only draw crisp AD pills & Allegro snap reticle on the foreground pass (no muddy shadow pass!)
        if( drawingDropShadows )
            return;

        gal->ResetTextAttributes();
        gal->SetTextMirrored( false );

        auto& rt = LixteenGetMeasureRuntime();
        if( m_drawHistory )
        {
            for( auto& rec : rt.history )
            {
                DrawAdCleanMeasurement( aView, m_iuScale, m_userUnits,
                                        VECTOR2D( rec.startIU ), VECTOR2D( rec.endIU ),
                                        rec.displayMode, false, ( rt.selectedId == rec.id ), &rec );
            }
        }

        if( m_activeSegmentVisible )
        {
            const VECTOR2D origin = m_geomMgr.GetOrigin();
            const VECTOR2D end = m_geomMgr.GetEnd();
            if( origin != end )
            {
                DrawAdCleanMeasurement( aView, m_iuScale, m_userUnits,
                                        origin, end, rt.defaultDisplayMode, true, false, nullptr );
            }
        }

        if( rt.hoverSnapped )
        {
            gal->SetLayerDepth( gal->GetMinDepth() );
            drawSnapReticle( aView, VECTOR2D( rt.hoverSnapPosIU ), rt.hoverSnapKind );
        }
        return;
    }

    VECTOR2D origin = m_geomMgr.GetOrigin();
    VECTOR2D end = m_geomMgr.GetEnd();

    gal->SetIsStroke( true );
    gal->SetIsFill( false );
    gal->SetTextMirrored( false );

    if( m_color )
        gal->SetStrokeColor( *m_color );
    else
        gal->SetStrokeColor( rs->GetLayerColor( LAYER_AUX_ITEMS ) );

    if( drawingDropShadows )
        gal->SetStrokeColor( GetShadowColor( gal->GetStrokeColor() ) );

    gal->ResetTextAttributes();
    TEXT_DIMS textDims = GetConstantGlyphHeight( gal );

    // draw the main line from the origin to cursor
    gal->SetLineWidth( getTickLineWidth( textDims, drawingDropShadows ) );
    gal->DrawLine( origin, end );

    VECTOR2D rulerVec( end - origin );

    wxArrayString cursorStrings = GetDimensionStrings();

    // Choose a text quadrant that keeps the measurement text on-screen while avoiding
    // overlapping the ruler geometry.  Start with the preferred direction (away from the
    // origin) and fall back to other quadrants as needed to keep the label visible.
    int      prefX = rulerVec.y < 0.0 ? -1 : 1;
    int      prefY = rulerVec.x < 0.0 ? 1 : -1;

    double      scale = gal->GetWorldScale();

    TEXT_DIMS     dims = GetConstantGlyphHeight( gal );
    KIFONT::FONT* font = KIFONT::FONT::GetFont();
    double        width = 0.0;

    for( const wxString& s : cursorStrings )
    {
        VECTOR2I extents = font->StringBoundaryLimits( s, dims.GlyphSize, dims.StrokeWidth, false, false,
                                                       KIFONT::METRICS::Default() );
        width = std::max( width, (double) extents.x );
    }

    double height = dims.LinePitch * cursorStrings.size();

    // Convert to screen coordinates for visibility checks
    VECTOR2D cursorScreen = gal->ToScreen( end );
    VECTOR2I screenSize = gal->GetScreenPixelSize();
    double   offsetX = 15.0;                   // same as DrawTextNextToCursor()
    double   offsetY = dims.LinePitch * scale; // vertical spacing from cursor

    auto fits =
            [&]( int sx, int sy )
            {
                double left, right, top, bottom;
                double xStart = cursorScreen.x + ( sx < 0 ? offsetX : -offsetX );

                if( sx < 0 )
                {
                    left = xStart;
                    right = left + width * scale;
                }
                else
                {
                    right = xStart;
                    left = right - width * scale;
                }

                if( sy > 0 ) // above cursor
                {
                    bottom = cursorScreen.y - offsetY;
                    top = bottom - height * scale;
                }
                else // below cursor
                {
                    top = cursorScreen.y + offsetY;
                    bottom = top + height * scale;
                }

                return left >= 0 && right <= screenSize.x && top >= 0 && bottom <= screenSize.y;
            };

    std::vector<VECTOR2I> candidates = { { prefX, prefY }, { -prefX, prefY },
                                         { prefX, -prefY }, { -prefX, -prefY } };

    VECTOR2I  chosen = candidates[0];
    double    bestDot = -1.0;

    for( const VECTOR2I& c : candidates )
    {
        double dot = c.x * prefX + c.y * prefY;

        if( dot >= 0 && fits( c.x, c.y ) )
        {
            if( dot > bestDot )
            {
                bestDot = dot;
                chosen = c;
            }
        }
    }

    VECTOR2D quadrant( chosen.x, chosen.y );
    DrawTextNextToCursor( aView, end, quadrant, cursorStrings, drawingDropShadows );

    // basic tick size
    double minorTickLen = 5.0 / gal->GetWorldScale();
    double majorTickLen = minorTickLen * majorTickLengthFactor;

    minorTickLen = std::min( minorTickLen, (double) INT_MAX / 2.0 );
    majorTickLen = std::min( majorTickLen, (double) INT_MAX / 2.0 );

    if( m_showTicks )
    {
        drawTicksAlongLine( aView, origin, rulerVec, minorTickLen, m_iuScale, m_userUnits, drawingDropShadows );
        drawBacksideTicks( aView, origin, rulerVec, majorTickLen, 2, drawingDropShadows );
    }

    if( m_showEndArrowHead )
    {
        const EDA_ANGLE arrowAngle{ 30.0 };
        VECTOR2D        arrowHead = rulerVec;
        RotatePoint( arrowHead, arrowAngle );
        arrowHead = arrowHead.Resize( majorTickLen );

        gal->DrawLine( end, end - arrowHead );

        arrowHead = rulerVec;
        RotatePoint( arrowHead, -arrowAngle );
        arrowHead = arrowHead.Resize( majorTickLen );

        gal->DrawLine( end, end - arrowHead );
    }
    else
    {
        // draw the back of the origin "crosshair"
        gal->DrawLine( origin, origin + rulerVec.Resize( -minorTickLen * midTickLengthFactor ) );
    }
}


wxArrayString RULER_ITEM::GetDimensionStrings() const
{
    const VECTOR2D rulerVec = m_geomMgr.GetEnd() - m_geomMgr.GetOrigin();
    VECTOR2D       temp = rulerVec;

    if( m_flipX )
        temp.x = -temp.x;

    if( m_flipY )
        temp.y = -temp.y;

    wxArrayString cursorStrings;

    auto formatDualDim = [&]( const wxString& aPrefix, double aVal ) -> wxString
    {
        if( m_userUnits == EDA_UNITS::MM )
        {
            const double mm  = EDA_UNIT_UTILS::UI::ToUserUnit( m_iuScale, EDA_UNITS::MM, aVal );
            const double mil = EDA_UNIT_UTILS::UI::ToUserUnit( m_iuScale, EDA_UNITS::MILS, aVal );
            return wxString::Format( "%s: %.3f mm (%.1f mil)", aPrefix, mm, mil );
        }
        if( m_userUnits == EDA_UNITS::MILS || m_userUnits == EDA_UNITS::INCH )
        {
            const double mm  = EDA_UNIT_UTILS::UI::ToUserUnit( m_iuScale, EDA_UNITS::MM, aVal );
            const double mil = EDA_UNIT_UTILS::UI::ToUserUnit( m_iuScale, EDA_UNITS::MILS, aVal );
            return wxString::Format( "%s: %.1f mil (%.3f mm)", aPrefix, mil, mm );
        }
        return DimensionLabel( aPrefix, aVal, m_iuScale, m_userUnits );
    };

    cursorStrings.push_back( formatDualDim( "x", temp.x ) );
    cursorStrings.push_back( formatDualDim( "y", temp.y ) );

    cursorStrings.push_back( formatDualDim( "r", rulerVec.EuclideanNorm() ) );

    EDA_ANGLE angle = -EDA_ANGLE( rulerVec );
    cursorStrings.push_back( DimensionLabel( wxString::FromUTF8( "θ" ), angle.AsDegrees(), m_iuScale,
                                             EDA_UNITS::DEGREES ) );
    return cursorStrings;
}
