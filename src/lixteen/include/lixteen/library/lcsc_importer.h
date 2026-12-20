#pragma once

#include "lixteen/library/naming_standard.h"
#include "lixteen/library/parts_database.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

/// Compact search candidate returned by LCSC / EasyEDA catalog search.
struct LcscSearchItem
{
    std::string lcsc_part;
    std::string mpn;
    std::string manufacturer;
    std::string package_raw;
    std::string title;
    std::string category;
    std::string jlcpcb_class = "Extended";  ///< Basic | Extended
    int         stock        = -1;
    double      unit_price_cny = 0.0;
    std::string datasheet_url;
    std::string image_url;
};

/// Result of fetching and normalizing an LCSC / EasyEDA component (Symbol + Footprint + 3D + Market Data).
struct LcscFetchedComponent
{
    bool        ok = false;
    std::string error;

    // Commercial & technical metadata
    std::string lcsc_part;
    std::string mpn;
    std::string manufacturer;
    std::string title;
    std::string value;
    std::string category;
    std::string jlcpcb_class = "Extended";
    std::string specs;
    std::string params_json;
    int         lcsc_stock     = -1;
    double      lcsc_price_cny = 0.0;
    std::string price_tiers_json;
    std::string datasheet_url;
    std::string image_url;
    std::string purchase_url;
    std::string image_bytes;       ///< Optional downloaded product photo bytes (JPEG/PNG)
    std::string image_ext = ".jpg";

    // Original vs Standardized Lixteen naming
    std::string               raw_symbol_name;
    std::string               raw_footprint_name;
    std::string               standardized_symbol_name;
    std::string               target_sym_lib_nick;
    bool                      reuse_builtin_symbol         = false; ///< True when reusing clean built-in passive/discrete/crystal/switch symbol
    bool                      used_original_lcsc_symbol    = false; ///< True when 1:1 converted directly from EasyEDA/LCSC official symbol graphics
    bool                      used_original_lcsc_footprint = false; ///< True when 1:1 converted directly from EasyEDA/LCSC official footprint file
    int                       symbol_pin_count             = 0;
    int                       symbol_unit_count            = 1;
    std::string               reused_symbol_lib_id;                 ///< e.g. "LX_SYM_Passive:C", "LX_SYM_Passive:R"
    StandardizedFootprintName standardized_fp;
    std::string               geom_fingerprint;

    // Converted KiCad 10 native artifacts
    std::string kicad_sym_entry;       ///< Single (symbol "...") S-expr block
    std::string kicad_mod_text;        ///< Sanitized 0.10mm fine-silkscreen .kicad_mod
    std::string model_3d_wrl_text;     ///< Converted colored VRML 2.0 3D model (exact 1:1 mm -> 0.1in)
    std::string model_3d_step_text;    ///< Official CAD STEP AP214 3D model (preferred when available)
    std::string model_3d_uuid;
    bool        has_real_3d_model = false;
    double      model_height_mm   = 0.0; ///< Auto-extracted seated height Z_max - Z_min (mm)
    double      model_offset_x_mm = 0.0;
    double      model_offset_y_mm = 0.0;
    double      model_offset_z_mm = 0.0;
    double      model_rot_x_deg   = 0.0;
    double      model_rot_y_deg   = 0.0;
    double      model_rot_z_deg   = 0.0;

    // DFM audit & Database deduplication status
    FootprintDfmSanitizeResult dfm_audit;
    bool                       footprint_exists_in_db = false;
    std::string                existing_fp_id;
    bool                       part_exists_in_db      = false;
    std::string                existing_part_id;
};

