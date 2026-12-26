#include "ai/ai_cli_internal.h"
#include "lixteen/update/auto_updater.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace lixteen::ai
{
using namespace lixteen::ai::detail;
using namespace lixteen::ai::cli_detail;

// ============================================================================
// OpenAI Codex CLI Discovery, Auth, One-Click Installer & Headless JSONL Runner
// ============================================================================

namespace
{

std::filesystem::path ResolveCodexHomeDir()
{
#ifdef _WIN32
    if (const std::string ch = TrimCliCopy(GetEnvVarUtf8Local(L"CODEX_HOME")); !ch.empty())
    {
        return std::filesystem::path(Utf8ToWide(ch));
    }
    if (const std::string up = TrimCliCopy(GetEnvVarUtf8Local(L"USERPROFILE")); !up.empty())
    {
        return std::filesystem::path(Utf8ToWide(up)) / L".codex";
    }
    return {};
#else
    if (const std::string ch = TrimCliCopy(GetEnvVarUtf8Posix("CODEX_HOME")); !ch.empty())
    {
        return ExpandPosixUserPath(ch);
    }
    if (const std::filesystem::path home = ResolvePosixHomeDir(); !home.empty())
    {
        return home / ".codex";
    }
    return {};
#endif
}

#ifdef _WIN32
std::filesystem::path ResolveCodexTargetDir(const std::filesystem::path& overrideDir)
{
    if (!overrideDir.empty())
    {
        return overrideDir;
    }
    const std::string localApp = GetEnvVarUtf8Local(L"LOCALAPPDATA");
    if (localApp.empty())
    {
        return {};
    }
    return std::filesystem::path(Utf8ToWide(localApp)) / L"OpenAI" / L"Codex" / L"current";
}

std::filesystem::path ResolveCodexStagingDir(const std::filesystem::path& overrideDir)
{
    if (!overrideDir.empty())
    {
        return overrideDir;
    }
    const std::string localApp = GetEnvVarUtf8Local(L"LOCALAPPDATA");
    if (localApp.empty())
    {
        return std::filesystem::temp_directory_path() / L"codex_staging";
    }
    return std::filesystem::path(Utf8ToWide(localApp)) / L"OpenAI" / L"Codex" / L"staging";
}

std::filesystem::path FindCodexExeInRoot(const std::filesystem::path& rootDir)
{
    std::error_code ec;
    if (rootDir.empty() || !std::filesystem::exists(rootDir, ec))
    {
        return {};
    }
    for (const auto& cand : {
             rootDir / L"bin" / L"codex.exe",
             rootDir / L"codex.exe",
             rootDir / L"codex-x86_64-pc-windows-msvc.exe",
             rootDir / L"codex-aarch64-pc-windows-msvc.exe",
         })
    {
        if (std::filesystem::exists(cand, ec) && !std::filesystem::is_directory(cand, ec))
        {
            return cand;
        }
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(rootDir, ec))
    {
        if (ec)
        {
            break;
        }
        if (entry.is_regular_file(ec))
        {
            const std::string fn = ToLowerAscii(WideToUtf8(entry.path().filename().wstring()));
            if (fn == "codex.exe" ||
                fn == "codex-x86_64-pc-windows-msvc.exe" ||
                fn == "codex-aarch64-pc-windows-msvc.exe")
            {
                return entry.path();
            }
        }
    }
    return {};
}

void ClearZoneIdentifiersInDir(const std::filesystem::path& dir)
{
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec))
    {
        if (ec)
        {
            break;
        }
        if (entry.is_regular_file(ec))
        {
            const std::string ext = ToLowerAscii(WideToUtf8(entry.path().extension().wstring()));
            if (ext == ".exe" || ext == ".dll")
            {
                const std::wstring ads = entry.path().wstring() + L":Zone.Identifier";
                DeleteFileW(ads.c_str());
            }
        }
    }
}
#endif

struct CodexCliCapabilities
{
    bool        probed             = false;
    bool        has_json           = true;
    bool        has_skip_git_check = true;
    bool        has_bypass_sandbox = true;
    bool        has_full_auto      = true;
    bool        has_model          = true;
    bool        has_config         = true;
    bool        has_resume         = true;
};

CodexCliCapabilities ProbeCodexCliCapabilities(std::string_view cli_path_utf8)
{
    CodexCliCapabilities caps;
    std::error_code      ec;
    const std::filesystem::path cliP = PathFromUtf8(cli_path_utf8);
    std::string cacheKey(cli_path_utf8);
    if (std::filesystem::exists(cliP, ec))
    {
        const auto mtime = std::filesystem::last_write_time(cliP, ec);
        cacheKey += "|" + std::to_string(static_cast<long long>(
                              std::chrono::duration_cast<std::chrono::nanoseconds>(mtime.time_since_epoch()).count()));
    }

    static std::mutex s_codexCapMutex;
    static std::unordered_map<std::string, CodexCliCapabilities> s_codexCapCache;
    {
        std::lock_guard<std::mutex> lock(s_codexCapMutex);
        if (const auto it = s_codexCapCache.find(cacheKey); it != s_codexCapCache.end())
        {
            return it->second;
        }
    }

    const auto helpRun = RunCliProcessUtf8(
        cli_path_utf8, {"exec", "--help"}, {}, {}, false, 8000, nullptr, {}, {"OPENAI_API_KEY"});
    const std::string helpLower = ToLowerAscii(helpRun.stdout_text + "\n" + helpRun.stderr_text);
    if (helpRun.launched && helpRun.exit_code == 0 && !helpLower.empty())
    {
        caps.probed             = true;
        caps.has_json           = (helpLower.find("--json") != std::string::npos);
        caps.has_skip_git_check = (helpLower.find("--skip-git-repo-check") != std::string::npos);
        caps.has_bypass_sandbox =
            (helpLower.find("--dangerously-bypass-approvals-and-sandbox") != std::string::npos);
        caps.has_full_auto      = (helpLower.find("--full-auto") != std::string::npos);
        caps.has_model          = (helpLower.find("--model") != std::string::npos ||
                          helpLower.find("-m,") != std::string::npos ||
                          helpLower.find("-m ") != std::string::npos);
        caps.has_config         = (helpLower.find("--config") != std::string::npos ||
                           helpLower.find("-c,") != std::string::npos ||
                           helpLower.find("-c ") != std::string::npos);
        caps.has_resume         = (helpLower.find("resume") != std::string::npos);
    }

    {
        std::lock_guard<std::mutex> lock(s_codexCapMutex);
        s_codexCapCache[cacheKey] = caps;
    }
    return caps;
}

}  // namespace

