#pragma once

#include "lixteen/agent/sch_synthesis.h"

#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

/// IPC-7351A/B/C land pattern density level.
enum class IpcDensityLevel : int
{
    Least   = 0,  ///< Level C (L): High-density / compact portable
    Nominal = 1,  ///< Level B (N): General-purpose balanced fillets (default)
    Most    = 2   ///< Level A (M): High-reliability / harsh environment / hand-solder
};

/// IPC-7351 revision flavor (affects corner rounding & fine-pitch rules).
enum class IpcStandardRevision : int
{
    IPC_7351A = 0,
    IPC_7351B = 1,
    IPC_7351C = 2
};

/// Footprint prototype archetype supported by the M9.1 IPC-7351 wizard.
enum class IpcPackageArchetype : int
{
    SOP_SOIC = 0,      ///< Dual-row gull-wing SOP / SOIC / MSOP
    TSSOP    = 1,      ///< Fine-pitch gull-wing TSSOP / SSOP
    QFN_DFN  = 2,      ///< 4-side QFN or 2-side DFN no-lead + optional thermal EP & vias
    QFP_LQFP = 3,      ///< 4-side gull-wing LQFP / TQFP
    BGA      = 4,      ///< Ball Grid Array with JEDEC row lettering (no I/O/Q/S/X/Z)
    Chip2Pin = 5,      ///< 2-terminal SMD Chip (R/C/L/Diode)
    SOT_SOD  = 6,      ///< SOT-23-3/5/6, SOT-223, SOD-123/323
    ConnectorTht = 7,  ///< 1xN / 2xN PinHeader / Socket / THT connector (IPC-2222)
    ConnectorSmd = 8,  ///< Single/dual-row SMD header / FPC / USB-style with shield tabs
    IrregularPad = 9   ///< Custom irregular pad: Castellated module, D-shape, L-tab, Slotted shield
};

/// Irregular pad sub-style when archetype == IrregularPad.
enum class IrregularPadStyle : int
{
    CastellatedModule = 0,  ///< Half-hole castellated stamp-hole module (e.g., Wi-Fi/BLE)
    DShapePowerTab    = 1,  ///< Rounded-D power/RF pad + ground return pads
    LShapeStepped     = 2,  ///< Stepped / L-shaped high-current thermal polygon pad
    SlottedShield     = 3   ///< Slotted oval PTH mechanical/EMI shield + signal row
};

/// User/datasheet input parameters for IPC-7351 footprint & 3D generation.
struct IpcFootprintParams
{
    IpcPackageArchetype archetype = IpcPackageArchetype::SOP_SOIC;
    IpcDensityLevel     density   = IpcDensityLevel::Nominal;
    IpcStandardRevision revision  = IpcStandardRevision::IPC_7351C;

    std::string custom_name;       ///< Optional override; auto-generated IPC name if empty
    std::string description;       ///< Optional human description

    // Pin / grid counts
    int    pin_count  = 8;         ///< Total perimeter pins (SOP/TSSOP/QFN/QFP/SOT/Connector)
    int    bga_rows   = 8;         ///< BGA / 2D connector rows
    int    bga_cols   = 8;         ///< BGA / 2D connector columns
    int    bga_perimeter_rows = 0; ///< 0 = full grid; >0 = depopulated center leaving N outer rings
    int    conn_rows  = 1;         ///< 1 or 2 rows for connectors
    double pitch_mm   = 1.27;      ///< Primary pin pitch
    double row_pitch_mm = 2.54;    ///< Row-to-row pitch for 2-row connectors / BGA Y pitch (0 = pitch_mm)

    // Component body dimensions (nominal mm)
    double body_w_mm = 3.90;       ///< Body width along X (between left/right rows)
    double body_h_mm = 4.90;       ///< Body length along Y
    double body_z_mm = 1.50;       ///< 3D package overall height along +Z

