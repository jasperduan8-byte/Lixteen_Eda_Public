#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{

/// Single modular engineering reference playbook synced alongside SKILL.md.
struct McpReferenceDoc
{
    std::string rel_path;  ///< e.g. "skill/references/10_schematic_design_standards.md"
    std::string filename;  ///< e.g. "10_schematic_design_standards.md"
    std::string content;
    std::string source;    ///< "user" | "bundled" | "builtin"
};

/// Hot-reloadable MCP rules & skill bundle synced to Antigravity (agy) and Codex CLI.
struct McpPromptBundle
{
    std::string                  version      = "1.0.0";
    std::string                  source_label = "builtin";  ///< builtin | bundled_assets | user_override | user_override(partial)
    std::string                  active_directory;
    std::string                  agy_agents_md;             ///< Composed from rules.agy[]
    std::string                  codex_agents_block_body;   ///< Composed from rules.codex[] (without BEGIN/END markers)
    std::string                  skill_md;                  ///< Loaded from skill.entry
    std::vector<McpReferenceDoc> skill_references;          ///< Loaded from skill.references[] + extra *.md in skill/references/
    std::vector<std::string>     loaded_modules;            ///< Diagnostic trace: "<rel_path> (user|bundled|builtin)"
};

/// Registers the process-wide user MCP prompt override root (e.g. <UserSettings>/prompts/mcp).
void SetUserMcpPromptOverrideRoot(const std::filesystem::path& dir);

/// Returns the registered user MCP prompt override directory (or empty if unset).
std::filesystem::path GetUserMcpPromptOverrideRoot();

/// Probes executable-relative and CWD-relative asset directories for `assets/prompts/mcp`
/// (or `share/.../prompts/mcp`).
std::filesystem::path ResolveBundledMcpPromptDir();

/// Returns compiled-in baseline template content for a canonical relative path inside `assets/prompts/mcp/`,
/// e.g. "manifest.json", "rules/00_core_control_rules.md", "skill/SKILL.md", etc.
std::string_view BuiltinMcpPromptContent(std::string_view rel_path);

/// Loads and composes the MCP rules & skill bundle using priority:
/// (1) explicit user_override_dir / LIXTEEN_MCP_PROMPTS_DIR / registered user root
/// (2) bundled assets/prompts/mcp directory
/// (3) compiled-in C++ baseline.
McpPromptBundle LoadMcpPromptBundle(const std::filesystem::path& user_override_dir = {});

/// Seeds missing starter MCP prompt files into user_override_dir without overwriting
/// existing user-edited files, enabling live iteration without recompilation.
bool EnsureUserMcpPromptTemplates(
    const std::filesystem::path& user_override_dir,
    std::string*                 err_out = nullptr);

}  // namespace lixteen::agent
