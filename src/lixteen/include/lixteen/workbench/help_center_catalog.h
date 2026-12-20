#pragma once

#include "lixteen/workbench/hotkey_keymap.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

struct HelpCenterShortcutEntry
{
    std::string id;
    std::string scope;        // "global" | "schematic" | "pcb" | "viewer3d" | "footprint" | "symbol"
    std::string scope_label;  // Chinese display label
    std::string category;
    std::string title;
    std::string description;
    std::string shortcut;
    std::string default_shortcut;
    bool        customized = false;
    std::string keywords;
};

struct HelpCenterModuleSummary
{
    std::string              id;
    std::string              badge;
    std::string              title;
    std::string              subtitle;
    std::string              summary;
    std::vector<std::string> highlights;
    std::string              demo_name;
    std::string              keywords;
};

struct HelpCenterRuntimeContext
{
    std::string        version            = "1.0.19";
    std::string        theme_mode         = "light";  // "light" | "dark" | "eyecare"
    double             font_size_pt       = 11.0;
    std::string        hotkey_profile     = "ad";
    HotkeyCustomConfig custom_hotkeys     = {};
    bool               has_active_project = false;
    std::string        active_editor      = "welcome";  // "welcome" | "schematic" | "pcb" | "3d"
    std::string        initial_section    = "quickstart";
};

/// Canonical 12-module Help Center directory (used by interactive WebView2 app and native fallback).
const std::vector<HelpCenterModuleSummary>& BuiltinHelpCenterModules();

/// Collects live, deduplicated shortcuts across all 6 scopes (resolving user overrides from HotkeyCustomConfig).
std::vector<HelpCenterShortcutEntry> CollectLiveHelpShortcuts(std::string_view          aProfile,
                                                              const HotkeyCustomConfig& aCustomHotkeys);

/// Filters shortcuts by scope ("all" or specific scope key) and multi-token search query.
std::vector<HelpCenterShortcutEntry> FilterHelpShortcuts(const std::vector<HelpCenterShortcutEntry>& aEntries,
                                                         std::string_view                            aScope,
                                                         std::string_view                            aQuery);

/// Searches help center modules by multi-token query (matches title, subtitle, summary, highlights, keywords).
std::vector<HelpCenterModuleSummary> SearchHelpCenterModules(std::string_view aQuery);

/// Builds the complete runtime JSON payload injected into share/kicad/help/index.html.
std::string BuildHelpCenterRuntimePayloadJson(const HelpCenterRuntimeContext& aCtx);

/// Resolves the offline Help Center HTML asset across installed, staging, and developer build directories.
std::filesystem::path ResolveHelpCenterHtmlPath(const std::filesystem::path& aExeOrAppDir);

}  // namespace lixteen::workbench