std::string FindCodexCliExePath(std::string_view custom_override)
{
#ifdef _WIN32
    std::error_code ec;
    auto tryPath = [&](const std::filesystem::path& p) -> std::string {
        if (!p.empty() && std::filesystem::exists(p, ec) && !std::filesystem::is_directory(p, ec))
        {
            return WideToUtf8(p.wstring());
        }
        return {};
    };

    const std::string ov = TrimCliCopy(custom_override);
    if (!ov.empty())
    {
        if (const std::string hit = tryPath(std::filesystem::path(Utf8ToWide(ov))); !hit.empty())
        {
            return hit;
        }
    }

    if (const std::string envCli = TrimCliCopy(GetEnvVarUtf8Local(L"LIXTEEN_CODEX_CLI_EXE")); !envCli.empty())
    {
        if (const std::string hit = tryPath(std::filesystem::path(Utf8ToWide(envCli))); !hit.empty())
        {
            return hit;
        }
    }

    std::vector<std::filesystem::path> candidates;
    const std::string localApp = GetEnvVarUtf8Local(L"LOCALAPPDATA");
    if (!localApp.empty())
    {
        const std::filesystem::path la(Utf8ToWide(localApp));
        candidates.push_back(la / L"OpenAI" / L"Codex" / L"current" / L"bin" / L"codex.exe");
        candidates.push_back(la / L"OpenAI" / L"Codex" / L"current" / L"codex.exe");
        candidates.push_back(la / L"OpenAI" / L"Codex" / L"bin" / L"codex.exe");
        candidates.push_back(la / L"Programs" / L"OpenAI" / L"Codex" / L"bin" / L"codex.exe");
        candidates.push_back(la / L"Programs" / L"OpenAI" / L"Codex" / L"codex.exe");
        candidates.push_back(la / L"Microsoft" / L"WinGet" / L"Links" / L"codex.exe");
    }
    const std::filesystem::path codexHome = ResolveCodexHomeDir();
    if (!codexHome.empty())
    {
        candidates.push_back(codexHome / L"packages" / L"standalone" / L"current" / L"bin" / L"codex.exe");
        candidates.push_back(codexHome / L"packages" / L"standalone" / L"current" / L"codex.exe");
    }
    const std::string userProf = GetEnvVarUtf8Local(L"USERPROFILE");
    if (!userProf.empty())
    {
        const std::filesystem::path up(Utf8ToWide(userProf));
        candidates.push_back(up / L".local" / L"bin" / L"codex.exe");
        candidates.push_back(up / L"scoop" / L"shims" / L"codex.exe");
        candidates.push_back(up / L"scoop" / L"shims" / L"codex.cmd");
        candidates.push_back(up / L".bun" / L"bin" / L"codex.exe");
        candidates.push_back(up / L".bun" / L"bin" / L"codex.cmd");
    }
    const std::string appData = GetEnvVarUtf8Local(L"APPDATA");
    if (!appData.empty())
    {
        const std::filesystem::path ad(Utf8ToWide(appData));
        candidates.push_back(ad / L"npm" / L"codex.cmd");
        candidates.push_back(ad / L"npm" / L"codex.exe");
    }

    for (const auto& cand : candidates)
    {
        if (const std::string hit = tryPath(cand); !hit.empty())
        {
            return hit;
        }
    }

    for (const wchar_t* binName : {L"codex.exe", L"codex.cmd"})
    {
        wchar_t foundBuf[MAX_PATH * 2]{};
        const DWORD len = SearchPathW(nullptr, binName, nullptr, static_cast<DWORD>(std::size(foundBuf)), foundBuf, nullptr);
        if (len > 0 && len < std::size(foundBuf))
        {
            if (const std::string hit = tryPath(std::filesystem::path(foundBuf)); !hit.empty())
            {
                return hit;
            }
        }
    }
#else
    auto tryPath = [&](const std::filesystem::path& p) -> std::string {
        if (IsExistingExecutableFilePosix(p))
        {
            return PathToUtf8(p);
        }
        return {};
    };

    const std::string ov = TrimCliCopy(custom_override);
    if (!ov.empty())
    {
        if (const std::string hit = tryPath(ExpandPosixUserPath(ov)); !hit.empty())
        {
            return hit;
        }
    }
    if (const std::string envCli = TrimCliCopy(GetEnvVarUtf8Posix("LIXTEEN_CODEX_CLI_EXE")); !envCli.empty())
    {
        if (const std::string hit = tryPath(ExpandPosixUserPath(envCli)); !hit.empty())
        {
            return hit;
        }
    }

    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path        codexHome = ResolveCodexHomeDir();
    if (!codexHome.empty())
    {
        candidates.push_back(codexHome / "packages" / "standalone" / "current" / "bin" / "codex");
        candidates.push_back(codexHome / "packages" / "standalone" / "current" / "codex");
    }
    candidates.push_back("/opt/homebrew/bin/codex");
    candidates.push_back("/usr/local/bin/codex");
    const std::filesystem::path home = ResolvePosixHomeDir();
    if (!home.empty())
    {
        candidates.push_back(home / ".local" / "bin" / "codex");
        candidates.push_back(home / ".npm-global" / "bin" / "codex");
        candidates.push_back(home / ".bun" / "bin" / "codex");
        candidates.push_back(home / ".cargo" / "bin" / "codex");
        candidates.push_back(home / "bin" / "codex");
    }
    for (const auto& cand : candidates)
    {
        if (const std::string hit = tryPath(cand); !hit.empty())
        {
            return hit;
        }
    }
    if (const std::string onPath = FindExecutableOnPosixPath("codex"); !onPath.empty())
    {
        return onPath;
    }
#endif
    return {};
}

CodexCliAuthStatus CheckCodexCliAuthStatus(
    std::string_view custom_override,
    int timeout_ms)
{
    CodexCliAuthStatus st;
    st.cli_path = FindCodexCliExePath(custom_override);
    if (st.cli_path.empty())
    {
        st.cli_installed = false;
#ifdef _WIN32
        st.error_message = "未安装 OpenAI Codex CLI (codex.exe)。";
#else
        st.error_message = "未安装 OpenAI Codex CLI (codex)。";
#endif
        return st;
    }
    st.cli_installed = true;

    const auto run = RunCliProcessUtf8(
        st.cli_path, {"login", "status"}, {}, {}, false, timeout_ms, nullptr, {}, {"OPENAI_API_KEY"});
    const std::string combined = TrimCliCopy(
        run.stdout_text + (run.stderr_text.empty() ? "" : ("\n" + run.stderr_text)));
    st.raw_status = combined;
    if (!run.launched)
    {
        st.error_message = run.error_message;
        return st;
    }
    if (run.timed_out)
    {
        st.error_message = "检测 Codex 登录状态超时。";
        return st;
    }

    const std::string trimmedOut = TrimCliCopy(run.stdout_text);
    if (!trimmedOut.empty() && trimmedOut.front() == '{')
    {
        const auto j = nlohmann::json::parse(trimmedOut.begin(), trimmedOut.end(), nullptr, false);
        if (j.is_object())
        {
            st.authenticated = j.value("authenticated", j.value("logged_in", false));
            st.account_label = j.value("email", j.value("account", ""));
            st.tier_label    = j.value("plan", j.value("tier", ""));
            if (!st.authenticated && st.error_message.empty())
            {
                st.error_message = j.value("message", "尚未登录 Codex 账号。");
            }
            return st;
        }
    }

    const std::string low = ToLowerAscii(combined);
    const bool negativeHit =
        low.find("not logged in") != std::string::npos ||
        low.find("unauthenticated") != std::string::npos ||
        low.find("not authenticated") != std::string::npos ||
        low.find("not signed in") != std::string::npos ||
        low.find("logged out") != std::string::npos ||
        low.find("login required") != std::string::npos ||
        low.find("please log in") != std::string::npos ||
        low.find("expired") != std::string::npos ||
        combined.find("未登录") != std::string::npos;

    const std::size_t atPos = combined.find('@');
    if (atPos != std::string::npos)
    {
        std::size_t left = atPos;
        while (left > 0 && !std::isspace(static_cast<unsigned char>(combined[left - 1])) &&
               combined[left - 1] != ':' && combined[left - 1] != '(' && combined[left - 1] != '<')
        {
            --left;
        }
        std::size_t right = atPos + 1;
        while (right < combined.size() && !std::isspace(static_cast<unsigned char>(combined[right])) &&
               combined[right] != ')' && combined[right] != '>' && combined[right] != ',')
        {
            ++right;
        }
        if (right > atPos + 1 && left < atPos)
        {
            st.account_label = combined.substr(left, right - left);
        }
    }

    if (low.find("enterprise") != std::string::npos) st.tier_label = "Enterprise";
    else if (low.find("team") != std::string::npos) st.tier_label = "Team";
    else if (low.find("pro") != std::string::npos) st.tier_label = "Pro";
    else if (low.find("plus") != std::string::npos) st.tier_label = "Plus";
    else if (low.find("chatgpt") != std::string::npos) st.tier_label = "ChatGPT";

    const bool positiveHit =
        !negativeHit &&
        run.exit_code == 0 &&
        (low.find("logged in") != std::string::npos ||
         low.find("authenticated") != std::string::npos ||
         low.find("signed in") != std::string::npos ||
         low.find("chatgpt") != std::string::npos ||
         !st.account_label.empty());

    // Fallback: older codex binaries without `login status` write ~/.codex/auth.json
    if (!positiveHit && !negativeHit && run.exit_code != 0 &&
        (low.find("unrecognized") != std::string::npos || low.find("unknown") != std::string::npos))
    {
        std::error_code ec;
        const std::filesystem::path authJson = ResolveCodexHomeDir() / "auth.json";
        if (std::filesystem::exists(authJson, ec) && std::filesystem::file_size(authJson, ec) > 20)
        {
            st.authenticated = true;
            st.account_label = "ChatGPT Auth Cache";
            return st;
        }
    }

    st.authenticated = positiveHit;
    if (st.authenticated && st.account_label.empty())
    {
        st.account_label = !st.tier_label.empty() ? (st.tier_label + " 账号") : "ChatGPT 账号";
    }
    if (!st.authenticated)
    {
        st.error_message = !combined.empty() ? combined : "Codex CLI 尚未登录 ChatGPT 账号。";
    }
    return st;
}

