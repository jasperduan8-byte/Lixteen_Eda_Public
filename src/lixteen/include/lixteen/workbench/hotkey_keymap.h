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

std::string SerializeHotkeyCustomConfigJson(const HotkeyCustomConfig& aCfg);
bool        ParseHotkeyCustomConfigJson(std::string_view aJson, HotkeyCustomConfig& aOutCfg);

}  // namespace lixteen::workbench
