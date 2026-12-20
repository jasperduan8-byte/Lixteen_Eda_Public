#pragma once

#include "lixteen/ai/ai_check_engine.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::ai
{

/// Versioned hardware review prompt pack (builtin baseline + hot-reloaded assets + user overrides).
struct ReviewPromptBundle
{
    std::string              version        = "2.1.0";
    std::string              source_label   = "builtin";  ///< builtin | bundled_assets | user_override | user_override(partial)
    std::string              active_directory;
    std::string              core_discipline;
    std::string              schematic_checklist;
    std::string              reference_audit;
    std::string              pcb_checklist;
    std::string              cross_domain_and_output;
    std::string              extra_custom_rules;
    std::vector<std::string> loaded_modules;
};

/// Registers the process-wide user prompt override root (e.g. <UserSettings>/prompts/review).
void SetUserReviewPromptOverrideRoot(const std::filesystem::path& dir);

/// Returns the registered user prompt override directory (or empty if unset).
std::filesystem::path GetUserReviewPromptOverrideRoot();

/// Probes well-known asset locations relative to the executable / working directory
/// for `assets/prompts/review` (or `share/.../prompts/review`).
std::filesystem::path ResolveBundledReviewPromptDir();

/// Returns compiled-in baseline markdown content for a named module key
/// ("manifest" | "core" | "schematic" | "reference" | "pcb" | "output_and_parity").
std::string_view BuiltinReviewPromptContent(std::string_view module_key);

/// Loads the prompt pack using priority:
/// (1) explicit user_override_dir / LIXTEEN_REVIEW_PROMPTS_DIR / registered user root
/// (2) bundled assets/prompts/review directory
/// (3) compiled-in C++ baseline.
ReviewPromptBundle LoadReviewPromptBundle(const std::filesystem::path& user_override_dir = {});

/// Seeds missing starter prompt files into user_override_dir without overwriting
/// existing user-edited files, enabling safe live iteration.
bool EnsureUserReviewPromptTemplates(
    const std::filesystem::path& user_override_dir,
    std::string*                 err_out = nullptr);

/// Returns true when natural-language user_prompt expresses an engineering design review,
/// inspection, error-finding, ERC/DRC/DFM audit, or troubleshooting intent.
bool IsHardwareReviewIntent(std::string_view user_prompt);

/// Returns true when natural-language user_prompt explicitly asks to create, draw, modify,
/// place, connect, layout, route, sync, or auto-fix schematic/PCB objects.
bool IsHardwareModificationIntent(std::string_view user_prompt);

/// Assembles scope-locked schematic / PCB / cross-domain review instructions from bundle.
std::string BuildScopedReviewPromptBlock(
    AiReviewScope             scope,
    const ReviewPromptBundle& bundle,
    bool                      copilot_mode);

}  // namespace lixteen::ai
