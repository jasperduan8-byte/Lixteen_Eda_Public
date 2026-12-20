#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::cad
{

// ============================================================================
// 1. Schematic Grid-Snapped Alignment & Equal-Spacing Distribution
// ============================================================================
enum class SchAlignMode : int
{
    AlignLeft = 0,
    AlignRight,
    AlignTop,
    AlignBottom,
    AlignCenterX,
    AlignCenterY,
    DistributeHorizontally,
    DistributeVertically
};

struct SchAlignItemInput
{
    std::string id;
    double      anchor_x_mm = 0.0;
    double      anchor_y_mm = 0.0;
    double      min_x_mm    = 0.0;
    double      min_y_mm    = 0.0;
    double      max_x_mm    = 0.0;
    double      max_y_mm    = 0.0;
    bool        locked      = false;
    bool        snap_to_grid = true;
};

struct SchAlignItemDelta
{
    std::string id;
    double      dx_mm = 0.0;
    double      dy_mm = 0.0;
    bool        moved = false;
};

struct SchAlignResult
{
    bool                           ok          = false;
    int                            moved_count = 0;
    double                         span_mm     = 0.0;
    double                         step_mm     = 0.0;
    std::vector<SchAlignItemDelta> deltas;
    std::string                    summary;
};

/// Computes grid-snapped (default 1.27 mm / 50 mil) alignment or equal-spacing
/// distribution deltas for schematic symbols, labels, and texts.
SchAlignResult ComputeSchematicAlignAndDistribute(
    const std::vector<SchAlignItemInput>& aItems,
    SchAlignMode                          aMode,
    double                                aGridStepMm       = 1.27,
    bool                                  aPreferEqualGap   = false,
    double                                aMinPairSpacingMm = 5.08);

// ============================================================================
// 2. Cursor-Directed Sequential Bus / Pin-Header Wire Stubs & Auto-Labels
// ============================================================================
enum class PinFanoutSideFilter : int
{
    AutoAllOutward = 0,
    CursorDominantSide,
    LeftOnly,
    RightOnly,
    TopOnly,
    BottomOnly
};

struct SchPinEndpointInput
{
    std::string pin_number;
    std::string pin_name;
    double      tip_x_mm          = 0.0;
    double      tip_y_mm          = 0.0;
    double      root_x_mm         = 0.0;
    double      root_y_mm         = 0.0;
    bool        is_power          = false;
    bool        is_no_connect     = false;
    bool        already_connected = false;
};

struct SequentialPinFanoutOptions
{
    /// Pattern examples:
    ///   "" or "AUTO"  -> derive clean net names from pin names (fallback NET1..NETn)
    ///   "D0..D7"      -> D0, D1, ..., D7
    ///   "PA{0..15}"   -> PA0, PA1, ..., PA15
    ///   "CH1"         -> CH1, CH2, CH3, ...
    ///   "SPI1_"       -> SPI1_0, SPI1_1, ...
    std::string         label_pattern            = "AUTO";
    PinFanoutSideFilter side_filter              = PinFanoutSideFilter::AutoAllOutward;
    double              symbol_center_x_mm       = 0.0;
    double              symbol_center_y_mm       = 0.0;
    double              cursor_x_mm              = 0.0;
    double              cursor_y_mm              = 0.0;
    double              stub_length_mm           = 5.08;   ///< 200 mil standard stub
    double              grid_step_mm             = 1.27;   ///< 50 mil electrical grid
    bool                skip_power_pins          = true;
    bool                skip_nc_pins             = true;
    bool                skip_already_connected   = true;
    bool                draw_bus_spine           = false;
};

struct PlannedPinStubLabel
{
    std::string pin_number;
    std::string pin_name;
    std::string net_label;
    std::string side;          ///< "left" | "right" | "top" | "bottom"
    double      x0_mm      = 0.0;
    double      y0_mm      = 0.0;
    double      x1_mm      = 0.0;
    double      y1_mm      = 0.0;
    double      label_x_mm = 0.0;
    double      label_y_mm = 0.0;
    int         label_rot_deg = 0;  ///< 0 for horizontal wires, 90 for vertical wires
    int         label_justify = 0;  ///< -1 left, 0 center, +1 right
    bool        has_bus_entry = false;
    double      bus_entry_x0_mm = 0.0;
    double      bus_entry_y0_mm = 0.0;
    double      bus_entry_x1_mm = 0.0;
    double      bus_entry_y1_mm = 0.0;
};

struct PlannedBusSpine
{
    std::string side;
    std::string bus_label;
    double      x0_mm = 0.0;
    double      y0_mm = 0.0;
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
};

struct SequentialPinFanoutPlan
{
    bool                             ok = false;
    std::vector<PlannedPinStubLabel> stubs;
    std::vector<PlannedBusSpine>     bus_spines;
    int                              skipped_power_or_nc = 0;
    int                              skipped_connected   = 0;
    std::string                      resolved_side_label;
    std::string                      summary;
};

/// Expands a sequential label pattern ("D0..D7", "PA{0..15}", "CH1", "AUTO")
/// into count net labels.
std::vector<std::string> ExpandSequentialLabelPattern(
    std::string_view                aPattern,
    const std::vector<std::string>& aPinNames,
    std::size_t                     aCount);

/// Plans grid-snapped outward wire stubs, above-wire net labels, and optional
/// bus spines in natural geometric order.
SequentialPinFanoutPlan PlanSequentialPinFanoutLabels(
    const std::vector<SchPinEndpointInput>& aPins,
    const SequentialPinFanoutOptions&       aOpts);

// ============================================================================
// 3. PCB BGA / QFN / LQFP Escape Fanout + Power/GND Local Via Planner
// ============================================================================
struct FanoutPadInput
{
    std::string pad_number;
    int         net_code        = 0;
    std::string net_name;
    double      x_mm            = 0.0;
    double      y_mm            = 0.0;
    double      w_mm            = 0.50;
    double      h_mm            = 0.50;
    bool        is_smd          = true;
    bool        is_thermal_ep   = false;
    bool        is_power_or_gnd = false;
    bool        already_routed  = false;
};

struct FanoutObstacleCircle
{
    int    net_code  = 0;
    double x_mm      = 0.0;
    double y_mm      = 0.0;
    double radius_mm = 0.25;
};

struct FanoutRules
{
    double track_width_mm       = 0.15;
    double power_track_width_mm = 0.30;
    double via_size_mm          = 0.45;
    double via_drill_mm         = 0.20;
    double clearance_mm         = 0.12;
    double signal_stub_min_mm   = 0.85;
    double power_stub_len_mm    = 0.65;
    bool   place_signal_vias    = true;
    bool   place_power_gnd_vias = true;
    bool   stitch_thermal_ep    = true;
    bool   outer_bga_place_vias = false;
};

struct FanoutFootprintInput
{
    std::string                       ref;
    std::string                       footprint_name;
    bool                              on_bottom_layer = false;
    double                            center_x_mm     = 0.0;
    double                            center_y_mm     = 0.0;
    double                            body_min_x_mm   = 0.0;
    double                            body_min_y_mm   = 0.0;
    double                            body_max_x_mm   = 0.0;
    double                            body_max_y_mm   = 0.0;
    std::vector<FanoutPadInput>       pads;
    std::vector<FanoutObstacleCircle> existing_obstacles;
};

struct PlannedFanoutTrack
{
    int         net_code        = 0;
    std::string net_name;
    std::string pad_number;
    bool        on_bottom_layer = false;
    double      x0_mm           = 0.0;
    double      y0_mm           = 0.0;
    double      x1_mm           = 0.0;
    double      y1_mm           = 0.0;
    double      width_mm        = 0.15;
    bool        is_power_or_gnd = false;
};

struct PlannedFanoutVia
{
    int         net_code        = 0;
    std::string net_name;
    std::string pad_number;
    double      x_mm            = 0.0;
    double      y_mm            = 0.0;
    double      size_mm         = 0.45;
    double      drill_mm        = 0.20;
    bool        is_power_or_gnd = false;
    bool        is_thermal_ep   = false;
};

struct FootprintFanoutPlan
{
    bool                            ok = false;
    std::string                     detected_archetype;  ///< "BGA" | "QFN" | "QFP_SOP" | "GENERIC"
    double                          detected_pitch_mm = 0.0;
    std::vector<PlannedFanoutTrack> tracks;
    std::vector<PlannedFanoutVia>   vias;
    int                             fanned_signal_pads = 0;
    int                             fanned_power_pads  = 0;
    int                             ep_thermal_vias    = 0;
    int                             skipped_already_routed = 0;
    int                             skipped_drc_blocked    = 0;
    std::vector<std::string>        diagnostics;
    std::string                     summary;
};

/// Returns true if a net name represents a power rail or ground plane.
bool IsPowerOrGroundNetName(std::string_view aNetName);

/// Plans DRC-safe BGA quadrant dog-bone escape, QFN/QFP outward escape,
/// wider local Power/GND vias, and thermal EP stitching vias.
FootprintFanoutPlan PlanFootprintEscapeFanout(
    const FanoutFootprintInput& aFootprint,
    const FanoutRules&          aRules);

// ============================================================================
// 4. Differential-Pair & Length-Tuning Live Floating HUD Bubble (mm / mil / ps)
// ============================================================================
enum class TuningHudMode : int
{
    SingleLength = 0,
    DiffPairLength,
    DiffPairSkew,
    DiffPairLiveRouting
};

enum class TuningHudStatus : int
{
    Matched = 0,
    TooShort,
    TooLong,
    SkewWarning,
    InfoOnly
};

struct DiffPairTuningHudInput
{
    TuningHudMode mode             = TuningHudMode::DiffPairLength;
    std::string   net_label;
    double        current_len_mm   = 0.0;
    bool          has_target_range = false;
    double        target_min_mm    = 0.0;
    double        target_max_mm    = 0.0;
    bool          has_skew         = false;
    double        skew_mm          = 0.0;     ///< Signed L_P - L_N (mm)
    double        max_skew_tol_mm  = 0.127;   ///< Default 5 mil intra-pair tolerance
    double        delay_ps_per_mm  = 6.10;    ///< Real physical stackup delay (ps/mm)
    std::string   layer_name;
};

struct DiffPairTuningHudMetrics
{
    TuningHudStatus status            = TuningHudStatus::InfoOnly;
    double          current_mm        = 0.0;
    double          current_mil       = 0.0;
    double          current_ps        = 0.0;
    bool            has_target        = false;
    double          target_nom_mm     = 0.0;
    double          target_nom_mil    = 0.0;
    double          target_nom_ps     = 0.0;
    double          target_tol_mm     = 0.0;
    double          delta_mm          = 0.0;  ///< current - target_nom
    double          delta_mil         = 0.0;
    double          delta_ps          = 0.0;
    bool            has_skew          = false;
    double          skew_mm           = 0.0;
    double          skew_mil          = 0.0;
    double          skew_ps           = 0.0;
    double          progress_0_to_1   = 0.5;
    std::string     status_badge;
    std::string     headline;
    std::string     length_line;
    std::string     skew_delay_line;
};

DiffPairTuningHudMetrics ComputeDiffPairTuningHudMetrics(
    const DiffPairTuningHudInput& aInput);

// ============================================================================
// 5. Non-Orthogonal Board Outline DXF Contour Chaining & Origin Alignment
// ============================================================================
enum class OutlinePrimitiveKind : int
{
    Line = 0,
    Arc,
    Circle
};

struct OutlinePrimitive2D
{
    OutlinePrimitiveKind kind     = OutlinePrimitiveKind::Line;
    double               x0_mm    = 0.0;
    double               y0_mm    = 0.0;
    double               xm_mm    = 0.0;  ///< Arc midpoint (or Circle center X)
    double               ym_mm    = 0.0;  ///< Arc midpoint (or Circle center Y)
    double               x1_mm    = 0.0;
    double               y1_mm    = 0.0;
    double               radius_mm = 0.0; ///< Circle radius
};

enum class OutlineOriginAnchor : int
{
    BottomLeft = 0,          ///< (min_x, max_y) in KiCad PCB +Y-down screen coords
    TopLeft,                 ///< (min_x, min_y)
    GeometricCenter,         ///< ((min_x+max_x)/2, (min_y+max_y)/2)
    FirstMountingHoleCenter, ///< Center of first circular cutout/hole in outline
    CustomCoordinate         ///< User-specified target (custom_x_mm, custom_y_mm)
};

struct OutlineLoopSummary
{
    bool        is_closed        = false;
    bool        is_outer_contour = false;
    int         primitive_count  = 0;
    double      min_x_mm         = 0.0;
    double      min_y_mm         = 0.0;
    double      max_x_mm         = 0.0;
    double      max_y_mm         = 0.0;
    double      perimeter_mm     = 0.0;
    double      signed_area_mm2  = 0.0;
    double      max_gap_mm       = 0.0;
};

struct BoardOutlineChainAndOriginResult
{
    bool                            ok                  = false;
    bool                            has_closed_outer    = false;
    bool                            has_non_orthogonal  = false;
    int                             total_primitives    = 0;
    int                             closed_loop_count   = 0;
    int                             open_chain_count    = 0;
    int                             mounting_hole_count = 0;
    double                          min_x_mm            = 0.0;
    double                          min_y_mm            = 0.0;
    double                          max_x_mm            = 0.0;
    double                          max_y_mm            = 0.0;
    double                          width_mm            = 0.0;
    double                          height_mm           = 0.0;
    double                          anchor_x_mm         = 0.0;
    double                          anchor_y_mm         = 0.0;
    double                          translate_dx_mm     = 0.0;
    double                          translate_dy_mm     = 0.0;
    std::vector<OutlineLoopSummary> loops;
    std::vector<std::pair<double, double>> hole_centers_mm;
    std::vector<std::string>        diagnostics;
    std::string                     summary;
};

/// Chains unordered non-orthogonal lines/arcs/circles into closed loops,
/// detects open gaps and interior cutouts/holes, and calculates precision origin
/// coordinates & translation offsets.
BoardOutlineChainAndOriginResult ChainAndAlignBoardOutline(
    const std::vector<OutlinePrimitive2D>& aPrimitives,
    OutlineOriginAnchor                    aAnchor,
    double                                 aTargetOriginXMm = 0.0,
    double                                 aTargetOriginYMm = 0.0,
    double                                 aSnapTolMm       = 0.05);

// ============================================================================
// 6. Core Workflow Reachability & Click-Count Audit
// ============================================================================
struct WorkflowStageAuditItem
{
    int         stage_index           = 0;
    std::string stage_name;
    std::string primary_entry;
    std::string shortcut_ad;
    std::string shortcut_kicad;
    int         clicks_before_m92     = 0;
    int         clicks_after_m92      = 0;
    int         blocking_modals_after = 0;
    bool        reachable_in_two_ops  = false;
    std::string improvement_note;
};

struct WorkflowReachabilityAuditReport
{
    bool                                ok                      = false;
    int                                 ad_hotkey_conflicts     = 0;
    int                                 kicad_hotkey_conflicts  = 0;
    int                                 total_clicks_before     = 0;
    int                                 total_clicks_after      = 0;
    int                                 max_blocking_modals     = 0;
    std::vector<WorkflowStageAuditItem> stages;
    std::vector<std::string>            conflict_details;
    std::string                         summary;
};

WorkflowReachabilityAuditReport BuildCoreWorkflowReachabilityAudit();

}  // namespace lixteen::cad
