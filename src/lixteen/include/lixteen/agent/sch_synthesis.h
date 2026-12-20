#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{

inline constexpr double kSchGrid50MilMm  = 1.27;
inline constexpr double kSchGrid100MilMm = 2.54;

int MmToGrid50Mil(double mm);
double Grid50MilToMm(int grid);
double SnapToGrid50MilMm(double mm);
double SnapToGrid100MilMm(double mm);
std::string FormatCoordMm(double mm);

/// Parametric schematic symbol synthesis specification.
struct SynthPinSpec
{
    std::string number;
    std::string name;
    std::string electrical_type = "passive";  ///< KiCad pin electrical type
    std::string side            = "left";     ///< left | right | top | bottom
    int         unit            = 1;          ///< Multi-unit symbol partition index (1 = Unit A, 2 = Unit B, ...)
};

struct SynthSymbolPinInfo
{
    std::string number;
    std::string name;
    std::string electrical_type;
    double      offset_x_mm    = 0.0;  ///< Schematic Y-down offset from symbol origin (rot 0)
    double      offset_y_mm    = 0.0;  ///< Schematic Y-down offset from symbol origin (rot 0)
    int         sch_angle_deg  = 0;    ///< Pin angle in symbol def (0, 90, 180, 270)
    int         out_dx         = 0;    ///< Outward wire stub X direction (-1, 0, +1)
    int         out_dy         = 0;    ///< Outward wire stub Y direction (-1, 0, +1)
};

struct SynthSymbolSpec
{
    std::string               name;
    std::string               archetype        = "ic";  ///< ic|resistor|capacitor|inductor|ferrite_bead|crystal|diode|led|tvs|nmos|pmos|npn|pnp|sw_push|test_point|connector|usb_c_power|power|pwr_flag
    std::string               reference_prefix = "U";
    std::string               default_value;
    std::string               default_footprint;
    std::string               description;
    std::string               datasheet_url;
    std::string               lcsc_part;
    std::string               mpn;
    std::string               manufacturer;
    std::string               specs;
    std::vector<SynthPinSpec> pins;
    bool                      is_power = false;
    std::vector<std::string>  unit_names;  ///< Optional labels per unit (e.g. "Unit A: Power & System", "Unit B: GPIO")
};

/// Parametric footprint synthesis specification.
struct SynthFootprintPadInfo
{
    std::string number;
    std::string pad_type = "smd";
    std::string shape    = "roundrect";
    double      x_mm     = 0.0;
    double      y_mm     = 0.0;
    double      width_mm = 0.0;
    double      height_mm = 0.0;
    double      drill_mm  = 0.0;
};

struct SynthFootprintSpec
{
    std::string              name;
    std::string              package_type;  ///< chip_0201|chip_0402|chip_0603|chip_0805|chip_1206|sod123|sod323|d_sma|sot23_3|sot23_5|sot23_6|sot223_3|to252|soic|tssop|msop|dfn|qfn|lqfp|bga|wlcsp|pin_header_1xN|usb_c_power|fpc|conn_gh|crystal_3225|sw_smd_2p|testpoint|mounting_hole
    int                      pin_count          = 0;
    double                   pitch_mm           = 0.0;
    double                   body_width_mm      = 0.0;
    double                   body_height_mm     = 0.0;
    double                   pad_width_mm       = 0.0;
    double                   pad_height_mm      = 0.0;
    double                   drill_mm           = 0.0;
    double                   pad_diameter_mm    = 0.0;
    bool                     plated             = true;
    bool                     is_board_only      = false;
    double                   exposed_pad_w_mm   = 0.0;
    double                   exposed_pad_h_mm   = 0.0;
    std::string              exposed_pad_number;
    int                      thermal_via_rows   = 0;
    int                      thermal_via_cols   = 0;
    int                      bga_rows           = 0;   ///< Optional explicit BGA row count (2..32)
    int                      bga_cols           = 0;   ///< Optional explicit BGA col count (2..32)
    double                   ball_diameter_mm   = 0.0; ///< Optional BGA solder ball diameter (mm)
    int                      bga_perimeter_rows = 0;   ///< Optional hollow-center outer ring count (0=full)
    std::vector<std::string> pin_numbers;
    bool                     high_density       = false;  ///< true for _HD (IPC-L compact pads + 0.10mm courtyard)
};

