#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lixteen::cad
{

struct SchPointI
{
    int64_t x = 0;
    int64_t y = 0;

    bool operator==(const SchPointI& aOther) const noexcept
    {
        return x == aOther.x && y == aOther.y;
    }

    bool operator!=(const SchPointI& aOther) const noexcept
    {
        return !(*this == aOther);
    }
};

struct SchBoxI
{
    int64_t min_x = 0;
    int64_t min_y = 0;
    int64_t max_x = 0;
    int64_t max_y = 0;

    int64_t Width() const noexcept { return max_x - min_x; }
    int64_t Height() const noexcept { return max_y - min_y; }
};

struct SchWireSegInput
{
    uint64_t  id = 0;
    SchPointI start;
    SchPointI end;
};

// ============================================================================
// 1. Two-Pin Component Auto-Cut Into Wire (Single + Multi-Segment Collinear)
//    & Magnetic Wire-Axis Snap & Delete-and-Heal
// ============================================================================
struct WireCutPlan
{
    bool                                           can_cut = false;
    std::vector<uint64_t>                          remove_ids;
    std::vector<std::pair<SchPointI, SchPointI>>   add_segments;
    SchPointI                                      pin_a;
    SchPointI                                      pin_b;
};

/// Plans exact wire cuts when a 2-pin symbol (e.g. resistor/capacitor/diode) is
/// placed, pasted, cloned, or moved onto a wire. Unlike stock single-segment trim,
/// this handles multi-segment collinear wires AND exact-span wire segments [pinA, pinB],
/// while refusing to sever an unrelated interior branch/junction inside (pinA, pinB).
WireCutPlan PlanTwoPinWireCuts(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    const std::vector<SchPointI>&       aForbiddenInteriorNodes = {},
    int64_t                             aToleranceIU            = 10);

struct WireAxisSnapResult
{
    bool      snapped = false;
    SchPointI delta;
    SchPointI snapped_pin_a;
    SchPointI snapped_pin_b;
};

/// Computes a magnetic snap delta that aligns a 2-pin orthogonal symbol onto the
/// nearest continuous collinear wire within aMaxSnapDistIU so the user can effortlessly
/// paste/place/move a resistor directly into a wire.
WireAxisSnapResult ComputeTwoPinWireAxisSnap(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    int64_t                             aMaxSnapDistIU = 19050,  // 75 mil
    int64_t                             aGridStepIU    = 12700,  // 50 mil
    const std::vector<SchPointI>&       aForbiddenInteriorNodes = {});

struct DeleteHealPlan
{
    bool                                         can_heal = false;
    std::vector<uint64_t>                        remove_ids;
    std::vector<std::pair<SchPointI, SchPointI>> add_segments;
};

/// Plans seamless wire healing when deleting an inline 2-pin symbol (Shift+Del):
/// merges collinear outer segments into a single continuous wire, or bridges [pinA, pinB].
DeleteHealPlan PlanDeleteAndHealWire(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    int64_t                             aToleranceIU = 10);

// ============================================================================
// 2. Fuzzy Net Autocomplete & Live Typo Guard (Damerau-Levenshtein)
// ============================================================================
std::vector<std::string> FilterFuzzyNetNames(
    const std::vector<std::string>& aAllNets,
    std::string_view                aQuery,
    std::size_t                     aMaxResults = 12);

int ComputeDamerauLevenshtein(std::string_view aLeft, std::string_view aRight);

struct NetTypoSuggestion
{
    bool        has_suggestion = false;
    std::string typed_net;
    std::string suggested_net;
    int         edit_distance    = 0;
    int         suggested_count  = 0;
};

/// Detects probable net-name typos on singleton nets (count <= 1) against existing
/// project nets while suppressing legitimate bus/channel/diff-pair siblings
/// (e.g. SPI1_CS0 vs SPI1_CS1, USB_DP vs USB_DN, UART1_TX vs UART2_TX).
NetTypoSuggestion DetectNetTypoSuggestion(
    std::string_view                              aCandidateNet,
    const std::unordered_map<std::string, int>&   aNetOccurrenceCounts,
    int                                           aMaxDistance = 2);

// ============================================================================
// 3. Smart Paste (Multiline Signal List -> Global Label / Wire Stub Array)
// ============================================================================
enum class SmartPasteMode : int
{
    NetLabelsOnly = 0,
    WireStubsWithNetLabels
};

enum class SmartPasteDirection : int
{
    VerticalDown = 0,
    VerticalUp,
    HorizontalRight
};

struct SmartPasteOptions
{
    SmartPasteMode      mode           = SmartPasteMode::WireStubsWithNetLabels;
    SmartPasteDirection direction      = SmartPasteDirection::VerticalDown;
    int64_t             pitch_iu       = 25400;  // 100 mil
    int64_t             stub_length_iu = 50800;  // 200 mil
    bool                stub_to_right  = true;   // false => stub goes left
    bool                strip_pin_nums = true;   // "12\tUART_TX" -> "UART_TX"
    bool                expand_ranges  = true;   // "D[0..3]" / "LED1..LED4"
};

struct PlannedSmartPasteItem
{
    std::string net_name;
    bool        has_wire = false;
    SchPointI   wire_start;
    SchPointI   wire_end;
    SchPointI   label_pos;
    int         label_spin_style = 0;  // KiCad 0=RIGHT, 1=UP, 2=LEFT, 3=DOWN
};

/// Parses newline/comma/tab-delimited signal names from clipboard text, stripping
/// comments, quotes, optional leading pin numbers, and expanding [a..b] ranges.
std::vector<std::string> ParseSmartPasteSignalList(
    std::string_view aClipboardText,
    bool             aStripLeadingPinNumbers = true,
    bool             aExpandRanges           = true);

std::vector<PlannedSmartPasteItem> PlanSmartPasteArray(
    const std::vector<std::string>& aSignals,
    const SchPointI&                aOrigin,
    const SmartPasteOptions&        aOptions = {});

// ============================================================================
// 4. Multi-Pin Auto-Connect (Zero-Crossing Orthogonal Channels)
// ============================================================================
enum class PinOutwardDir : int
{
    Right = 0,  // +X
    Left  = 1,  // -X
    Down  = 2,  // +Y (KiCad schematic +Y is down)
    Up    = 3   // -Y
};

struct AutoConnectPinInput
{
    uint64_t      owner_id = 0;
    std::string   pin_number;
    std::string   pin_name;
    SchPointI     pos;
    PinOutwardDir outward_dir = PinOutwardDir::Right;
    bool          already_connected = false;
};

struct PlannedAutoConnectWire
{
    std::vector<SchPointI> polyline;  // 2 points (straight) or 4 points (orthogonal Z-channel)
};

struct MultiPinAutoConnectPlan
{
    bool                                ok = false;
    int                                 paired_count = 0;
    std::vector<PlannedAutoConnectWire> wires;
    std::string                         summary;
};

/// Pairs facing unconnected pins from selected symbols and routes direct or
/// staggered zero-crossing orthogonal channels between them.
MultiPinAutoConnectPlan PlanMultiPinAutoConnect(
    const std::vector<AutoConnectPinInput>& aPins,
    int64_t                                 aChannelSpacingIU = 25400,  // 100 mil
    int64_t                                 aMinStubIU        = 25400); // 100 mil

// ============================================================================
// 5. One-Click Smart Field Auto-Tidy (Collision-Aware Ref/Value)
// ============================================================================
struct SmartFieldTidyInput
{
    SchBoxI                body_box;
    bool                   has_core_box  = false;
    SchBoxI                core_box{};
    std::vector<SchPointI> pin_positions;
    int64_t                ref_width_iu  = 60000;
    int64_t                ref_height_iu = 16000;
    int64_t                val_width_iu  = 70000;
    int64_t                val_height_iu = 16000;
    int64_t                margin_iu     = 12700;  // 50 mil
    int64_t                line_gap_iu   = 19050;  // 75 mil
    int64_t                grid_step_iu  = 12700;  // 50 mil
    std::vector<SchBoxI>   obstacle_boxes;
};

struct SmartFieldTidyResult
{
    SchPointI ref_pos;
    SchPointI val_pos;
    int       horiz_justify     = 0;  // -1 left, 0 center, +1 right (shared legacy field)
    int       ref_horiz_justify = 0;  // -1 left, 0 center, +1 right
    int       val_horiz_justify = 0;  // -1 left, 0 center, +1 right
    int       angle_deg         = 0;  // Always 0° horizontal readable
    int64_t   collision_score   = 0;
};

SmartFieldTidyResult PlanSmartFieldAutoTidy(const SmartFieldTidyInput& aInput);

// ============================================================================
// 6. Senior Hardware Engineer Boosters: E24 Value Stepper & Repeat Vector Learner
// ============================================================================
struct StandardValueStepResult
{
    bool        changed = false;
    std::string formatted_value;
};

/// Steps R / C / L component values along the standard E24 engineering series
/// (e.g. "10k 1%" -> "11k 1%", "100nF 25V X7R" -> "110nF 25V X7R", "4.7uH" -> "5.1uH"),
/// preserving trailing voltage/tolerance/package annotations.
StandardValueStepResult StepStandardComponentValue(
    std::string_view aValueStr,
    int              aStepDelta);

/// Learns the delta vector between two consecutive placements for smart Insert repeat.
SchPointI LearnRepeatStepVector(
    const SchPointI& aPreviousPos,
    const SchPointI& aCurrentPos,
    const SchPointI& aFallbackStep = { 0, 25400 },
    int64_t          aMaxLearnDistIU = 508000);  // 2000 mil

}  // namespace lixteen::cad
