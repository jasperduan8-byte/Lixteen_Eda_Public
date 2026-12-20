#pragma once

#include <lixteen/contracts/library_contract.h>

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

// ============================================================================
// Lixteen Unified Standard Library Nicknames (8 Footprint + 8 Symbol + 3D)
// Single source of truth: lixteen::contracts::* in <lixteen/contracts/library_contract.h>
// ============================================================================
inline constexpr const char* kLxFpChip       = lixteen::contracts::kFpLibChip.data();
inline constexpr const char* kLxFpDiscrete   = lixteen::contracts::kFpLibDiscrete.data();
inline constexpr const char* kLxFpIcDual     = lixteen::contracts::kFpLibIcDual.data();
inline constexpr const char* kLxFpIcQuad     = lixteen::contracts::kFpLibIcQuad.data();
inline constexpr const char* kLxFpPowerInd   = lixteen::contracts::kFpLibPowerInd.data();
inline constexpr const char* kLxFpConn       = lixteen::contracts::kFpLibConn.data();
inline constexpr const char* kLxFpCrystalSw  = lixteen::contracts::kFpLibCrystalSw.data();
inline constexpr const char* kLxFpUser       = lixteen::contracts::kFpLibUser.data();

inline constexpr const char* kLxSymPowerNet    = lixteen::contracts::kSymLibPowerNet.data();
inline constexpr const char* kLxSymPassive     = lixteen::contracts::kSymLibPassive.data();
inline constexpr const char* kLxSymDiscrete    = lixteen::contracts::kSymLibDiscrete.data();
inline constexpr const char* kLxSymPowerIc     = lixteen::contracts::kSymLibPowerIc.data();
inline constexpr const char* kLxSymMcuMpu      = lixteen::contracts::kSymLibMcuMpu.data();
inline constexpr const char* kLxSymAnalogLogic = lixteen::contracts::kSymLibAnalogLogic.data();
inline constexpr const char* kLxSymConnMech    = lixteen::contracts::kSymLibConnMech.data();
inline constexpr const char* kLxSymUser        = lixteen::contracts::kSymLibUser.data();

/// Returns the canonical 3D shapes directory name (e.g., "LX_3D_Chip.3dshapes") for an LX_FP_* library.
std::string Model3dShapesDirForFpLib(std::string_view fp_lib_nick);

/// Returns all 8 standard footprint library nicknames in display priority order.
std::vector<std::string> AllStandardFootprintLibNicks();

/// Returns all 8 standard symbol library nicknames in display priority order.
std::vector<std::string> AllStandardSymbolLibNicks();

/// Maps a package_family ("chip", "sot_sod", "soic_tssop", "qfn_qfp", "power_ind", "connector", "crystal_sw")
/// to the canonical LX_FP_* library nickname.
std::string StandardFpLibNickForFamily(std::string_view package_family);

/// Maps a part category ("resistor", "capacitor", "inductor", "discrete", "power_ic", "mcu_mpu",
/// "analog_logic", "connector_mech") to the canonical LX_SYM_* library nickname.
std::string StandardSymLibNickForCategory(std::string_view category);

/// Normalizes legacy category aliases ("basic", "mos_bjt", "diode_protection", "connector") to the
/// 8 standardized engineering categories.
std::string NormalizePartCategory(std::string_view raw_category,
                                  std::string_view ref_or_symbol_hint = {},
                                  std::string_view value_hint         = {});

// ============================================================================
// Footprint Density Tier & BOM Merging Normalization
// ============================================================================

/// Extracts density tier from a footprint name/FPID: "HD" (high-density / IPC-L), "HS" (hand-solder / IPC-M), or "N".
std::string ExtractFootprintDensityTier(std::string_view fp_or_fpid);

/// Strips density suffixes (_HD, _HS, _L, _N, _M, _HandSolder, _Compact) while preserving any "Lib:" prefix.
std::string StripFootprintDensitySuffix(std::string_view fp_or_fpid);

/// Switches a footprint name or FPID to the requested density tier ("N", "HD", "HS").
std::string ApplyFootprintDensitySuffix(std::string_view fp_or_fpid, std::string_view target_tier);

/// Returns a canonical, density-agnostic base package token for BOM grouping and Part matching.
/// Guarantees that e.g. "LX_FP_Chip:C_0402", "LX_FP_Chip:C_0402_HD", and "Capacitor_SMD:C_0402_1005Metric"
/// all produce the exact same BOM grouping package key.
std::string NormalizeBomBasePackage(std::string_view raw_fp, bool compact_jlcpcb_badge = false);

/// Extracts normalized key electrical qualifiers (rated voltage, dielectric, tolerance, saturation current)
/// from value & specs so BOM merging combines HD & non-HD of the same rating while never merging e.g. 16V & 50V.
std::string ExtractBomElectricalRatingKey(std::string_view value, std::string_view specs);

// ============================================================================
// Unified Footprint & Symbol Naming Standardizer
// ============================================================================

