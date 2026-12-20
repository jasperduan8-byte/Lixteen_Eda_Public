#pragma once

#include "lixteen/pcb/copper_edit_ops.h"

#include <functional>
#include <vector>

namespace lixteen::pcb
{

struct ViaStitchAreaParams
{
    double min_x_mm      = 0.0;
    double min_y_mm      = 0.0;
    double max_x_mm      = 50.0;
    double max_y_mm      = 30.0;
    double pitch_x_mm    = 3.0;
    double pitch_y_mm    = 3.0;
    bool   staggered     = true;
    double edge_inset_mm = 1.0;
};

enum class ViaShieldSideMode
{
    BothSides = 0,
    LeftOnly,
    RightOnly
};

struct ViaShieldFenceParams
{
    double            offset_mm         = 1.0;  // center-to-center distance from trace centerline
    double            pitch_mm          = 2.0;  // spacing along trace
    ViaShieldSideMode side_mode         = ViaShieldSideMode::BothSides;
    bool              stagger_opposite  = true; // offset right side by pitch/2 for tighter RF shielding
    double            min_via_spacing_mm = 0.65;
};

using PointPredicateFn = std::function<bool(double xMm, double yMm)>;

// Generate DRC-safe staggered/orthogonal stitching via coordinates inside a bounding box/polygon.
// `aCanPlace` returns true iff `(xMm, yMm)` is inside target copper/board and clears all obstacles.
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> PlanAreaViaStitching(const ViaStitchAreaParams& aParams,
                                                               const PointPredicateFn&    aCanPlace);

// Generate shielding/fence via coordinates along one or more trace polylines or board edges.
LIXTEEN_PCB_OPS_API std::vector<Point2Mm> PlanViaShieldingFence(const std::vector<std::vector<Point2Mm>>& aPolylines,
                                                                const ViaShieldFenceParams&               aParams,
                                                                const PointPredicateFn&                   aCanPlace);

}  // namespace lixteen::pcb
