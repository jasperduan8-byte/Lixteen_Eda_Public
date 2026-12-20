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

#ifndef PREVIEW_ITEMS_RULER_ITEM_H
#define PREVIEW_ITEMS_RULER_ITEM_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <kicommon.h>
#include <eda_item.h>
#include <eda_units.h>
#include <gal/color4d.h>
#include <kiid.h>
#include <math/box2.h>
#include <preview_items/two_point_geom_manager.h>

enum class LIXTEEN_MEASURE_DISPLAY_MODE : int
{
    ALL          = 0,
    DIAGONAL     = 1,
    HORIZONTAL_X = 2,
    VERTICAL_Y   = 3,
};

enum class LIXTEEN_MEASURE_ANCHOR_KIND : int
{
    FREE                  = 0,
    PAD                   = 1,
    FOOTPRINT_ORIGIN      = 2,
    FOOTPRINT_GEOM_CENTER = 3,
    VIA                   = 4,
    TRACK_START           = 5,
    TRACK_END             = 6,
    TRACK_MID             = 7,
    ARC_START             = 8,
    ARC_END               = 9,
    ARC_MID               = 10,
    ARC_CENTER            = 11,
    SHAPE_PT              = 12,
};

struct LIXTEEN_MEASURE_ANCHOR
{
    LIXTEEN_MEASURE_ANCHOR_KIND kind = LIXTEEN_MEASURE_ANCHOR_KIND::FREE;
    KIID                        itemUuid{ niluuid };
    int                         subIndex = 0;
    std::string                 targetDisplayName;
};

struct LIXTEEN_MEASURE_SNAP_OPTIONS
{
    bool padCenter   = true;
    bool viaCenter   = true;
    bool fpCenter    = true;
    bool vertex      = true;
    bool midpoint    = true;
    bool arcCenter   = true;
    bool grid        = true;
    bool keepHistory = true;
};

struct LIXTEEN_MEASURE_RECORD
{
    uint64_t                     id          = 0;
    LIXTEEN_MEASURE_DISPLAY_MODE displayMode = LIXTEEN_MEASURE_DISPLAY_MODE::ALL;
    VECTOR2I                     startIU     = { 0, 0 };
    VECTOR2I                     endIU       = { 0, 0 };
    double                       x1Mm        = 0.0;
    double                       y1Mm        = 0.0;
    double                       x2Mm        = 0.0;
    double                       y2Mm        = 0.0;
    double                       dxMm        = 0.0;
    double                       dyMm        = 0.0;
    double                       distMm      = 0.0;
    double                       angleDeg    = 0.0;
    std::string                  startSnapLabel;
    std::string                  endSnapLabel;
    LIXTEEN_MEASURE_ANCHOR       startAnchor;
    LIXTEEN_MEASURE_ANCHOR       endAnchor;

    // World-space pill hit-boxes populated during GAL rendering for pixel-exact click/dblclick
    BOX2I                        diagPillBox;
    BOX2I                        xPillBox;
    BOX2I                        yPillBox;
    bool                         hasDiagPill = false;
    bool                         hasXPill    = false;
    bool                         hasYPill    = false;
};

struct LIXTEEN_MEASURE_RUNTIME
{
    bool                                active             = false;
    bool                                measuring          = false;
    bool                                hasValue           = false;
    std::string                         editor;
    LIXTEEN_MEASURE_DISPLAY_MODE        defaultDisplayMode = LIXTEEN_MEASURE_DISPLAY_MODE::ALL;
    uint64_t                            selectedId         = 0;
    uint64_t                            nextRecordId       = 1;
    LIXTEEN_MEASURE_SNAP_OPTIONS        snap;
    LIXTEEN_MEASURE_RECORD              current;
    std::string                         hoverSnapLabel;
    std::string                         hoverSnapKind;
    bool                                hoverSnapped       = false;
    VECTOR2I                            hoverSnapPosIU     = { 0, 0 };
    std::vector<LIXTEEN_MEASURE_RECORD> history;
    uint64_t                            clearNonce         = 0;
    uint64_t                            version            = 0;
    uint64_t                            syncedSnapVersion  = 0;
};

