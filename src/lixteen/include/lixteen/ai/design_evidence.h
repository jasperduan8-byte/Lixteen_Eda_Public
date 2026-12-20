#pragma once

#include "lixteen/workbench/messages_model.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::ai
{

inline constexpr std::string_view kReviewSpecId      = "lixteen-eda-design-review";
inline constexpr std::string_view kReviewSpecVersion = "2.0.0";

/// One item from Lixteen's 22-rule canonical hardware design review specification.
struct HardwareReviewRuleSpec
{
    std::string_view id;
    std::string_view category;
    std::string_view title;
    std::string_view focus;
};

struct SchPinEvidence
{
    std::string  pin_number;
    std::string  pin_name;
    std::string  electrical_type;
    std::string  net_name;
    bool         dangling = false;
    std::int64_t pos_x_iu = 0;
    std::int64_t pos_y_iu = 0;
    double       x_mm     = 0.0;
    double       y_mm     = 0.0;
};

struct SchSymbolEvidence
{
    std::string                 uuid;
    std::string                 ref_des;
    std::string                 value;
    std::string                 lib_id;
    std::string                 footprint;
    std::string                 datasheet;
    std::string                 mpn;
    std::string                 sheet_path;
    std::string                 sheet_human_path;
    bool                        is_power = false;
    bool                        is_dnp   = false;
    std::int64_t                pos_x_iu = 0;
    std::int64_t                pos_y_iu = 0;
    double                      x_mm     = 0.0;
    double                      y_mm     = 0.0;
    std::vector<SchPinEvidence> pins;
};

struct SchNetNode
{
    std::string  ref_des;
    std::string  pin_number;
    std::string  pin_name;
    std::string  electrical_type;
    std::string  symbol_uuid;
    std::string  sheet_path;
    std::int64_t pos_x_iu = 0;
    std::int64_t pos_y_iu = 0;
    double       x_mm     = 0.0;
    double       y_mm     = 0.0;
};

struct SchNetEvidence
{
    std::string              net_name;
    int                      net_code     = 0;
    bool                     is_power_rail = false;
    int                      pin_count    = 0;
    int                      driver_count = 0;
    std::vector<std::string> sheets;
    std::vector<SchNetNode>  nodes;
};

struct PcbPadEvidence
{
    std::string  uuid;
    std::string  pad_number;
    std::string  net_name;
    bool         is_thru_hole = false;
    double       drill_mm     = 0.0;
    double       size_x_mm    = 0.0;
    double       size_y_mm    = 0.0;
    std::int64_t pos_x_iu     = 0;
    std::int64_t pos_y_iu     = 0;
    double       x_mm         = 0.0;
    double       y_mm         = 0.0;
};

struct PcbFootprintEvidence
{
    std::string                 uuid;
    std::string                 ref_des;
    std::string                 value;
    std::string                 fpid;
    std::string                 layer_name;
    int                         layer_id = -1;
    bool                        is_dnp   = false;
    std::int64_t                pos_x_iu = 0;
    std::int64_t                pos_y_iu = 0;
    double                      x_mm            = 0.0;
    double                      y_mm            = 0.0;
    double                      angle_deg       = 0.0;
    double                      bbox_width_mm   = 0.0;
    double                      bbox_height_mm  = 0.0;
    std::vector<PcbPadEvidence> pads;
};

struct PcbNetGeometryEvidence
{
    std::string              net_name;
    int                      net_code            = 0;
    int                      pad_count           = 0;
    int                      track_segment_count = 0;
    int                      via_count           = 0;
    int                      zone_count          = 0;
    double                   total_track_length_mm = 0.0;
    double                   min_track_width_mm  = 0.0;
    double                   max_track_width_mm  = 0.0;
    double                   min_via_drill_mm    = 0.0;
    std::string              sample_item_uuid;
    int                      sample_layer_id     = -1;
    std::int64_t             sample_pos_x_iu     = 0;
    std::int64_t             sample_pos_y_iu     = 0;
    double                   sample_x_mm         = 0.0;
    double                   sample_y_mm         = 0.0;
    std::vector<std::string> layers;
};

/// Unified in-memory schematic + PCB evidence snapshot extracted directly from KiCad RAM.
struct DesignEvidenceSnapshot
{
    std::string project_name;
    std::string sch_file_path;
    std::string pcb_file_path;

    bool   schematic_present          = false;
    bool   pcb_present                = false;
    int    sheet_count                = 0;
    int    copper_layer_count         = 0;
    double board_min_track_width_mm   = 0.0;
    double board_min_clearance_mm     = 0.0;
    double board_min_via_dia_mm       = 0.0;
    double board_min_through_drill_mm = 0.0;
    double board_width_mm             = 0.0;
    double board_height_mm            = 0.0;
    double board_min_x_mm             = 0.0;
    double board_min_y_mm             = 0.0;
    double board_max_x_mm             = 0.0;
    double board_max_y_mm             = 0.0;
    int    pcb_zone_count             = 0;
    int    pcb_unfilled_zone_count    = 0;

    std::vector<SchSymbolEvidence>                     sch_symbols;
    std::vector<SchNetEvidence>                        sch_nets;
    std::vector<PcbFootprintEvidence>                  pcb_footprints;
    std::vector<PcbNetGeometryEvidence>                pcb_nets;
    std::vector<lixteen::workbench::DiagnosticEntry>   erc_entries;
    std::vector<lixteen::workbench::DiagnosticEntry>   drc_entries;
    std::vector<lixteen::workbench::DiagnosticEntry>   import_entries;
};

/// Returns Lixteen's 22 canonical hardware design review specification items.
const std::vector<HardwareReviewRuleSpec>& Canonical22ReviewRules();

/// Returns true if rule_id is one of the 22 canonical rule identifiers.
bool IsCanonicalRuleId(std::string_view rule_id) noexcept;

/// JSON serialization helpers for transferring in-memory evidence over KIWAY ExpressMail.
std::string SerializeSchematicEvidenceJson(const DesignEvidenceSnapshot& snap);
bool MergeSchematicEvidenceJson(std::string_view json_str, DesignEvidenceSnapshot& out_snap);

std::string SerializePcbEvidenceJson(const DesignEvidenceSnapshot& snap);
bool MergePcbEvidenceJson(std::string_view json_str, DesignEvidenceSnapshot& out_snap);

/// Produces a bounded, token-safe project summary for the initial LLM prompt.
std::string BuildCompactDesignOverviewJson(const DesignEvidenceSnapshot& snap);

/// Returns JSON array string declaring the read-only evidence, calculation & reference/web tools.
std::string BuildToolDeclarationsJson(
    bool anthropic_dialect,
    bool include_web_search = true,
    bool include_pcb_tools = true);

/// Executes one read-only evidence query or engineering calculation against snap.
std::string ExecuteDesignQueryTool(
    const DesignEvidenceSnapshot& snap,
    std::string_view tool_name,
    std::string_view args_json);

}  // namespace lixteen::ai
