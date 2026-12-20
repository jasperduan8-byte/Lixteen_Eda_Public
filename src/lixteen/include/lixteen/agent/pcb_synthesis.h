#pragma once

#include "lixteen/pcb/stackup_impedance.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lixteen::agent
{

struct PcbPoint2D
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct PcbLineSegmentMm
{
    double x1_mm = 0.0;
    double y1_mm = 0.0;
    double x2_mm = 0.0;
    double y2_mm = 0.0;
};

struct PcbArcPrimitiveMm
{
    double start_x_mm = 0.0;
    double start_y_mm = 0.0;
    double mid_x_mm   = 0.0;
    double mid_y_mm   = 0.0;
    double end_x_mm   = 0.0;
    double end_y_mm   = 0.0;
};

struct PcbMountingHoleSpec
{
    double x_mm            = 0.0;
    double y_mm            = 0.0;
    double drill_mm        = 2.7;
    double pad_diameter_mm = 0.0;
    bool   plated          = false;
    std::string ref;
};

struct PcbOutlineSpec
{
    std::string                      shape            = "rect";  ///< rect | rounded_rect | polygon
    double                           x_mm             = 100.0;
    double                           y_mm             = 100.0;
    double                           width_mm         = 60.0;
    double                           height_mm        = 40.0;
    double                           corner_radius_mm = 2.0;
    double                           stroke_mm        = 0.1;
    std::vector<PcbPoint2D>          points_mm;
    std::vector<PcbMountingHoleSpec> mounting_holes;
};

struct PcbOutlineGeometryResult
{
    std::vector<PcbLineSegmentMm> segments;
    std::vector<PcbArcPrimitiveMm> arcs;
    double                        min_x_mm = 0.0;
    double                        min_y_mm = 0.0;
    double                        max_x_mm = 0.0;
    double                        max_y_mm = 0.0;
};

/// Generates Edge.Cuts segments & 90-deg corner arcs forming a watertight closed outline.
PcbOutlineGeometryResult BuildPcbOutlinePrimitives(const PcbOutlineSpec& spec);

bool IsPointInsidePcbOutline(double x_mm,
                             double y_mm,
                             const PcbOutlineSpec& spec,
                             double edge_margin_mm);

bool IsBoxInsidePcbOutline(double min_x_mm,
                           double min_y_mm,
                           double max_x_mm,
                           double max_y_mm,
                           const PcbOutlineSpec& spec,
                           double edge_margin_mm);

/// Rotates a local offset (dx, dy) in KiCad 10 PCB Y-down coordinates using KiCad's convention
/// (90 deg -> (+dy, -dx)).
PcbPoint2D RotatePcbOffsetMm(double dx_mm, double dy_mm, double angle_deg);

struct PcbBox2DMm
{
    double min_x_mm = 0.0;
    double min_y_mm = 0.0;
    double max_x_mm = 0.0;
    double max_y_mm = 0.0;
};

PcbBox2DMm RotatePcbLocalBoxMm(const PcbBox2DMm& local_box, double angle_deg);

struct PcbPlacementPadInput
{
    std::string pad_number;
    double      local_x_mm = 0.0;
    double      local_y_mm = 0.0;
    double      size_x_mm  = 0.8;
    double      size_y_mm  = 0.8;
    double      drill_mm   = 0.0;
    bool        is_tht     = false;
    bool        is_npth    = false;
    std::string net_name;
};

struct PcbFootprintLayoutInput
{
    std::string                       ref;
    std::string                       fpid;
    double                            cur_x_mm      = 0.0;
    double                            cur_y_mm      = 0.0;
    double                            cur_angle_deg = 0.0;
    std::string                       cur_layer     = "F.Cu";
    PcbBox2DMm                        local_crtyd_mm;
    bool                              locked        = false;
    bool                              is_board_only = false;
    std::vector<PcbPlacementPadInput> pads;
    std::string                       value;
    double                            height_mm     = 0.0;  ///< 0 = auto-infer from fpid/ref
};

double InferFootprintHeightMm(const std::string& ref, const std::string& fpid);

struct PcbHeightKeepoutSpec
{
    double      min_x_mm      = 0.0;
    double      min_y_mm      = 0.0;
    double      max_x_mm      = 0.0;
    double      max_y_mm      = 0.0;
    double      max_height_mm = 2.0;
    std::string layer;  ///< empty = both sides, or "F.Cu" / "B.Cu"
    std::string name;
};

struct PcbExplicitPlacementReq
{
    std::string ref;
    bool        has_pos   = false;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    bool        has_angle = false;
    double      angle_deg = 0.0;
    std::string layer;  ///< F.Cu | B.Cu
};

struct PcbPlacementConstraintReq
{
    std::string type;  ///< edge_lock | near_pin | near_ref | keepout
    std::string ref;
    std::string edge;         ///< left | right | top | bottom
    std::string target;       ///< e.g. "U1.3" or "U1"
    double      max_dist_mm  = 4.0;
    double      min_x_mm     = 0.0;
    double      min_y_mm     = 0.0;
    double      max_x_mm     = 0.0;
    double      max_y_mm     = 0.0;
    bool        has_angle    = false;
    double      angle_deg    = 0.0;
};

struct PcbFootprintPoseOutput
{
    std::string ref;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    double      angle_deg = 0.0;
    std::string layer     = "F.Cu";
    PcbBox2DMm  world_crtyd_mm;
};

struct PcbLayoutSolveOptions
{
    double                            grid_step_mm     = 0.5;
    double                            edge_margin_mm   = 1.6;
    double                            courtyard_gap_mm = 1.6;
    bool                              enable_hybrid_sa = true;
    int                               sa_iterations    = 1500;
    std::uint64_t                     random_seed      = 0x4C49585445454E39ULL;
    std::vector<PcbHeightKeepoutSpec> height_keepouts;
};

struct PcbLayoutSolveResult
{
    std::vector<PcbFootprintPoseOutput> placements;
    std::vector<PcbBox2DMm>             crystal_keepouts;
    double                              initial_wirelength_mm   = 0.0;
    double                              optimized_wirelength_mm = 0.0;
    double                              max_decoupling_loop_mm  = 0.0;
    std::vector<std::string>            warnings;
};

PcbLayoutSolveResult ComputePcbConstraintLayout(
    const PcbOutlineSpec& outline,
    const std::vector<PcbFootprintLayoutInput>& footprints,
    const std::vector<PcbExplicitPlacementReq>& explicit_placements,
    const std::vector<PcbPlacementConstraintReq>& constraints,
    const PcbLayoutSolveOptions& options = {});

struct PcbCollisionPair
{
    std::string ref_a;
    std::string ref_b;
    double      overlap_area_mm2 = 0.0;
};

struct PcbPlacementConstraintViolation
{
    std::string type;       ///< near_pin | near_ref | edge_lock | keepout
    std::string ref;
    std::string target;
    double      actual_mm = 0.0;
    double      limit_mm  = 0.0;
    std::string detail;
};

struct PcbPlacementEvalResult
{
    std::vector<PcbCollisionPair>                courtyard_collisions;
    std::vector<PcbCollisionPair>                hole_courtyard_collisions;
    std::vector<std::string>                     out_of_board_refs;
    std::vector<std::string>                     height_keepout_violations;
    std::vector<PcbPlacementConstraintViolation> constraint_violations;
    double                                       max_decoupling_pad_dist_mm    = 0.0;
    int                                          decoupling_cap_count          = 0;
    int                                          decoupling_reversed_count     = 0;
    std::vector<std::string>                     decoupling_reversed_refs;
    std::vector<std::string>                     misaligned_connector_refs;
    int                                          estimated_ratsnest_crossings  = 0;
    double                                       total_manhattan_wirelength_mm = 0.0;
    std::vector<std::pair<std::string, double>>  net_wirelengths_mm;
};

PcbPlacementEvalResult EvaluatePcbPlacement(
    const PcbOutlineSpec& outline,
    const std::vector<PcbFootprintLayoutInput>& footprints,
    double edge_margin_mm = 0.35,
    const std::vector<PcbHeightKeepoutSpec>& height_keepouts = {},
    const std::vector<PcbPlacementConstraintReq>& constraints = {});

struct PcbRouterPadInput
{
    std::string              ref;
    std::string              pad_number;
    double                   x_mm     = 0.0;
    double                   y_mm     = 0.0;
    double                   size_x_mm = 0.8;
    double                   size_y_mm = 0.8;
    double                   drill_mm  = 0.0;
    bool                     is_tht    = false;
    bool                     is_npth   = false;
    std::vector<std::string> copper_layers;  ///< e.g. {"F.Cu"} or {"F.Cu", "B.Cu"}
    std::string              net_name;
};

struct PcbExistingTrackInput
{
    double      x1_mm    = 0.0;
    double      y1_mm    = 0.0;
    double      x2_mm    = 0.0;
    double      y2_mm    = 0.0;
    double      width_mm = 0.25;
    std::string layer    = "F.Cu";
    std::string net_name;
};

struct PcbExistingViaInput
{
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      diameter_mm = 0.6;
    double      drill_mm    = 0.3;
    std::string net_name;
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    std::string via_type    = "through";
};

struct PcbNetRoutingRule
{
    std::string net_name;
    double      track_width_mm = 0.25;
    double      clearance_mm   = 0.20;
    double      via_diameter_mm = 0.60;
    double      via_drill_mm   = 0.30;
    int         priority       = 0;
};

struct PcbDiffPairRoutingReq
{
    std::string pos_net;
    std::string neg_net;
    double      width_mm    = 0.0;
    double      gap_mm      = 0.0;
    double      target_ohms = 0.0;  ///< e.g. 90.0 for USB, 100.0 for LVDS/ETH; 0 = auto from net name
};

struct PcbAutorouteOptions
{
    std::vector<std::string>           layer_names              = {"F.Cu", "B.Cu"};
    std::vector<std::string>           plane_layers;            ///< Solid reference plane layers (e.g. In1.Cu, In2.Cu)
    std::vector<PcbBox2DMm>            reference_plane_boxes;   ///< Optional coverage polygons for ref-plane awareness
    std::vector<PcbBox2DMm>            crystal_keepouts;        ///< Under-crystal keepout boxes blocking non-osc signals
    std::vector<std::string>           crystal_nets;            ///< Allowed nets inside crystal_keepouts (auto-inferred if empty)
    lixteen::pcb::StackupSnapshot      stackup;                 ///< Live board stackup for impedance synthesis
    bool                               auto_impedance           = true;
    bool                               auto_detect_diff_pairs   = true;
    bool                               cleanup_geometry         = true;
    double                             default_track_width_mm   = 0.25;
    double                             default_clearance_mm     = 0.20;
    double                             default_via_diameter_mm  = 0.60;
    double                             default_via_drill_mm     = 0.30;
    double                             copper_edge_clearance_mm = 0.45;
    double                             hole_clearance_mm        = 0.30;
    double                             hole_to_hole_mm          = 0.30;
    double                             grid_step_mm             = 0.25;
    double                             neckdown_width_mm        = 0.0;  ///< 0 = auto fine-pitch pad-entry neckdown
    bool                               allow_vias               = true;
    std::vector<std::string>           target_nets;
    std::vector<std::string>           skip_nets;
    std::vector<PcbNetRoutingRule>                   net_rules;
    std::vector<PcbDiffPairRoutingReq>               diff_pairs;
    std::map<std::string, std::vector<PcbBox2DMm>>   plane_zone_boxes_by_net;
    std::map<std::string, std::vector<std::string>>  plane_zone_layers_by_net;
    std::string                                      hdi_mode = "none";  ///< none | standard | 1_n_1 | 2_n_2 | any_layer | custom
    std::vector<lixteen::pcb::HdiViaSpanPreset>      via_spans;
};

struct PcbRoutedTrackSeg
{
    double      x1_mm    = 0.0;
    double      y1_mm    = 0.0;
    double      x2_mm    = 0.0;
    double      y2_mm    = 0.0;
    double      width_mm = 0.25;
    std::string layer    = "F.Cu";
    std::string net_name;
};

struct PcbRoutedVia
{
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      diameter_mm = 0.60;
    double      drill_mm    = 0.30;
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    std::string net_name;
    std::string via_type    = "through";  ///< through | blind | buried | microvia
};

struct PcbNetRouteSummary
{
    std::string net_name;
    int         pad_count   = 0;
    bool        routed      = false;
    int         track_count = 0;
    int         via_count   = 0;
    double      length_mm   = 0.0;
    std::string note;
};

struct PcbAutorouteResult
{
    std::vector<PcbRoutedTrackSeg> tracks;
    std::vector<PcbRoutedVia>      vias;
    std::vector<PcbNetRouteSummary> net_summaries;
    int                            total_nets           = 0;
    int                            routed_nets          = 0;
    int                            unrouted_nets        = 0;
    int                            corners_mitered      = 0;
    int                            acute_angles_beveled = 0;
    int                            impedance_nets_tuned = 0;
    std::vector<std::string>       warnings;
};

int CountAcuteTrackAngles(const std::vector<PcbRoutedTrackSeg>& tracks);

PcbAutorouteResult AutoroutePcbNets(
    const PcbOutlineSpec& outline,
    const std::vector<PcbRouterPadInput>& pads,
    const std::vector<PcbExistingTrackInput>& existing_tracks,
    const std::vector<PcbExistingViaInput>& existing_vias,
    const PcbAutorouteOptions& options = {});

}  // namespace lixteen::agent