LIXTEEN_MEASURE_RUNTIME& LixteenGetMeasureRuntime();
void LixteenSyncMeasureSnapFromGlobal();
void LixteenSyncMeasureSnapIfStale();
void LixteenSyncGlobalFromMeasureSnap();
void LixteenRequestClearMeasurements();
bool LixteenDeleteMeasurement( uint64_t aId );
bool LixteenSelectMeasurement( uint64_t aId );
LIXTEEN_MEASURE_DISPLAY_MODE LixteenCycleMeasurementDisplayMode( uint64_t aTargetId = 0 );
void LixteenSetMeasurementDisplayMode( LIXTEEN_MEASURE_DISPLAY_MODE aMode, uint64_t aTargetId = 0 );
bool LixteenHitTestMeasurement( const VECTOR2I& aWorldPos, int aLineTolIU,
                                uint64_t& aOutId, std::string& aOutAxis,
                                bool aPillsOnly = false );
std::string LixteenMeasureModeToString( LIXTEEN_MEASURE_DISPLAY_MODE aMode );
LIXTEEN_MEASURE_DISPLAY_MODE LixteenMeasureModeFromString( const std::string& aModeStr );

namespace KIGFX
{
class GAL;

namespace PREVIEW
{
class TWO_POINT_GEOMETRY_MANAGER;

/**
 * A drawn ruler item for showing the distance between two points.
 */
class RULER_ITEM : public EDA_ITEM
{
public:
    RULER_ITEM( const TWO_POINT_GEOMETRY_MANAGER& m_geomMgr, const EDA_IU_SCALE& aIuScale,
                EDA_UNITS userUnits, bool aFlipX, bool aFlipY );

    ///< @copydoc EDA_ITEM::ViewBBox()
    const BOX2I ViewBBox() const override;

    ///< @copydoc EDA_ITEM::ViewGetLayers()
    std::vector<int> ViewGetLayers() const override;

    ///< @copydoc EDA_ITEM::ViewDraw();
    void ViewDraw( int aLayer, KIGFX::VIEW* aView ) const override final;

    void SetColor( const COLOR4D& aColor ) { m_color = aColor; }

    void SetShowTicks( bool aShow ) { m_showTicks = aShow; }

    void SetShowEndArrowHead( bool aShow ) { m_showEndArrowHead = aShow; }

    void SetAdCleanStyle( bool aEnable ) { m_adCleanStyle = aEnable; }

    void SetActiveSegmentVisible( bool aVisible ) { m_activeSegmentVisible = aVisible; }

    void SetDrawHistory( bool aDraw ) { m_drawHistory = aDraw; }

    static void DrawAdCleanMeasurement( KIGFX::VIEW* aView, const EDA_IU_SCALE& aIuScale,
                                        EDA_UNITS aUserUnits, const VECTOR2D& aOrigin,
                                        const VECTOR2D& aEnd, LIXTEEN_MEASURE_DISPLAY_MODE aMode,
                                        bool aIsLive, bool aIsSelected,
                                        LIXTEEN_MEASURE_RECORD* aOutHitRec = nullptr );

    /**
     * Get the strings for the dimensions of the ruler.
     */
    wxArrayString GetDimensionStrings() const;

#if defined(DEBUG)
    void Show( int x, std::ostream& st ) const override
    {
    }
#endif

    /**
     * Get class name.
     *
     * @return  string "RULER_ITEM".
     */
    wxString GetClass() const override
    {
        return wxT( "RULER_ITEM" );
    }

    /**
     * Switch the ruler units.
     *
     * @param aUnits is the new unit system the ruler should use.
     */
    void SwitchUnits( EDA_UNITS aUnits ) { m_userUnits = aUnits; }

    void UpdateDir( bool aFlipX, bool aFlipY )
    {
        m_flipX = aFlipX;
        m_flipY = aFlipY;
    }

private:
    void drawSnapReticle( KIGFX::VIEW* aView, const VECTOR2D& aPos, const std::string& aKind ) const;

    const TWO_POINT_GEOMETRY_MANAGER& m_geomMgr;
    EDA_UNITS                         m_userUnits;
    const EDA_IU_SCALE&               m_iuScale;
    bool                              m_flipX;
    bool                              m_flipY;
    std::optional<COLOR4D>            m_color;
    bool                              m_showTicks = true;
    bool                              m_showEndArrowHead = false;
    bool                              m_adCleanStyle = false;
    bool                              m_activeSegmentVisible = true;
    bool                              m_drawHistory = true;
};

} // PREVIEW
} // KIGFX

#endif // PREVIEW_ITEMS_RULER_ITEM_H
