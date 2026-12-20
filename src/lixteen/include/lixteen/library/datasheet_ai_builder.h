#pragma once

#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/library/symbol_table_wizard.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

/// Loaded datasheet source (local PDF/TXT/MD/CSV or remote PDF/web URL) prepared for AI extraction.
struct DatasheetSourceLoadResult
{
    bool        ok = false;
    std::string error;
    std::string source_path_or_url;
    std::string source_type;       ///< "pdf" | "url" | "text" | "html"
    std::string raw_text;          ///< Extracted plain text
    std::string focused_excerpt;   ///< High-signal excerpt prioritized for Specs, Pinout & Mechanical Outline
    bool        truncated = false;
    std::string extraction_note;
};

/// Structured engineering metadata extracted from a component datasheet by AI (or manually refined by user).
struct DatasheetAiExtractedSpec
{
    bool        ok = false;
    std::string error;

    std::string mpn;
    std::string manufacturer;
    std::string value;
    std::string category         = "power_ic";  ///< Canonical 8-category ID
    std::string reference_prefix = "U";
    std::string description;
    std::string specs_summary;
    std::string datasheet_url;
    std::string lcsc_part;
    std::string params_json;                    ///< Category-specific structured JSON parameters
    std::string raw_package_name;               ///< Original package name from datasheet (e.g. "QFN-32 5x5mm")

    IpcFootprintParams         ipc_params;      ///< Mechanical dimensions fed into deterministic IPC-7351 + 3D engine
    std::vector<TabularPinRow> pins;            ///< Functional pinout fed into deterministic topology/multi-unit engine
    std::vector<std::string>   unit_names;
    std::vector<std::string>   ai_notes;
    std::string                raw_ai_json;
};

/// Options controlling deterministic asset synthesis from an extracted datasheet spec.
struct DatasheetAiBuildOptions
{
    IpcDensityLevel     primary_density                  = IpcDensityLevel::Nominal;
    bool                generate_hd_companion            = true;
    bool                auto_partition_units             = true;
    PinArrangementStyle pin_arrangement                  = PinArrangementStyle::PowerTopGndBottom;
    bool                reuse_existing_footprint_if_match = true;
    std::string         custom_symbol_lib_nick;
    std::string         custom_fp_lib_nick;
    std::string         custom_purchase_url;
};

/// Complete deterministic Symbol + IPC-7351 Footprint (N & _HD) + STEP/VRML 3D + DB record generated from datasheet.
struct DatasheetAiBuildResult
{
    bool        ok = false;
    std::string error;

    DatasheetAiExtractedSpec extracted;

    // Canonical Lixteen naming & library reuse match
    std::string canonical_symbol_name;
    std::string symbol_lib_nick;
    std::string canonical_footprint_name;
    std::string canonical_hd_footprint_name;
    std::string footprint_lib_nick;
    bool        matched_existing_footprint = false;
    std::string existing_footprint_id;
    std::string existing_footprint_fpid;
    bool        matched_existing_part = false;
    std::string existing_part_id;

    // Deterministic symbol artifacts
    SymbolTableSpec        symbol_table_spec;
    agent::SynthSymbolSpec symbol_spec;
    SymbolPreviewGeometry  symbol_preview;
    std::string            kicad_sym_entry;

    // Deterministic IPC-7351 footprint & 3D artifacts
    IpcFootprintResult fp_result;
    IpcFootprintResult fp_hd_result;
    std::string        kicad_mod_content;
    std::string        kicad_mod_hd_content;
    std::string        step_3d_content;
    std::string        wrl_3d_content;
    FootprintDfmSanitizeResult dfm_audit;
    std::string        geometry_fingerprint;

    // Ready-to-upsert DB record
    PartRecord               part_record;
    std::vector<std::string> warnings;
};

