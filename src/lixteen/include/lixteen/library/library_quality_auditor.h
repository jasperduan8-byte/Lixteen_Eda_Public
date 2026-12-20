#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

enum class LrcSeverity
{
    Info = 0,
    Warning,
    Error,
};

struct LrcIssue
{
    std::string code;      ///< e.g. PIN_PAD_MISMATCH, PAD_SHORT_CLEARANCE, MODEL_3D_SCALE
    LrcSeverity severity = LrcSeverity::Info;
    std::string message;
    std::string detail;
};

struct PinPadMappingRow
{
    std::string pin_number;
    std::string pin_name;
    std::string electrical_type;
    int         unit         = 1;
    bool        has_symbol   = false;
    bool        has_pad      = false;
    double      pad_x_mm     = 0.0;
    double      pad_y_mm     = 0.0;
    double      pad_w_mm     = 0.0;
    double      pad_h_mm     = 0.0;
    double      pad_drill_mm = 0.0;
    std::string status;      ///< "ok" | "missing_pad" | "orphan_pad" | "duplicate_pin"
};

struct FootprintAutoDimensions
{
    bool   valid           = false;
    int    copper_pad_count = 0;
    int    npth_hole_count  = 0;
    double span_x_mm       = 0.0;  ///< Outer pad-to-pad X span (mm)
    double span_y_mm       = 0.0;  ///< Outer pad-to-pad Y span (mm)
    double pitch_mm        = 0.0;  ///< Measured nearest-neighbor center pitch (mm)
    double typical_pad_w_mm = 0.0;
    double typical_pad_h_mm = 0.0;
    double typical_drill_mm = 0.0;
    double min_clearance_mm = 0.0; ///< Minimum edge-to-edge clearance between distinct pads
    double body_w_mm       = 0.0;
    double body_h_mm       = 0.0;
    double height_mm       = 0.0;  ///< Extracted from real 3D model or footprint metadata
};

struct LibraryAuditReport
{
    bool                           passed = true;      ///< true iff error_count == 0
    int                            error_count   = 0;
    int                            warning_count = 0;
    int                            symbol_pin_count = 0;
    int                            footprint_pad_count = 0;
    int                            matched_pin_count = 0;
    std::string                    recommended_verify_status = "unverified"; ///< verified | unverified | error
    std::string                    summary;
    std::vector<LrcIssue>          issues;
    std::vector<PinPadMappingRow>  pin_pad_table;
    FootprintAutoDimensions        dimensions;
};

struct Model3dBoundsMm
{
    bool   valid     = false;
    double min_x_mm  = 0.0;
    double max_x_mm  = 0.0;
    double min_y_mm  = 0.0;
    double max_y_mm  = 0.0;
    double min_z_mm  = 0.0;
    double max_z_mm  = 0.0;
    double size_x_mm = 0.0;
    double size_y_mm = 0.0;
    double size_z_mm = 0.0;
};

/// Parses a real 3D `.step`/`.stp` or `.wrl` (VRML2, converting 0.1-inch units -> mm) bounding box.
bool Measure3dModelBoundsMm(const std::filesystem::path& model_path,
                            double&                      out_min_x_mm,
                            double&                      out_max_x_mm,
                            double&                      out_min_y_mm,
                            double&                      out_max_y_mm,
                            double&                      out_min_z_mm,
                            double&                      out_max_z_mm);

Model3dBoundsMm Measure3dModelBoundsMm(const std::filesystem::path& model_path);

/// Repartitions an existing symbol inside a `.kicad_sym` library into `target_units` (1..6)
/// while strictly preserving 100% of real pin numbers, names, electrical types, and symbol properties.
bool RepartitionSymbolInKiCadLib(const std::filesystem::path& sym_lib_path,
                                 std::string_view             symbol_name,
                                 int                          target_units,
                                 std::string*                 out_err = nullptr);

/// Runs the full 6-rule deterministic Library Rule Check (LRC) against real `.kicad_sym` entry text,
/// real `.kicad_mod` text, and optional real 3D `.step`/`.wrl` file on disk.
/// Either `symbol_sexpr` or `footprint_mod_text` may be empty to audit a standalone footprint or symbol.
LibraryAuditReport AuditLibraryItemLrc(std::string_view             symbol_sexpr,
                                       std::string_view             footprint_mod_text,
                                       std::string_view             footprint_name_hint = {},
                                       std::string_view             category_hint       = {},
                                       const std::filesystem::path& model_3d_path       = {},
                                       std::string_view             source_kind_hint    = {});

/// Convenience helper that extracts a single named `(symbol "<name>" ...)` entry from a `.kicad_sym` file
/// and reads a `.kicad_mod` file from disk before running `AuditLibraryItemLrc`.
LibraryAuditReport AuditLibraryFilesLrc(const std::filesystem::path& sym_lib_path,
                                        std::string_view             symbol_name,
                                        const std::filesystem::path& mod_file_path,
                                        std::string_view             category_hint    = {},
                                        const std::filesystem::path& model_3d_path    = {},
                                        std::string_view             source_kind_hint = {});

}  // namespace lixteen::library
