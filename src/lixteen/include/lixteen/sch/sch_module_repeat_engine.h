#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#if defined( LIXTEEN_STANDALONE_CORE )
#    define LIXTEEN_SCH_MOD_API
#else
#    include <kicommon.h>
#    define LIXTEEN_SCH_MOD_API KICOMMON_API
#endif

namespace lixteen::sch
{

// Standard hidden SCH_FIELD keys stored on SCH_SHEET items for repeat-module blocks.
// All fields use native KiCad SCH_FIELD serialization for 100% .kicad_sch compatibility.
inline constexpr const char* kFieldModuleKind       = "Lixteen_Module_Kind";       // "repeat_block" | "repeat_channel"
inline constexpr const char* kFieldModuleName       = "Lixteen_Module_Name";       // e.g. "ISO_DRV"
inline constexpr const char* kFieldRepeatCount      = "Lixteen_Repeat_Count";      // e.g. "8"
inline constexpr const char* kFieldStartIndex       = "Lixteen_Start_Index";       // "1" or "0"
inline constexpr const char* kFieldRefRule          = "Lixteen_Ref_Rule";          // "ch100" | "suffix" | "seq"
inline constexpr const char* kFieldNetSuffix        = "Lixteen_Net_Suffix";        // "underscore" | "ch" | "plain"
inline constexpr const char* kFieldPartsPerCh       = "Lixteen_Parts_Per_Ch";      // non-power component count per channel
inline constexpr const char* kFieldTemplateFile     = "Lixteen_Template_File";     // relative path e.g. "lixteen_modules/ISO_DRV.kicad_sch"
inline constexpr const char* kFieldPortSpec         = "Lixteen_Port_Spec";         // serialized port policy list
inline constexpr const char* kFieldChannelIndex     = "Lixteen_Channel_Index";     // 1-based ordinal on child channel sheet
inline constexpr const char* kFieldMissingCount     = "Lixteen_Missing_Count";     // cached missing-net count for canvas badge
inline constexpr const char* kFieldMissingSummary   = "Lixteen_Missing_Summary";   // cached concise summary for canvas badge

inline constexpr const char* kModuleKindRepeatBlock   = "repeat_block";
inline constexpr const char* kModuleKindRepeatChannel = "repeat_channel";

enum class ModulePortRole
{
    PerChannel = 0, // Distinct signal per channel (e.g. PWM_1..PWM_8 -> bus PWM_[1..8])
    Shared     = 1, // Shared across all channels (e.g. +12V, GND, EN_ALL, SPI_CLK)
    Internal   = 2  // Private internal node inside each channel (isolated per channel)
};

enum class ModulePortSide
{
    Left  = 0,
    Right = 1
};

enum class ModuleRefRule
{
    Ch100      = 0, // R101, R102 ... R201, R202 ...
    Suffix     = 1, // R1_1, R2_1 ... R1_2, R2_2 ...
    Sequential = 2  // R1, R2, R3, R4 ...
};

enum class ModuleNetSuffix
{
    Underscore = 0, // PWM_1 .. PWM_8  (bus: PWM_[1..8])
    Ch         = 1, // PWM_CH1 .. PWM_CH8 (bus: PWM_CH[1..8])
    Plain      = 2  // PWM1 .. PWM8    (bus: PWM[1..8])
};

struct ModulePortSpec
{
    std::string    base_name;
    std::string    original_label; // Original label name seen inside the selected source circuit
    ModulePortRole role = ModulePortRole::PerChannel;
    ModulePortSide side = ModulePortSide::Left;
    bool           is_power_symbol = false;
};

struct RepeatModuleSpec
{
    std::string                 module_name = "MOD_BLOCK";
    int                         repeat_count = 4;       // 1..64
    int                         start_index = 1;        // 0 or 1
    ModuleRefRule               ref_rule = ModuleRefRule::Ch100;
    ModuleNetSuffix             net_suffix = ModuleNetSuffix::Underscore;
    int                         parts_per_channel = 0;
    std::string                 template_rel_file;      // e.g. "lixteen_modules/ISO_DRV.kicad_sch"
    std::vector<ModulePortSpec> ports;
};

// Grid unit helper: Schematic IU uses 10000 IU = 1 mm, 25400 IU = 100 mil (2.54 mm).
inline constexpr int64_t kSchGrid100MilIU = 25400;
inline constexpr int64_t kSchGrid50MilIU  = 12700;

struct PlannedPinPos
{
    std::string    pin_name;
    std::string    port_base;
    ModulePortSide side = ModulePortSide::Left;
    int64_t        x_iu = 0;
    int64_t        y_iu = 0;
};

struct PlannedOuterBlock
{
    int64_t                    width_iu = 0;
    int64_t                    height_iu = 0;
    std::vector<PlannedPinPos> pins; // Coordinates relative to outer sheet top-left (0, 0)
};

struct PlannedWireSeg
{
    int64_t x1 = 0;
    int64_t y1 = 0;
    int64_t x2 = 0;
    int64_t y2 = 0;
    bool    is_bus = false;
};

struct PlannedBusEntry
{
    int64_t x = 0;
    int64_t y = 0;
    int64_t dx = 0;
    int64_t dy = 0;
};

struct PlannedLabelItem
{
    std::string text;
    int64_t     x = 0;
    int64_t     y = 0;
    int         spin_style = 0; // 0=RIGHT, 1=UP, 2=LEFT, 3=BOTTOM
    bool        is_hier = false;
};

struct PlannedChildSheet
{
    int                        channel_ordinal = 0; // 0-based index
    int                        channel_number = 1;  // start_index + channel_ordinal
    std::string                sheet_name;          // e.g. "CH1"
    int64_t                    x = 0;
    int64_t                    y = 0;
    int64_t                    w = 0;
    int64_t                    h = 0;
    std::vector<PlannedPinPos> pins;                // Absolute coords on wrapper sheet
};

struct PlannedWrapperLayout
{
    std::vector<PlannedChildSheet> child_sheets;
    std::vector<PlannedWireSeg>    wires;
    std::vector<PlannedBusEntry>   bus_entries;
    std::vector<PlannedLabelItem>  labels;
};

struct MissingChannelNet
{
    std::string port_base;
    int         channel_ordinal = 0;
    int         channel_number = 1;
    std::string net_name;
};

struct ModuleConnectivityAudit
{
    int                            total_channels = 0;
    int                            closed_channels = 0;
    int                            total_expected_nets = 0;
    int                            connected_nets = 0;
    std::vector<MissingChannelNet> missing_nets;
    std::vector<std::string>       duplicate_nets;
    std::string                    summary_zh;

