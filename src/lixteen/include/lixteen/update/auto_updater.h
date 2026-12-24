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
    int           hotfix_rev = 0;
    std::string   build_id;
    std::string   url;
    std::string   sha256;
    std::uint64_t size = 0;
    std::string   notes;
    std::string   hotfix_notes;
    std::string   published_at;
    std::string   channel = "stable";
    std::string   patch_url;
    bool          require_authenticode = false;
    std::string   publisher_thumbprint;
    std::string   manifest_signature;  ///< ECDSA P-256 / SHA-256, 64-byte IEEE P1363 signature as hex
};

struct UpdateCheckResult
{
    bool           ok                 = false;
    bool           update_available   = false;
    bool           is_hotfix          = false;
    std::string    current_version;
    int            current_hotfix_rev = 0;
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
    bool                  signature_checked  = false;
    bool                  signature_verified = false;
    std::string           signature_status;
};

struct AuthenticodeVerifyResult
{
    bool        signature_valid     = false;
    bool        thumbprint_matched  = false;
    long        win_verify_trust_hr = 0;
    std::string signer_subject;
    std::string signer_thumbprint_hex;
    std::string status_message;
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
    int                   target_hotfix_rev = 0; ///< Expected same-version hotfix rev verified after install
    std::uint32_t         wait_pid          = 0;
    bool                  is_installed_mode = true;
};

constexpr std::string_view kDefaultUpdateManifestUrl =
    "https://eda.lixteen.com/updates/stable/manifest.json";

/// Parses a SemVer string such as "1.0.0", "v1.2.3", or "1.2.0-rc.1".
SemVer ParseSemVer(std::string_view aText);

/// Returns <0 if a < b, 0 if equal, >0 if a > b.
int CompareSemVer(const SemVer& aA, const SemVer& aB);

/// Formats canonical release key used for skip-list persistence ("1.0.22" or "1.0.22+r1").
std::string FormatUpdateReleaseKey(std::string_view aVersion, int aHotfixRev = 0);

/// Returns true when remote (version, hotfix_rev) is newer than current (version, hotfix_rev).
/// Sets *aOutIsHotfix to true iff SemVer matches and remote hotfix_rev > current hotfix_rev.
bool IsRemoteUpdateNewer(std::string_view aCurrentVersion,
                         int              aCurrentHotfixRev,
                         std::string_view aRemoteVersion,
                         int              aRemoteHotfixRev,
                         bool*            aOutIsHotfix = nullptr);

/// Reads installed hotfix_rev from <aAppDir>/BUILD_MANIFEST.json if its version matches aExpectedVersion.
int ReadInstalledHotfixRev(const std::filesystem::path& aAppDir,
                           std::string_view             aExpectedVersion);

/// Detects hotfix_rev of the currently running executable's installation directory.
int DetectCurrentProcessHotfixRev(std::string_view aExpectedVersion);

/// Resolves manifest URL from explicit override, LIXTEEN_UPDATE_MANIFEST_URL env, or stable URL.
std::string ResolveUpdateManifestUrl(std::string_view aOverrideUrl = {});

/// Enforces strict HTTPS + official Lixteen domain allowlist (`eda.lixteen.com`, `dl.lixteen.com`,
/// `cdn.lixteen.com`, `api.lixteen.com`, `lixteen.com`), with optional loopback / test-host override.
bool IsAllowedUpdateUrl(std::string_view aUrl,
                        bool             aAllowLoopbackForTesting = true,
                        std::string*     aOutReason               = nullptr);

/// Optional unit-test override allowing an additional HTTPS test host (pass "" to clear).
void SetAllowedUpdateTestHostOverride(std::string_view aHost);

/// Verifies PE Authenticode signature via Win32 WinVerifyTrust (+ optional SHA-1/SHA-256 thumbprint).
AuthenticodeVerifyResult VerifyPeAuthenticodeSignature(
    const std::filesystem::path& aPePath,
    std::string_view             aExpectedThumbprintHex = {});

/// Validates and parses update manifest JSON payload.
bool ParseUpdateManifestJson(std::string_view aJsonText,
                             UpdateManifest&  aOutManifest,
                             std::string*     aOutError = nullptr);

/// Authenticates all fields used for display, download and installation with the embedded key.
bool VerifyUpdateManifestSignature(const UpdateManifest& aManifest);

/// Computes lowercase hex SHA-256 digest of a file using Win32 BCrypt.
std::string ComputeFileSha256Hex(const std::filesystem::path& aFilePath,
                                 std::string*                 aOutError = nullptr);

/// Queries remote update manifest synchronously via WinHTTP.
UpdateCheckResult CheckForUpdates(std::string_view aCurrentVersion,
                                  std::string_view aManifestUrlOverride = {},
                                  int              aTimeoutMs           = 8000,
                                  int              aCurrentHotfixRev    = 0);

/// Resolves the final verified installer path inside aCacheDir for aManifest.
std::filesystem::path ResolveCachedInstallerPath(const UpdateManifest&        aManifest,
                                                 const std::filesystem::path& aCacheDir);

/// Authenticates the manifest again before network or cache access, verifies size + SHA-256,
/// and additionally checks Authenticode when requested by the signed release.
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
