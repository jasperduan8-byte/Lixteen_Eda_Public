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

#include <array>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lixteen/pcb/stackup_impedance.h"

namespace lixteen::pcb
{

enum class FlexBoardMode : int
{
    RigidOnly = 0,
    PureFpc   = 1,
    RigidFlex = 2
};

enum class BendCurveProfile : int
{
    SmoothArc = 0, // C2 continuous circular/raised-cosine arc across flex span
    SCurve    = 1, // Antisymmetric dual-arc keeping rigid ends parallel
    ULoop     = 2, // 180-degree natural teardrop U-loop arc
    FoldLine  = 3  // Multi-segment bends at explicit bend lines (segmented / per-line R)
};

enum class BendAxisDirection : int
{
    AlongX = 0, // Board spans along X; bend lines run parallel to Y
    AlongY = 1  // Board spans along Y; bend lines run parallel to X
};

enum class StiffenerMaterial : int
{
    PI        = 0, // Polyimide stiffener (amber, typical ZIF fingers)
    FR4       = 1, // Fiberglass epoxy stiffener (light green)
    SUS304    = 2, // Stainless steel sheet (brushed metallic silver)
    Aluminum  = 3, // Aluminum stiffener/heatsink plate (bright silver)
    PSA3M     = 4, // 3M pressure-sensitive adhesive tape (translucent frost)
    EmiShield = 5  // Matte dark EMI shielding film
};

enum class BoardSide : int
{
    Top    = 0,
    Bottom = 1
};

enum class RegionKind : int
{
    Rigid = 0,
    Flex  = 1
};

struct BoardRegionSpec
{
    std::string id                 = "R1";
    std::string name               = "刚性区";
    RegionKind  kind               = RegionKind::Rigid;
    double      x0_mm              = 0.0;
    double      y0_mm              = 0.0;
    double      x1_mm              = 40.0;
    double      y1_mm              = 20.0;
    double      thickness_mm       = 1.60;
    int         copper_layers      = 2;
    std::string coverlay_color_hex = "#1E6B43"; // Rigid mask or Flex PI coverlay hex
};

struct StiffenerSpec
{
    std::string       id           = "S1";
    std::string       name         = "PI 补强";
    StiffenerMaterial material     = StiffenerMaterial::PI;
    BoardSide         side         = BoardSide::Bottom;
    double            x0_mm        = 0.0;
    double            y0_mm        = 0.0;
    double            x1_mm        = 10.0;
    double            y1_mm        = 10.0;
    double            thickness_mm = 0.18;
    bool              enabled      = true;
};

struct BendLineSpec
{
    std::string id          = "B1";
    std::string name        = "弯折线 B1";
    double      axis_pos_mm = 0.0; // X coordinate (AlongX) or Y coordinate (AlongY)
    double      angle_deg   = 90.0;
    double      radius_mm   = 2.5;
    bool        enabled     = true;
    bool        is_dynamic  = false;
};

struct RigidFlexConfig
{
    bool              enabled                = false;
    FlexBoardMode     board_mode             = FlexBoardMode::RigidOnly;
    BendCurveProfile  curve_profile          = BendCurveProfile::SmoothArc;
    BendAxisDirection bend_axis              = BendAxisDirection::AlongX;
    double            arc_total_angle_deg    = 120.0; // SmoothArc total bend angle (-180..+180)
    double            arc_softness           = 0.72;  // 0.0 = constant arc, 1.0 = C2 cosine bell
    double            s_curve_amplitude_deg  = 75.0;  // SCurve peak slope (-110..+110)
    int               u_loop_sign            = 1;     // +1 upward / -1 downward 180 deg U-loop
    bool              is_dynamic_application = false; // false = static (>=6T), true = dynamic (>=20T)
    double            preview_fold_ratio     = 0.75;  // 0.0..1.0 default 3D fold state
    int               bend_subdivisions      = 24;    // 8..64 mesh slices per flex/bend span
    bool              auto_play_on_3d_open   = true;
    bool              show_stiffeners_3d     = true;
    bool              show_psa_3d            = true;
    bool              show_bend_overlay      = true;