/// Commit preferences when saving the previewed AI datasheet build into the user's unified library.
struct DatasheetAiCommitOptions
{
    bool        reuse_existing_footprint     = true;
    bool        overwrite_existing_footprint = false;
    bool        write_hd_companion           = true;
    bool        write_3d_models              = true;
    bool        copy_local_datasheet_pdf     = true;
    std::string override_symbol_name;
    std::string override_footprint_name;
    std::string override_purchase_url;
    std::string override_image_local_path;
};

/// Result of writing AI-generated datasheet library assets to disk and SQLite PartsDatabase.
struct DatasheetAiCommitResult
{
    bool                  ok = false;
    std::string           error;
    std::string           saved_part_id;
    std::string           saved_symbol_id;
    std::string           saved_footprint_fpid;
    std::string           saved_hd_footprint_fpid;
    std::filesystem::path sym_lib_path;
    std::filesystem::path fp_mod_path;
    std::filesystem::path fp_hd_mod_path;
    std::filesystem::path model_step_path;
    std::filesystem::path model_wrl_path;
    std::filesystem::path cached_datasheet_path;
    bool                  reused_existing_footprint = false;
};

/// Reads local PDF/text datasheet or remote datasheet URL and builds a high-signal excerpt
/// focusing on specs, pin definitions, and mechanical package dimensions.
DatasheetSourceLoadResult LoadDatasheetSourceForAi(
    std::string_view         local_path_or_url,
    int                      max_chars   = 24000,
    int                      page_offset = 0,
    const ai::AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr);

/// Builds the strict JSON-only system prompt for AI datasheet extraction.
std::string BuildDatasheetExtractionSystemPrompt();

/// Builds the user prompt wrapping the focused datasheet excerpt and optional engineer hint.
std::string BuildDatasheetExtractionUserPrompt(
    std::string_view datasheet_excerpt,
    std::string_view user_hint = {});

/// Runs AI datasheet extraction using any configured Lixteen AI provider (Gemini/DeepSeek/OpenAI/Claude/Antigravity/Codex).
DatasheetAiExtractedSpec RunAiDatasheetExtraction(
    const ai::AiEndpointConfig&         cfg,
    std::string_view                    datasheet_excerpt,
    std::string_view                    user_hint        = {},
    std::string_view                    api_key_override = {},
    const ai::AiHttpTransport&          transport        = {},
    const std::atomic<bool>*            cancel_flag      = nullptr,
    std::function<void(std::string_view)> progress_cb    = {});

/// Parses raw AI text (tolerating markdown fences or `<think>` blocks) into DatasheetAiExtractedSpec.
DatasheetAiExtractedSpec ParseDatasheetAiJson(std::string_view raw_ai_text);

/// Deterministically synthesizes standardized Lixteen Symbol (functional topology + multi-unit),
/// IPC-7351 Footprint (N + optional _HD), STEP/VRML 3D model, DFM audit, and PartRecord from extracted spec.
DatasheetAiBuildResult BuildLibraryAssetsFromAiDatasheet(
    const DatasheetAiExtractedSpec& extracted,
    const PartsDatabase*            existing_db = nullptr,
    const DatasheetAiBuildOptions&  opts        = {});

/// Convenience pipeline: parses raw AI JSON text then runs deterministic asset synthesis.
DatasheetAiBuildResult BuildLibraryAssetsFromAiDatasheetJson(
    std::string_view               raw_ai_text,
    const PartsDatabase*           existing_db = nullptr,
    const DatasheetAiBuildOptions& opts        = {});

/// Persists generated `.kicad_sym`, `.kicad_mod` (+ `_HD`), `.step`/`.wrl`, cached PDF, and SQLite DB records.
DatasheetAiCommitResult CommitDatasheetAiBuildToLibrary(
    const DatasheetAiBuildResult&   build,
    PartsDatabase&                  db,
    const std::filesystem::path&    user_lib_root,
    const std::filesystem::path&    source_pdf_path = {},
    const DatasheetAiCommitOptions& opts            = {});

}  // namespace lixteen::library
