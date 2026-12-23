#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::fab
{

struct Point2DMm
{
    double x = 0.0;
    double y = 0.0;
};

struct SmdPadGeomMm
{
    double      center_x_mm  = 0.0;
    double      center_y_mm  = 0.0;
    double      size_x_mm    = 0.0;
    double      size_y_mm    = 0.0;
    double      rotation_deg = 0.0;
    bool        is_smd       = true;
    bool        is_npth_mech = false;
    std::string pin_number;
};

struct JlcpcbRotationLookupResult
{
    double           offset_deg     = 0.0;
    bool             matched_family = false;
    std::string_view family_tag;
};

/// Normalizes any angle in degrees into [0.0, 360.0), snapping near-zero / near-360 residuals to 0.0.
double NormalizeSmtAngle360(double aAngleDeg) noexcept;

/// Looks up the IPC-7351B (KiCad / Lixteen LX_FP_*) -> JLCPCB EIA-481 SMT carrier-tape 0-deg Pin-1 offset.
JlcpcbRotationLookupResult LookupJlcpcbPackageRotationOffset(
    std::string_view aFootprintName,
    std::string_view aLcsc = {}) noexcept;

/// Computes the final JLCPCB CPL Rotation angle in [0.0, 360.0), combining:
/// 1) KiCad 10 B.Cu bottom-layer X-mirror rotation transform (`180.0 - aKicadRotationDeg` on bottom side), and
/// 2) Package-family Pin-1 tape-pocket zero-orientation offset (`LookupJlcpcbPackageRotationOffset`).
double ComputeJlcpcbCplRotationDeg(
    std::string_view aFootprintName,
    std::string_view aLcsc,
    double           aKicadRotationDeg,
    bool             aIsBottomLayer) noexcept;

/// Computes the true pick-and-place nozzle center of numbered SMD pads (excluding NPTH / unnumbered mechanical
/// mounting pads) using the rotated pad envelope bounding-box midpoint so connectors & asymmetric packages
/// output geometric body pick center instead of Pin-1 anchor.
Point2DMm ComputeSmdPadCentroidMm(
    const std::vector<SmdPadGeomMm>& aPads,
    Point2DMm                        aFallbackAnchor) noexcept;

// ---- Panelization Mouse-Bite Edge.Cuts Tab-Bridge Geometry ----

struct PanelOutlineSegmentMm
{
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 0.0;
};

struct PanelMouseBiteBridgeMm
{
    double center_x_mm       = 0.0;
    double center_y_mm       = 0.0;
    double tab_width_mm      = 3.0;   ///< Uncut FR-4 breakaway tab width along board edge
    double bridge_length_mm  = 2.0;   ///< Gap span between adjacent sub-board edges
    bool   horizontal_bridge = true;  ///< true: spans X gap between vertical board edges; false: spans Y gap between horizontal board edges
};

struct SplitPanelOutlineResult
{
    std::vector<PanelOutlineSegmentMm> trimmed_board_segments;
    std::vector<PanelOutlineSegmentMm> bridge_sidewall_segments;
    int                                opened_gap_count = 0;
};

/// Splits sub-board Edge.Cuts line segments across Mouse-Bite breakaway tab openings and emits
/// connecting side-wall Edge.Cuts segments across the inter-board routing channel so CNC milling
/// routes around the stamp-hole bridges instead of severing sub-boards completely.
SplitPanelOutlineResult SplitPanelOutlineForMouseBiteTabs(
    const std::vector<PanelOutlineSegmentMm>& aSubBoardSegments,
    const std::vector<PanelMouseBiteBridgeMm>& aBridges,
    double                                     aEdgeAlignTolMm = 0.12);

}  // namespace lixteen::fab