bool RunCodexCliInteractiveLogin(
    std::string_view cli_path_override,
    std::string* out_status,
    std::string* out_error,
    int timeout_ms)
{
    return RunCliInteractiveLoginCommon(
        cli_path_override,
        "未检测到 Codex CLI (codex)，请先点击「一键安装 Codex CLI」。",
        "未检测到有效 Codex 登录态，请在打开的终端或浏览器中完成 ChatGPT 账号授权。",
        {"OPENAI_API_KEY"},
        FindCodexCliExePath,
        CheckCodexCliAuthStatus,
        out_status,
        out_error,
        timeout_ms);
}

bool LogoutCodexCli(
    std::string_view cli_path_override,
    std::string* out_error,
    int timeout_ms)
{
    const std::string cliPath = FindCodexCliExePath(cli_path_override);
    if (cliPath.empty())
    {
        if (out_error) *out_error = "未检测到 Codex CLI (codex)。";
        return false;
    }
    const auto run = RunCliProcessUtf8(
        cliPath, {"logout"}, {}, {}, false, timeout_ms, nullptr, {}, {"OPENAI_API_KEY"});
    if (!run.launched)
    {
        if (out_error) *out_error = run.error_message;
        return false;
    }
    if (run.timed_out)
    {
        if (out_error) *out_error = "退出 Codex 登录态超时。";
        return false;
    }
    if (run.exit_code != 0)
    {
        const std::string combined = TrimCliCopy(
            run.stdout_text + (run.stderr_text.empty() ? "" : ("\n" + run.stderr_text)));
        if (out_error) *out_error = !combined.empty() ? combined : "退出 Codex 账号失败。";
        return false;
    }
    return true;
}

bool QueryCodexCliCachedDownload(
    std::uint64_t* out_cached_bytes,
    std::uint64_t* out_total_bytes,
    std::string* out_version,
    const std::filesystem::path& staging_dir_override)
{
    if (out_cached_bytes) *out_cached_bytes = 0;
    if (out_total_bytes) *out_total_bytes = 0;
    if (out_version) out_version->clear();
#ifdef _WIN32
    const std::filesystem::path stagingDir = ResolveCodexStagingDir(staging_dir_override);
    return QueryStagingCachedDownloadInternal(
        stagingDir / L"codex_download.part",
        stagingDir / L"codex_download.part.json",
        out_cached_bytes,
        out_total_bytes,
        out_version);
#else
    std::filesystem::path stagingDir = staging_dir_override;
    if (stagingDir.empty())
    {
        const std::filesystem::path home = ResolvePosixHomeDir();
        if (home.empty()) return false;
#if defined(__APPLE__)
        stagingDir = home / "Library" / "Caches" / "LixteenEDA" / "codex-cli-staging";
#else
        stagingDir = home / ".cache" / "LixteenEDA" / "codex-cli-staging";
#endif
    }
    const std::filesystem::path partPath = stagingDir / "codex_download.part";
    const std::filesystem::path metaPath = stagingDir / "codex_download.part.json";
    std::error_code             ec;
    if (!std::filesystem::is_regular_file(partPath, ec) || ec)
    {
        return false;
    }
    const auto sz = std::filesystem::file_size(partPath, ec);
    if (ec || sz == 0)
    {
        return false;
    }
    if (out_cached_bytes) *out_cached_bytes = static_cast<std::uint64_t>(sz);
    std::ifstream mifs(metaPath, std::ios::binary);
    if (mifs.is_open())
    {
        const auto mj = nlohmann::json::parse(mifs, nullptr, false);
        if (mj.is_object())
        {
            if (out_total_bytes) *out_total_bytes = mj.value("total_bytes", static_cast<std::uint64_t>(0));
            if (out_version) *out_version = mj.value("version", std::string());
        }
    }
    return true;
#endif
}

bool InstallCodexCliWithProgress(
    const CodexCliInstallOptions& opts,
    std::string* out_cli_path,
    std::string* out_log,
    std::string* out_error,
    const std::atomic<bool>* cancel_flag,
    const CodexCliInstallProgressCallback& progress_cb)
{
    if (out_cli_path) out_cli_path->clear();
    if (out_log) out_log->clear();
    if (out_error) out_error->clear();

#ifndef _WIN32
    auto emitProgress = [&](const CodexCliInstallProgress& p) {
        if (progress_cb)
        {
            progress_cb(p);
        }
    };
    std::string logAccum;
    auto appendLog = [&](std::string_view line) {
        if (!line.empty())
        {
            logAccum += std::string(line) + "\n";
        }
    };
    auto checkCancelled = [&](const char* msg) -> bool {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (out_error) *out_error = msg;
            if (out_log) *out_log = logAccum;
            return true;
        }
        return false;
    };

    const std::filesystem::path home = ResolvePosixHomeDir();
    const std::filesystem::path targetDir =
        !opts.target_dir_override.empty()
            ? opts.target_dir_override
            : (home.empty() ? std::filesystem::path() : (home / ".local" / "bin"));
    if (targetDir.empty())
    {
        if (out_error) *out_error = "无法定位用户主目录 (~/.local/bin)。";
        return false;
    }

    std::filesystem::path stagingDir = opts.staging_dir_override;
    if (stagingDir.empty())
    {
#if defined(__APPLE__)
        stagingDir = home / "Library" / "Caches" / "LixteenEDA" / "codex-cli-staging";
#else
        stagingDir = home / ".cache" / "LixteenEDA" / "codex-cli-staging";
#endif
    }

    std::error_code ec;
    std::filesystem::create_directories(targetDir, ec);
    std::filesystem::create_directories(stagingDir, ec);

#if defined(__APPLE__)
#if defined(__arm64__) || defined(__aarch64__)
    const std::vector<std::string> targetTriples = {"aarch64-apple-darwin"};
#else
    const std::vector<std::string> targetTriples = {"x86_64-apple-darwin"};
#endif
#elif defined(__aarch64__)
    const std::vector<std::string> targetTriples = {
        "aarch64-unknown-linux-musl", "aarch64-unknown-linux-gnu"};
#else
    const std::vector<std::string> targetTriples = {
        "x86_64-unknown-linux-musl", "x86_64-unknown-linux-gnu"};
