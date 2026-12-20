#pragma once

#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"

#include <filesystem>
#include <string>
#include <vector>

namespace lixteen::library
{

enum class IngestItemKind : int
{
    Footprint = 0,
    SymbolAndPart = 1
};

enum class IngestItemStatus : int
{
    MissingInLibrary   = 0,  ///< Not found in unified library -> checked by default!
    ExistsWithDiff     = 1,  ///< Found in library with differences -> unchecked by default (opt-in replace)
    IdenticalInLibrary = 2   ///< Already identical in library -> unchecked by default (reuse)
};

struct ProjectIngestItem
{
    IngestItemKind            kind   = IngestItemKind::Footprint;
    IngestItemStatus          status = IngestItemStatus::MissingInLibrary;
    bool                      selected = true;   ///< Default true for Missing, false for Existing
    bool                      replace_existing = false;
    /// Opt-in explicit in-place replacement of a standard library footprint/symbol (OFF by default).
    bool                      replace_standard_target = false;
    /// Exact target ID in PartsDatabase (e.g. "LX_FP_Chip:C_0201" or "LX_SYM_Passive:C").
    std::string               replace_target_id;
    /// Auto-suggested matching standard library target ID computed during scan.
    std::string               suggested_standard_target_id;
    /// When replacing a standard symbol, update symbol graphics IN-PLACE without spawning a duplicate PRJ_* part.
    bool                      symbol_replace_graphics_only = true;

    std::string               original_name;      ///< Raw name in imported project
    std::string               source_file;        ///< Source .kicad_mod / .kicad_sym / .kicad_sch / .kicad_pcb
    std::string               standardized_name;  ///< Canonical Lixteen standard name
    std::string               target_lib_nick;    ///< LX_FP_User / LX_SYM_User or canonical standard lib
    std::string               existing_db_id;     ///< Matching ID in PartsDatabase (if status != Missing)
    std::string               diff_summary;       ///< Human-readable comparison summary

    // Footprint payload (when kind == Footprint)
    std::string               raw_mod_text;
    std::string               sanitized_mod_text;
    std::string               geom_fingerprint;
    std::filesystem::path     source_3d_path;
    int                       pin_count = 0;
    double                    pitch_mm  = 0.0;
    double                    body_w_mm = 0.0;
    double                    body_h_mm = 0.0;
    std::string               mount_type = "SMD";
    std::string               package_family = "ic_dual";
    int                       dfm_warning_count = 0;
    int                       lrc_error_count   = 0;
    int                       lrc_warning_count = 0;
    std::string               lrc_summary;

    // Symbol / Part payload (when kind == SymbolAndPart)
    std::string               raw_sym_block;
    std::string               category;
    std::string               value;
    std::string               mapped_footprint_fpid;
    std::string               mpn;
    std::string               manufacturer;
    std::string               lcsc_part;
    std::string               specs;
    std::string               datasheet_url;
};

struct ProjectIngestPlan
{
    std::filesystem::path          project_dir;
    std::vector<ProjectIngestItem> items;
    int                            missing_count   = 0;
    int                            existing_count  = 0;
    int                            identical_count = 0;
    /// Opt-in project rewrite (UNCHECKED by default — never mutates original project unless requested).
    bool                           redirect_project_references = false;
};

struct ProjectIngestCommitSummary
{
    bool        ok = false;
    std::string error;
    int         footprints_added         = 0;
    int         footprints_replaced      = 0;
    int         symbols_added            = 0;
    int         symbols_replaced         = 0;
    int         models_3d_copied         = 0;
    int                      skipped_count            = 0;
    int                      project_files_redirected = 0;
    std::vector<std::string> touched_fp_libs;
    std::vector<std::string> touched_sym_libs;
};

struct StandardReplaceValidation
{
    bool        ok                   = false;
    bool        has_warning          = false;
    std::string target_display;
    int         affected_parts_count = 0;
    std::string message;
};

/// Validates whether a project footprint/symbol can safely replace a target standard library entry
/// (checks target existence, pin/pad count parity, passive pin-number sanity, and affected part count).
StandardReplaceValidation ValidateStandardLibraryReplacement(
    const ProjectIngestItem& item,
    std::string_view         target_id,
    const PartsDatabase&     db);

/// Scans an open or externally imported project directory (.pretty, .kicad_sym, embedded .kicad_sch/.kicad_pcb, 3D),
/// normalizes names to Lixteen unified standard, compares against `db`, and builds a selective ingest plan
/// (default-selecting Missing items and leaving Existing items unchecked for optional replacement).
ProjectIngestPlan ScanProjectForLibraryIngest(
    const std::filesystem::path& project_dir,
    const PartsDatabase&         db);

/// Commits all user-selected items in `plan` into `user_lib_root` (LX_FP_User / LX_SYM_User / LX_3D_User) and `db`,
/// applying unified naming and 0.10mm fine-silkscreen DFM sanitization.
ProjectIngestCommitSummary CommitProjectLibraryIngest(
    const ProjectIngestPlan&     plan,
    PartsDatabase&               db,
    const std::filesystem::path& user_lib_root);

}  // namespace lixteen::library