    std::vector<BoardRegionSpec> regions;
    std::vector<StiffenerSpec>   stiffeners;
    std::vector<BendLineSpec>    bend_lines;
};

struct Vec3d
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct BendFrame3d
{
    Vec3d pos;    // Bent neutral-axis position in mm (KiCad Y-down mapped cleanly by caller)
    Vec3d basisX; // Unit tangent along board +X after bend
    Vec3d basisY; // Unit tangent along board +Y after bend
    Vec3d basisZ; // Unit normal pointing toward board +Z (Top surface) after bend
};

struct BendSpan1d
{
    double s0_mm        = 0.0;
    double s1_mm        = 0.0;
    double thickness_mm = 0.13;
};

enum class FlexDrcSeverity : int
{
    Pass    = 0,
    Warning = 1,
    Error   = 2
};

struct FlexDrcIssue
{
    FlexDrcSeverity severity     = FlexDrcSeverity::Pass;
    std::string     code;
    std::string     message_zh;
    std::string     item_uuid;
    double          focus_x_mm   = 0.0;
    double          focus_y_mm   = 0.0;
    bool            has_location = false;
};

struct FlexBoardObstacleMm
{
    std::string label; // e.g. "U1", "Via(GND)"
    double      x0_mm = 0.0;
    double      y0_mm = 0.0;
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    std::string item_uuid;
};

struct FlexLayerPolygonHint
{
    std::string layer_name; // e.g. "User.Eco1", "Mechanical 5 - PI Stiffener"
    std::string text_hint;  // Optional text inside or near the polygon
    double      x0_mm = 0.0;
    double      y0_mm = 0.0;
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    bool        is_line_only = false; // Open line segment hint (potential bend line)
};

struct FlexAutoDetectInput
{
    double                            board_min_x_mm      = 0.0;
    double                            board_min_y_mm      = 0.0;
    double                            board_max_x_mm      = 60.0;
    double                            board_max_y_mm      = 30.0;
    double                            board_thickness_mm  = 1.60;
    int                               copper_layers       = 2;
    std::string                       dielectric_material; // e.g. "Polyimide", "FR4"
    std::string                       board_name_hint;     // e.g. "Camera_FPC_v2"
    std::vector<FlexLayerPolygonHint> layer_hints;
};

struct FlexAutoDetectResult
{
    bool            detected_flex = false;
    std::string     summary_zh;
    RigidFlexConfig config;
};

struct StiffenerVisualStyle
{
    float       r           = 0.63f;
    float       g           = 0.38f;
    float       b           = 0.03f;
    float       alpha       = 1.0f;
    bool        is_metallic = false;
    double      default_thickness_mm = 0.18;
    const char* label_zh    = "PI 补强";
    const char* short_code  = "PI";
};

class LIXTEEN_PCB_API RigidFlexBendSolver
{
public:
    RigidFlexBendSolver() = default;

    void Build(const RigidFlexConfig& aCfg,
               double                 aFoldRatio,
               double                 aBoardMinXmm,
               double                 aBoardMinYmm,
               double                 aBoardMaxXmm,
               double                 aBoardMaxYmm);

    bool   IsActive() const noexcept { return m_active; }
    bool   HasNonZeroBend() const noexcept { return m_hasBend; }
    double FoldRatio() const noexcept { return m_foldRatio; }
    double MinCurvatureRadiusMm() const noexcept { return m_minRadiusMm; }
    double MaxAbsCurvature() const noexcept { return m_maxAbsKappa; }

    const std::vector<BendSpan1d>& ActiveFlexSpans() const noexcept { return m_spans; }

    // Evaluates bent 3D position in mm (x, y in KiCad board mm; z_mm > 0 = Top surface).
    Vec3d EvalPointMm(double aXmm, double aYmm, double aZmm) const noexcept;

    // Evaluates local orthonormal rigid frame at planar board point (aXmm, aYmm).
    BendFrame3d EvalFrameMm(double aXmm, double aYmm) const noexcept;

    // Resolves local substrate thickness (mm) at (aXmm, aYmm), falling back to aDefaultThickMm.
    double LocalBoardThicknessMm(double aXmm, double aYmm, double aDefaultThickMm) const noexcept;

    // Returns true if (aXmm, aYmm) lies within a Flex region (or entire board in PureFpc mode).
    bool IsPointInFlexMm(double aXmm, double aYmm) const noexcept;

    // Resolves local coverlay / soldermask RGB color (returns false to keep board default).
    bool LocalSurfaceColorRgb(double aXmm, double aYmm, float& aR, float& aG, float& aB) const noexcept;

private:
    struct LutSample
    {
        double s   = 0.0;
        double ps  = 0.0;
        double pz  = 0.0;
        double phi = 0.0;
        double ts  = 1.0;
        double tz  = 0.0;
        double ns  = 0.0;
        double nz  = 1.0;
    };

