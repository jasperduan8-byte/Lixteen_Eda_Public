#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::import
{

/// Checks whether a layer name on an imported board is merely a standard/generic vendor
/// alias for that PCB layer slot (e.g. Altium "Top Layer", "Top Overlay", "Mid-Layer 1",
/// EasyEDA "TopSilkLayer"), rather than a custom user/power-plane name (e.g. "GND_1").
/// When true, normalizing to empty user-name lets Lixteen's standard names take effect:
/// Top, Bottom, In1..In30, T.Silk, B.Silk, T.Mask, T.Paste, T.Adhesive, T.Courtyard, T.Fab.
bool IsDefaultVendorPcbLayerAlias(
    std::string_view canonical_kicad_layer,
    std::string_view layer_display_name);

struct ImportedPointMm
{
    double x = 0.0;
    double y = 0.0;
};

enum class ImportedShapeKind
{
    Segment = 0,
    Arc     = 1,
    Rect    = 2,
    Circle  = 3,
    Poly    = 4,
};

struct ImportedGraphicPrimitive
{
    std::uint64_t                uid                = 0;
    int                          layer_id           = -1;
    std::string                  layer_name;
    std::string                  canonical_layer;
    bool                         is_edge_cuts       = false;
    bool                         is_footprint_child = false;
    std::uint64_t                footprint_uid      = 0;
    ImportedShapeKind            kind               = ImportedShapeKind::Segment;
    ImportedPointMm              p0;
    ImportedPointMm              p1;
    double                       radius_mm          = 0.0;
    std::vector<ImportedPointMm> poly_pts;
};

struct ImportedCopperFootprintBounds
{
    double center_x = 0.0;
    double center_y = 0.0;
    double min_x    = 0.0;
    double min_y    = 0.0;
    double max_x    = 0.0;
    double max_y    = 0.0;
};

struct ImportedOutlineInput
{
    std::vector<ImportedGraphicPrimitive>    primitives;
    std::vector<ImportedCopperFootprintBounds> copper_items;
    bool                                     has_copper_bounds = false;
    double                                   copper_min_x      = 0.0;
    double                                   copper_min_y      = 0.0;
    double                                   copper_max_x      = 0.0;
    double                                   copper_max_y      = 0.0;
    // Separate from component/track centres used to score the outer outline.
    std::vector<ImportedCopperFootprintBounds> pad_bounds;
};

struct ImportedOutlineAnalysisResult
{
    std::vector<std::uint64_t> move_to_edge_cuts_uids;
    std::vector<std::uint64_t> remove_duplicate_edge_uids;
    std::size_t                promoted_outline_count        = 0;
    std::size_t                promoted_cutout_count         = 0;
    std::size_t                footprint_slot_cutout_count   = 0;
    std::vector<std::string>   source_layers_used;
    std::vector<std::string>   notes;
};

/// Analyzes imported graphic primitives across mechanical/user/milling/margin/Edge.Cuts layers,
/// extracts closed boundary & slot loops (tolerance-aware segment/arc chaining + closed shapes),
/// and determines which board outlines and internal cutouts/slots should be moved to Edge.Cuts.
ImportedOutlineAnalysisResult AnalyzeImportedOutlinesAndCutouts(const ImportedOutlineInput& input);

}  // namespace lixteen::import