#endif

    {
        CodexCliInstallProgress p;
        p.phase       = "manifest";
        p.status_text = "正在获取 OpenAI Codex CLI 官方版本清单...";
        emitProgress(p);
    }

    std::vector<std::string> manifestUrls;
    if (!opts.manifest_url_override.empty())
    {
        manifestUrls.push_back(opts.manifest_url_override);
    }
    else
    {
        manifestUrls.push_back("https://releases.openai.com/codex/channels/latest");
        manifestUrls.push_back("https://api.github.com/repos/openai/codex/releases/latest");
    }

    auto isHex64 = [](std::string_view s) {
        if (s.size() != 64) return false;
        for (unsigned char c : s)
        {
            if (!std::isxdigit(c)) return false;
        }
        return true;
    };
    auto extractDigestSha256 = [&](const nlohmann::json& obj) -> std::string {
        if (!obj.is_object()) return {};
        std::string dig = ToLowerAscii(TrimCliCopy(obj.value("digest", std::string())));
        if (dig.rfind("sha256:", 0) == 0) dig = dig.substr(7);
        if (isHex64(dig)) return dig;
        std::string raw = ToLowerAscii(TrimCliCopy(obj.value("sha256", std::string())));
        return isHex64(raw) ? raw : std::string();
    };

    std::string versionStr;
    std::string downloadUrl;
    std::string fallbackUrl;
    std::string assetName;
    std::string expectedSha256;
    std::string lastManifestErr;

    for (const std::string& mu : manifestUrls)
    {
        std::string body;
        int         httpStatus = 0;
        std::string fetchErr;
        const bool  ok = FetchUrlTextCurlPosix(
            mu, (std::min)(opts.stall_timeout_ms, 20000), body, &httpStatus, cancel_flag, &fetchErr);
        if (checkCancelled("已暂停获取版本清单。")) return false;
        if (!ok || httpStatus < 200 || httpStatus >= 300)
        {
            lastManifestErr = "获取官方版本清单失败" +
                              (httpStatus > 0 ? (" (HTTP " + std::to_string(httpStatus) + ")") : "") +
                              (fetchErr.empty() ? "" : ("：" + fetchErr));
            continue;
        }
        const auto mj = nlohmann::json::parse(body, nullptr, false);
        if (!mj.is_object())
        {
            lastManifestErr = "官方版本清单 JSON 格式无效。";
            continue;
        }

        // Case A: Direct manifest JSON (used by tests / custom mirrors)
        if (mj.contains("url") && mj["url"].is_string())
        {
            const std::string urlCand = TrimCliCopy(mj["url"].get<std::string>());
            const std::string shaCand = extractDigestSha256(mj);
            if (!urlCand.empty() && !shaCand.empty())
            {
                versionStr     = TrimCliCopy(mj.value("version", std::string("latest")));
                downloadUrl    = urlCand;
                expectedSha256 = shaCand;
                assetName      = TrimCliCopy(mj.value("name", std::string()));
                if (assetName.empty())
                {
                    const auto slash = urlCand.rfind('/');
                    assetName = (slash != std::string::npos) ? urlCand.substr(slash + 1) : "codex.tar.gz";
                }
                break;
            }
        }

        // Case B: releases.openai.com or GitHub Releases API JSON
        if (mj.contains("assets") && mj["assets"].is_array())
        {
            std::string rawTag  = TrimCliCopy(mj.value("tag_name", std::string()));
            std::string normVer = rawTag;
            if (normVer.rfind("rust-v", 0) == 0) normVer = normVer.substr(6);
            else if (!normVer.empty() && normVer.front() == 'v') normVer = normVer.substr(1);
            if (normVer.empty()) normVer = TrimCliCopy(mj.value("version", std::string("latest")));

            std::vector<std::string> preferredAssets;
            for (const std::string& triple : targetTriples)
            {
                preferredAssets.push_back("codex-package-" + triple + ".tar.gz");
                preferredAssets.push_back("codex-" + triple + ".tar.gz");
                preferredAssets.push_back("codex-" + triple + ".zip");
                preferredAssets.push_back("codex-" + triple);
            }
            bool foundAsset = false;
            for (const std::string& wantName : preferredAssets)
            {
                for (const auto& asset : mj["assets"])
                {
                    if (!asset.is_object()) continue;
                    const std::string aName = TrimCliCopy(asset.value("name", std::string()));
                    if (aName != wantName) continue;
                    const std::string u   = TrimCliCopy(asset.value("browser_download_url", std::string()));
                    const std::string sha = extractDigestSha256(asset);
                    if (!u.empty() && !sha.empty())
                    {
                        versionStr     = normVer;
                        downloadUrl    = u;
                        assetName      = aName;
                        expectedSha256 = sha;
                        if (!rawTag.empty() && u.find("releases.openai.com") != std::string::npos)
                        {
                            fallbackUrl = "https://github.com/openai/codex/releases/download/" +
                                          rawTag + "/" + aName;
                        }
                        foundAsset = true;
                        break;
                    }
                }
                if (foundAsset) break;
            }
            if (foundAsset) break;
            lastManifestErr = "官方发布清单中未找到适用于 " + targetTriples.front() + " 的 Codex CLI 安装包。";
        }
    }

    if (downloadUrl.empty() || !isHex64(expectedSha256))
    {
        if (out_error)
        {
            *out_error = !lastManifestErr.empty()
                             ? lastManifestErr
                             : "获取 Codex CLI 官方版本清单失败，请检查网络连接或系统代理（也可运行 brew install --cask codex）。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("Codex manifest resolved: version=" + versionStr + " url=" + downloadUrl);

    const std::filesystem::path installedManifestPath = targetDir / ".lixteen_codex_manifest.json";
    const std::filesystem::path targetBin             = targetDir / "codex";
    if (!opts.force_reinstall &&
        std::filesystem::is_regular_file(installedManifestPath, ec) &&
        IsExistingExecutableFilePosix(targetBin))
    {
        std::ifstream mifs(installedManifestPath, std::ios::binary);
        const auto    instJ = nlohmann::json::parse(mifs, nullptr, false);
        if (instJ.is_object() &&
            ToLowerAscii(instJ.value("sha256", std::string())) == expectedSha256)
        {
            if (out_cli_path) *out_cli_path = targetBin.string();
            CodexCliInstallProgress doneP;
            doneP.phase            = "done";
            doneP.version          = versionStr;
            const auto sz          = std::filesystem::file_size(targetBin, ec);
            doneP.downloaded_bytes = static_cast<std::uint64_t>(sz);
            doneP.total_bytes      = static_cast<std::uint64_t>(sz);
            doneP.status_text      = "OpenAI Codex CLI v" + versionStr + " 已安装并校验通过。";
            emitProgress(doneP);
            if (out_log) *out_log = logAccum;
            return true;
        }
    }

    const std::filesystem::path partPath = stagingDir / "codex_download.part";
    const std::filesystem::path metaPath = stagingDir / "codex_download.part.json";
    {
        std::ofstream mofs(metaPath, std::ios::binary | std::ios::trunc);
        if (mofs.is_open())
        {
            mofs << nlohmann::json{{"version", versionStr}, {"sha256", expectedSha256}, {"url", downloadUrl}}.dump(2);
        }
    }

    std::uint64_t totalBytes = 0;
    std::string   dlErr;
    auto onDlProgress = [&](std::uint64_t downloaded, std::uint64_t total, double speed_bps) {
        CodexCliInstallProgress p;
        p.phase            = "downloading";
        p.version          = versionStr;
        p.downloaded_bytes = downloaded;
        p.total_bytes      = total;
        p.speed_bytes_sec  = speed_bps;
        p.status_text      = "正在下载 OpenAI Codex CLI v" + versionStr + "...";
        emitProgress(p);
    };

    bool downloadedOk = DownloadFileCurlPosix(
        downloadUrl, partPath, totalBytes, opts.stall_timeout_ms, cancel_flag, onDlProgress, &dlErr);
    if (!downloadedOk && !(cancel_flag && cancel_flag->load(std::memory_order_relaxed)) && !fallbackUrl.empty())
    {
        appendLog("Primary Codex CDN failed (" + dlErr + "), retrying fallback: " + fallbackUrl);
        dlErr.clear();
        downloadedOk = DownloadFileCurlPosix(
            fallbackUrl, partPath, totalBytes, opts.stall_timeout_ms, cancel_flag, onDlProgress, &dlErr);
    }
    if (checkCancelled("已暂停下载 Codex CLI。")) return false;
    if (!downloadedOk)
    {
        if (out_error) *out_error = dlErr.empty() ? "下载 Codex CLI 失败。" : dlErr;
        if (out_log) *out_log = logAccum;
        return false;
    }

    {
        CodexCliInstallProgress vp;
        vp.phase            = "verifying";
        vp.version          = versionStr;
        vp.downloaded_bytes = totalBytes;
        vp.total_bytes      = totalBytes;
        vp.status_text      = "正在校验 Codex CLI SHA-256 安全完整性签名...";
        emitProgress(vp);
    }

    std::string shaErr;
    const std::string actualSha = lixteen::update::ComputeFileSha256Hex(partPath, &shaErr);
    if (actualSha.empty() || ToLowerAscii(actualSha) != expectedSha256)
    {
        std::filesystem::remove(partPath, ec);
        std::filesystem::remove(metaPath, ec);
        if (out_error)
        {
            *out_error = "Codex CLI 安装包 SHA-256 校验失败，已清理损坏缓存。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("SHA-256 verified: " + actualSha);

    {
        CodexCliInstallProgress ep;
        ep.phase            = "extracting";
        ep.version          = versionStr;
        ep.downloaded_bytes = totalBytes;
        ep.total_bytes      = totalBytes;
        ep.status_text      = "正在解压并部署 OpenAI Codex CLI...";
        emitProgress(ep);
    }

    const std::filesystem::path extractDir = stagingDir / "extract";
    std::filesystem::remove_all(extractDir, ec);
    std::filesystem::create_directories(extractDir, ec);

    const std::string lowAsset = ToLowerAscii(assetName);
    std::filesystem::path extractedBin;
    if (lowAsset.ends_with(".tar.gz") || lowAsset.ends_with(".tgz"))
    {
        const ProcessRunOutput tarOut = RunCliProcessPosix(
            "/usr/bin/tar", {"-xzf", partPath.string(), "-C", extractDir.string()},
            stagingDir, {}, false, 60000, cancel_flag);
        if (!tarOut.launched || tarOut.exit_code != 0)
        {
            if (out_error) *out_error = "解压 Codex CLI tar.gz 失败：" + tarOut.stderr_text;
            if (out_log) *out_log = logAccum;
            return false;
        }
    }
    else if (lowAsset.ends_with(".zip"))
    {
        const ProcessRunOutput unzipOut = RunCliProcessPosix(
            "/usr/bin/unzip", {"-o", partPath.string(), "-d", extractDir.string()},
            stagingDir, {}, false, 60000, cancel_flag);
        if (!unzipOut.launched || unzipOut.exit_code != 0)
        {
            if (out_error) *out_error = "解压 Codex CLI zip 失败：" + unzipOut.stderr_text;
            if (out_log) *out_log = logAccum;
            return false;
        }
    }
    else
    {
        extractedBin = extractDir / "codex";
        std::filesystem::copy_file(partPath, extractedBin, std::filesystem::copy_options::overwrite_existing, ec);
    }

    if (extractedBin.empty())
    {
        std::error_code walkEc;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(extractDir, walkEc))
        {
            if (!entry.is_regular_file(walkEc)) continue;
            const std::string fn = entry.path().filename().string();
            if (fn == "codex" || fn.rfind("codex-", 0) == 0)
            {
                extractedBin = entry.path();
                if (fn == "codex") break;
            }
        }
    }

    if (extractedBin.empty() || !std::filesystem::is_regular_file(extractedBin, ec))
    {
        if (out_error) *out_error = "安装包中未找到 codex 可执行文件。";
        if (out_log) *out_log = logAccum;
        return false;
    }

    const std::filesystem::path tmpInstall = targetDir / ".codex.new";
    std::filesystem::copy_file(extractedBin, tmpInstall, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        if (out_error) *out_error = "部署 codex 到 " + targetDir.string() + " 失败：" + ec.message();
        if (out_log) *out_log = logAccum;
        return false;
    }
    (void)::chmod(tmpInstall.c_str(), 0755);
#if defined(__APPLE__)
    (void)RunCliProcessPosix("/usr/bin/xattr", {"-d", "com.apple.quarantine", tmpInstall.string()},
                             targetDir, {}, false, 5000);
#endif
    std::filesystem::rename(tmpInstall, targetBin, ec);
    if (ec)
    {
        std::filesystem::remove(tmpInstall, ec);
        if (out_error) *out_error = "原子替换 codex 可执行文件失败。";
        if (out_log) *out_log = logAccum;
        return false;
    }

    {
        std::ofstream mofs(installedManifestPath, std::ios::binary | std::ios::trunc);
        if (mofs.is_open())
        {
            mofs << nlohmann::json{
                {"version", versionStr},
                {"sha256", expectedSha256},
                {"binary", targetBin.string()},
            }.dump(2) << "\n";
        }
    }
    std::filesystem::remove(partPath, ec);
    std::filesystem::remove(metaPath, ec);
    std::filesystem::remove_all(extractDir, ec);

    if (out_cli_path) *out_cli_path = targetBin.string();
    CodexCliInstallProgress doneP;
    doneP.phase            = "done";
    doneP.version          = versionStr;
    doneP.downloaded_bytes = totalBytes;
    doneP.total_bytes      = totalBytes;
    doneP.status_text      = "OpenAI Codex CLI v" + versionStr + " 已安装至 " + targetBin.string();
    emitProgress(doneP);
    appendLog("Installed Codex CLI to " + targetBin.string());
    if (out_log) *out_log = logAccum;
    return true;
#else
    auto emitProgress = [&](const CodexCliInstallProgress& p) {
        if (progress_cb)
        {
            progress_cb(p);
        }
    };

    std::string logAccum;
    auto appendLog = [&](std::string_view line) {
        if (!line.empty())
        {
            logAccum += std::string(line) + "\n";
        }
    };

    const std::filesystem::path targetDir = ResolveCodexTargetDir(opts.target_dir_override);
    if (targetDir.empty())
    {
        if (out_error) *out_error = "无法定位用户 LOCALAPPDATA 安装目录。";
        return false;
    }
    const std::filesystem::path stagingDir = ResolveCodexStagingDir(opts.staging_dir_override);

    WinHttpCancelRegistry cancelReg;
    std::atomic<bool>     watchStop{false};
    std::thread           cancelWatcher;
    if (cancel_flag)
    {
        cancelWatcher = std::thread([&]() {
            bool abortedOnce = false;
            while (!watchStop.load(std::memory_order_relaxed))
            {
                if (!abortedOnce && cancel_flag->load(std::memory_order_relaxed))
                {
                    cancelReg.AbortAll();
                    abortedOnce = true;
                }
                ::Sleep(25);
            }
        });
    }
    struct WatcherJoinGuard
    {
        std::atomic<bool>& stop;
        std::thread&       thr;
        ~WatcherJoinGuard()
        {
            stop.store(true, std::memory_order_relaxed);
            if (thr.joinable())
            {
                thr.join();
            }
        }
    } watcherGuard{watchStop, cancelWatcher};

    auto checkCancelled = [&](std::string* errSlot, const char* msg) -> bool {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (errSlot) *errSlot = msg;
            return true;
        }
        return false;
    };

    // 1. Fetch official Codex CLI release manifest JSON (releases.openai.com -> GitHub Releases fallback)
    SYSTEM_INFO sysInfo{};
    GetNativeSystemInfo(&sysInfo);
    const std::string targetTriple =
        (sysInfo.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64)
            ? "aarch64-pc-windows-msvc"
            : "x86_64-pc-windows-msvc";

    {
        CodexCliInstallProgress p;
        p.phase       = "manifest";
        p.status_text = "正在获取 OpenAI Codex CLI 官方版本清单...";
        emitProgress(p);
    }

    std::vector<std::string> manifestUrls;
    if (!opts.manifest_url_override.empty())
    {
        manifestUrls.push_back(opts.manifest_url_override);
    }
    else
    {
        manifestUrls.push_back("https://releases.openai.com/codex/channels/latest");
        manifestUrls.push_back("https://api.github.com/repos/openai/codex/releases/latest");
    }

    std::string versionStr;
    std::string downloadUrl;
    std::string fallbackUrl;
    std::string expectedSha256;
    std::string lastManifestErr;

    auto extractDigestSha256 = [](const nlohmann::json& obj) -> std::string {
        if (!obj.is_object())
        {
            return {};
        }
        std::string dig = ToLowerAscii(TrimCliCopy(obj.value("digest", std::string())));
        if (dig.rfind("sha256:", 0) == 0)
        {
            dig = dig.substr(7);
        }
        if (IsValidHexSha256(dig))
        {
            return dig;
        }
        std::string raw256 = ToLowerAscii(TrimCliCopy(obj.value("sha256", std::string())));
        return IsValidHexSha256(raw256) ? raw256 : std::string();
    };

    for (const std::string& mu : manifestUrls)
    {
        HttpRequestOutcome mh = ExecuteWinHttpGet(
            mu, {}, (std::min)(opts.stall_timeout_ms, 20000), false, {}, cancel_flag, &cancelReg);
        if (mh.cancelled || checkCancelled(out_error, "已暂停获取版本清单。"))
        {
            if (out_error && out_error->empty()) *out_error = "已暂停获取版本清单。";
            if (out_log) *out_log = logAccum;
            return false;
        }
        if (!mh.ok || mh.status_code < 200 || mh.status_code >= 300)
        {
            lastManifestErr =
                "获取官方版本清单失败" +
                (mh.status_code > 0 ? (" (HTTP " + std::to_string(mh.status_code) + ")") : "") +
                (mh.error_message.empty() ? "" : ("：" + mh.error_message));
            continue;
        }
        const auto mj = nlohmann::json::parse(mh.body, nullptr, false);
        if (!mj.is_object())
        {
            lastManifestErr = "官方版本清单 JSON 格式无效。";
            continue;
        }

        // Case A: Simple direct manifest JSON (used by tests / custom mirrors)
        if (mj.contains("url") && mj["url"].is_string() && mj.contains("sha256") && mj["sha256"].is_string())
        {
            const std::string urlCand = TrimCliCopy(mj["url"].get<std::string>());
            const std::string shaCand = extractDigestSha256(mj);
            if (!urlCand.empty() && !shaCand.empty())
            {
                versionStr     = TrimCliCopy(mj.value("version", std::string("latest")));
                downloadUrl    = urlCand;
                expectedSha256 = shaCand;
                break;
            }
        }

        // Case B: releases.openai.com/codex/channels/latest or GitHub Releases API JSON
        if (mj.contains("assets") && mj["assets"].is_array())
        {
            std::string rawTag = TrimCliCopy(mj.value("tag_name", std::string()));
            std::string normVer = rawTag;
            if (normVer.rfind("rust-v", 0) == 0) normVer = normVer.substr(6);
            else if (!normVer.empty() && normVer.front() == 'v') normVer = normVer.substr(1);
            if (normVer.empty()) normVer = TrimCliCopy(mj.value("version", std::string("latest")));

            const std::vector<std::string> preferredAssets = {
                "codex-package-" + targetTriple + ".tar.gz",
                "codex-" + targetTriple + ".exe.tar.gz",
                "codex-" + targetTriple + ".exe.zip",
                "codex-" + targetTriple + ".exe",
            };
            bool foundAsset = false;
            for (const std::string& wantName : preferredAssets)
            {
                for (const auto& asset : mj["assets"])
                {
                    if (!asset.is_object()) continue;
                    const std::string aName = TrimCliCopy(asset.value("name", std::string()));
                    if (aName != wantName) continue;
                    const std::string u   = TrimCliCopy(asset.value("browser_download_url", std::string()));
                    const std::string sha = extractDigestSha256(asset);
                    if (!u.empty() && !sha.empty())
                    {
                        versionStr     = normVer;
                        downloadUrl    = u;
                        expectedSha256 = sha;
                        if (!rawTag.empty() && u.find("releases.openai.com") != std::string::npos)
                        {
                            fallbackUrl = "https://github.com/openai/codex/releases/download/" +
                                          rawTag + "/" + aName;
                        }
                        foundAsset = true;
                        break;
                    }
                }
                if (foundAsset) break;
            }
            if (foundAsset)
            {
                break;
            }
            lastManifestErr = "官方发布清单中未找到适用于 " + targetTriple + " 的 Codex CLI 安装包。";
        }
    }

    if (downloadUrl.empty() || !IsValidHexSha256(expectedSha256))
    {
        if (out_error)
        {
            *out_error = !lastManifestErr.empty()
                             ? lastManifestErr
                             : "获取 Codex CLI 官方版本清单失败，请检查网络连接或系统代理后重试。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("Codex manifest resolved: version=" + versionStr + " url=" + downloadUrl);

    // 2. Check if already installed and matching manifest SHA-256
    std::error_code ec;
    const std::filesystem::path installedManifestPath = targetDir / L".lixteen_codex_manifest.json";
    if (!opts.force_reinstall && std::filesystem::exists(installedManifestPath, ec))
    {
        std::ifstream mifs(installedManifestPath, std::ios::binary);
        const auto    instJ = nlohmann::json::parse(mifs, nullptr, false);
        if (instJ.is_object() &&
            ToLowerAscii(instJ.value("sha256", std::string())) == expectedSha256)
        {
            const std::filesystem::path existingExe = FindCodexExeInRoot(targetDir);
            if (!existingExe.empty())
            {
                if (!opts.skip_post_install_cmd && opts.target_dir_override.empty())
                {
                    EnsureDirectoryInProcessAndUserPath(existingExe.parent_path());
                }
                const std::string exeUtf8 = WideToUtf8(existingExe.wstring());
                if (out_cli_path) *out_cli_path = exeUtf8;
                CodexCliInstallProgress doneP;
                doneP.phase            = "done";
                doneP.version          = versionStr;
                const auto sz          = std::filesystem::file_size(existingExe, ec);
                doneP.downloaded_bytes = sz;
                doneP.total_bytes      = sz;
                doneP.status_text      = "OpenAI Codex CLI v" + versionStr + " 已安装并校验通过。";
                emitProgress(doneP);
                appendLog("Existing Codex CLI installation matches manifest SHA-256.");
                if (out_log) *out_log = logAccum;
                return true;
            }
        }
    }

    // 3. Multi-stream resumable download (with fallback URL if primary CDN fails)
    const std::filesystem::path partPath = stagingDir / L"codex_download.part";
    const std::filesystem::path metaPath = stagingDir / L"codex_download.part.json";
    std::uint64_t               totalBytes = 0;
    std::string                 dlErr;
    bool downloadedOk = DownloadArtifactWithResumeWinHttp(
        downloadUrl, versionStr, "Codex CLI", "sha256", expectedSha256,
        stagingDir, partPath, metaPath, opts, cancel_flag, cancelReg, progress_cb,
        totalBytes, &dlErr);
    if (!downloadedOk && !(cancel_flag && cancel_flag->load(std::memory_order_relaxed)) && !fallbackUrl.empty())
    {
        appendLog("Primary Codex CDN failed (" + dlErr + "), retrying fallback: " + fallbackUrl);
        dlErr.clear();
        downloadedOk = DownloadArtifactWithResumeWinHttp(
            fallbackUrl, versionStr, "Codex CLI", "sha256", expectedSha256,
            stagingDir, partPath, metaPath, opts, cancel_flag, cancelReg, progress_cb,
            totalBytes, &dlErr);
    }
    if (!downloadedOk)
    {
        if (out_error) *out_error = dlErr;
        if (out_log) *out_log = logAccum;
        return false;
    }

    // 4. SHA-256 Verification
    {
        CodexCliInstallProgress vp;
        vp.phase            = "verifying";
        vp.version          = versionStr;
        vp.downloaded_bytes = totalBytes;
        vp.total_bytes      = totalBytes;
        vp.status_text      = "正在校验 Codex CLI SHA-256 安全完整性签名...";
        emitProgress(vp);
    }
    std::string       hashErr;
    const std::string actualSha = ComputeFileSha256Hex(partPath, cancel_flag, &hashErr);
    if (actualSha.empty())
    {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (out_error) *out_error = "已暂停安装（断点缓存已保留）。";
        }
        else
        {
            if (out_error) *out_error = hashErr.empty() ? "SHA-256 校验失败。" : hashErr;
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    if (actualSha != expectedSha256)
    {
        std::filesystem::remove(partPath, ec);
        std::filesystem::remove(metaPath, ec);
        if (out_error)
        {
            *out_error = "安全校验失败：下载文件的 SHA-256 与官方清单不一致，已自动清理损坏缓存，请重试。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("SHA-256 verified: " + actualSha);

    // 5. Inspect Magic Header & Extract / Atomic Deploy
    {
        CodexCliInstallProgress ip;
        ip.phase            = "installing";
        ip.version          = versionStr;
        ip.downloaded_bytes = totalBytes;
        ip.total_bytes      = totalBytes;
        ip.status_text      = "正在解压并部署 codex.exe 到本地工作区...";
        emitProgress(ip);
    }

    unsigned char magic[4]{};
    {
        std::ifstream mfs(partPath, std::ios::binary);
        mfs.read(reinterpret_cast<char*>(magic), sizeof(magic));
    }
    const bool isPeExe = (magic[0] == 'M' && magic[1] == 'Z');
    const bool isGzip  = (magic[0] == 0x1F && magic[1] == 0x8B);
    const bool isZip   = (magic[0] == 'P' && magic[1] == 'K');

    std::filesystem::create_directories(targetDir, ec);
    if (ec)
    {
        if (out_error) *out_error = "无法创建 Codex 安装目录：" + WideToUtf8(targetDir.wstring());
        if (out_log) *out_log = logAccum;
        return false;
    }

    std::filesystem::path deployedExe;
    if (isPeExe)
    {
        const bool targetIsBin = (ToLowerAscii(WideToUtf8(targetDir.filename().wstring())) == "bin");
        const std::filesystem::path binDir = targetIsBin ? targetDir : (targetDir / L"bin");
        std::filesystem::create_directories(binDir, ec);
        deployedExe = binDir / L"codex.exe";
        if (!MoveFileExW(partPath.c_str(), deployedExe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
        {
            const DWORD err = GetLastError();
            if (out_error)
            {
                *out_error = "部署 codex.exe 失败 (Win32 err=" + std::to_string(err) + ")，请确认无其他 codex 进程正在运行。";
            }
            if (out_log) *out_log = logAccum;
            return false;
        }
    }
    else if (isGzip || isZip)
    {
        const std::filesystem::path extractDir = stagingDir / L"extract_tmp";
        std::filesystem::remove_all(extractDir, ec);
        std::filesystem::create_directories(extractDir, ec);

        const std::filesystem::path archiveTmp =
            stagingDir / (isGzip ? L"codex_archive.tar.gz" : L"codex_archive.zip");
        std::filesystem::remove(archiveTmp, ec);
        if (!MoveFileExW(partPath.c_str(), archiveTmp.c_str(), MOVEFILE_REPLACE_EXISTING))
        {
            std::filesystem::copy_file(partPath, archiveTmp, std::filesystem::copy_options::overwrite_existing, ec);
        }

        std::filesystem::path tarExe(LR"(C:\Windows\System32\tar.exe)");
        if (!std::filesystem::exists(tarExe, ec))
        {
            wchar_t tarBuf[MAX_PATH * 2]{};
            const DWORD tLen = SearchPathW(nullptr, L"tar.exe", nullptr, static_cast<DWORD>(std::size(tarBuf)), tarBuf, nullptr);
            if (tLen > 0 && tLen < std::size(tarBuf))
            {
                tarExe = std::filesystem::path(tarBuf);
            }
        }
        const std::vector<std::string> tarArgs =
            isGzip
                ? std::vector<std::string>{"-xzf", WideToUtf8(archiveTmp.wstring()), "-C", WideToUtf8(extractDir.wstring())}
                : std::vector<std::string>{"-xf", WideToUtf8(archiveTmp.wstring()), "-C", WideToUtf8(extractDir.wstring())};
        const auto tarRun = RunCliProcessWin32(
            WideToUtf8(tarExe.wstring()), tarArgs, stagingDir, {}, false, 120000);
        std::filesystem::remove(archiveTmp, ec);
        if (!tarRun.stdout_text.empty()) appendLog(tarRun.stdout_text);
        if (!tarRun.stderr_text.empty()) appendLog(tarRun.stderr_text);

        if (!tarRun.launched || tarRun.exit_code != 0)
        {
            std::filesystem::remove_all(extractDir, ec);
            std::filesystem::remove(metaPath, ec);
            if (out_error)
            {
                *out_error = "解压 Codex CLI 压缩包失败：" +
                             (!tarRun.error_message.empty() ? tarRun.error_message : tarRun.stderr_text);
            }
            if (out_log) *out_log = logAccum;
            return false;
        }

        const std::filesystem::path extractedExe = FindCodexExeInRoot(extractDir);
        if (extractedExe.empty())
        {
            std::filesystem::remove_all(extractDir, ec);
            std::filesystem::remove(metaPath, ec);
            if (out_error) *out_error = "下载的 Codex 安装包内未找到 codex.exe 可执行文件。";
            if (out_log) *out_log = logAccum;
            return false;
        }

        // Determine archive payload root (handle packages extracted with or without `bin/codex.exe`)
        std::filesystem::path payloadRoot = extractDir;
        if (ToLowerAscii(WideToUtf8(extractedExe.parent_path().filename().wstring())) == "bin" &&
            extractedExe.parent_path().has_parent_path())
        {
            payloadRoot = extractedExe.parent_path().parent_path();
        }
        else if (extractedExe.parent_path() != extractDir)
        {
            payloadRoot = extractedExe.parent_path();
        }
        const std::filesystem::path relExe = std::filesystem::relative(extractedExe, payloadRoot, ec);

        // Copy full tree into targetDir
        std::filesystem::copy(
            payloadRoot,
            targetDir,
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
            ec);
        if (ec)
        {
            std::filesystem::remove_all(extractDir, ec);
            std::filesystem::remove(metaPath, ec);
            if (out_error)
            {
                *out_error = "部署 Codex CLI 文件失败（请确认无其他 codex 进程占用）： " + ec.message();
            }
            if (out_log) *out_log = logAccum;
            return false;
        }

        // Ensure standard `codex.exe` name if archive used architecture suffix (`codex-x86_64-pc-windows-msvc.exe`)
        deployedExe = (!relExe.empty() && relExe != ".") ? (targetDir / relExe) : FindCodexExeInRoot(targetDir);
        if (deployedExe.empty() || !std::filesystem::exists(deployedExe, ec))
        {
            deployedExe = FindCodexExeInRoot(targetDir);
        }
        if (!deployedExe.empty() &&
            ToLowerAscii(WideToUtf8(deployedExe.filename().wstring())) != "codex.exe")
        {
            const std::filesystem::path normExe = deployedExe.parent_path() / L"codex.exe";
            MoveFileExW(deployedExe.c_str(), normExe.c_str(), MOVEFILE_REPLACE_EXISTING);
            deployedExe = normExe;
        }
        std::filesystem::remove_all(extractDir, ec);
    }
    else
    {
        std::filesystem::remove(partPath, ec);
        std::filesystem::remove(metaPath, ec);
        if (out_error) *out_error = "不支持的 Codex 安装包文件格式（仅支持 .exe / .tar.gz / .zip）。";
        if (out_log) *out_log = logAccum;
        return false;
    }

    std::filesystem::remove(partPath, ec);
    std::filesystem::remove(metaPath, ec);
    ClearZoneIdentifiersInDir(targetDir);

    if (deployedExe.empty() || !std::filesystem::exists(deployedExe, ec))
    {
        if (out_error) *out_error = "Codex CLI 部署后未定位到 codex.exe。";
        if (out_log) *out_log = logAccum;
        return false;
    }

    WriteDownloadMetaJsonAtomic(
        installedManifestPath,
        nlohmann::json{
            {"version", versionStr},
            {"sha256", expectedSha256},
            {"cli_path", WideToUtf8(deployedExe.wstring())},
        });

    if (!opts.skip_post_install_cmd && opts.target_dir_override.empty())
    {
        EnsureDirectoryInProcessAndUserPath(deployedExe.parent_path());
    }

    const std::string targetExeUtf8 = WideToUtf8(deployedExe.wstring());
    if (out_cli_path) *out_cli_path = targetExeUtf8;
    if (out_log) *out_log = logAccum;
    {
        CodexCliInstallProgress dp;
        dp.phase            = "done";
        dp.version          = versionStr;
        dp.downloaded_bytes = totalBytes;
        dp.total_bytes      = totalBytes;
        dp.status_text      = "OpenAI Codex CLI v" + versionStr + " 安装与 SHA-256 校验完成！";
        emitProgress(dp);
    }
    return true;
#endif
}

bool ParseCodexExecJsonLine(std::string_view line_utf8, AntigravityCliStreamEvent& out_evt)
{
    out_evt = {};
    const std::string trimmed = TrimCliCopy(line_utf8);
    if (trimmed.empty() || trimmed.front() != '{')
    {
        return false;
    }
    const auto j = nlohmann::json::parse(trimmed.begin(), trimmed.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }

    out_evt.session_id = j.value("thread_id", j.value("session_id", ""));
    const std::string evtType = ToLowerAscii(j.value("type", j.value("event", "")));

    if (j.contains("item") && j["item"].is_object())
    {
        const auto& item     = j["item"];
        const std::string it = ToLowerAscii(item.value("type", ""));

        if (it == "mcp_tool_call" || it == "tool_call")
        {
            const std::string toolName = item.value("tool", item.value("name", ""));
            if (!toolName.empty())
            {
                out_evt.tool_name = toolName;
                if (item.contains("arguments") && !item["arguments"].is_null())
                {
                    out_evt.tool_detail =
                        item["arguments"].is_string()
                            ? item["arguments"].get<std::string>()
                            : item["arguments"].dump();
                }
                else
                {
                    out_evt.tool_detail = item.value("status", "");
                }
            }
        }
        else if (it == "command_execution" || it == "function_call")
        {
            const std::string cmdName = item.value("command", item.value("name", ""));
            if (!cmdName.empty())
            {
                out_evt.tool_name   = it == "function_call" ? cmdName : "shell";
                out_evt.tool_detail = cmdName;
            }
        }
        else if (it == "agent_message" || it == "message" || it == "assistant_message")
        {
            std::string msgText;
            if (item.contains("delta") && item["delta"].is_string())
            {
                out_evt.text_delta += item["delta"].get<std::string>();
            }
            if (item.contains("text") && item["text"].is_string())
            {
                msgText = item["text"].get<std::string>();
            }
            else if (item.contains("content") && item["content"].is_array())
            {
                for (const auto& blk : item["content"])
                {
                    if (blk.is_object() && blk.contains("text") && blk["text"].is_string())
                    {
                        msgText += blk["text"].get<std::string>();
                    }
                }
            }
            if (!msgText.empty())
            {
                if (evtType == "item.completed")
                {
                    out_evt.is_result         = true;
                    out_evt.final_result_text = msgText;
                    if (out_evt.text_delta.empty())
                    {
                        out_evt.text_delta = msgText;
                    }
                }
                else if (out_evt.text_delta.empty() && evtType != "item.started")
                {
                    out_evt.text_delta = msgText;
                }
            }
        }
    }

    if (evtType == "error" || evtType == "turn.failed" || j.value("is_error", false))
    {
        out_evt.is_error = true;
        if (j.contains("error"))
        {
            if (j["error"].is_string())
            {
                out_evt.error_message = j["error"].get<std::string>();
            }
            else if (j["error"].is_object())
            {
                out_evt.error_message = j["error"].value("message", j["error"].dump());
            }
        }
        else if (j.contains("message") && j["message"].is_string())
        {
            out_evt.error_message = j["message"].get<std::string>();
        }
    }

    return true;
}

AntigravityCliRunResult RunCodexCliPrompt(
    const AntigravityCliRunRequest& req,
    const std::atomic<bool>* cancel_flag,
    const AntigravityCliStreamCallback& stream_cb)
{
    AntigravityCliRunResult out;
    out.cli_path = FindCodexCliExePath(req.cli_path_override);
    if (out.cli_path.empty())
    {
        out.error_message =
            "未检测到 OpenAI Codex CLI (codex)。请点击发送栏右侧齿轮或设置页中的「一键安装 Codex CLI」，"
            "安装并登录 ChatGPT 账号后即可直接在 Lixteen 侧栏复用 Codex 套餐对话与改图。";
        return out;
    }

    const auto caps = ProbeCodexCliCapabilities(out.cli_path);
    const std::string initialModelTrimmed = TrimCliCopy(req.model_tier);
    const std::string initialEffortTrimmed =
        TrimCliCopy(req.reasoning_effort).empty()
            ? std::string{}
            : NormalizeCodexCliEffort(req.reasoning_effort, initialModelTrimmed);

    std::vector<std::pair<std::string, std::string>> extraEnv;
    if (!req.mcp_session_file_path.empty())
    {
        extraEnv.emplace_back("LIXTEEN_MCP_SESSION_FILE", PathToUtf8(req.mcp_session_file_path));
    }
    const std::vector<std::string> envRemovals = {"OPENAI_API_KEY"};

    auto executeOnce = [&](const std::string& resumeId, const std::string& modelArg,
                           const std::string& effortArg, ProcessRunOutput& rawRun,
                           std::string& streamedReply, std::string& finalResultText,
                           std::string& capturedSessionId, std::string& streamErr,
                           std::string& plainStdoutAccum) {
        std::vector<std::string> args;
        const std::string promptArg = TruncateCliPromptUtf8Safe(req.prompt, 26000);

        args.push_back("exec");
        if (!resumeId.empty() && caps.has_resume)
        {
            args.push_back("resume");
            args.push_back(resumeId);
        }
        if (caps.has_json)
        {
            args.push_back("--json");
        }
        if (caps.has_skip_git_check)
        {
            args.push_back("--skip-git-repo-check");
        }
        if (caps.has_bypass_sandbox && req.allow_unrestricted_autonomy)
        {
            args.push_back("--dangerously-bypass-approvals-and-sandbox");
        }
        else if (caps.has_full_auto)
        {
            args.push_back("--full-auto");
            if (caps.has_config)
            {
                // Keep workspace-write sandbox from --full-auto while preventing headless MCP edits
                // from stalling on interactive approval prompts.
                args.push_back("-c");
                args.push_back("approval_policy=\"never\"");
            }
        }

        const std::string lowerM = ToLowerAscii(TrimCliCopy(modelArg));
        const bool isExplicit =
            !lowerM.empty() && lowerM != "auto" && lowerM != "codex" && lowerM != "default";
        if (caps.has_model && isExplicit)
        {
            args.push_back("-m");
            args.push_back(TrimCliCopy(modelArg));
        }
        if (caps.has_config && !effortArg.empty())
        {
            args.push_back("-c");
            args.push_back("model_reasoning_effort=" + effortArg);
        }
        args.push_back(promptArg);

        const int timeoutMs = (std::max)(15, req.timeout_seconds) * 1000;
        rawRun = RunCliProcessUtf8(
            out.cli_path,
            args,
            req.working_dir,
            extraEnv,
            false,
            timeoutMs,
            cancel_flag,
            [&](std::string_view line) {
                AntigravityCliStreamEvent evt;
                if (ParseCodexExecJsonLine(line, evt))
                {
                    if (!evt.session_id.empty())
                    {
                        capturedSessionId = evt.session_id;
                    }
                    if (!evt.text_delta.empty())
                    {
                        streamedReply += evt.text_delta;
                    }
                    if (evt.is_result && !evt.final_result_text.empty())
                    {
                        finalResultText = evt.final_result_text;
                    }
                    if (evt.is_error && !evt.error_message.empty())
                    {
                        streamErr = evt.error_message;
                    }
                    if (stream_cb)
                    {
                        stream_cb(evt);
                    }
                }
                else
                {
                    const std::string t = TrimCliCopy(line);
                    if (!t.empty())
                    {
                        if (!plainStdoutAccum.empty())
                        {
                            plainStdoutAccum.push_back('\n');
                        }
                        plainStdoutAccum += t;
                    }
                }
            },
            envRemovals);
    };

    std::string fallbackModel = "gpt-6.2-sol";
    {
        const auto discovered = DiscoverLocalCliModels(AiProviderKind::CodexCli);
        if (!discovered.empty())
        {
            fallbackModel = discovered.back().id;
            for (const auto& dm : discovered)
            {
                const std::string low = ToLowerAscii(dm.id);
                if (low.find("sol") != std::string::npos || low.find("luna") != std::string::npos)
                {
                    fallbackModel = dm.id;
                    break;
                }
            }
        }
    }

    return ExecuteCliWithSessionRetryAndFallback<ProcessRunOutput>(
        req, out.cli_path, initialModelTrimmed, initialEffortTrimmed,
        "Codex CLI",
        "本机 Codex CLI 尚未登录账号或登录态已过期。请点击「登录 Codex 账号 (codex login)」完成授权后重试。",
        "codex",
        fallbackModel.c_str(),
        NormalizeCodexCliEffort,
        [](std::string_view errLow) {
            return errLow.find("not available") != std::string_view::npos ||
                   errLow.find("model not found") != std::string_view::npos ||
                   errLow.find("unknown model") != std::string_view::npos ||
                   errLow.find("unsupported") != std::string_view::npos ||
                   errLow.find("invalid model") != std::string_view::npos ||
                   errLow.find("plan") != std::string_view::npos ||
                   errLow.find("quota exceeded") != std::string_view::npos;
        },
        executeOnce);
}


}  // namespace lixteen::ai
