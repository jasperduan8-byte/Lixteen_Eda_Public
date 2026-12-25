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

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::pcb
{

inline constexpr const char* kAdMatrixBeginMarker    = "# >>> LIXTEEN_AD_RULES_BEGIN";
inline constexpr const char* kAdMatrixEndMarker      = "# <<< LIXTEEN_AD_RULES_END";
inline constexpr const char* kClassMatrixBeginMarker = "# >>> LIXTEEN_CLASS_MATRIX_BEGIN";
inline constexpr const char* kClassMatrixEndMarker   = "# <<< LIXTEEN_CLASS_MATRIX_END";
inline constexpr const char* kXSignalBeginMarker     = "# >>> LIXTEEN_XSIGNAL_RULES_BEGIN";
inline constexpr const char* kXSignalEndMarker       = "# <<< LIXTEEN_XSIGNAL_RULES_END";
inline constexpr const char* kDisabledRulePrefix     = "# [LIXTEEN_DISABLED] ";

enum class StudioConstraintKind : int
{
    Clearance = 0,
    Creepage,
    TrackWidth,
    DiffPairGap,
    DiffPairUncoupled,
    ViaCount,
    Length,
    Skew,
    TrackAngle,
    Disallow,
    PhysicalClearance,
    EdgeClearance,
    CustomRaw
};

enum class StudioScopeKind : int
{
    Any = 0,
    NetClass,
    NetName,
    ComponentClass,
    RuleArea,
    ObjTrack,
    ObjSmdPad,
    ObjThPad,
    ObjVia,
    ObjZone,
    BoardEdge
};

struct StudioScopeSpec
{
    StudioScopeKind kind = StudioScopeKind::Any;
    std::string     value;
};

struct StudioRuleEntry
{
    std::string          name;
    bool                 enabled         = true;
    std::string          layer;          // "" = all, "outer", "inner", "F.Cu", ...
    std::string          severity;       // "" = default, "error", "warning", "ignore"
    std::string          condition;      // KiCad condition expression without outer quotes
    StudioConstraintKind constraint_kind = StudioConstraintKind::CustomRaw;
    std::string          constraint_token;
    bool                 has_min         = false;
    double               min_val         = 0.0;
    bool                 has_opt         = false;
    double               opt_val         = 0.0;
    bool                 has_max         = false;
    double               max_val         = 0.0;
    std::string          disallow_tokens; // e.g. "via track"
    std::string          managed_origin;  // "", "ad_matrix", "class_matrix", "xsignal"
    std::string          raw_sexpr;       // Original (rule ...) block if preserved

    bool IsUnitless() const
    {
        return constraint_kind == StudioConstraintKind::ViaCount
               || constraint_kind == StudioConstraintKind::TrackAngle
               || constraint_kind == StudioConstraintKind::Disallow;
    }

    bool IsSingleObjectConstraint() const
    {
        return constraint_kind == StudioConstraintKind::TrackWidth
               || constraint_kind == StudioConstraintKind::DiffPairGap
               || constraint_kind == StudioConstraintKind::DiffPairUncoupled
               || constraint_kind == StudioConstraintKind::ViaCount
               || constraint_kind == StudioConstraintKind::Length
               || constraint_kind == StudioConstraintKind::Skew
               || constraint_kind == StudioConstraintKind::TrackAngle
               || constraint_kind == StudioConstraintKind::Disallow;
    }
};

struct DruRuleDocument
{
    int                          version = 1;
    std::string                  header_comments;
    std::string                  ad_matrix_block;
    std::string                  class_matrix_block;
    std::string                  xsignal_block;
    // Priority order for GUI: index 0 = P1 (highest priority -> serialized LAST in .kicad_dru)
    std::vector<StudioRuleEntry> user_rules_priority_order;
    // Parsed read-only view of rules inside managed blocks (also priority order)
    std::vector<StudioRuleEntry> managed_rules_priority_order;

    // Slots in original file order. Negative indices identify user rules, positive
    // ones identify managed rules. Preserve interleaving and unmodelled syntax.
    struct Slot
    {
        size_t begin, end;
        int    index;
    };
    std::string       source;
    std::vector<Slot> slots;
};

struct ConflictProbeObject
{
    std::string net_class;   // e.g. "HV_220V", "Default"
    std::string net_name;    // e.g. "AC_L", "GND"
    std::string comp_class;  // e.g. "BGA_FinePitch"
    std::string rule_area;   // e.g. "BGA_U1_Fanout"
    std::string obj_type;    // "Track", "SMD", "Through-hole", "Via", "Zone", "BoardEdge"
};

struct ConflictCandidate
{
    std::string          rule_name;
    std::string          origin;        // "用户规则", "类间矩阵", "对象矩阵", "xSignal"
    int                  priority_rank = 0; // 1 = highest
    bool                 enabled       = true;
    bool                 matched       = false;
    bool                 is_winner     = false;
    bool                 is_overridden = false;
    std::string          value_summary;
    std::string          reason;
};

struct ConflictResolutionResult
{
    std::vector<ConflictCandidate> candidates;
    int                            winner_index = -1;
    std::string                    fallback_summary;
    bool                           indeterminate = false;
};

struct ClassClearanceMatrixConfig
{
    std::vector<std::string>         class_names;
    std::vector<std::vector<double>> clearance_mm; // <= 0 means inherit default
    std::vector<std::vector<double>> creepage_mm;  // <= 0 means no creepage rule
    bool                             creepage_outer_only = true;
};

struct SafetyVoltagePreset
{
    int         voltage_v;
    const char* label;
    double      clearance_mm;
    double      creepage_mm;
    const char* note;
};

struct XSignalGroupDruSpec
{
    std::string              group_name;
    double                   tolerance_mm = 0.50;
    int                      max_vias     = 0; // 0 = unlimited
    bool                     enable_drc   = true;
    std::vector<std::string> single_hop_nets;
};

// Constraint & scope helpers
LIXTEEN_PCB_API const char* ConstraintKindToToken(StudioConstraintKind aKind);
LIXTEEN_PCB_API StudioConstraintKind ConstraintTokenToKind(std::string_view aToken);
LIXTEEN_PCB_API const char* ConstraintKindDisplayZh(StudioConstraintKind aKind);
LIXTEEN_PCB_API bool IsSingleObjectConstraintKind(StudioConstraintKind aKind);

LIXTEEN_PCB_API std::string BuildScopeExpression(const StudioScopeSpec& aScopeA,
                                                 const StudioScopeSpec& aScopeB,
                                                 bool                   aSingleObjectConstraint);
LIXTEEN_PCB_API std::string BuildRuleSExpr(const StudioRuleEntry& aRule);
LIXTEEN_PCB_API std::string FormatConstraintSummary(const StudioRuleEntry& aRule, bool aImperialMil);
LIXTEEN_PCB_API std::string FormatScopeSummaryZh(std::string_view aCondition);

// .kicad_dru structured parsing & priority-preserving serialization
LIXTEEN_PCB_API DruRuleDocument ParseDruRuleDocument(std::string_view aDruText);
LIXTEEN_PCB_API std::string SerializeDruRuleDocument(const DruRuleDocument& aDoc);
LIXTEEN_PCB_API bool MoveUserRulePriority(DruRuleDocument& aDoc, size_t aPriorityIdx, int aDelta);
LIXTEEN_PCB_API std::string UpsertManagedDruBlock(std::string_view aExistingDru,
                                                  std::string_view aBeginMarker,
                                                  std::string_view aEndMarker,
                                                  std::string_view aNewBlockContent);

// Effective rule conflict simulator ("哪条规则生效？")
LIXTEEN_PCB_API ConflictResolutionResult EvaluateRuleConflicts(
    const DruRuleDocument&     aDoc,
    StudioConstraintKind       aConstraint,
    std::string_view           aLayer,
    const ConflictProbeObject& aObjA,
    const ConflictProbeObject& aObjB,
    bool                       aImperialMil,
    std::string_view           aDefaultFallbackText);

// Class x Class clearance & creepage matrix codec
LIXTEEN_PCB_API const std::vector<SafetyVoltagePreset>& GetSafetyVoltagePresets();
LIXTEEN_PCB_API void EnsureMatrixClassNames(ClassClearanceMatrixConfig&     aCfg,
                                            const std::vector<std::string>& aClassNames);
LIXTEEN_PCB_API void ApplyVoltagePresetToClass(ClassClearanceMatrixConfig& aCfg,
                                               size_t                      aClassIdx,
                                               double                      aClearanceMm,
                                               double                      aCreepageMm,
                                               bool                        aApplySelf = false);
LIXTEEN_PCB_API bool ParseClassMatrixFromDru(std::string_view            aDruText,
                                             ClassClearanceMatrixConfig& aOutCfg);
LIXTEEN_PCB_API std::string BuildClassMatrixDruBlock(const ClassClearanceMatrixConfig& aCfg);

// xSignal match group -> .kicad_dru rule block
LIXTEEN_PCB_API std::string BuildXSignalDruBlock(const std::vector<XSignalGroupDruSpec>& aGroups);

// Smart differential pair P/N detection (matches identical naming with P/N polarity at prefix, middle, or suffix)
struct SmartDiffPairMatch
{
    bool                     is_candidate = false;
    int                      polarity     = 0; // +1 positive, -1 negative
    std::string              leaf_name;
    std::vector<std::string> candidate_complements; // ordered by priority (exact suffix first, then mid/prefix P<->N)
};

LIXTEEN_PCB_API SmartDiffPairMatch AnalyzeSmartDiffPairName(std::string_view aRawNetName);
LIXTEEN_PCB_API bool AreSmartDiffPairNames(std::string_view aNetA,
                                           std::string_view aNetB,
                                           int*             aOutPolarityA = nullptr);

} // namespace lixteen::pcb
