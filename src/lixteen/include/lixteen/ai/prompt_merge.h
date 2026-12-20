#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::ai
{

/// Outcome of a line-level three-way merge between official baseline (`base`),
/// user-edited file (`local`), and updated official template (`incoming`).
enum class MergeOutcome
{
    AlreadySynced = 0,  ///< local == incoming
    FastForward,        ///< local == base, incoming changed -> cleanly adopt incoming
    KeptLocal,          ///< incoming == base, local changed -> keep user edits untouched
    AutoMerged,         ///< both sides edited non-overlapping lines -> merged cleanly
    Conflict,           ///< both sides edited overlapping lines -> user decision required
};

struct MergeConflictHunk
{
    int         base_start_line = 0;  ///< 1-based line number in base
    std::string base_text;
    std::string local_text;
    std::string incoming_text;
};

struct ThreeWayMergeResult
{
    MergeOutcome                   outcome        = MergeOutcome::AlreadySynced;
    int                            local_hunks    = 0;
    int                            incoming_hunks = 0;
    int                            conflict_count = 0;
    std::string                    merged_text;          ///< Clean merged text, or Git-style conflict text if Conflict
    std::string                    smart_combined_text;  ///< Conflict-free best-effort union (keeps local + appends net-new incoming lines)
    std::vector<MergeConflictHunk> conflicts;
};

/// Normalizes CRLF/CR line endings to LF and strips UTF-8 BOM.
std::string NormalizePromptText(std::string_view raw);

/// Performs an exact LCS-based 3-way line merge. Never silently drops user lines.
ThreeWayMergeResult ThreeWayMergeText(
    std::string_view base,
    std::string_view local,
    std::string_view incoming);

/// Identifies which prompt library suite is being managed in the Prompt Studio.
enum class PromptSuiteKind
{
    Review = 0,
    Mcp    = 1,
};

enum class PromptFileStatus
{
    OfficialSynced = 0,  ///< Identical to current official version
    Customized,          ///< User customized; no pending official conflict
    AutoMerged,          ///< Official update was cleanly 3-way merged with user edits on this sync
    PendingConflict,     ///< Official update conflicts on same lines; user's file preserved untouched
    UserAdded,           ///< Extra user-created custom .md module
};

struct PromptFileEntry
{
    std::string           rel_path;         ///< Forward-slash relative path, e.g. "20_pcb_checklist.md"
    std::string           display_title;    ///< Friendly Chinese display title
    std::filesystem::path user_file_path;   ///< Absolute path inside user override dir
    std::string           official_content; ///< Current official template (bundled assets or builtin)
    std::string           base_content;     ///< Last synced official baseline from `.base/`
    std::string           local_content;    ///< Active file text on disk
    PromptFileStatus      status       = PromptFileStatus::OfficialSynced;
    bool                  is_canonical = true;
    ThreeWayMergeResult   merge_result;
};

struct PromptSyncSummary
{
    int seeded_count       = 0;
    int fast_forward_count = 0;
    int auto_merged_count  = 0;
    int kept_local_count   = 0;
    int conflict_count     = 0;
    int user_added_count   = 0;
};

/// Resolves the official template content for a canonical relative path in the given suite
/// (preferring bundled `assets/prompts/...` over compiled-in baseline).
std::string LoadOfficialPromptContent(PromptSuiteKind suite, std::string_view rel_path);

/// Synchronizes `user_dir` against the current official templates using `.base/` 3-way diff merge:
/// - Seeds missing canonical files + `.base/` snapshots
/// - Auto fast-forwards untouched files when the software ships newer prompts
/// - Auto 3-way merges non-conflicting user & official edits
/// - NEVER overwrites conflicting user files (leaves local intact and marks PendingConflict)
/// - Populates `out_entries` with all canonical + user-added `.md` modules for the Prompt Studio.
bool SyncAndListPromptSuite(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::vector<PromptFileEntry>& out_entries,
    PromptSyncSummary*           out_summary = nullptr,
    std::string*                 err_out     = nullptr);

/// Saves edited Markdown content into `user_dir/<rel_path>`. When `update_base_to_official` is true
/// (e.g., after resolving a merge conflict), updates `user_dir/.base/<rel_path>` to current official content.
bool SavePromptFileContent(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             rel_path,
    std::string_view             new_content,
    bool                         update_base_to_official = false,
    std::string*                 err_out                 = nullptr);

/// Restores a canonical file back to the current official template and updates `.base/`.
bool RestorePromptFileToOfficial(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             rel_path,
    std::string*                 err_out = nullptr);

/// Creates a new custom `.md` extension module inside the suite (`<name>.md` for Review,
/// `skill/references/<name>.md` for MCP) so it is automatically loaded on the next run.
bool CreateCustomPromptModule(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             filename_hint,
    std::string_view             initial_content,
    std::string*                 out_rel_path = nullptr,
    std::string*                 err_out      = nullptr);

}  // namespace lixteen::ai