    bool IsAllClosed() const
    {
        return missing_nets.empty() && duplicate_nets.empty();
    }
};

struct FanoutAssignment
{
    int         pin_slot_offset = 0; // Offset from chosen start pin index
    int         channel_ordinal = 0;
    int         channel_number = 1;
    std::string net_name;
};

// Enum string conversions
LIXTEEN_SCH_MOD_API std::string    RefRuleToString( ModuleRefRule aRule );
LIXTEEN_SCH_MOD_API ModuleRefRule  ParseRefRule( const std::string& aStr );
LIXTEEN_SCH_MOD_API std::string    NetSuffixToString( ModuleNetSuffix aSuffix );
LIXTEEN_SCH_MOD_API ModuleNetSuffix ParseNetSuffix( const std::string& aStr );

// Port classification & base-name normalization
LIXTEEN_SCH_MOD_API ModulePortRole ClassifyPortNetRole( const std::string& aNetName, bool aIsPowerSymbol );
LIXTEEN_SCH_MOD_API std::string    ExtractPortBaseAndSuffix( const std::string& aRawLabel,
                                                             ModuleNetSuffix*   aDetectedSuffix = nullptr );

// Naming & vector bus formatting (100% compatible with NET_SETTINGS::ParseBusVector)
LIXTEEN_SCH_MOD_API std::string FormatChannelNetName( const std::string& aBase,
                                                      ModuleNetSuffix    aSuffix,
                                                      int                aStartIndex,
                                                      int                aChannelOrdinal );

LIXTEEN_SCH_MOD_API std::string FormatBusVectorLabel( const std::string& aBase,
                                                      ModuleNetSuffix    aSuffix,
                                                      int                aStartIndex,
                                                      int                aRepeatCount );

// RefDes allocation per channel (collision-safe against externally used references)
LIXTEEN_SCH_MOD_API std::pair<std::string, int> SplitRefPrefixAndNumber( const std::string& aRef );

LIXTEEN_SCH_MOD_API std::string ComputeChannelRefDes( const std::string&           aPrefix,
                                                      int                          aSlotInPrefix,
                                                      int                          aCountInPrefix,
                                                      int                          aChannelOrdinal,
                                                      int                          aStartIndex,
                                                      ModuleRefRule                aRule,
                                                      const std::set<std::string>& aReservedRefs );

// Compact serialization / parsing of port specs in hidden SCH_FIELD
LIXTEEN_SCH_MOD_API std::string                 SerializePortSpecs( const std::vector<ModulePortSpec>& aPorts );
LIXTEEN_SCH_MOD_API std::vector<ModulePortSpec> ParsePortSpecs( const std::string& aSerialized );

// Filesystem-safe slug for module sub-sheet filenames
LIXTEEN_SCH_MOD_API std::string SanitizeModuleSlug( const std::string& aModuleName );

// Outer collapsed xN block geometry & wrapper sheet layout planners (grid-snapped to 100 mil)
LIXTEEN_SCH_MOD_API PlannedOuterBlock    PlanOuterBlockGeometry( const RepeatModuleSpec& aSpec );
LIXTEEN_SCH_MOD_API PlannedWrapperLayout PlanWrapperSheetLayout( const RepeatModuleSpec& aSpec );

// Zero-miss connectivity audit & missing-only / batch external pin fanout planner
LIXTEEN_SCH_MOD_API ModuleConnectivityAudit AuditModuleConnectivity(
        const RepeatModuleSpec&          aSpec,
        const std::map<std::string, int>& aExternalNetUseCounts );

LIXTEEN_SCH_MOD_API std::vector<FanoutAssignment> PlanExternalPinFanoutSequence(
        const std::string&           aPortBase,
        int                          aRepeatCount,
        int                          aStartIndex,
        ModuleNetSuffix              aSuffix,
        const std::set<std::string>& aAlreadyConnectedExternally,
        bool                         aOnlyMissing,
        int                          aPinStep,
        bool                         aReverseOrder );

} // namespace lixteen::sch
