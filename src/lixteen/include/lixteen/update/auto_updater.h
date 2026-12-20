#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace lixteen::update
{

struct SemVer
{
    int         major = 0;
    int         minor = 0;
    int         patch = 0;
    std::string prerelease;
    bool        valid = false;
};

struct UpdateManifest
{
    std::string   version;
    std::string   url;
    std::string   sha256;
    std::uint64_t size = 0;
    std::string   notes;
    std::string   published_at;
    std::string   channel = "stable";
};

struct UpdateCheckResult
{
    bool           ok               = false;
    bool           update_available = false;
    std::string    current_version;
    std::string    resolved_manifest_url;
    UpdateManifest manifest;
    std::string    error_message;
};

struct DownloadProgress
{
    std::uint64_t downloaded_bytes    = 0;
    std::uint64_t total_bytes         = 0;
    int           percent             = 0;
    double        speed_bytes_per_sec = 0.0;
};

struct DownloadVerifyResult
{
    bool                  ok = false;
    bool                  cancelled = false;
    std::filesystem::path installer_path;
    std::string           actual_sha256;
    std::string           error_message;
};

struct UpdateInstallPlan
{
    std::filesystem::path installer_path;
    std::filesystem::path app_dir;
    std::filesystem::path relaunch_exe;
    std::filesystem::path log_path;
    std::filesystem::path reopen_project;
    std::string           expected_sha256;    ///< Optional 64-hex SHA-256 verified right before exec
    std::string           target_version;     ///< Expected version verified on disk after install
    std::uint32_t         wait_pid          = 0;
    bool                  is_installed_mode = true;
};

constexpr std::string_view kDefaultUpdateManifestUrl =
    "https://eda.lixteen.com/updates/stable/manifest.json";

/// Parses a SemVer string such as "1.0.0", "v1.2.3", or "1.2.0-rc.1".
SemVer ParseSemVer(std::string_view aText);

/// Returns <0 if a < b, 0 if equal, >0 if a > b.
int CompareSemVer(const SemVer& aA, const SemVer& aB);

/// Resolves manifest URL from explicit override, LIXTEEN_UPDATE_MANIFEST_URL env, or stable URL.
std::string ResolveUpdateManifestUrl(std::string_view aOverrideUrl = {});

/// Validates and parses update manifest JSON payload.
bool ParseUpdateManifestJson(std::string_view aJsonText,
                             UpdateManifest&  aOutManifest,
                             std::string*     aOutError = nullptr);

/// Computes lowercase hex SHA-256 digest of a file using Win32 BCrypt.
std::string ComputeFileSha256Hex(const std::filesystem::path& aFilePath,
                                 std::string*                 aOutError = nullptr);

/// Queries remote update manifest synchronously via WinHTTP.
UpdateCheckResult CheckForUpdates(std::string_view aCurrentVersion,
                                  std::string_view aManifestUrlOverride = {},
                                  int              aTimeoutMs           = 8000);

/// Resolves the final verified installer path inside aCacheDir for aManifest.
std::filesystem::path ResolveCachedInstallerPath(const UpdateManifest&        aManifest,
                                                 const std::filesystem::path& aCacheDir);

/// Downloads installer (with .part resume & cancellation) and verifies size + SHA-256.
DownloadVerifyResult DownloadAndVerifyInstaller(
    const UpdateManifest&                         aManifest,
    const std::filesystem::path&                  aCacheDir,
    const std::function<void(const DownloadProgress&)>& aOnProgress = {},
    const std::atomic<bool>*                      aCancelFlag = nullptr);

/// Builds the detached Windows PowerShell 5.1 bootstrapper script for silent update + relaunch.
std::string BuildUpdateBootstrapPowerShellScript(const UpdateInstallPlan& aPlan);

/// Writes bootstrapper script into cacheDir and launches it detached so the app can exit cleanly.
bool LaunchSeamlessUpdateAndRestart(const UpdateInstallPlan&     aPlan,
                                    const std::filesystem::path& aScriptDir,
                                    std::string*                 aOutError = nullptr);

} // namespace lixteen::update