bool LooksLikeBgaBallPinNumber(std::string_view pin_num);
bool IsBgaBallGridPins(const std::vector<std::string>& pin_numbers);

std::string NormalizePinElectricalType(std::string_view raw);
std::string NormalizePinSide(std::string_view raw);
std::string FormatCompactFootprintBadge(std::string_view raw_footprint);

bool IsBuiltinSymbolTemplate(std::string_view name_or_id);
bool TryBuildBuiltinSymbolSpec(std::string_view name_or_id, SynthSymbolSpec& out_spec);
std::vector<std::string> ListBuiltinSymbolTemplates();
std::vector<std::string> ListBuiltinFootprintTemplates();

std::string SynthesizeKiCadSymbolEntry(
    const SynthSymbolSpec& spec,
    std::vector<SynthSymbolPinInfo>* out_pins = nullptr,
    double* out_body_w_mm = nullptr,
    double* out_body_h_mm = nullptr);

bool UpsertSymbolsIntoKiCadSymLib(
    const std::filesystem::path& sym_lib_path,
    const std::vector<SynthSymbolSpec>& specs,
    std::string* out_error = nullptr);

bool TryInferFootprintSpecFromName(std::string_view fp_name, SynthFootprintSpec& out_spec);

std::string SynthesizeKiCadFootprintMod(
    const SynthFootprintSpec& spec,
    std::vector<SynthFootprintPadInfo>* out_pads,
    double* out_crtyd_w_mm,
    double* out_crtyd_h_mm,
    std::string_view model_3d_path);

inline std::string SynthesizeKiCadFootprintMod(
    const SynthFootprintSpec& spec,
    std::vector<SynthFootprintPadInfo>* out_pads = nullptr,
    double* out_crtyd_w_mm = nullptr,
    double* out_crtyd_h_mm = nullptr)
{
    return SynthesizeKiCadFootprintMod(spec, out_pads, out_crtyd_w_mm, out_crtyd_h_mm, std::string_view{});
}

bool WriteFootprintModFileWithModelDir(
    const std::filesystem::path& pretty_dir,
    const SynthFootprintSpec& spec,
    const std::filesystem::path& model_disk_dir,
    std::string_view model_uri_prefix,
    std::string* out_error = nullptr);

bool WriteFootprintModFile(
    const std::filesystem::path& pretty_dir,
    const SynthFootprintSpec& spec,
    std::string* out_error = nullptr);

/// Grid-aligned block layout solver (schematic Y-down, 50mil/100mil snapped).
struct SchPlacedObstacleBox
{
    std::string ref;
    double      min_x_mm = 0.0;
    double      min_y_mm = 0.0;
    double      max_x_mm = 0.0;
    double      max_y_mm = 0.0;
};

struct SchLayoutComponentRequest
{
    std::string ref;
    std::string zone_hint;  ///< input | power | core | decoupling | indicator | output
    double      span_w_mm      = 20.32;
    double      span_h_mm      = 15.24;
    bool        has_explicit_pos = false;
    double      explicit_x_mm  = 0.0;
    double      explicit_y_mm  = 0.0;
};

struct SchLayoutPlacementResult
{
    std::string ref;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
};

std::vector<SchLayoutPlacementResult> ComputeSchematicBlockLayout(
    const std::vector<SchPlacedObstacleBox>& existing_obstacles,
    const std::vector<SchLayoutComponentRequest>& requests);