    LutSample sampleAxis(double aAxisCoordMm) const noexcept;

    RigidFlexConfig         m_cfg;
    bool                    m_active      = false;
    bool                    m_hasBend     = false;
    double                  m_foldRatio   = 0.0;
    double                  m_sMin        = 0.0;
    double                  m_sMax        = 100.0;
    double                  m_ds          = 0.5;
    double                  m_maxAbsKappa = 0.0;
    double                  m_minRadiusMm = 1e9;
    std::vector<BendSpan1d> m_spans;
    std::vector<LutSample>  m_lut;
};

LIXTEEN_PCB_API StiffenerVisualStyle GetStiffenerVisualStyle(StiffenerMaterial aMat) noexcept;
LIXTEEN_PCB_API const char*          GetBendCurveProfileLabelZh(BendCurveProfile aProfile) noexcept;
LIXTEEN_PCB_API const char*          GetFlexBoardModeLabelZh(FlexBoardMode aMode) noexcept;
LIXTEEN_PCB_API bool                 ParseHexColorRgb(std::string_view aHex, float& aR, float& aG, float& aB) noexcept;

LIXTEEN_PCB_API RigidFlexConfig MakePresetRigidFlexConfig(std::string_view aPresetId,
                                                          double           aBoardMinXmm,
                                                          double           aBoardMinYmm,
                                                          double           aBoardMaxXmm,
                                                          double           aBoardMaxYmm,
                                                          double           aBoardThickMm = 1.60);

LIXTEEN_PCB_API FlexAutoDetectResult DetectRigidFlexFromHints(const FlexAutoDetectInput& aInput);

LIXTEEN_PCB_API std::vector<FlexDrcIssue> EvaluateRigidFlexDrc(
    const RigidFlexConfig&                  aCfg,
    double                                  aFoldRatio,
    double                                  aBoardMinXmm,
    double                                  aBoardMinYmm,
    double                                  aBoardMaxXmm,
    double                                  aBoardMaxYmm,
    const std::vector<FlexBoardObstacleMm>& aObstacles         = {},
    std::size_t                             aMaxObstacleIssues = 3);

LIXTEEN_PCB_API std::filesystem::path RigidFlexConfigPathForBoard(const std::filesystem::path& aBoardPath);
LIXTEEN_PCB_API std::string           SerializeRigidFlexConfigJson(const RigidFlexConfig& aCfg);
LIXTEEN_PCB_API bool                  DeserializeRigidFlexConfigJson(std::string_view aJson, RigidFlexConfig& aOutCfg);
LIXTEEN_PCB_API bool                  LoadRigidFlexConfig(const std::filesystem::path& aBoardPath, RigidFlexConfig& aOutCfg);
LIXTEEN_PCB_API bool                  SaveRigidFlexConfig(const std::filesystem::path& aBoardPath, const RigidFlexConfig& aCfg);

// Netclass exact-before-wildcard assignment ordering & multi-layer controlled impedance .kicad_dru block helpers
inline constexpr const char* kImpedanceLayerBeginMarker = "# >>> LIXTEEN_IMPEDANCE_LAYER_RULES_BEGIN";
inline constexpr const char* kImpedanceLayerEndMarker   = "# <<< LIXTEEN_IMPEDANCE_LAYER_RULES_END";

LIXTEEN_PCB_API bool IsWildcardOrRegexNetPattern(
    std::string_view             aPattern,
    const std::set<std::string>* aKnownExactNets = nullptr);

LIXTEEN_PCB_API std::vector<std::pair<std::string, std::string>> OrderExactBeforeWildcardNetAssignments(
    const std::vector<std::pair<std::string, std::string>>& aAssignments,
    const std::set<std::string>*                            aKnownExactNets = nullptr);

LIXTEEN_PCB_API std::string BuildPerLayerImpedanceDruBlock(
    const StackupSnapshot&        aStackup,
    const ProjectImpedanceConfig& aConfig);

LIXTEEN_PCB_API bool CompareReferenceDesignatorNatural(
    std::string_view aLhs,
    std::string_view aRhs) noexcept;

LIXTEEN_PCB_API std::string FormatRigidFlexMainDrcCode(std::string_view aIssueCode);
LIXTEEN_PCB_API std::string FormatRigidFlexMainDrcTitleZh(std::string_view aIssueCode);

} // namespace lixteen::pcb