struct LcscImportOptions
{
    std::string easyeda_api_base  = "https://easyeda.com";         ///< Override for loopback testing
    std::string easyeda_3d_base   = "https://modules.easyeda.com"; ///< Override for loopback testing
    std::string lcsc_api_base     = "https://wmsc.lcsc.com";       ///< Override for loopback testing
    std::string jlcpcb_search_url = "https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList";
    std::string jlcsearch_api_base = "https://jlcsearch.tscircuit.com";
    bool        download_3d                   = true;
    bool        download_photo                = true;
    bool        preserve_original_lcsc_symbol = true;  ///< True: 1:1 convert EasyEDA official symbol for ICs/connectors/modules (passives still reuse clean built-in symbols)
    bool        topology_arrange_symbol       = true;  ///< Fallback only when preserve_original_lcsc_symbol=false or raw symbol graphics absent
    bool        reuse_existing_footprint      = true;  ///< Reuse matching standard footprint if already in DB
    bool        reuse_only_standard_small_fp  = true;  ///< True: only reuse standard small chip passives (0201~1206/CP); ICs/connectors/special parts use 1:1 EasyEDA original footprint
    bool        overwrite_existing_part       = true;
    std::string override_fp_name;                  ///< Optional user-tweaked canonical footprint name
    std::string override_sym_name;                 ///< Optional user-tweaked canonical symbol name
    std::string extra_purchase_url;                ///< Optional Taobao/1688/custom link
    int         timeout_ms       = 15000;
};

struct LcscCommitResult
{
    bool                  ok = false;
    std::string           error;
    std::string           part_id;
    std::string           symbol_lib_id;
    std::string           footprint_fpid;
    bool                  reused_existing_footprint = false;
    std::filesystem::path saved_sym_lib_path;
    std::filesystem::path saved_mod_path;
    std::filesystem::path saved_3d_path;
    std::filesystem::path saved_photo_path;
};

/// Extracts a normalized LCSC part code (e.g. "C2040") from raw code, URL, or text. Returns empty if not found.
std::string ExtractLcscCodeFromInput(std::string_view raw_input);

/// Parses EasyEDA component JSON (`easyeda.com/api/products/C.../components`) + optional LCSC market JSON
/// + optional EasyEDA 3D OBJ/STEP text completely offline (also used internally by online fetcher and unit tests).
LcscFetchedComponent ParseEasyEdaComponentPayloads(
    std::string_view             lcsc_code,
    std::string_view             easyeda_component_json,
    std::string_view             lcsc_market_json = {},
    std::string_view             easyeda_3d_obj   = {},
    const PartsDatabase*         existing_db      = nullptr,
    const LcscImportOptions&     opts             = {},
    std::string_view             easyeda_3d_step  = {});

/// Converts EasyEDA Wavefront `.obj` (with embedded `newmtl`/`Kd` color statements) into KiCad VRML 2.0 `.wrl`.
std::string ConvertEasyEdaObjToVrml2(std::string_view obj_text,
                                     double           offset_x_mm = 0.0,
                                     double           offset_y_mm = 0.0,
                                     double           offset_z_mm = 0.0);

/// Fetches component symbol, footprint, 3D model, live stock/price, and product photo from LCSC/EasyEDA.
LcscFetchedComponent FetchLcscComponentFull(
    std::string_view         lcsc_input,
    const PartsDatabase*     existing_db = nullptr,
    const LcscImportOptions& opts        = {});

/// Parses JLCPCB SMT search JSON, jlcsearch JSON, or legacy EasyEDA productList JSON completely offline.
std::vector<LcscSearchItem> ParseLcscCatalogSearchPayload(
    std::string_view json_body,
    std::string_view query_hint = {});

/// Searches LCSC/EasyEDA catalog by keyword or part number (returns compact list for UI selection).
std::vector<LcscSearchItem> SearchLcscCatalog(
    std::string_view         query,
    std::string*             out_err = nullptr,
    const LcscImportOptions& opts    = {});

/// Refreshes ONLY live stock, unit price, price tiers, datasheet, and photo URL for an existing LCSC part.
bool FetchLcscMarketQuote(
    std::string_view         lcsc_code,
    int&                     out_stock,
    double&                  out_unit_price_cny,
    std::string&             out_price_tiers_json,
    std::string&             out_datasheet_url,
    std::string&             out_image_url,
    std::string*             out_err = nullptr,
    const LcscImportOptions& opts    = {});

/// Writes fetched LCSC symbol/footprint/3D/photo into `user_lib_root` (LX_SYM_User / LX_FP_User / LX_3D_User / photos)
/// and registers/updates the records inside `db`.
LcscCommitResult CommitLcscImportToLibrary(
    const LcscFetchedComponent&  fetched,
    PartsDatabase&               db,
    const std::filesystem::path& user_lib_root,
    const LcscImportOptions&     opts = {});

}  // namespace lixteen::library