/// Manhattan A* orthogonal schematic wire router with stub & label fallback.
struct SchRouterPin
{
    std::string ref;
    std::string pin_number;
    std::string pin_name;
    double      x_mm            = 0.0;
    double      y_mm            = 0.0;
    int         out_dx          = 0;
    int         out_dy          = 0;
    std::string existing_net;
    bool        is_power_symbol = false;
};

struct SchRouterWireSegment
{
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    double      x2_mm = 0.0;
    double      y2_mm = 0.0;
    std::string net_name;
};

struct SchRouterConnectionReq
{
    std::vector<std::string> endpoints;  ///< "REF.PIN" or "REF.NAME"
    std::string              net_name;
    std::string              style = "auto";  ///< auto | wire | label | global_label
};

struct SchRouterPoint
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct SchRouterLabelOut
{
    std::string text;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    std::string kind      = "local";
    int         angle_deg = 0;
    std::string justify;
};

struct SchRouterOutput
{
    bool                              ok = false;
    std::vector<SchRouterWireSegment> wires;
    std::vector<SchRouterPoint>       junctions;
    std::vector<SchRouterLabelOut>    labels;
    std::vector<std::string>          warnings;
    int                               routed_wire_nets    = 0;
    int                               label_fallback_nets = 0;
};

SchRouterOutput RouteSchematicManhattanConnections(
    const std::vector<SchPlacedObstacleBox>& body_obstacles,
    const std::vector<SchRouterPin>& sheet_pins,
    const std::vector<SchRouterWireSegment>& existing_wires,
    const std::vector<SchRouterConnectionReq>& requests);

/// M9.3 Parametric hardware circuit topology module synthesis.
struct SchModuleSynthesisSpec
{
    std::string module_kind;                   ///< usb_c_pd_esd | buck_converter | boost_converter | ldo_regulator | mcu_minimal_system
    std::string instance_prefix;               ///< Optional ref suffix/prefix tag
    int         start_index  = 1;              ///< Starting reference index (auto-bumped past existing_refs)
    int         bay_index    = 0;              ///< Functional bay slot (0..7) for tidy multi-column drafting layout
    bool        has_explicit_origin = false;
    double      origin_x_mm  = 0.0;
    double      origin_y_mm  = 0.0;
    std::string vin_net      = "+5V";
    std::string vout_net     = "+3V3";
    std::string gnd_net      = "GND";
    double      vout_target_v = 3.3;
    double      vfb_ref_v     = 0.80;
    double      crystal_mhz   = 8.0;
    std::string ic_part_name;                  ///< Optional IC value/part override
    bool        use_global_intermodule_labels = false;
};

struct SchModuleComponentPlan
{
    std::string lib_id;
    std::string ref;
    std::string value;
    std::string footprint;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    int         angle_deg = 0;
};

struct SchModulePowerAttachPlan
{
    std::string pin;           ///< "REF.PIN"
    std::string power_net;
    bool        add_pwr_flag = false;
};

struct SchModuleSynthesisResult
{
    bool                                  ok = false;
    std::string                           error;
    std::string                           module_kind;
    double                                bay_min_x_mm = 0.0;
    double                                bay_min_y_mm = 0.0;
    double                                bay_max_x_mm = 0.0;
    double                                bay_max_y_mm = 0.0;
    std::vector<SynthSymbolSpec>          custom_symbols;
    std::vector<SynthFootprintSpec>       custom_footprints;
    std::vector<SchModuleComponentPlan>   components;
    std::vector<SchRouterConnectionReq>   connections;
    std::vector<SchModulePowerAttachPlan> power_attachments;
    std::vector<std::string>              no_connect_pins;
    std::vector<SchRouterLabelOut>        extra_emblems;
    double                                achieved_vout_v = 0.0;
    double                                r_fb_top_kohm   = 0.0;
    double                                r_fb_bot_kohm   = 0.0;
    std::string                           summary_note;
};

SchModuleSynthesisResult SynthesizeSchematicModuleTopology(
    const SchModuleSynthesisSpec& spec,
    const std::vector<std::string>& existing_refs = {});

}  // namespace lixteen::agent
