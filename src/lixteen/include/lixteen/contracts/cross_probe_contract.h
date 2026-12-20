#pragma once

// Pure C++20 typed Cross-Probe & KiWay ExpressMail protocol contract.
// Centralizes string prefixes, parameter structs, and lossless encode/decode helpers
// so Schematic, PCB, 3D Viewer, and Workbench Host never drift on wire formats.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::contracts
{

// Canonical KiWay ExpressMail payload constants (single source of truth).
inline constexpr std::string_view kMailQueryLinkContext        = "LIXTEEN_QUERY_LINK_CONTEXT";
inline constexpr std::string_view kMailQueryLinkContextShuttle = "LIXTEEN_QUERY_LINK_CONTEXT_SHUTTLE";
inline constexpr std::string_view kMailEnsureInitialZoomFit    = "LIXTEEN_ENSURE_INITIAL_ZOOM_FIT";
inline constexpr std::string_view kMailSuspend3DIfOverlapping  = "LIXTEEN_SUSPEND_3D_IF_OVERLAPPING";
inline constexpr std::string_view kMailPrefixSelect            = "$SELECT:";
inline constexpr std::string_view kMailPrefixNet               = "$NET:";
inline constexpr std::string_view kMailPrefixNet3D             = "$NET3D:";
inline constexpr std::string_view kMailPrefixClear3D           = "$CLEAR3D:";
inline constexpr std::string_view kMailPrefixClear3DBare       = "$CLEAR3D";
inline constexpr std::string_view kMailPrefixAltNet            = "$LIXTEEN_ALT_NET:";
inline constexpr std::string_view kMailPrefixPcbLocate         = "LIXTEEN_PCB_LOCATE:";
inline constexpr std::string_view kMailPrefixSchLocate         = "LIXTEEN_SCH_LOCATE:";

enum class CrossProbeTargetKind
{
    None      = 0,
    Footprint = 1,
    Symbol    = 2,
    Pad       = 3,
    Pin       = 4,
    Net       = 5,
    Clear     = 6,
};

struct CrossProbeSelectToken
{
    CrossProbeTargetKind kind = CrossProbeTargetKind::None;
    std::string          ref;
    std::string          pin_or_pad;
};

struct CrossProbeSelectMessage
{
    bool                               force_focus = false;
    std::vector<CrossProbeSelectToken> tokens;
};

// Parameter object for 3D / 2D highlight synchronization (append-only fields with defaults).
struct CrossProbeHighlightRequest
{
    std::vector<std::string> footprint_refs;
    std::vector<int>         net_codes;
    bool                     auto_flip_side    = false;
    bool                     allow_camera_flip = true;
    std::string              status_hint;
};

// Parameter object for cross-editor locate commands (append-only fields with defaults).
struct CrossProbeLocateRequest
{
    CrossProbeTargetKind kind         = CrossProbeTargetKind::None;
    std::string          ref;
    std::string          pin_or_pad;
    std::string          net_name;
    bool                 zoom_fit     = true;
    bool                 switch_layer = true;
    bool                 sync_3d      = true;
};

// Returns true when a KiWay cross-probe payload targets only 3D preview overlays ($NET3D:/$CLEAR3D).
bool Is3DOnlyCrossProbePayload(std::string_view aPayload) noexcept;
bool IsClear3DCrossProbePayload(std::string_view aPayload) noexcept;

// Encodes/decodes KiCad/Lixteen "$SELECT: <0|1>,<tokens...>" selection cross-probe payloads
// using KiCad's CTX_IPC escaping ({slash}, {comma}, {dblquote}) for 100% wire compatibility.
std::string                            EncodeSelectMail(const CrossProbeSelectMessage& aMsg);
std::optional<CrossProbeSelectMessage> DecodeSelectMail(std::string_view aPayload);

// Encodes/decodes KiCad/Lixteen "$NET: \"<netName>\"" cross-probe net highlight payloads.
std::string                EncodeNetMail(std::string_view aNetName);
std::optional<std::string> DecodeNetMail(std::string_view aPayload);

// Encodes/decodes 3D-only net highlight & clear payloads ($NET3D: / $CLEAR3D:).
std::string                EncodeNet3DMail(std::string_view aNetListCsv);
std::optional<std::string> DecodeNet3DMail(std::string_view aPayload);
std::string                EncodeClear3DMail();

// Encodes/decodes typed LIXTEEN_PCB_LOCATE payloads with lossless escaping.
std::string                            EncodePcbLocateMail(const CrossProbeLocateRequest& aReq);
std::optional<CrossProbeLocateRequest> DecodePcbLocateMail(std::string_view aPayload);

}  // namespace lixteen::contracts