    // Datasheet lead dimensions (mm). If min/max == 0, derived from nominal +/- tol.
    double lead_span_nom_mm = 6.00;  ///< Overall tip-to-tip span L (gull-wing/chip)
    double lead_span_tol_mm = 0.20;  ///< +/- tolerance on lead span (C_L = 2*tol)
    double lead_len_nom_mm  = 0.80;  ///< Foot contact length T (or QFN pad length)
    double lead_len_tol_mm  = 0.15;  ///< +/- tolerance on contact length
    double lead_wid_nom_mm  = 0.42;  ///< Lead width W (or BGA ball diameter / THT pin dia)
    double lead_wid_tol_mm  = 0.08;  ///< +/- tolerance on lead width

    // Manual pad override (when > 0, overrides computed IPC pad L x W)
    double override_pad_l_mm = 0.0;
    double override_pad_w_mm = 0.0;

    // Manufacturing & placement tolerances (IPC-7351 defaults: F=0.05, P=0.05)
    double fab_tol_mm   = 0.05;
    double place_tol_mm = 0.05;

    // Solder mask & paste parameters
    double solder_mask_margin_mm = 0.05;    ///< Positive expansion (0.05mm NSMD standard)
    double solder_paste_ratio    = 0.0;     ///< 0 = 100% aperture; e.g. -0.05 = 95%
    bool   bga_solder_mask_defined = false; ///< false = NSMD (recommended), true = SMD

    // QFN/DFN/SOP exposed thermal pad & via array
    bool        has_exposed_pad  = false;
    double      ep_w_mm          = 2.60;
    double      ep_h_mm          = 2.60;
    std::string ep_pad_number;              ///< Empty => auto (pin_count + 1)
    int         ep_paste_grid_x  = 2;       ///< Segmented stencil aperture grid X (1..4)
    int         ep_paste_grid_y  = 2;       ///< Segmented stencil aperture grid Y (1..4)
    double      ep_paste_coverage = 0.65;   ///< Target paste area coverage (0.50..0.85)
    int         thermal_via_rows = 2;
    int         thermal_via_cols = 2;
    double      thermal_via_drill_mm = 0.25;
    double      thermal_via_dia_mm   = 0.50;

    // Connector THT / shield pegs
    double tht_drill_override_mm = 0.0;
    bool   add_shield_pegs       = false;

    // Irregular pad options
    IrregularPadStyle irregular_style = IrregularPadStyle::CastellatedModule;
    double            slot_length_mm  = 1.80;
    double            slot_width_mm   = 0.80;

    // Rectangular QFP/QFN perimeter pin counts & depopulated BGA ball cutouts (Batch 2 Slice 2C)
    int         pins_horizontal    = 0;    ///< Top & bottom edge pin count each (nx); 0 = square pin_count / 4
    int         pins_vertical      = 0;    ///< Left & right edge pin count each (ny); 0 = square pin_count / 4
    double      lead_span_y_nom_mm = 0.0;  ///< Optional Y-axis tip-to-tip span for rectangular QFP; 0 = auto
    std::string excluded_balls;            ///< Comma-separated BGA ball names or cutout ranges (e.g. "B2,B3,C2,C3" or "B2:C3")
};

struct IpcComputedPad
{
    std::string number;
    std::string pad_type = "smd";        ///< smd | thru_hole | np_thru_hole
    std::string shape    = "roundrect";  ///< roundrect | rect | circle | oval | custom
    double      x_mm     = 0.0;
    double      y_mm     = 0.0;
    double      w_mm     = 0.0;
    double      h_mm     = 0.0;
    double      drill_mm = 0.0;
    double      drill_slot_y_mm = 0.0;   ///< >0 for oval slotted drill
    double      roundrect_rratio = 0.25;
    double      solder_mask_margin_mm = 0.05;
    double      solder_paste_ratio    = 0.0;
    bool        copper_only_no_paste  = false;
    bool        paste_only_aperture   = false;
    /// Custom polygon vertices in pad-local coordinates (mm) when shape == "custom"
    std::vector<std::pair<double, double>> custom_poly_mm;
};

/// Complete IPC-7351 calculation result, diagnostics, and ready-to-save footprint geometry.
struct IpcFootprintResult
{
    bool        ok = false;
    std::string error;
    std::string resolved_name;
    std::string package_family;   ///< chip | sot_sod | soic_tssop | qfn_qfp | connector | crystal_sw
    std::string mount_type;       ///< SMD | THT
    std::string ipc_density_code; ///< "L" | "N" | "M"

