#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workspace
{

enum class ServerKind
{
    GitHttp = 0,
    GitSsh,
    SmbShare,
    HttpService,
};

enum class RepoPurpose
{
    Project = 0,
    Library,
};

std::string ServerKindToString(ServerKind kind);
std::string ServerKindDisplayZh(ServerKind kind);
ServerKind  ParseServerKind(std::string_view text);

std::string RepoPurposeToString(RepoPurpose purpose);
RepoPurpose ParseRepoPurpose(std::string_view text);

struct TrustedServerEntry
{
    std::string id;
    std::string name;
    ServerKind  kind                 = ServerKind::GitHttp;
    std::string url_or_path;
    std::string username;
    std::string ssh_key_path;
    bool        ssh_strict_host_key  = true;
    bool        allow_projects       = true;
    bool        allow_libraries      = true;
    bool        allow_ai_read        = true;
    bool        enabled              = true;
    std::string updated_at_utc;
    std::string last_error;
};

struct ManagedGitRepoEntry
{
    std::string id;
    std::string server_id;
    std::string name;
    RepoPurpose purpose              = RepoPurpose::Project;
    std::string remote_url;
    std::string branch;
    std::string local_dir;
    bool        allow_ai_read        = true;
    bool        lib_mount_enabled    = true;
    std::string lib_namespace;
    std::string last_sync_utc;
    std::string last_commit;
    std::string last_branch;
    std::string last_status_summary;
};

struct TrustedSourcesConfig
{
    std::vector<TrustedServerEntry>  servers;
    std::vector<ManagedGitRepoEntry> repos;
    std::filesystem::path            cache_root_override;
};

struct GitCommandResult
{
    bool                     ok        = false;
    int                      exit_code = -1;
    std::string              stdout_text;
    std::string              stderr_text;
    std::string              error_message;
    std::string              current_branch;
    std::string              head_commit;
    std::string              head_subject;
    std::string              remote_origin_url;
    std::vector<std::string>           changed_files;
    std::vector<std::filesystem::path> discovered_projects;
};

struct LibraryInventoryScan
{
    std::vector<std::filesystem::path> symbol_libs;
    std::vector<std::filesystem::path> footprint_dirs;
    std::vector<std::filesystem::path> model3d_dirs;
    std::vector<std::filesystem::path> catalog_files;
};

// ---- Config & runtime allowlist snapshot ------------------------------------------------------

std::filesystem::path DefaultTrustedSourcesConfigPath();
void SetTrustedSourcesConfigPathOverride(const std::filesystem::path& path);

std::filesystem::path DefaultServerCacheRoot(const TrustedSourcesConfig* cfg = nullptr);
std::filesystem::path ResolveManagedRepoCacheDir(
    const TrustedSourcesConfig& cfg,
    RepoPurpose                 purpose,
    std::string_view            name_or_url,
    std::string_view            preferred_id = {});

bool LoadTrustedSourcesConfig(TrustedSourcesConfig& out_cfg, std::string* err_out = nullptr);
bool SaveTrustedSourcesConfig(const TrustedSourcesConfig& cfg, std::string* err_out = nullptr);

void                 ApplyTrustedSourcesPolicySnapshot(const TrustedSourcesConfig& cfg);
TrustedSourcesConfig GetActiveTrustedSourcesSnapshot();

// ---- Win32 Credential Manager (PAT / Password storage — never written to JSON/Git) ------------

void SetServerCredentialPrefixOverrideForTest(const std::wstring& prefix);
bool StoreServerCredential(
    std::string_view server_id,
    std::string_view username,
    std::string_view secret_token,
    std::string*     err_out = nullptr);
bool LoadServerCredential(
    std::string_view server_id,
    std::string*     out_username,
    std::string*     out_secret,
    std::string*     err_out = nullptr);
bool HasServerCredential(std::string_view server_id);
bool DeleteServerCredential(std::string_view server_id, std::string* err_out = nullptr);

// ---- Security validation & SSRF / UNC / Arg-Injection allowlist -------------------------------

bool IsNetworkOrUncPathSpec(std::string_view path_utf8);
bool ValidateGitRemoteSpec(std::string_view spec, std::string* err_out = nullptr);
bool ValidateSshKeyPath(std::string_view path_utf8, std::string* err_out = nullptr);

std::string MakeStableEntryId(std::string_view prefix, std::string_view seed);

const TrustedServerEntry* FindMatchingServerForRemote(
    const TrustedSourcesConfig& cfg,
    std::string_view            remote_url_or_path);

bool IsGitRemoteTrustedByConfig(
    const TrustedSourcesConfig& cfg,
    std::string_view            remote_url_or_path,
    std::string*                matched_server_id = nullptr);

bool IsHttpUrlAllowedByTrustedServers(
    const TrustedSourcesConfig& cfg,
    std::string_view            url,
    bool                        require_ai_read   = true,
    std::string*                matched_server_id = nullptr);

bool IsLocalOrSmbPathAllowedByTrustedSources(
    const TrustedSourcesConfig& cfg,
    std::string_view            path_utf8,
    bool                        require_ai_read = true);

bool IsHttpUrlInActiveTrustedPolicy(std::string_view url, bool require_ai_read = true);
bool IsHttpConnectedIpAllowedForTrustedUrl(std::string_view url, std::string_view connected_ip);
bool IsPathInActiveTrustedPolicy(std::string_view path_utf8, bool require_ai_read = true);
std::vector<std::string> ListAiReadableTrustedRoots();

// ---- Git & SMB workspace operations -----------------------------------------------------------

bool DetectGitExecutable(std::filesystem::path& out_git_exe, std::string* out_version = nullptr);

GitCommandResult TestServerConnection(
    const TrustedServerEntry& server,
    int                         timeout_ms = 15000);

GitCommandResult CloneOrPullManagedRepo(
    const TrustedSourcesConfig& cfg,
    ManagedGitRepoEntry&        in_out_repo,
    int                         timeout_ms = 120000);

GitCommandResult InspectGitWorkingTree(
    const std::filesystem::path& repo_dir,
    int                          timeout_ms = 15000);

GitCommandResult CommitAndPushManagedRepo(
    const TrustedSourcesConfig& cfg,
    ManagedGitRepoEntry&        in_out_repo,
    std::string_view            commit_message,
    bool                        create_kicad_gitignore_if_missing = true,
    int                         timeout_ms                        = 120000);

std::vector<std::filesystem::path> DiscoverProjectsInDirectory(
    const std::filesystem::path& root_dir,
    std::size_t                  max_results = 64);

LibraryInventoryScan ScanSyncedLibraryDirectory(const std::filesystem::path& root_dir);

std::string SuggestTeamLibraryNickname(
    const ManagedGitRepoEntry&   repo,
    const std::filesystem::path& lib_item_path,
    bool                         is_symbol);

}  // namespace lixteen::workspace
