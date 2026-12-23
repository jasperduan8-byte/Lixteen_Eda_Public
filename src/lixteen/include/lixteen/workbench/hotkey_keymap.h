#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

enum class HotkeyScope
{
    Global    = 0,
    Schematic = 1,
    Pcb       = 2,
    Footprint = 3,
    Symbol    = 4
};

struct WorkbenchHotkeyDef
{
    std::string id;
    HotkeyScope scope = HotkeyScope::Global;
    std::string category_label;
    std::string title;
    std::string description;
    std::string keywords;
    std::string default_ad_key;
    std::string default_kicad_key;
    bool        allow_in_text_input = false;
    bool        is_core_featured    = true;
};

struct CuratedKicadActionMeta
{
    std::string action_name;
    HotkeyScope scope = HotkeyScope::Global;
    std::string title;
    std::string description;
    std::string keywords;
};

struct HotkeyCustomConfig
{
    std::map<std::string, std::string> workbench_overrides;
    std::map<std::string, std::string> kicad_action_overrides;
};

const std::vector<WorkbenchHotkeyDef>& BuiltinWorkbenchHotkeys();
const WorkbenchHotkeyDef* FindWorkbenchHotkeyDef(std::string_view aId);

const std::vector<CuratedKicadActionMeta>& CuratedCoreKicadActions();
const CuratedKicadActionMeta* FindCuratedCoreKicadAction(std::string_view aActionName);

std::string NormalizeShortcutString(std::string_view aRaw);
bool        IsReservedSystemShortcut(std::string_view aCanonical);
bool        IsSafeMenuAcceleratorShortcut(std::string_view aCanonical);
bool        ScopesCanConflict(HotkeyScope aFirst, HotkeyScope aSecond);

std::string NormalizeHotkeyProfileName(std::string_view aRaw);
const std::map<std::string, std::string>& GetProfileKicadActionPreset(std::string_view aProfile);

std::string GetDefaultWorkbenchHotkey(std::string_view aId, std::string_view aProfile);
std::string ResolveWorkbenchHotkey(std::string_view aId,
                                   std::string_view aProfile,
                                   const HotkeyCustomConfig& aCfg);

/// Infers the editor scope for a KiCad TOOL_ACTION name (e.g. "eeschema.*", "pcbnew.*").
HotkeyScope InferKicadActionScope(std::string_view aActionName);

/// Returns known upstream KiCad factory default shortcut for core actions when unloaded.
std::string LookupUpstreamKicadActionDefaultHotkey(std::string_view aActionName);

/// Computes the effective factory-baseline shortcut for a KiCad TOOL_ACTION under aProfile
/// (applying GetProfileKicadActionPreset and de-conflicting keys claimed by workbench/profile baseline).
std::string ResolveProfileDefaultKicadActionHotkey(std::string_view aActionName,
                                                   std::string_view aProfile,
                                                   std::string_view aUpstreamDefaultKey = {});

/// Resolves the live effective shortcut for a KiCad TOOL_ACTION (custom override -> profile baseline).
std::string ResolveEffectiveKicadActionHotkey(std::string_view          aActionName,
                                              std::string_view          aProfile,
                                              const HotkeyCustomConfig& aCfg,
                                              std::string_view          aUpstreamDefaultKey = {});

/// Counts user-customized shortcuts differing from the active profile's factory baseline (0 on clean profile).
std::size_t CountCustomizedHotkeys(std::string_view aProfile, const HotkeyCustomConfig& aCfg);

/// Returns true when aWorkbenchId and aKicadActionName are 1-to-1 mirrors of the exact same command.
bool IsMirroredWorkbenchKicadActionPair(std::string_view aWorkbenchId, std::string_view aKicadActionName);

/// Context-sensitive initial tab for `Ctrl+Shift+L` (`lixteen.open_parts_db`):
/// opens "footprints" in PCB, and "parts" in Schematic / Welcome.
std::string ResolveContextualPartsDbTab(bool aIsPcbActive);

/// Decoupled PCB silkscreen default font policy: rejects thin-serif fonts (e.g. "Times New Roman")
/// so standard 0402/0603 silkscreen labels never trigger min text_thickness DRC floods.
bool        IsSerifFontUnsuitableForPcbSilkscreen(std::string_view aFontName);
std::string SanitizePcbSilkscreenDefaultFont(std::string_view aRequestedFont);

/// Formats a semantic ERC/DRC diagnostic title where component/pin/net identifiers lead
/// (e.g. "[U1 · Pin 5 (VDD)] 引脚未连接" or "[NetA ∩ NetB] 安全间距违规") instead of raw mm coords.
std::string ExtractDiagnosticEntityLead(std::string_view aTitle, std::string_view aDetail);
std::string FormatSemanticDiagnosticTitle(std::string_view aRuleOrRawTitle, std::string_view aDetail);

std::string SerializeHotkeyCustomConfigJson(const HotkeyCustomConfig& aCfg);
bool        ParseHotkeyCustomConfigJson(std::string_view aJson, HotkeyCustomConfig& aOutCfg);

}  // namespace lixteen::workbench
