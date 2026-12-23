#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lixteen::library
{

/// Describes one structured engineering parameter field for a component category.
struct CategoryParamFieldSpec
{
    std::string key;           ///< JSON key in params_json (e.g. "voltage_v", "isat_a", "platform")
    std::string label;         ///< Chinese UI label (e.g. "额定耐压", "饱和电流 Isat")
    std::string unit;          ///< Display unit (e.g. "V", "A", "mΩ", "%", "°C")
    std::string placeholder;   ///< Hint text (e.g. "16V / 25V / 50V")
    bool        is_numeric  = false;
    bool        is_filter   = false;  ///< Whether shown in dynamic category filter bar
    std::vector<std::string> quick_options;  ///< Quick dropdown / chip presets
};

/// Describes one of the 8 standardized component categories and its tailored schema.
struct CategorySchemaSpec
{
    std::string                         category_id;   ///< resistor | capacitor | inductor | discrete | power_ic | mcu_mpu | analog_logic | connector_mech
    std::string                         display_name;  ///< 电阻 | 电容 | 电感/磁珠 | 分立半导体 | 电源芯片 | 处理器/MCU | 模拟/接口 | 连接器/结构
    std::string                         sym_lib_nick;  ///< Canonical LX_SYM_* library
    std::vector<CategoryParamFieldSpec> fields;
};

/// Returns the full list of 8 standardized categories with category-specific fields & filter options.
const std::vector<CategorySchemaSpec>& AllCategorySchemas();

/// Returns the schema descriptor for a given category (handles legacy category aliases).
const CategorySchemaSpec& GetCategorySchema(std::string_view category);

/// Describes one extensible component category or subcategory (backed by SQLite `part_categories`).
struct PartCategoryRecord
{
    std::string code;              ///< e.g. "resistor", "memory", "memory/ddr", "custom_optics"
    std::string parent_code;       ///< "" for top-level macro category, or parent code for subcategory
    std::string display_name;      ///< e.g. "存储器", "DDR / LPDDR"
    int         sort_order = 100;
    bool        is_builtin = false;
    std::string sym_lib_nick;      ///< Default LX_SYM_* library nickname
    std::string facet_keys_json;   ///< JSON array of facet keys active for this category
};

/// One alternate manufacturer / supplier (AVL) row bound to a logical PartRecord (`part_alternates`).
struct PartAlternateRecord
{
    std::int64_t alt_id = 0;
    std::string  part_id;
    std::string  manufacturer;
    std::string  mpn;
    std::string  lcsc_part;
    std::string  jlcpcb_class = "Extended";
    int          stock        = -1;
    double       unit_price_cny = 0.0;
    std::string  price_tiers_json;
    std::string  datasheet_url;
    std::string  purchase_url;
    bool         is_primary       = false;
    std::int64_t updated_at_epoch = 0;
};

/// One selectable option inside a dynamic data-driven filter facet.
struct FacetOption
{
    std::string value;           ///< Internal filter token
    std::string label;           ///< Concise UI display label
    int         count    = 0;    ///< Matching item count
    double      sort_key = 0.0;  ///< Physical-unit sort key
};

/// One dynamic filter dropdown / chip group computed from the active catalog scope.
struct FacetGroup
{
    std::string              key;      ///< e.g. "package", "voltage_v", "spec_tag", "vin", "ripple", "height_mm", "extra:<k>"
    std::string              label;    ///< Concise Chinese label
    std::vector<FacetOption> options;
};

struct SymbolRecord
{
    std::string symbol_id;            ///< Canonical global ID, e.g. LX_SYM_Passive:R or LX_SYM_User:MY_IC
    std::string lib_nick;             ///< Global symbol library nickname (LX_SYM_*)
    std::string symbol_name;          ///< Item name inside library (e.g. R, D_Schottky, AMS1117-3.3)
    std::string display_name;         ///< Clear Chinese display label
    std::string category;             ///< passive | discrete | power_ic | mcu_mpu | analog_logic | connector | power_net | user
    std::string archetype;            ///< resistor | capacitor | inductor | diode | schottky | led | tvs | nmos | pmos | npn | pnp | ic | connector | power
    std::string reference_prefix;     ///< R | C | L | D | Q | U | J | Y | SW | #PWR
    int         pin_count  = 0;
    int         unit_count = 1;       ///< >1 for multi-unit partitioned MCUs
    std::string default_footprint_id; ///< Default global footprint ID (e.g. R_0603, D_SOD123)
    std::string description;
    std::string keywords;
    std::string source_kind = "builtin";  ///< builtin | user | lcsc | ai (always global!)
    std::filesystem::path disk_sym_lib_path;
    int                   revision         = 1;
    std::int64_t          updated_at_epoch = 0;
    std::string           verify_status    = "verified";  ///< verified | unverified | error
    std::string           verified_note;
};

struct SymbolFilterQuery
{
    std::string search_query;
    std::string category;        ///< "" | passive | discrete | power_ic | mcu_mpu | analog_logic | connector | power_net | user
    std::string source_kind;     ///< "" | builtin | user | lcsc | ai
    bool        multi_unit_only = false;
    std::string verify_status;   ///< "" | verified | unverified | error
    std::string sort_mode;       ///< "" | default | recent | pins_asc
};

struct FootprintRecord
{
    std::string footprint_id;
    std::string standard_code;
    std::string display_name;
    std::string package_family;   ///< chip | sot_sod | soic_tssop | qfn_qfp | power_ind | connector | crystal_sw
    std::string mount_type;       ///< SMD | THT | MECH
    int         pin_count = 0;
    double      pitch_mm  = 0.0;
    double      body_w_mm = 0.0;
    double      body_h_mm = 0.0;
    std::string ipc_density = "N";
    std::string keywords;
    std::string description;
    std::string kicad_fpid;
    std::string source_kind = "builtin";  ///< builtin | project | user | lcsc | ai
    std::filesystem::path disk_mod_path;
    std::filesystem::path model_3d_path;
    int                   revision         = 1;
    std::int64_t          updated_at_epoch = 0;
    // Schema v3 unified naming & density extensions
    std::string density_tier = "N";       ///< N | HD | HS
    std::string base_footprint_id;        ///< Density-stripped base ID (e.g. C_0402 for C_0402_HD)
    double      body_z_mm        = 0.0;   ///< 3D height along +Z
    double      silk_width_mm    = 0.10;  ///< Fine silkscreen stroke width (mm)
    std::string geom_fingerprint;         ///< Deterministic geometric hash for dedup
    std::string aliases_json;             ///< JSON array of legacy KiCad/AD/EasyEDA names
    // Schema v5 verification state
    std::string verify_status = "verified";  ///< verified | unverified | error
    std::string verified_note;
};

struct PartRecord
{
    std::string part_id;
    std::string category;         ///< Macro or subcategory code from part_categories
    std::string title;
    std::string symbol_lib_id;
    std::string value;
    std::string footprint_id;
    std::string package_code;
    std::string mpn;
    std::string manufacturer;
    std::string lcsc_part;
    std::string jlcpcb_class = "Basic";   ///< Basic | Extended | Custom
    std::string specs;
    std::string datasheet_url;
    std::string keywords;
    bool        is_favorite    = false;
    bool        is_user_custom = false;
    int         revision         = 1;
    std::int64_t updated_at_epoch = 0;
    std::string sync_source = "builtin";  ///< builtin | wizard | schematic_writeback | lcsc | project_ingest | ai_datasheet | user
    // Schema v3 commercial, media, procurement & category-specific technical fields
    std::string  params_json;             ///< JSON object of category-specific specs
    int          lcsc_stock          = -1;   ///< LCSC live stock count (-1 = unknown)
    double       lcsc_price_cny      = 0.0;  ///< LCSC unit reference price (CNY)
    std::string  price_tiers_json;        ///< JSON array [{"qty":1,"price":0.01}, ...]
    std::int64_t market_updated_at   = 0;    ///< Epoch seconds when stock/price last refreshed
    std::string  datasheet_local_path;    ///< Cached local PDF path
    std::string  image_url;               ///< Remote real-photo URL (e.g. LCSC photo)
    std::string  image_local_path;        ///< Local cached / user-pasted product photo path
    std::string  purchase_url;            ///< Primary purchase URL (LCSC / Taobao / 1688 / DigiKey)
    std::string  purchase_links_json;     ///< Additional procurement links JSON array
    // Indexed numeric / attribute filter columns (auto-derived from params_json / specs if unset)
    double      voltage_rating_v  = 0.0;  ///< Rated V (cap) / Vr (diode) / Vds (MOS) / Vin max (power IC)
    double      current_rating_a  = 0.0;  ///< Isat (inductor) / If (diode) / Id (MOS) / Iout (power IC)
    double      power_rating_w    = 0.0;  ///< Resistor W / TVS W
    double      tolerance_pct     = 0.0;  ///< Resistance/Cap tolerance % (e.g. 1.0, 5.0, 10.0)
    double      dcr_or_rds_mohm   = 0.0;  ///< Inductor DCR (mOhm) or MOS Rds(on) (mOhm)
    double      efficiency_pct    = 0.0;  ///< Power IC peak efficiency %
    int         temp_max_c        = 0;    ///< Max operating temperature (e.g. 85, 105, 125)
    std::string spec_tag;                 ///< Dielectric (C0G/X7R/X5R), topology (Buck/LDO), platform (ARM/RISC-V), subtype (NMOS/TVS)
    // Schema v5 height, power-IC Vin/Vout/Ripple, custom facets & verification state
    double      height_mm        = 0.0;         ///< Component height along +Z (mm), synced with footprint body_z_mm
    std::string verify_status    = "verified";  ///< verified | unverified | error
    std::string verified_note;
    std::string vin_range;                      ///< Power IC input voltage range (e.g. "4.5~17V")
    std::string vout_range;                     ///< Power IC output voltage (e.g. "3.3V" or "0.76~7V")
    double      ripple_mv        = 0.0;         ///< Power IC output ripple (mVpp)
    std::string subcategory;                    ///< Optional subcategory code (e.g. "memory/ddr", "power_ic/buck")
    std::string extra_specs_json;               ///< Arbitrary JSON key-value specs for custom categories
};

struct SchematicComponentSyncInput
{
    std::string ref;
    std::string lib_id;
    std::string value;
    std::string footprint;
    std::string lcsc_part;
    std::string mpn;
    std::string manufacturer;
    std::string package_code;
    std::string specs;
    std::string datasheet_url;
    std::string part_id;
};

enum class SchematicSyncStateKind : int
{
    Unlinked         = 0,  ///< No matching library record yet
    Synced           = 1,  ///< Matches local library record
    SchematicDiffers = 2,  ///< Schematic parameters/footprint differ from local library -> ready to write back
    StaleCopyConflict = 3  ///< Value/Footprint was edited after copy, contradicting stale LCSC/MPN/PartID!
};

struct SchematicSyncEvaluation
{
    SchematicSyncStateKind state = SchematicSyncStateKind::Unlinked;
    std::string            matched_part_id;
    int                    db_revision = 0;
    std::string            diff_summary;
};

/// Result of matching a schematic component strictly by (Category/Ref, Value, Base Footprint)
/// while ignoring any stale copied LCSC/MPN/PartID fields.
struct ValueFootprintRematchResult
{
    bool                           has_stale_conflict         = false;
    std::string                    conflict_reason;
    const PartRecord*              best_match                 = nullptr;
    std::vector<const PartRecord*> candidates;
    bool                           multiple_ratings_ambiguous = false;
};

struct FootprintPadPreview
{
    std::string number;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    double      w_mm = 0.0;
    double      h_mm = 0.0;
    double      rot_deg = 0.0;
    double      drill_mm = 0.0;
    bool        is_thru_hole = false;
    bool        is_circle    = false;
};

struct FootprintPreviewGeometry
{
    std::vector<FootprintPadPreview>    pads;
    std::vector<std::array<double, 4>>  silk_lines;   ///< Real F.SilkS segments (x1, y1, x2, y2) from .kicad_mod
    double                              body_w_mm = 2.0;
    double                              body_h_mm = 1.25;
    double                              crtyd_w_mm = 3.0;
    double                              crtyd_h_mm = 2.0;
    double                              pitch_mm = 0.0;
    int                                 smd_pad_count = 0;
    int                                 tht_pad_count = 0;
    bool                                from_real_disk_file = false;
    bool                                missing_disk_mod    = false;
};

struct FootprintComponentFilterSpec
{
    std::string              component_kind;  ///< "capacitor" | "resistor" | "inductor" | "led" | "diode" | "transistor" | "ic" | "connector" | "crystal_clock" | "switch_relay" | ""
    std::string              ref;
    std::string              symbol_lib_id;
    std::string              value;
    std::string              current_fpid;
    int                      pin_count = 0;
    std::vector<std::string> wildcard_fp_filters;
    bool                     strict_enabled = true;
};

struct FootprintFilterQuery
{
    std::string                  search_query;
    std::string                  mount_type;       ///< "" | SMD | THT | MECH
    std::string                  package_family;   ///< "" | chip | sot_sod | soic_tssop | qfn_qfp | power_ind | connector | crystal_sw
    int                          exact_pin_count = 0;
    int                          min_pin_count   = 0;
    int                          max_pin_count   = 0;
    double                       pitch_mm        = 0.0;  ///< 0 = any
    std::string                  source_kind;      ///< "" | builtin | project | user | lcsc | ai
    std::string                  density_tier;     ///< "" = standard N only (default), "ALL" = N+HD+HS, "N", "HD", "HS"
    bool                         has_3d_only     = false;
    bool                         global_only     = false;  ///< When true, excludes temporary per-project caches (source_kind == "project")
    double                       max_height_mm   = 0.0;    ///< 0 = any; >0 = body_z_mm <= max_height_mm
    std::string                  verify_status;            ///< "" | verified | unverified | error
    std::string                  sort_mode;                ///< "" | default | recent | pins_asc | height_asc
    FootprintComponentFilterSpec comp_filter;              ///< Optional strict component-type footprint filter
};

struct PartFilterQuery
{
    std::string search_query;
    std::string category;
    std::string symbol_lib_id;
    std::string footprint_id;
    std::string package_code;
    bool        jlcpcb_basic_only        = false;
    bool        favorites_only           = false;
    bool        favorites_or_custom_only = false;
    // Schema v3 category-specific dynamic filters
    double      min_voltage_v        = 0.0;
    double      exact_voltage_v      = 0.0;   ///< >0: match voltage_rating_v == exact_voltage_v (±5% tol)
    double      min_current_a        = 0.0;
    double      max_dcr_or_rds_mohm  = 0.0;
    double      min_efficiency_pct   = 0.0;
    double      max_tolerance_pct    = 0.0;
    int         min_temp_max_c       = 0;
    std::string spec_tag;            ///< Dielectric / Topology / Platform / Subtype
    std::string primary_value_filter; ///< Normalized primary value filter (e.g. "22uF", "0.1uF", "10k")
    bool        in_stock_only        = false;
    // Schema v5 height, power-IC Vin/Vout/Ripple, verification, source, sort & custom facets
    double      max_height_mm        = 0.0;   ///< 0 = any; >0 = height_mm <= max_height_mm (strict mechanical limit)
    std::string vin_filter;                   ///< Power IC Vin range or rail (e.g. "5V", "12V", "24V", "4.5~17V")
    std::string vout_filter;                  ///< Power IC Vout (e.g. "3.3V", "5V", "可调")
    double      max_ripple_mv        = 0.0;   ///< Power IC max output ripple (mVpp), e.g. 10, 20, 50
    std::string verify_status;                ///< "" | verified | unverified | error
    std::string sync_source;                  ///< "" | builtin | lcsc | project_ingest | ai_datasheet | user
    std::string sort_mode;                    ///< "" | default | recent | height_asc | value_asc | stock_desc
    std::vector<std::pair<std::string, std::string>> extra_facet_filters;  ///< Custom key=value filters
};

struct ParsedComponentSpec
{
    std::string category;              ///< Inferred category ("capacitor", "resistor", "inductor", "discrete", ...)
    std::string primary_value;         ///< Primary electrical value or model (e.g. "22uF", "10k", "4.7uH")
    std::string primary_value_norm;    ///< Normalized primary value (e.g. "22u", "10k", "4.7uh")
    std::string package_code;          ///< Normalized package (e.g. "0805", "0603", "sot-23-3")
    double      voltage_v       = 0.0; ///< Rated voltage in V (e.g. 25.0 from "22uF 25V" or "22uF/25V")
    double      tolerance_pct   = 0.0; ///< Tolerance % (e.g. 1.0, 5.0, 10.0, 20.0)
    double      current_a       = 0.0; ///< Current rating in A (e.g. 3.0 from "4.7uH 3A")
    double      power_w         = 0.0; ///< Power rating in W (e.g. 0.25 from "10k 1/4W")
    std::string dielectric;            ///< Dielectric / spec tag (e.g. "C0G", "X7R", "X5R", "NP0")
    bool        voltage_from_value = false; ///< True when voltage_v came directly from the Value string
    bool        has_compound_params = false; ///< True when Value itself included rating/package/dielectric tokens
};

std::string NormalizeComponentValueToken(std::string_view raw);
std::string NormalizePackageToken(std::string_view raw);
/// Converts a physical component value (e.g. "0R5", "4.7k", "22pF", "100nF", "47uF", "2.2uH") into a sortable scalar.
double ParsePhysicalValueSortKey(std::string_view raw);

/// Parses compound schematic values like "22uF 25V", "22uF/25V X5R", "10k 1% 1/4W", "4.7uH 3A"
/// alongside ref/lib_id, footprint, and optional specs into structured filter parameters.
ParsedComponentSpec ParseComponentValueAndSpecs(std::string_view ref_or_lib,
                                                std::string_view value,
                                                std::string_view footprint = {},
                                                std::string_view specs     = {});

/// Derives indexed numeric & tag columns on `rec` from its `params_json`, `specs`, and `value`.
void PopulatePartIndexedParameters(PartRecord& rec);

/// Strips library prefix, density suffix (_HD/_HS/_M/_N/_HandSolder), and KiCad _XXXXMetric/_Pad* suffixes
/// to produce the lowercase canonical footprint base stem (e.g. "c_0402", "r_0402", "r_jumper_0402", "l_0402", "led_0402", "cp_elec_4x5.4").
std::string CanonicalFootprintBaseStem(std::string_view raw_fp_id);

/// Returns true if `p` uses the canonical base footprint of `targetFpId` (strictly distinguishing C_0402 vs R_0402 vs R_Jumper_0402 vs L_0402 vs LED_0402).
bool PartUsesCanonicalFootprint(const PartRecord& p, std::string_view targetFpId);

/// Infers strict component-type footprint filtering rules from schematic/PCB component context.
FootprintComponentFilterSpec InferFootprintComponentFilter(
    std::string_view                ref,
    std::string_view                symbol_lib_id,
    std::string_view                value,
    std::string_view                current_fpid,
    const std::vector<std::string>& wildcard_fp_filters = {},
    int                             pin_count           = 0);

/// Returns Chinese UI label for a component_kind (e.g. "电容封装", "电阻封装", "电感/磁珠封装", "LED 封装").
std::string FootprintComponentKindLabelZh(std::string_view component_kind);

/// Returns true when `fp` is allowed under the strict component-type footprint filter `spec`.
bool FootprintMatchesComponentFilter(const FootprintRecord& fp, const FootprintComponentFilterSpec& spec);

class PartsDatabase
{
public:
    PartsDatabase() = default;
    ~PartsDatabase();

    PartsDatabase(const PartsDatabase&) = delete;
    PartsDatabase& operator=(const PartsDatabase&) = delete;

    bool Open(const std::filesystem::path& sqlite_path, std::string* out_err = nullptr);
    void Close();

    bool IsOpen() const noexcept { return m_open; }
    bool IsSqliteBacked() const noexcept { return m_sqliteBacked; }
    const std::filesystem::path& DatabasePath() const noexcept { return m_dbPath; }

    void ScanExternalPrettyDirectories(
        const std::vector<std::pair<std::string, std::filesystem::path>>& nick_and_pretty_dirs);
    void ScanExternalPrettyDirectories(
        const std::vector<std::pair<std::string, std::filesystem::path>>& nick_and_pretty_dirs,
        bool                                                              force);

    /// Scans the user's GLOBAL library folder (e.g. %APPDATA%/kicad/10.0/libraries) for global
    /// .kicad_sym libraries and .pretty footprint folders (NOT per-project temp caches).
    void ScanGlobalUserLibraries(const std::filesystem::path& user_lib_root);
    void ScanGlobalUserLibraries(const std::filesystem::path& user_lib_root,
                                 bool                         force);

    std::vector<SymbolRecord>    QuerySymbols(const SymbolFilterQuery& query) const;
    std::vector<FootprintRecord> QueryFootprints(const FootprintFilterQuery& query) const;
    std::vector<PartRecord>      QueryParts(const PartFilterQuery& query) const;
    std::vector<PartRecord>      FindPartsForFootprint(std::string_view footprint_id_or_code) const;
    std::vector<PartRecord>      FindPartsForSymbol(std::string_view symbol_id_or_name) const;
    int                          CountPartsUsingFootprint(std::string_view footprint_id_or_code) const;
    int                          CountPartsUsingSymbol(std::string_view symbol_id_or_name) const;

    const SymbolRecord*    FindSymbol(std::string_view symbol_id_or_name) const;
    const FootprintRecord* FindFootprint(std::string_view id_or_fpid_or_code) const;
    const FootprintRecord* FindFootprintByGeometryFingerprint(std::string_view fingerprint) const;
    const PartRecord*      FindPart(std::string_view part_id) const;
    const PartRecord*      FindPartByLcscOrMpn(std::string_view lcsc, std::string_view mpn = {}) const;

    /// Thread-safe value-returning lookup variants for background worker threads.
    std::optional<FootprintRecord> FindFootprintCopy(std::string_view id_or_fpid_or_code) const;
    std::optional<FootprintRecord> FindFootprintByGeometryFingerprintCopy(std::string_view fingerprint) const;
    std::optional<PartRecord>      FindPartCopy(std::string_view part_id) const;
    std::optional<PartRecord>      FindPartByLcscOrMpnCopy(std::string_view lcsc, std::string_view mpn = {}) const;

    /// Finds the highest-confidence BOM part matching reference/lib, value, footprint, LCSC or MPN.
    const PartRecord* MatchBestPart(std::string_view ref_or_lib,
                                    std::string_view value,
                                    std::string_view footprint = {},
                                    std::string_view lcsc      = {},
                                    std::string_view mpn       = {}) const;

    /// Matches strictly by (ref/lib category, Value, density-agnostic Base Footprint), ignoring stale copied
    /// LCSC/MPN/PartID, and detects copy-edit conflicts + multi-voltage ambiguity.
    ValueFootprintRematchResult MatchByValueAndFootprint(
        std::string_view ref_or_lib,
        std::string_view value,
        std::string_view footprint,
        std::string_view current_lcsc    = {},
        std::string_view current_mpn     = {},
        std::string_view current_part_id = {},
        std::string_view current_specs   = {}) const;

    bool UpsertGlobalSymbol(const SymbolRecord& rec, std::string* out_err = nullptr);
    bool DeleteGlobalSymbol(std::string_view             symbol_id,
                            std::string*                 out_err  = nullptr,
                            const std::filesystem::path& lib_root = {});
    bool UpsertCustomFootprint(const FootprintRecord& rec, std::string* out_err = nullptr);
    bool DeleteGlobalFootprint(std::string_view             footprint_id,
                               std::string*                 out_err  = nullptr,
                               const std::filesystem::path& lib_root = {});
    bool UpsertCustomPart(const PartRecord& rec, std::string* out_err = nullptr);
    bool DeleteCustomPart(std::string_view part_id, std::string* out_err = nullptr);
    bool SetPartCategory(std::string_view part_id,
                         std::string_view category_or_subcat,
                         std::string*     out_err = nullptr);
    bool RestoreAllDeletedBuiltins(const std::filesystem::path& lib_root           = {},
                                   int*                         out_restored_count = nullptr,
                                   std::string*                 out_err            = nullptr);
    int  DeletedBuiltinCount() const;
    bool SetPartFavorite(std::string_view part_id, bool favorite);
    bool SetPartVerifyStatus(std::string_view part_id,
                             std::string_view verify_status,
                             std::string_view verified_note = {},
                             std::string*     out_err       = nullptr);
    bool SetSymbolVerifyStatus(std::string_view symbol_id,
                               std::string_view verify_status,
                               std::string_view verified_note = {},
                               std::string*     out_err       = nullptr);
    bool SetFootprintVerifyStatus(std::string_view footprint_id,
                                  std::string_view verify_status,
                                  std::string_view verified_note = {},
                                  std::string*     out_err       = nullptr);
    bool UpdatePartMarketInfo(std::string_view part_id,
                              int              lcsc_stock,
                              double           lcsc_price_cny,
                              std::string_view price_tiers_json,
                              std::string_view datasheet_url = {},
                              std::string_view image_url     = {},
                              std::string*     out_err       = nullptr);

    // Extensible Category Tree (`part_categories`)
    std::vector<PartCategoryRecord>    ListCategories() const;
    std::optional<PartCategoryRecord>  FindCategory(std::string_view code) const;
    bool UpsertCategory(const PartCategoryRecord& rec, std::string* out_err = nullptr);
    bool DeleteCategoryAndMigrateParts(std::string_view code,
                                       std::string_view target_category_code = "custom",
                                       std::string*     out_err              = nullptr);
    int  CountPartsInCategoryTree(std::string_view category_code) const;

    // Multi-Vendor AVL Alternates (`part_alternates`)
    std::vector<PartAlternateRecord> GetPartAlternates(std::string_view part_id) const;
    int                              CountPartAlternates(std::string_view part_id) const;
    bool UpsertPartAlternate(const PartAlternateRecord& alt,
                             std::int64_t*              out_alt_id = nullptr,
                             std::string*               out_err    = nullptr);
    bool SetPrimaryPartAlternate(std::string_view part_id,
                                 std::int64_t     alt_id,
                                 std::string*     out_err = nullptr);
    bool DeletePartAlternate(std::int64_t alt_id, std::string* out_err = nullptr);

    // Dynamic Data-Driven Facets (True physical-unit sorting + live counts)
    std::vector<FacetGroup> ComputePartFacets(const PartFilterQuery& scope_query) const;
    std::vector<FacetGroup> ComputeFootprintFacets(const FootprintFilterQuery& scope_query) const;

    // 3D Model Management (bind local STEP/WRL, generate parametric STEP, unbind + auto height_mm sync)
    bool BindLocal3dModelToFootprint(std::string_view             footprint_id_or_fpid,
                                     const std::filesystem::path& source_3d_file,
                                     const std::filesystem::path& lib_root,
                                     std::array<double, 3>        offset_mm = {{0.0, 0.0, 0.0}},
                                     std::array<double, 3>        rot_deg   = {{0.0, 0.0, 0.0}},
                                     std::string*                 out_err   = nullptr);
    bool GenerateParametricStepForFootprint(std::string_view             footprint_id_or_fpid,
                                            const std::filesystem::path& lib_root,
                                            double                       height_mm_override = 0.0,
                                            std::string*                 out_err            = nullptr);
    bool Unbind3dModelFromFootprint(std::string_view footprint_id_or_fpid,
                                    std::string*     out_err = nullptr);

    /// Compares a live schematic component against the local library to detect drift / stale-copy conflicts.
    SchematicSyncEvaluation EvaluateSchematicSyncStatus(const SchematicComponentSyncInput& input) const;

    /// Reconciles hidden LCSC / MPN / Manufacturer / Specs fields whenever a component's Value or Footprint
    /// is modified across any schematic editing path (inline edit, inspector, footprint picker, E24 step, format brush).
    enum class SkuReconcileAction
    {
        KeepExisting,
        AutoUpdatedSku,
        ClearStaleSku,
    };

    struct SkuReconcileInput
    {
        std::string ref_prefix;
        std::string new_value;
        std::string new_footprint;
        std::string current_lcsc;
        std::string current_mpn;
        std::string current_voltage;
        std::string current_tolerance;
    };

    struct SkuReconcileResult
    {
        SkuReconcileAction action = SkuReconcileAction::KeepExisting;
        std::string        lcsc;
        std::string        mpn;
        std::string        manufacturer;
        std::string        specs;
        std::string        part_id;
        std::string        package_code;
        std::string        cleared_stale_lcsc;
        std::string        cleared_stale_mpn;
        std::string        reason;
    };

    SkuReconcileResult ReconcileComponentSkuOnParamChange(const SkuReconcileInput& aInput) const;

    /// Registers or retrieves the active process-lifetime PartsDatabase (falling back to a thread-safe
    /// in-memory builtin-seeded PartsDatabase when called from eeschema tools or standalone unit tests).
    static void                 SetGlobalActiveInstance(const PartsDatabase* aDb) noexcept;
    static const PartsDatabase& ActiveOrBuiltinInstance();

    /// Synchronizes schematic component edits (value, footprint, LCSC, MPN, manufacturer, specs, datasheet)
    /// back into the local SQLite parts library with automatic revision increment and timestamping.
    bool WritebackFromSchematicComponent(const SchematicComponentSyncInput& input,
                                         std::string*                       out_part_id      = nullptr,
                                         int*                               out_new_revision = nullptr,
                                         std::string*                       out_err          = nullptr);

    bool ExportCatalogJson(const std::filesystem::path& path, bool custom_only = false) const;
    bool ImportCatalogJson(const std::filesystem::path& path,
                           int* out_imported_count = nullptr,
                           std::string* out_err = nullptr);
    bool ExportPartsCsvUtf8Bom(const std::filesystem::path& path) const;

    /// Exports user custom catalog + user .kicad_sym/.pretty/.3dshapes/photos/datasheets into one portable ZIP.
    bool ExportPortableLibraryBundleZip(const std::filesystem::path& zip_path,
                                        const std::filesystem::path& user_lib_root,
                                        std::string*                 out_err = nullptr) const;

    FootprintPreviewGeometry GetFootprintPreview(std::string_view footprint_id_or_fpid) const;

    std::size_t TotalSymbolCount() const
    {
        std::shared_lock<std::shared_mutex> lk(m_mutex);
        return m_symbols.size();
    }
    std::size_t TotalFootprintCount() const
    {
        std::shared_lock<std::shared_mutex> lk(m_mutex);
        return m_footprints.size();
    }
    std::size_t TotalPartCount() const
    {
        std::shared_lock<std::shared_mutex> lk(m_mutex);
        return m_parts.size();
    }

private:
    bool openSqliteAndSync(const std::filesystem::path& db_path, std::string* out_err);
    void seedBuiltinsIntoMemoryAndDb();
    bool persistSymbolRow(const SymbolRecord& rec, std::string* out_err);
    bool deleteSymbolRow(std::string_view symbol_id, std::string* out_err);
    bool persistFootprintRow(const FootprintRecord& rec, std::string* out_err);
    bool deleteFootprintRow(std::string_view footprint_id, std::string* out_err);
    bool persistPartRow(const PartRecord& rec, std::string* out_err);
    bool deletePartRow(std::string_view part_id, std::string* out_err);
    bool saveJsonFallback() const;
    bool loadJsonFallback();
    void closeLocked();

    std::vector<SymbolRecord>    querySymbolsLocked(const SymbolFilterQuery& query) const;
    std::vector<FootprintRecord> queryFootprintsLocked(const FootprintFilterQuery& query) const;
    std::vector<PartRecord>      queryPartsLocked(const PartFilterQuery& query) const;
    bool exportCatalogJsonLocked(const std::filesystem::path& path, bool custom_only) const;
    bool importCatalogJsonLocked(const std::filesystem::path& path,
                                 int*                         out_imported_count,
                                 std::string*                 out_err);

    const SymbolRecord*    findSymbolLocked(std::string_view symbol_id_or_name) const;
    const FootprintRecord* findFootprintLocked(std::string_view id_or_fpid_or_code) const;
    const FootprintRecord* findFootprintByGeometryFingerprintLocked(std::string_view fingerprint) const;
    const PartRecord*      findPartLocked(std::string_view part_id) const;
    const PartRecord*      findPartByLcscOrMpnLocked(std::string_view lcsc, std::string_view mpn = {}) const;
    const PartRecord*      matchBestPartLocked(std::string_view ref_or_lib,
                                               std::string_view value,
                                               std::string_view footprint,
                                               std::string_view lcsc,
                                               std::string_view mpn) const;
    ValueFootprintRematchResult matchByValueAndFootprintLocked(std::string_view ref_or_lib,
                                                               std::string_view value,
                                                               std::string_view footprint,
                                                               std::string_view current_lcsc,
                                                               std::string_view current_mpn,
                                                               std::string_view current_part_id,
                                                               std::string_view current_specs) const;
    SchematicSyncEvaluation evaluateSchematicSyncStatusLocked(const SchematicComponentSyncInput& input) const;
    SkuReconcileResult      reconcileComponentSkuOnParamChangeLocked(const SkuReconcileInput& aInput) const;
    bool upsertCustomFootprintLocked(const FootprintRecord& rec, std::string* out_err);
    bool upsertCustomPartLocked(const PartRecord& rec, std::string* out_err);

    void seedCategoriesIntoMemoryAndDb();
    void loadDeletedBuiltinsLocked();
    bool recordDeletedBuiltinLocked(std::string_view kind, std::string_view item_id);
    bool clearDeletedBuiltinLocked(std::string_view kind, std::string_view item_id);
    bool isBuiltinDeletedLocked(std::string_view kind, std::string_view item_id) const;
    void seedPrimaryAlternatesIfEmpty();
    void syncPartHeightsFromFootprintsLocked();
    bool persistCategoryRow(const PartCategoryRecord& rec, std::string* out_err);
    bool deleteCategoryRow(std::string_view code, std::string* out_err);
    bool persistAlternateRow(PartAlternateRecord& rec, std::string* out_err);
    bool deleteAlternateRow(std::int64_t alt_id, std::string* out_err);
    bool deleteAlternatesForPartLocked(std::string_view part_id);
    bool partMatchesCategoryTreeLocked(const PartRecord& p, std::string_view cat_code_lower) const;
    void invalidateReuseCacheLocked() const;
    void ensureReuseCacheLocked() const;

    mutable std::shared_mutex                    m_mutex;
    std::filesystem::path                        m_dbPath;
    void*                                        m_sqlite = nullptr;
    bool                                         m_open = false;
    bool                                         m_sqliteBacked = false;
    std::set<std::pair<std::string, std::string>> m_deletedBuiltins;
    std::vector<PartCategoryRecord>              m_categories;
    std::vector<PartAlternateRecord> m_alternates;
    std::vector<SymbolRecord>        m_symbols;
    std::vector<FootprintRecord>     m_builtinFootprints;
    std::vector<FootprintRecord>     m_footprints;
    std::vector<PartRecord>          m_parts;

    mutable std::mutex                                   m_reuseCacheMutex;
    mutable bool                                         m_reuseCacheDirty = true;
    mutable std::size_t                                  m_cachedPartsCountSnapshot = 0;
    mutable std::size_t                                  m_cachedFootprintsCountSnapshot = 0;
    mutable std::size_t                                  m_cachedAlternatesCountSnapshot = 0;
    mutable std::unordered_map<std::string, int>         m_cachedFpReuseCounts;
    mutable std::unordered_map<std::string, int>         m_cachedSymReuseCounts;
    mutable std::unordered_map<std::string, int>         m_cachedAltCounts;
    mutable std::unordered_map<std::string, std::string> m_cachedFpLookupToCanonicalBase;
    mutable std::vector<std::size_t>                     m_cachedLegacyEmptyFpPartIndices;

    std::chrono::steady_clock::time_point                m_lastGlobalScanTime{};
    std::filesystem::path                                m_lastGlobalScanRoot;
    std::uint64_t                                        m_lastGlobalScanMtimeSig = 0;
    std::chrono::steady_clock::time_point                m_lastExternalPrettyScanTime{};
    std::vector<std::pair<std::string, std::filesystem::path>> m_lastExternalPrettyDirs;
    std::uint64_t                                        m_lastExternalPrettyMtimeSig = 0;
};

/// Resolves the active writable global library root directory (<LibRoot>).
/// Reads `<user_settings_dir>/lixteen_library_config.json` ("library_root"); falls back to
/// `<user_settings_dir>/libraries` (default `%APPDATA%\LixteenEDA\10.0\libraries`).
std::filesystem::path ResolveActiveLibraryRoot(const std::filesystem::path& user_settings_dir);

/// Saves a custom global library root path into `<user_settings_dir>/lixteen_library_config.json`,
/// creates the canonical `{symbols,footprints,3dmodels,datasheets,photos}` subdirectories, and
/// optionally migrates (non-destructively, skip_existing) existing library files & SQLite DB from
/// the previous active root into `new_lib_root`.
bool SaveActiveLibraryRootConfig(const std::filesystem::path& user_settings_dir,
                                 const std::filesystem::path& new_lib_root,
                                 bool                         migrate_existing,
                                 std::string*                 out_err = nullptr);

/// Generates Lixteen native standardized libraries (LX_SYM_* / LX_FP_* / LX_3D_* with fine 0.10mm silkscreen,
/// standard + _HD high-density dual footprint variants, functional-topology & multi-unit MCU symbols) and
/// builds template/{sym-lib-table,fp-lib-table,design-block-lib-table}.
/// When `overwrite_existing == false` (default), existing user-modified `.kicad_sym`, `.kicad_mod`,
/// and `.step` files are preserved untouched across restarts and software upgrades!
bool ExportBuiltinStockLibraries(const std::filesystem::path& target_lib_root,
                                 std::string*                 out_err            = nullptr,
                                 bool                         overwrite_existing = false);

}  // namespace lixteen::library
