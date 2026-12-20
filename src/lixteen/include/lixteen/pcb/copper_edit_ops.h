#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_PCB_OPS_API
#else
#include <kicommon.h>
#define LIXTEEN_PCB_OPS_API KICOMMON_API
#endif

#include <utility>
#include <vector>

namespace lixteen::pcb
{

struct Point2Mm
{
    double x = 0.0;
    double y = 0.0;
};

enum class OutlineCornerStyle
{
    Square = 0,
    Fillet,
    Chamfer45,
    ChamferAsym
};

struct BoundaryReshapeResult
{
    bool                  ok = false;
    std::vector<Point2Mm> polygon;
    bool                  is_extension = false; // true = area grew, false = area trimmed
};

// Signed area of a simple polygon (mm^2). Positive = CCW in standard Cartesian.
LIXTEEN_PCB_OPS_API double ComputePolygonSignedAreaMm2(const std::vector<Point2Mm>& aPoly);

// Allegro-style Shape -> Edit Boundary:
// Given a closed boundary polygon `aPoly` and a user-drawn polyline `aDetour` whose first and
// last vertices lie on/near `aPoly`, projects endpoints onto `aPoly` and replaces the shorter
// perimeter arc between them with `aDetour`, seamlessly performing EITHER outward extension OR
// inward trimming in one unified geometric rule.
LIXTEEN_PCB_OPS_API BoundaryReshapeResult ReshapePolygonByBoundaryDetour(const std::vector<Point2Mm>& aPoly,
                                                                         const std::vector<Point2Mm>& aDetour,
                                                                         double                       aEndpointSnapTolMm = 3.0);

// AD-style Slice Polygon Pour:
// Thickens an open polyline `aCutLine` into a closed ribbon polygon of width `aGapMm`
// (extended by `aEndExtendMm` at both ends) ready for SHAPE_POLY_SET::BooleanSubtract.
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> BuildSliceCutRibbon(const std::vector<Point2Mm>& aCutLine,
                                                              double                       aGapMm       = 0.40,
                                                              double                       aEndExtendMm = 1.00);

// Parametric rectangular board outline with Square / Fillet / 45-deg Chamfer / Asymmetric Dx x Dy Chamfer.
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> GenerateParametricBoardOutline(double             aCenterXMm,
                                                                         double             aCenterYMm,
                                                                         double             aWidthMm,
                                                                         double             aHeightMm,
                                                                         OutlineCornerStyle aCornerStyle,
                                                                         double             aRadiusOrDxMm,
                                                                         double             aDyMm         = 0.0,
                                                                         int                aArcSegments  = 12);

// Non-destructive chamfer / fillet applied to all corners (or selected corner indices) of a closed polygon.
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> ApplyCornerChamferOrFillet(const std::vector<Point2Mm>& aPoly,
                                                                     OutlineCornerStyle           aStyle,
                                                                     double                       aRadiusOrDxMm,
                                                                     double                       aDyMm         = 0.0,
                                                                     int                          aArcSegments  = 8);

// Generate closed stadium/oblong milled slot outline on Edge.Cuts (exact 2 lines + 2 semicircles).
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> GenerateMilledSlotOutline(double aCenterXMm,
                                                                    double aCenterYMm,
                                                                    double aLengthMm,
                                                                    double aWidthMm,
                                                                    double aAngleDeg     = 0.0,
                                                                    int    aArcSegments  = 16);

}  // namespace lixteen::pcb
