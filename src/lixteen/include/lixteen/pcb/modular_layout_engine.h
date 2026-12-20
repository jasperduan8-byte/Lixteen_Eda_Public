#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_MODULAR_LAYOUT_API
#else
#include <kicommon.h>
#define LIXTEEN_MODULAR_LAYOUT_API KICOMMON_API
#endif

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::pcb
{

struct ModPadNet
{
    std::string pad_number;
    std::string net_name;
};

struct ModFootprintSnap
{
    std::string                 ref;
    std::string                 value;
    std::string                 footprint_id;   // e.g. Package_SO:SOIC-8 or short name
    std::string                 sheetfile;      // hierarchical sheet filename if any
    std::string                 sheetpath;      // instance sheet path (differentiates channels)
    std::string                 leaf_uuid;      // symbol leaf UUID inside sub-sheet
    double                      x_mm          = 0.0;
    double                      y_mm          = 0.0;
    double                      rot_deg       = 0.0;
    bool                        bottom_layer  = false;
    double                      ref_rel_x_mm  = 0.0;
    double                      ref_rel_y_mm  = -1.5;
    double                      ref_rot_deg   = 0.0;
    bool                        ref_visible   = true;
    double                      val_rel_x_mm  = 0.0;
    double                      val_rel_y_mm  = 1.5;
    double                      val_rot_deg   = 0.0;
    bool                        val_visible   = false;
    double                      bbox_w_mm     = 2.0;
    double                      bbox_h_mm     = 2.0;
    std::map<std::string, std::string> pad_nets;  // pad_number -> net_name
};

struct ModTrackSnap
{
    double      x1_mm    = 0.0;
    double      y1_mm    = 0.0;
    double      x2_mm    = 0.0;
    double      y2_mm    = 0.0;
    double      mid_x_mm = 0.0;
    double      mid_y_mm = 0.0;
    bool        is_arc   = false;
    double      width_mm = 0.25;
    int         layer_id = 0;  // KiCad PCB_LAYER_ID (0 = F_Cu, 2 = B_Cu, etc.)
    std::string net_name;
};

struct ModViaSnap
{
    double      x_mm     = 0.0;
    double      y_mm     = 0.0;
    double      dia_mm   = 0.6;
    double      drill_mm = 0.3;
    int         via_type = 0;  // 0 = THROUGH, 1 = BLIND_BURIED, 2 = MICROVIA
    std::string net_name;
};

struct ModZoneSnap
{
    int                                          layer_id = 0;
    int                                          priority = 0;
    std::string                                  net_name;
    std::vector<std::pair<double, double>>       outline_mm;
    std::vector<std::vector<std::pair<double, double>>> holes_mm;
};

/// Normalized reusable PCB module template (all coordinates relative to anchor footprint origin).
struct ModularTemplate
{
    std::string                   id;
    std::string                   name;
    std::string                   category;
    std::string                   description;
    std::string                   created_at;
    int                           anchor_slot_idx = 0;
    double                        bbox_w_mm       = 10.0;
    double                        bbox_h_mm       = 10.0;
    std::vector<ModFootprintSnap> footprints;
    std::vector<ModTrackSnap>     tracks;
    std::vector<ModViaSnap>       vias;
    std::vector<ModZoneSnap>      zones;
};

struct ModularChannelMatch
{
    std::string         label;            // e.g. "CH2 (U2)"
    std::string         anchor_ref;       // matched anchor footprint ref on board
    std::string         match_method;     // "hierarchical_sheet" | "topology_graph"
    double              confidence = 0.0; // 0.0 .. 1.0
    int                 matched_count = 0;
    int                 total_slots   = 0;
    double              anchor_cur_x_mm = 0.0;
    double              anchor_cur_y_mm = 0.0;
    std::map<int, std::string> slot_to_ref; // template slot index -> target board footprint ref
};

enum class ModularArrangeMode
{
    RowArray = 0,
    Grid2D,
    InPlaceOnAnchor
};

struct ModularReuseOptions
{
    ModularArrangeMode arrange_mode  = ModularArrangeMode::RowArray;
    double             origin_x_mm   = 0.0;   // Source anchor X (or placement origin X)
    double             origin_y_mm   = 0.0;   // Source anchor Y (or placement origin Y)
    double             gap_mm        = 4.0;   // Gap between adjacent module bounding boxes
    int                grid_cols     = 2;
    double             rotation_deg  = 0.0;   // 0, 90, 180, 270
    bool               mirror_bottom = false; // Flip Top <-> Bottom cleanly
    bool               copy_tracks   = true;
    bool               copy_vias     = true;
    bool               copy_zones    = true;
    bool               sync_silk     = true;
    bool               create_group  = true;
};

struct PlannedFootprintPlacement
{
    std::string ref;
    double      x_mm         = 0.0;
    double      y_mm         = 0.0;
    double      rot_deg      = 0.0;
    bool        bottom_layer = false;
    bool        sync_silk    = true;
    double      ref_rel_x_mm = 0.0;
    double      ref_rel_y_mm = -1.5;
    double      ref_rot_deg  = 0.0;
    double      val_rel_x_mm = 0.0;
    double      val_rel_y_mm = 1.5;
    double      val_rot_deg  = 0.0;
};

struct ModularReuseTargetPlan
{
    std::string                            group_name;
    std::vector<PlannedFootprintPlacement> footprints;
    std::vector<ModTrackSnap>              tracks;
    std::vector<ModViaSnap>                vias;
    std::vector<ModZoneSnap>               zones;
    std::map<std::string, std::string>     net_remap;     // src_net -> dst_net
    int                                    skipped_ambiguous_tracks = 0;
};

struct FunctionalClusterBlock
{
    std::string              name;
    std::vector<std::string> refs;
    double                   target_x_mm = 0.0;
    double                   target_y_mm = 0.0;
    double                   width_mm    = 10.0;
    double                   height_mm   = 10.0;
    std::map<std::string, std::pair<double, double>> ref_positions_mm;
};

/// Picks the best anchor footprint (highest pin count / IC > inductor/connector > passive)
/// and normalizes all footprint, track, via, and zone coordinates relative to the anchor origin.
LIXTEEN_MODULAR_LAYOUT_API ModularTemplate BuildNormalizedModularTemplate(
    const std::string&                   aName,
    const std::string&                   aCategory,
    const std::vector<ModFootprintSnap>& aFootprints,
    const std::vector<ModTrackSnap>&     aTracks,
    const std::vector<ModViaSnap>&       aVias,
    const std::vector<ModZoneSnap>&      aZones);

/// Scans candidate board footprints to automatically find all matching channels/instances
/// using (1) hierarchical sheet parity first, then (2) flat-schematic topology graph matching.
LIXTEEN_MODULAR_LAYOUT_API std::vector<ModularChannelMatch> MatchTemplateAgainstBoard(
    const ModularTemplate&               aTemplate,
    const std::vector<ModFootprintSnap>& aBoardFootprints,
    const std::vector<std::string>&      aExcludeRefs = {});

/// Computes a safe source-net -> destination-net mapping for one matched channel.
/// Shared power/ground rails stay connected; ambiguous cross-module nets are omitted safely.
LIXTEEN_MODULAR_LAYOUT_API std::map<std::string, std::string> BuildSafeNetRemap(
    const ModularTemplate&               aTemplate,
    const ModularChannelMatch&           aMatch,
    const std::vector<ModFootprintSnap>& aBoardFootprints);

/// Transforms a template + selected channel matches into exact target placements,
/// remapped tracks/arcs/vias/zones, and Top<->Bottom layer flips.
LIXTEEN_MODULAR_LAYOUT_API std::vector<ModularReuseTargetPlan> BuildModularReusePlans(
    const ModularTemplate&                  aTemplate,
    const std::vector<ModularChannelMatch>& aSelectedMatches,
    const std::vector<ModFootprintSnap>&    aBoardFootprints,
    const ModularReuseOptions&              aOptions,
    int                                     aTopCuLayerId = 0,
    int                                     aBotCuLayerId = 2);

/// Groups board footprints into neat non-overlapping functional clusters
/// (by hierarchical sheetfile when multi-sheet, or by non-power connected-component graph).
LIXTEEN_MODULAR_LAYOUT_API std::vector<FunctionalClusterBlock> ComputeFunctionalClusters(
    const std::vector<ModFootprintSnap>& aBoardFootprints,
    double                               aOriginXMm = 20.0,
    double                               aOriginYMm = 20.0,
    double                               aBlockGapMm = 6.0);

/// Checks if a net name represents a global power/ground rail (GND, VCC, +5V, +3V3, VBAT, etc.).
LIXTEEN_MODULAR_LAYOUT_API bool IsGlobalPowerOrGroundNet(std::string_view aNetName);

/// JSON serialization & local .lxmod.json library persistence.
LIXTEEN_MODULAR_LAYOUT_API std::string SerializeModularTemplateJson(const ModularTemplate& aTpl);
LIXTEEN_MODULAR_LAYOUT_API bool DeserializeModularTemplateJson(std::string_view aJsonText,
                                                               ModularTemplate& aOutTpl);
LIXTEEN_MODULAR_LAYOUT_API bool SaveModularTemplateToDir(const std::filesystem::path& aDir,
                                                         const ModularTemplate&       aTpl,
                                                         std::filesystem::path*       aOutFilePath = nullptr);
LIXTEEN_MODULAR_LAYOUT_API std::vector<ModularTemplate> LoadModularTemplatesFromDir(
    const std::filesystem::path& aDir);
LIXTEEN_MODULAR_LAYOUT_API bool DeleteModularTemplateFromDir(const std::filesystem::path& aDir,
                                                             const std::string&           aTemplateId);

}  // namespace lixteen::pcb