struct StandardizedFootprintName
{
    std::string lib_nick;        ///< Canonical LX_FP_* library nickname
    std::string fp_name;         ///< Canonical footprint name (with _HD/_HS if applicable)
    std::string base_fp_name;    ///< Canonical name without density suffix
    std::string full_fpid;       ///< lib_nick + ":" + fp_name
    std::string package_family;  ///< chip | discrete | ic_dual | ic_quad | power_ind | conn | crystal_sw
    std::string density_tier;    ///< N | HD | HS
    std::string model_3d_uri;    ///< ${KICAD10_3DMODEL_DIR}/LX_3D_*.3dshapes/<base_fp_name>.step
    bool        is_reusable_std = true;  ///< true for generic reusable geometric packages, false for MOD_/SPEC_
};

/// Normalizes any KiCad, Altium, EasyEDA/LCSC, or custom footprint name + optional geometric hints
/// into the unified Lixteen naming standard.
StandardizedFootprintName NormalizeFootprintNameToLixteenStandard(
    std::string_view raw_name_or_fpid,
    std::string_view ref_or_category_hint = {},
    int              hint_pin_count       = 0,
    double           hint_pitch_mm        = 0.0,
    double           hint_body_w_mm       = 0.0,
    double           hint_body_h_mm       = 0.0,
    double           hint_ep_w_mm         = 0.0,
    double           hint_ep_h_mm         = 0.0,
    std::string_view hint_mount_type      = {});

/// Normalizes a symbol name into Lixteen standard format (generic passive/discrete template or MPN_PkgCode).
std::string NormalizeSymbolNameToLixteenStandard(
    std::string_view raw_symbol_name,
    std::string_view category,
    std::string_view mpn             = {},
    std::string_view standard_fp     = {});

// ============================================================================
// Geometric Fingerprint & DFM Sanitizer (0.10mm Fine Silkscreen Guard)
// ============================================================================

struct FootprintGeometryHint
{
    std::string mount_type;  ///< SMD | THT | MECH
    int         pin_count   = 0;
    double      pitch_mm    = 0.0;
    double      body_w_mm   = 0.0;
    double      body_h_mm   = 0.0;
    bool        has_ep      = false;
    double      ep_w_mm     = 0.0;
    double      ep_h_mm     = 0.0;
};

/// Computes a deterministic geometry fingerprint for deduplicating identically-sized footprints across vendors.
std::string ComputeFootprintGeometryFingerprint(const FootprintGeometryHint& hint);

struct FootprintDfmIssue
{
    std::string code;     ///< SILK_TOO_WIDE | SILK_OVER_PAD | MISSING_CRTYD | MISSING_PIN1 | DUP_PAD | MISSING_3D | FINE_DAM
    std::string severity; ///< error | warning | info
    std::string message;
    bool        auto_fixed = false;
};

struct FootprintDfmSanitizeOptions
{
    double      target_silk_width_mm     = 0.10;  ///< Fine crisp 0.10mm silkscreen (JLCPCB 4mil safe)
    double      min_silk_pad_clearance_mm = 0.15; ///< Pad-to-silkscreen keepout clearance
    double      target_fab_width_mm      = 0.08;
    double      courtyard_excess_mm      = 0.25;  ///< 0.10 for _HD, 0.25 for standard
    bool        rewrite_footprint_name   = true;
    bool        enforce_fine_silkscreen  = true;
    bool        ensure_courtyard         = true;
    bool        ensure_pin1_marker       = true;
    bool        bind_3d_model_if_provided = true;
    double      model_offset_x_mm        = 0.0;
    double      model_offset_y_mm        = 0.0;
    double      model_offset_z_mm        = 0.0;
    double      model_rot_x_deg          = 0.0;
    double      model_rot_y_deg          = 0.0;
    double      model_rot_z_deg          = 0.0;
};

struct FootprintDfmSanitizeResult
{
    bool                           ok = false;
    std::string                    sanitized_mod_text;
    std::vector<FootprintDfmIssue> issues;
    int                            pad_count        = 0;
    double                         min_pad_gap_mm   = 0.0;
    double                         body_w_mm        = 0.0;
    double                         body_h_mm        = 0.0;
    double                         pitch_mm         = 0.0;
    bool                           has_smd          = false;
    bool                           has_tht          = false;
    bool                           has_ep           = false;
    double                         ep_w_mm          = 0.0;
    double                         ep_h_mm          = 0.0;
    bool                           has_3d_model     = false;
    int                            fixed_count      = 0;
};

/// Audits a KiCad `.kicad_mod` file text for DFM defects (silkscreen width/overlap, missing Courtyard,
/// missing Pin-1, duplicate pad numbers, missing 3D model) and optionally rewrites it to Lixteen standards.
FootprintDfmSanitizeResult SanitizeKicadModAndAuditDfm(
    std::string_view                   mod_text,
    std::string_view                   desired_fp_name = {},
    std::string_view                   model_3d_uri    = {},
    const FootprintDfmSanitizeOptions& opts            = {});

}  // namespace lixteen::library