    // IPC-7351 mathematical audit outputs (exact computed values in mm)
    double z_max_mm           = 0.0;  ///< Outer pad toe-to-toe span
    double g_min_mm           = 0.0;  ///< Inner pad heel-to-heel gap
    double x_max_mm           = 0.0;  ///< Pad width
    double pad_length_mm      = 0.0;  ///< Individual pad length
    double pad_width_mm       = 0.0;  ///< Individual pad width
    double pad_center_span_mm = 0.0;  ///< Center-to-center distance between opposing rows
    double fillet_toe_mm      = 0.0;  ///< J_T
    double fillet_heel_mm     = 0.0;  ///< J_H
    double fillet_side_mm     = 0.0;  ///< J_S
    double courtyard_excess_mm = 0.25;
    double body_w_mm          = 0.0;
    double body_h_mm          = 0.0;
    double body_z_mm          = 0.0;
    double crtyd_w_mm         = 0.0;
    double crtyd_h_mm         = 0.0;
    double min_pad_gap_mm     = 0.0;  ///< Minimum copper-to-copper spacing between adjacent pads
    double solder_mask_dam_mm = 0.0;  ///< Remaining mask web between adjacent pads
    int    signal_pad_count   = 0;
    int    thermal_via_count  = 0;

    std::vector<IpcComputedPad> pads;
    std::vector<std::string>    warnings;
};

/// Returns sensible default datasheet dimensions for a chosen archetype.
IpcFootprintParams MakeDefaultIpcFootprintParams(IpcPackageArchetype archetype);

/// Returns JEDEC JEP95 BGA row label (0->A, 1->B, ..., skipping I, O, Q, S, X, Z).
std::string FormatJedecBgaRowLabel(int row_index);

/// Parses comma/semicolon/whitespace-separated BGA ball exclusions or rectangular cutout ranges (e.g. "B2,B3,C2,C3" or "B2:C3").
std::set<std::string> ParseExcludedBgaBallsSpec(std::string_view spec, int max_rows = 32, int max_cols = 32);

/// Computes exact IPC-7351A/B/C pad geometry, fillets, courtyard, and mask-dam diagnostics.
IpcFootprintResult ComputeIpc7351Footprint(const IpcFootprintParams& params);

/// Formats a KiCad 10 `.kicad_mod` S-expression with IPC-7351 pads, mask/paste, Fab/SilkS/CrtYd, and 3D model link.
std::string FormatIpc7351KiCadMod(const IpcFootprintParams& params,
                                  const IpcFootprintResult& result,
                                  std::string_view          model_3d_uri = {});

/// Generates a watertight ISO-10303-21 AP214 `.step` B-Rep 3D CAD model matching the computed footprint & package height.
std::string SynthesizeIpc7351StepAp214(const IpcFootprintParams& params,
                                       const IpcFootprintResult& result);

/// Generates a matching VRML 2.0 `.wrl` 3D preview model for instant zero-OCCT rendering fallback.
std::string SynthesizeIpc7351Vrml2(const IpcFootprintParams& params,
                                   const IpcFootprintResult& result);

struct IpcWriteFootprintOutput
{
    bool                  ok = false;
    std::string           error;
    std::string           footprint_name;
    std::string           kicad_fpid;         ///< "<lib_nick>:<footprint_name>"
    std::filesystem::path mod_path;
    std::filesystem::path step_path;
    std::filesystem::path wrl_path;
    IpcFootprintResult    computed;
};

/// Writes `.kicad_mod` + `.step` + `.wrl` into `pretty_dir` (and 3D models into `model_dir`),
/// returning exact paths and `lib_nick:footprint_name`.
IpcWriteFootprintOutput WriteIpc7351FootprintAnd3d(
    const IpcFootprintParams&    params,
    const std::filesystem::path& pretty_dir,
    std::string_view             lib_nick,
    const std::filesystem::path& model_dir        = {},
    std::string_view             model_uri_prefix = {});

}  // namespace lixteen::library
