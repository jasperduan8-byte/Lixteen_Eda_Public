#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_PCB_API
#elif defined(LIXTEEN_BUILD_KICAD_HOST)
#include <kicommon.h>
#define LIXTEEN_PCB_API KICOMMON_API
#else
#include <kicommon.h>
#define LIXTEEN_PCB_API KICOMMON_API
#endif

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::pcb
{

inline constexpr int kMaxCopperLayers = 32;

struct HdiViaSpanPreset
{
    std::string via_type    = "through"; // "through" | "blind" | "buried" | "microvia"
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    double      diameter_mm = 0.55;
    double      drill_mm    = 0.25;
    double      cost_weight = 1.0;
};

struct StackupDielectricLayer
{
    std::string type_name = "prepreg"; // "core" or "prepreg"
    std::string material  = "FR4";
    double      thickness_mm = 0.10;
    double      epsilon_r    = 4.2;
    double      loss_tangent = 0.02;
};

struct StackupCopperLayer
{
    int         copper_index = 0;       // 0 = top (F.Cu), N-1 = bottom (B.Cu)
    std::string layer_name   = "F.Cu";  // "F.Cu", "In1.Cu", ..., "B.Cu"
    double      thickness_mm = 0.035;   // 1 oz ~= 0.035 mm, 0.5 oz ~= 0.0175 mm
    bool        is_plane_hint = false;
};

struct StackupSnapshot
{
    int                                   copper_layer_count   = 2;
    double                                top_soldermask_mm    = 0.025;
    double                                bottom_soldermask_mm = 0.025;
    double                                soldermask_er        = 3.5;
    std::vector<StackupCopperLayer>       copper_layers;
    std::vector<StackupDielectricLayer>   dielectrics; // size == max(0, copper_layer_count - 1)

    LIXTEEN_PCB_API double TotalThicknessMm() const noexcept;
    LIXTEEN_PCB_API void   NormalizeDefaultIfEmpty(int aCopperLayers = 2);
};

struct JlcpcbStackupPreset
{
    std::string     id;
    std::string     display_name;
    std::string     short_badge;
    int             copper_layers        = 4;
    double          nominal_thickness_mm = 1.6;
    double          outer_copper_oz      = 1.0;
    double          inner_copper_oz      = 0.5;
    std::string     hdi_tier             = "standard"; // "standard" | "1_n_1" | "2_n_2" | "any_layer"
    std::vector<HdiViaSpanPreset> via_spans;
    StackupSnapshot stackup;
};

enum class ImpedanceModelKind : int
{
    AutoByLayer        = 0,
    OuterMicrostrip    = 1,
    CoatedMicrostrip   = 2,
    InnerStripline     = 3,
    OuterDiffMicrostrip = 4,
    InnerDiffStripline = 5,
    OuterGcpwSingle    = 6,
    OuterGcpwDiff      = 7
};

struct ImpedanceGeometryParams
{
    int                copper_layer_index    = 0;
    ImpedanceModelKind model                 = ImpedanceModelKind::AutoByLayer;
    bool               is_differential       = false;
    double             width_mm              = 0.20;
    double             diff_gap_mm           = 0.15;
    double             coplanar_gnd_gap_mm   = 0.20;
    bool               include_soldermask    = true;
    int                custom_ref_upper_cu   = -1; // -1 = auto nearest adjacent copper layer
    int                custom_ref_lower_cu   = -1; // -1 = auto nearest adjacent copper layer
};

struct ImpedanceAnalysisResult
{
    bool               valid = false;
    ImpedanceModelKind resolved_model = ImpedanceModelKind::OuterMicrostrip;
    std::string        resolved_model_label;
    std::string        reference_layers_label;
    double             z0_ohms          = 0.0; // single-ended Z0 or odd-mode Z0o for diff pair
    double             zdiff_ohms       = 0.0; // 2*Z0o for diff pair, 0 for single-ended
    double             zeven_ohms       = 0.0;
    double             effective_er     = 1.0;
    double             delay_ps_per_mm  = 0.0;
    double             dielectric_h1_mm = 0.0;
    double             dielectric_h2_mm = 0.0;
    double             effective_er_base = 4.2;
    double             copper_t_mm      = 0.035;
    std::string        warning;
};

struct ImpedanceSynthesisRequest
{
    int                copper_layer_index  = 0;
    ImpedanceModelKind model               = ImpedanceModelKind::AutoByLayer;
    bool               is_differential     = false;
    double             target_ohms         = 50.0;
    double             preferred_gap_mm    = 0.15; // diff gap S or coplanar ground gap G
    double             min_width_mm        = 0.09; // fab min trace width (e.g. JLC 3.5mil = 0.09mm)
    double             max_width_mm        = 4.50;
    bool               include_soldermask  = true;
};

struct ImpedanceSynthesisResult
{
    bool               ok              = false;
    double             width_mm        = 0.20;
    double             gap_mm          = 0.15;
    double             achieved_ohms   = 0.0;
    double             z0_single_ohms  = 0.0;
    double             effective_er    = 1.0;
    double             delay_ps_per_mm = 0.0;
    ImpedanceModelKind resolved_model  = ImpedanceModelKind::OuterMicrostrip;
    std::string        resolved_model_label;
    std::string        reference_layers_label;
    std::string        note;
};

struct NetImpedanceRule
{
    std::string        id;
    std::string        scope_kind       = "netclass"; // "netclass" or "net"
    std::string        scope_name;                    // Netclass name or net name/pattern
    bool               is_differential  = false;
    double             target_ohms      = 50.0;
    ImpedanceModelKind model            = ImpedanceModelKind::AutoByLayer;
    std::string        preferred_layer  = "F.Cu";
    double             preferred_gap_mm = 0.15;
    double             computed_width_mm = 0.0;
    double             computed_gap_mm   = 0.0;
    bool               enabled          = true;
};

struct ProjectImpedanceConfig
{
    std::string                   active_stackup_preset_id;
    bool                          drc_check_enabled        = true;
    double                        drc_tolerance_pct        = 10.0;
    std::string                   drc_severity             = "error"; // "error" or "warning"
    bool                          auto_calc_on_import_and_eco = true;
    std::vector<NetImpedanceRule> rules;
};

struct RoutedTrackSample
{
    std::string net_name;
    std::string netclass_name;
    std::string partner_net_name;
    int         copper_layer_index    = 0;
    std::string layer_name            = "F.Cu";
    double      length_mm             = 0.0;
    double      width_mm              = 0.20;
    double      measured_diff_gap_mm  = -1.0; // <0 if single-ended or uncoupled
    double      coplanar_gnd_gap_mm   = -1.0; // >=0 if GCPW nearby ground pour gap known
    bool        has_reference_plane   = true;
    std::string item_uuid;
    double      x_mm                  = 0.0;
    double      y_mm                  = 0.0;
};

struct ImpedanceDrcFinding
{
    std::string rule_scope_name;
    std::string net_name;
    std::string partner_net_name;
    std::string layer_name;
    bool        is_differential        = false;
    bool        missing_reference_plane = false;
    double      target_ohms            = 50.0;
    double      measured_ohms          = 50.0;
    double      deviation_pct          = 0.0; // signed (measured - target)/target * 100
    double      tolerance_pct          = 10.0;
    double      actual_width_mm        = 0.0;
    double      actual_gap_mm          = 0.0;
    double      recommended_width_mm   = 0.0;
    double      recommended_gap_mm     = 0.0;
    std::string model_label;
    std::string item_uuid;
    double      x_mm                   = 0.0;
    double      y_mm                   = 0.0;
    std::string title;
    std::string detail;
};

struct JlcpcbLiveRefreshResult
{
    bool                             ok            = false;
    int                              fetched_count = 0;
    std::string                      source_label;
    std::string                      error_message;
    std::vector<JlcpcbStackupPreset> presets;
};

// JLCPCB & High-Layer HDI (2..32L) Preset Catalog + Live Official Refresh
LIXTEEN_PCB_API const std::vector<JlcpcbStackupPreset>& BuiltInJlcpcbStackupPresets();
LIXTEEN_PCB_API std::vector<int> SupportedJlcpcbLayerCounts();
LIXTEEN_PCB_API std::vector<double> SupportedJlcpcbThicknessesForLayers(int aCopperLayers);
LIXTEEN_PCB_API std::vector<JlcpcbStackupPreset> GetAllJlcpcbStackupPresets();
LIXTEEN_PCB_API std::vector<JlcpcbStackupPreset> ParseJlcpcbImpedanceTemplateJson(
    std::string_view aJsonText,
    int              aFallbackLayers = 0);
LIXTEEN_PCB_API JlcpcbLiveRefreshResult FetchLiveJlcpcbStackups(
    int    aCopperLayers,
    double aNominalThicknessMm,
    double aOuterOz   = 1.0,
    double aInnerOz   = 0.5,
    int    aTimeoutMs = 6000);
LIXTEEN_PCB_API bool LoadJlcpcbLiveCacheFromFile(const std::filesystem::path& aCachePath);
LIXTEEN_PCB_API bool SaveJlcpcbLiveCacheToFile(const std::filesystem::path& aCachePath);
LIXTEEN_PCB_API std::vector<HdiViaSpanPreset> BuildDefaultHdiViaSpans(
    int              aCopperLayers,
    std::string_view aHdiMode = "standard");
LIXTEEN_PCB_API std::vector<JlcpcbStackupPreset> FilterJlcpcbPresets(
    int    aCopperLayers,
    double aNominalThicknessMm = 0.0,
    double aOuterOz            = 0.0);
LIXTEEN_PCB_API const JlcpcbStackupPreset* FindJlcpcbPresetById(std::string_view aPresetId);
LIXTEEN_PCB_API std::string MatchClosestJlcpcbPresetId(const StackupSnapshot& aStackup);

// Analytical Impedance Forward Analysis & Inverse Width/Gap Synthesis
LIXTEEN_PCB_API std::string_view ImpedanceModelDisplayName(ImpedanceModelKind aModel);
LIXTEEN_PCB_API ImpedanceModelKind ResolveEffectiveModel(
    const StackupSnapshot& aStackup,
    int                    aCopperLayerIndex,
    bool                   aIsDifferential,
    ImpedanceModelKind     aRequestedModel);

LIXTEEN_PCB_API ImpedanceAnalysisResult AnalyzeTraceImpedance(
    const StackupSnapshot&         aStackup,
    const ImpedanceGeometryParams& aParams);

LIXTEEN_PCB_API ImpedanceSynthesisResult SynthesizeImpedanceGeometry(
    const StackupSnapshot&           aStackup,
    const ImpedanceSynthesisRequest& aReq);

// Layer name helpers ("F.Cu" <-> 0, "In1.Cu" <-> 1, ..., "B.Cu" <-> N-1)
LIXTEEN_PCB_API int ResolveCopperLayerIndexByName(
    const StackupSnapshot& aStackup,
    std::string_view       aLayerName);
LIXTEEN_PCB_API std::string CopperLayerDisplayName(
    const StackupSnapshot& aStackup,
    int                    aCopperLayerIndex);

// Net/Netclass impedance tag inference & wildcard matching
LIXTEEN_PCB_API bool TryInferImpedanceFromIdentifier(
    std::string_view aNameOrDirective,
    bool&            aOutIsDiff,
    double&          aOutTargetOhms);
LIXTEEN_PCB_API bool MatchNetOrClassScope(
    std::string_view aPattern,
    std::string_view aCandidate);

// Project Impedance Config JSON Persistence & DRC Verification
LIXTEEN_PCB_API std::filesystem::path ProjectImpedanceConfigPath(
    const std::filesystem::path& aProjectFileOrDir);
LIXTEEN_PCB_API bool LoadProjectImpedanceConfig(
    const std::filesystem::path& aConfigPath,
    ProjectImpedanceConfig&      aOutConfig);
LIXTEEN_PCB_API bool SaveProjectImpedanceConfig(
    const std::filesystem::path&  aConfigPath,
    const ProjectImpedanceConfig& aConfig);

LIXTEEN_PCB_API std::vector<ImpedanceDrcFinding> EvaluateRoutedTracksImpedance(
    const StackupSnapshot&              aStackup,
    const ProjectImpedanceConfig&       aConfig,
    const std::vector<RoutedTrackSample>& aSamples);

LIXTEEN_PCB_API std::vector<ImpedanceDrcFinding> EvaluateRoutedTracksImpedanceWithCount(
    const StackupSnapshot&              aStackup,
    const ProjectImpedanceConfig&       aConfig,
    const std::vector<RoutedTrackSample>& aSamples,
    size_t&                              aEvaluated);

} // namespace lixteen::pcb
