#include "ai/ai_cli_internal.h"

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

namespace lixteen::ai
{
using namespace lixteen::ai::detail;
using namespace lixteen::ai::cli_detail;

namespace
{
#ifdef _WIN32
struct FocusDesktopEnumCtx
{
    std::wstring target_exe_lower;
    HWND         matched_hwnd = nullptr;
};

BOOL CALLBACK EnumAntigravityDesktopProc(HWND hwnd, LPARAM lParam)
{
    auto* ctx = reinterpret_cast<FocusDesktopEnumCtx*>(lParam);
    if (!ctx || !IsWindowVisible(hwnd))
    {
        return TRUE;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr)
    {
        return TRUE;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_TOOLWINDOW) != 0)
    {
        return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0)
    {
        return TRUE;
    }
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc)
    {
        return TRUE;
    }
    wchar_t exeBuf[MAX_PATH * 2]{};
    DWORD   len = static_cast<DWORD>(std::size(exeBuf));
    const BOOL got = QueryFullProcessImageNameW(hProc, 0, exeBuf, &len);
    CloseHandle(hProc);
    if (!got || len == 0)
    {
        return TRUE;
    }
    const std::wstring procNorm = NormalizeWin32PathLower(std::wstring_view(exeBuf, len));
    if (procNorm == ctx->target_exe_lower)
    {
        ctx->matched_hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}
std::filesystem::path ResolveAgyTargetDir(const std::filesystem::path& overrideDir)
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
    return std::filesystem::path(Utf8ToWide(localApp)) / L"agy" / L"bin";
}

std::filesystem::path ResolveAgyStagingDir(const std::filesystem::path& overrideDir)
{
    if (!overrideDir.empty())
    {
        return overrideDir;
    }
    const std::string localApp = GetEnvVarUtf8Local(L"LOCALAPPDATA");
    if (localApp.empty())
    {
        return std::filesystem::temp_directory_path() / L"antigravity_staging";
    }
    return std::filesystem::path(Utf8ToWide(localApp)) / L"antigravity" / L"staging";
}

#endif  // _WIN32

struct AgyCliCapabilities
{
    bool        probed                = false;
    bool        has_print_p           = true;
    bool        has_prompt_long       = false;
    bool        has_output_fmt        = true;
    bool        has_stream_json       = true;
    bool        has_resume            = true;
    std::string resume_flag           = "--resume";
    bool        has_model             = true;
    bool        has_effort            = true;
    bool        has_mode              = false;
    bool        has_mode_accept_edits = false;
    std::string auto_approve_flag;
    std::string auto_approve_arg;
    bool        has_sandbox           = false;
};

AgyCliCapabilities ProbeAntigravityCliCapabilities(std::string_view cli_path_utf8)
{
    AgyCliCapabilities caps;
#ifdef _WIN32
    std::error_code ec;
    const std::filesystem::path cliP(Utf8ToWide(cli_path_utf8));
    std::string cacheKey(cli_path_utf8);
    if (std::filesystem::exists(cliP, ec))
    {
        const auto mtime = std::filesystem::last_write_time(cliP, ec);
        cacheKey += "|" + std::to_string(static_cast<long long>(
                              std::chrono::duration_cast<std::chrono::nanoseconds>(mtime.time_since_epoch()).count()));
    }

    static std::mutex s_capMutex;
    static std::unordered_map<std::string, AgyCliCapabilities> s_capCache;
    {
        std::lock_guard<std::mutex> lock(s_capMutex);
        if (const auto it = s_capCache.find(cacheKey); it != s_capCache.end())
        {
            return it->second;
        }
    }

    const auto helpRun = RunCliProcessWin32(
        cli_path_utf8, {"--help"}, {}, {}, false, 8000, nullptr, {});
    const std::string helpLower = ToLowerAscii(helpRun.stdout_text + "\n" + helpRun.stderr_text);
    const bool looksLikeHelpText =
        !helpLower.empty() &&
        (helpRun.exit_code == 0 ||
         helpLower.find("--output-format") != std::string::npos ||
         helpLower.find("--print") != std::string::npos ||
         helpLower.find("usage") != std::string::npos);
    if (helpRun.launched && looksLikeHelpText)
    {
        caps.probed          = true;
        caps.has_print_p     = (helpLower.find("-p") != std::string::npos);
        caps.has_prompt_long = (helpLower.find("--prompt") != std::string::npos);
        caps.has_output_fmt  = (helpLower.find("--output-format") != std::string::npos);
        caps.has_stream_json = (helpLower.find("stream-json") != std::string::npos);
        if (helpLower.find("--resume") != std::string::npos)
        {
            caps.has_resume  = true;
            caps.resume_flag = "--resume";
        }
        else if (helpLower.find("--conversation") != std::string::npos)
        {
            caps.has_resume  = true;
            caps.resume_flag = "--conversation";
        }
        else
        {
            caps.has_resume = false;
        }
        caps.has_model             = (helpLower.find("--model") != std::string::npos);
        caps.has_effort            = (helpLower.find("--effort") != std::string::npos);
        caps.has_mode              = (helpLower.find("--mode") != std::string::npos);
        caps.has_mode_accept_edits = (helpLower.find("accept-edits") != std::string::npos);
        if (helpLower.find("--dangerously-skip-permissions") != std::string::npos)
        {
            caps.auto_approve_flag = "--dangerously-skip-permissions";
        }
        else if (helpLower.find("--yolo") != std::string::npos)
        {
            caps.auto_approve_flag = "--yolo";
        }
        else if (caps.has_mode)
        {
            caps.auto_approve_flag = "--mode";
            caps.auto_approve_arg  = caps.has_mode_accept_edits ? "accept-edits" : "auto";
        }
        else if (helpLower.find("--yes") != std::string::npos)
        {
            caps.auto_approve_flag = "--yes";
        }
        caps.has_sandbox = (helpLower.find("--sandbox") != std::string::npos);
    }

    {
        std::lock_guard<std::mutex> lock(s_capMutex);
        s_capCache[cacheKey] = caps;
    }
#else
    (void)cli_path_utf8;
#endif
    return caps;
}
}  // namespace

std::string FindAntigravityCliExePath(std::string_view custom_override)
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

    if (const std::string envCli = TrimCliCopy(GetEnvVarUtf8Local(L"LIXTEEN_AGY_CLI_EXE")); !envCli.empty())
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
        candidates.push_back(la / L"agy" / L"bin" / L"agy.exe");
        candidates.push_back(la / L"agy" / L"bin" / L"agy.cmd");
        candidates.push_back(la / L"Programs" / L"antigravity" / L"bin" / L"agy.exe");
        candidates.push_back(la / L"Programs" / L"antigravity" / L"bin" / L"agy.cmd");
        candidates.push_back(la / L"Programs" / L"Antigravity" / L"bin" / L"agy.exe");
        candidates.push_back(la / L"Programs" / L"Antigravity" / L"bin" / L"agy.cmd");
    }
    const std::string appData = GetEnvVarUtf8Local(L"APPDATA");
    if (!appData.empty())
    {
        const std::filesystem::path ad(Utf8ToWide(appData));
        candidates.push_back(ad / L"npm" / L"agy.cmd");
    }
    const std::string deskExe = FindAntigravityDesktopExePath();
    if (!deskExe.empty())
    {
        const std::filesystem::path deskDir = std::filesystem::path(Utf8ToWide(deskExe)).parent_path();
        candidates.push_back(deskDir / L"bin" / L"agy.exe");
        candidates.push_back(deskDir / L"bin" / L"agy.cmd");
    }

    for (const auto& cand : candidates)
    {
        if (const std::string hit = tryPath(cand); !hit.empty())
        {
            return hit;
        }
    }

    for (const wchar_t* binName : {L"agy.exe", L"agy.cmd"})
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
    (void)custom_override;
#endif
    return {};
}

AntigravityCliAuthStatus CheckAntigravityCliAuthStatus(
    std::string_view custom_override,
    int timeout_ms)
{
    AntigravityCliAuthStatus st;
    st.cli_path = FindAntigravityCliExePath(custom_override);
    if (st.cli_path.empty())
    {
        st.cli_installed = false;
        st.error_message = "未安装 Antigravity CLI (agy.exe)。";
        return st;
    }
    st.cli_installed = true;

#ifdef _WIN32
    const auto run = RunCliProcessWin32(
        st.cli_path, {"login", "--status"}, {}, {}, false, timeout_ms, nullptr, {});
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
        st.error_message = "检测 Antigravity 登录状态超时。";
        return st;
    }

    const std::string trimmedOut = TrimCliCopy(run.stdout_text);
    if (!trimmedOut.empty() && trimmedOut.front() == '{')
    {
        const auto j = nlohmann::json::parse(trimmedOut.begin(), trimmedOut.end(), nullptr, false);
        if (j.is_object())
        {
            const bool hasEmail = j.contains("email") && j["email"].is_string() && !j["email"].get<std::string>().empty();
            st.authenticated    = j.value("authenticated", j.value("logged_in", hasEmail));
            st.account_label    = j.value("email", j.value("account", ""));
            st.tier_label       = j.value("tier", j.value("plan", ""));
            if (!st.authenticated && st.error_message.empty())
            {
                st.error_message = j.value("message", "尚未登录 Antigravity 账号。");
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
        low.find("signed out") != std::string::npos ||
        low.find("login required") != std::string::npos ||
        low.find("please log in") != std::string::npos ||
        low.find("no active") != std::string::npos ||
        low.find("expired") != std::string::npos ||
        combined.find("未登录") != std::string::npos;

    // Extract email token if present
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

    if (low.find("ultra") != std::string::npos) st.tier_label = "Ultra";
    else if (low.find("enterprise") != std::string::npos) st.tier_label = "Enterprise";
    else if (low.find("pro") != std::string::npos) st.tier_label = "Pro";
    else if (low.find("free") != std::string::npos) st.tier_label = "Free";

    const bool positiveHit =
        !negativeHit &&
        run.exit_code == 0 &&
        (low.find("logged in") != std::string::npos ||
         low.find("authenticated") != std::string::npos ||
         low.find("signed in") != std::string::npos ||
         !st.account_label.empty() ||
         !st.tier_label.empty());

    st.authenticated = positiveHit;
    if (!st.authenticated)
    {
        st.error_message = !combined.empty() ? combined : "Antigravity CLI 尚未登录账号。";
    }
#else
    (void)timeout_ms;
#endif
    return st;
}

bool RunAntigravityCliInteractiveLogin(
    std::string_view cli_path_override,
    std::string* out_status,
    std::string* out_error,
    int timeout_ms)
{
    return RunCliInteractiveLoginCommon(
        cli_path_override,
        "未检测到 Antigravity CLI (agy)，请先点击「一键安装 Antigravity CLI」。",
        "未检测到有效 Antigravity 登录态，请在打开的终端或浏览器中完成 Google 账号授权。",
        {},
        FindAntigravityCliExePath,
        CheckAntigravityCliAuthStatus,
        out_status,
        out_error,
        timeout_ms);
}

bool LogoutAntigravityCli(
    std::string_view cli_path_override,
    std::string* out_error,
    int timeout_ms)
{
    const std::string cliPath = FindAntigravityCliExePath(cli_path_override);
    if (cliPath.empty())
    {
        if (out_error) *out_error = "未检测到 Antigravity CLI (agy)。";
        return false;
    }
#ifdef _WIN32
    const auto run = RunCliProcessWin32(
        cliPath, {"logout"}, {}, {}, false, timeout_ms, nullptr, {});
    if (!run.launched)
    {
        if (out_error) *out_error = run.error_message;
        return false;
    }
    if (run.timed_out)
    {
        if (out_error) *out_error = "退出 Antigravity 登录态超时。";
        return false;
    }
    if (run.exit_code != 0)
    {
        const std::string combined = TrimCliCopy(
            run.stdout_text + (run.stderr_text.empty() ? "" : ("\n" + run.stderr_text)));
        if (out_error) *out_error = !combined.empty() ? combined : "退出 Antigravity 账号失败。";
        return false;
    }
    return true;
#else
    (void)timeout_ms;
    if (out_error) *out_error = "仅支持 Windows。";
    return false;
#endif
}

bool QueryAntigravityCliCachedDownload(
    std::uint64_t* out_cached_bytes,
    std::uint64_t* out_total_bytes,
    std::string* out_version,
    const std::filesystem::path& staging_dir_override)
{
    if (out_cached_bytes) *out_cached_bytes = 0;
    if (out_total_bytes) *out_total_bytes = 0;
    if (out_version) out_version->clear();
#ifdef _WIN32
    const std::filesystem::path stagingDir = ResolveAgyStagingDir(staging_dir_override);
    return QueryStagingCachedDownloadInternal(
        stagingDir / L"agy_download.part",
        stagingDir / L"agy_download.part.json",
        out_cached_bytes,
        out_total_bytes,
        out_version);
#else
    (void)staging_dir_override;
    return false;
#endif
}

bool InstallAntigravityCliWithProgress(
    const AntigravityCliInstallOptions& opts,
    std::string* out_cli_path,
    std::string* out_log,
    std::string* out_error,
    const std::atomic<bool>* cancel_flag,
    const AntigravityCliInstallProgressCallback& progress_cb)
{
    if (out_cli_path) out_cli_path->clear();
    if (out_log) out_log->clear();
    if (out_error) out_error->clear();

#ifndef _WIN32
    (void)opts;
    (void)cancel_flag;
    (void)progress_cb;
    if (out_error) *out_error = "仅支持 Windows。";
    return false;
#else
    auto emitProgress = [&](const AntigravityCliInstallProgress& p) {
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

    const std::filesystem::path targetDir = ResolveAgyTargetDir(opts.target_dir_override);
    if (targetDir.empty())
    {
        if (out_error) *out_error = "无法定位用户 LOCALAPPDATA 安装目录。";
        return false;
    }
    const std::filesystem::path targetExe  = targetDir / L"agy.exe";
    const std::filesystem::path stagingDir = ResolveAgyStagingDir(opts.staging_dir_override);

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

    // 1. Fetch official release manifest JSON
    SYSTEM_INFO sysInfo{};
    GetNativeSystemInfo(&sysInfo);
    const std::string platform =
        (sysInfo.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) ? "windows_arm64" : "windows_amd64";
    const std::string manifestUrl =
        !opts.manifest_url_override.empty()
            ? opts.manifest_url_override
            : ("https://antigravity-cli-auto-updater-974169037036.us-central1.run.app/manifests/" + platform + ".json");

    {
        AntigravityCliInstallProgress p;
        p.phase       = "manifest";
        p.status_text = "正在获取 Antigravity CLI 官方版本清单...";
        emitProgress(p);
    }

    HttpRequestOutcome manifestHttp = ExecuteWinHttpGet(
        manifestUrl, {}, (std::min)(opts.stall_timeout_ms, 20000), false, {}, cancel_flag, &cancelReg);
    if (manifestHttp.cancelled || checkCancelled(out_error, "已暂停获取版本清单。"))
    {
        if (out_error && out_error->empty()) *out_error = "已暂停获取版本清单。";
        if (out_log) *out_log = logAccum;
        return false;
    }
    if (!manifestHttp.ok || manifestHttp.status_code < 200 || manifestHttp.status_code >= 300)
    {
        if (out_error)
        {
            *out_error = "获取官方版本清单失败" +
                         (manifestHttp.status_code > 0 ? (" (HTTP " + std::to_string(manifestHttp.status_code) + ")") : "") +
                         (manifestHttp.error_message.empty() ? "" : ("：" + manifestHttp.error_message));
        }
        if (out_log) *out_log = logAccum;
        return false;
    }

    const auto manifestJson = nlohmann::json::parse(manifestHttp.body, nullptr, false);
    if (!manifestJson.is_object())
    {
        if (out_error) *out_error = "官方版本清单 JSON 格式无效。";
        if (out_log) *out_log = logAccum;
        return false;
    }
    const std::string versionStr = TrimCliCopy(manifestJson.value("version", std::string()));
    const std::string downloadUrl = TrimCliCopy(manifestJson.value("url", std::string()));
    const std::string expectedSha512 = ToLowerAscii(TrimCliCopy(manifestJson.value("sha512", std::string())));
    if (downloadUrl.empty() || !IsValidHexSha512(expectedSha512))
    {
        if (out_error) *out_error = "官方版本清单缺少有效的下载链接或 SHA-512 校验值。";
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("Manifest resolved: version=" + versionStr + " url=" + downloadUrl);

    // 2. Check if already installed and matching official SHA-512
    std::error_code ec;
    if (!opts.force_reinstall && std::filesystem::exists(targetExe, ec) &&
        std::filesystem::file_size(targetExe, ec) > 0)
    {
        std::string       hashErr;
        const std::string existingSha = ComputeFileSha512Hex(targetExe, cancel_flag, &hashErr);
        if (!existingSha.empty() && existingSha == expectedSha512)
        {
            if (!opts.skip_post_install_cmd)
            {
                (void)RunCliProcessWin32(WideToUtf8(targetExe.wstring()), {"install"}, targetDir, {}, false, 20000);
                EnsureDirectoryInProcessAndUserPath(targetDir);
            }
            const std::string exeUtf8 = WideToUtf8(targetExe.wstring());
            if (out_cli_path) *out_cli_path = exeUtf8;
            AntigravityCliInstallProgress doneP;
            doneP.phase            = "done";
            doneP.version          = versionStr;
            const auto sz          = std::filesystem::file_size(targetExe, ec);
            doneP.downloaded_bytes = sz;
            doneP.total_bytes      = sz;
            doneP.status_text      = "Antigravity CLI v" + versionStr + " 已安装并校验通过。";
            emitProgress(doneP);
            appendLog("Existing binary matches SHA-512.");
            if (out_log) *out_log = logAccum;
            return true;
        }
    }

    // 3. Resumable Download
    const std::filesystem::path partPath = stagingDir / L"agy_download.part";
    const std::filesystem::path metaPath = stagingDir / L"agy_download.part.json";
    std::uint64_t               totalBytes = 0;
    std::string                 dlErr;
    if (!DownloadArtifactWithResumeWinHttp(
            downloadUrl, versionStr, "Antigravity CLI", "sha512", expectedSha512,
            stagingDir, partPath, metaPath, opts, cancel_flag, cancelReg, progress_cb,
            totalBytes, &dlErr))
    {
        if (out_error) *out_error = dlErr;
        if (out_log) *out_log = logAccum;
        return false;
    }

    // 4. SHA-512 Verification
    {
        AntigravityCliInstallProgress vp;
        vp.phase            = "verifying";
        vp.version          = versionStr;
        vp.downloaded_bytes = totalBytes;
        vp.total_bytes      = totalBytes;
        vp.status_text      = "正在校验 SHA-512 安全完整性签名...";
        emitProgress(vp);
    }
    std::string       hashErr;
    const std::string actualSha = ComputeFileSha512Hex(partPath, cancel_flag, &hashErr);
    if (actualSha.empty())
    {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (out_error) *out_error = "已暂停安装（断点缓存已保留）。";
        }
        else
        {
            if (out_error) *out_error = hashErr.empty() ? "SHA-512 校验失败。" : hashErr;
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    if (actualSha != expectedSha512)
    {
        std::filesystem::remove(partPath, ec);
        std::filesystem::remove(metaPath, ec);
        if (out_error)
        {
            *out_error = "安全校验失败：下载文件的 SHA-512 与官方清单不一致，已自动清理损坏缓存，请重试。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    appendLog("SHA-512 verified: " + actualSha);

    // 5. Atomic Deploy & Post-Install
    {
        AntigravityCliInstallProgress ip;
        ip.phase            = "installing";
        ip.version          = versionStr;
        ip.downloaded_bytes = totalBytes;
        ip.total_bytes      = totalBytes;
        ip.status_text      = "正在部署 agy.exe 到本地工作区并配置环境...";
        emitProgress(ip);
    }
    std::filesystem::create_directories(targetDir, ec);
    if (ec)
    {
        if (out_error) *out_error = "无法创建 CLI 安装目录：" + WideToUtf8(targetDir.wstring());
        if (out_log) *out_log = logAccum;
        return false;
    }
    if (!MoveFileExW(partPath.c_str(), targetExe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
    {
        const DWORD err = GetLastError();
        if (out_error)
        {
            *out_error = "部署 agy.exe 失败 (Win32 err=" + std::to_string(err) + ")，请确认无其他 agy 进程正在运行。";
        }
        if (out_log) *out_log = logAccum;
        return false;
    }
    std::filesystem::remove(metaPath, ec);
    const std::wstring zoneIdStream = targetExe.wstring() + L":Zone.Identifier";
    DeleteFileW(zoneIdStream.c_str());

    const std::string targetExeUtf8 = WideToUtf8(targetExe.wstring());
    if (!opts.skip_post_install_cmd)
    {
        const auto instRun = RunCliProcessWin32(targetExeUtf8, {"install"}, targetDir, {}, false, 20000);
        if (!instRun.stdout_text.empty()) appendLog(instRun.stdout_text);
        if (!instRun.stderr_text.empty()) appendLog(instRun.stderr_text);
        if (opts.target_dir_override.empty())
        {
            EnsureDirectoryInProcessAndUserPath(targetDir);
        }
    }

    if (out_cli_path) *out_cli_path = targetExeUtf8;
    if (out_log) *out_log = logAccum;
    {
        AntigravityCliInstallProgress dp;
        dp.phase            = "done";
        dp.version          = versionStr;
        dp.downloaded_bytes = totalBytes;
        dp.total_bytes      = totalBytes;
        dp.status_text      = "Antigravity CLI v" + versionStr + " 安装与 SHA-512 校验完成！";
        emitProgress(dp);
    }
    return true;
#endif
}

bool InstallAntigravityCliOfficial(
    std::string* out_cli_path,
    std::string* out_log,
    std::string* out_error,
    int timeout_ms)
{
    AntigravityCliInstallOptions opts;
    if (timeout_ms > 0)
    {
        opts.stall_timeout_ms = std::clamp(timeout_ms, 5000, 120000);
    }
    return InstallAntigravityCliWithProgress(opts, out_cli_path, out_log, out_error, nullptr, {});
}

bool ParseAntigravityStreamJsonLine(std::string_view line_utf8, AntigravityCliStreamEvent& out_evt)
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

    out_evt.session_id = j.value("session_id", j.value("conversation_id", j.value("thread_id", "")));
    if (out_evt.session_id.empty() && j.contains("step_update") && j["step_update"].is_object())
    {
        const auto& su = j["step_update"];
        out_evt.session_id = su.value("conversation_id", su.value("session_id", ""));
    }

    const std::string evtType = ToLowerAscii(j.value("type", j.value("event", "")));

    auto extractContentBlocks = [&](const nlohmann::json& obj) {
        if (!obj.is_object())
        {
            return;
        }
        if (obj.contains("text_delta") && obj["text_delta"].is_string())
        {
            out_evt.text_delta += obj["text_delta"].get<std::string>();
        }
        if (obj.contains("delta"))
        {
            if (obj["delta"].is_string())
            {
                out_evt.text_delta += obj["delta"].get<std::string>();
            }
            else if (obj["delta"].is_object())
            {
                const auto& d = obj["delta"];
                if (d.contains("text_delta") && d["text_delta"].is_string())
                {
                    out_evt.text_delta += d["text_delta"].get<std::string>();
                }
                else if (d.contains("text") && d["text"].is_string())
                {
                    out_evt.text_delta += d["text"].get<std::string>();
                }
            }
        }
        if (out_evt.text_delta.empty() && obj.contains("text") && obj["text"].is_string() &&
            evtType != "result" && evtType != "done")
        {
            out_evt.text_delta += obj["text"].get<std::string>();
        }
        if (obj.contains("tool_name") && obj["tool_name"].is_string())
        {
            out_evt.tool_name = obj["tool_name"].get<std::string>();
        }
        else if (obj.contains("tool_call") && obj["tool_call"].is_object())
        {
            out_evt.tool_name   = obj["tool_call"].value("name", obj["tool_call"].value("tool_name", ""));
            out_evt.tool_detail = obj["tool_call"].value("status", "");
        }
        if (obj.contains("content"))
        {
            if (obj["content"].is_string() && out_evt.text_delta.empty() &&
                evtType != "result" && evtType != "done")
            {
                out_evt.text_delta += obj["content"].get<std::string>();
            }
            else if (obj["content"].is_array())
            {
                for (const auto& blk : obj["content"])
                {
                    if (!blk.is_object())
                    {
                        continue;
                    }
                    const std::string btype = ToLowerAscii(blk.value("type", ""));
                    if (btype == "text" && blk.contains("text") && blk["text"].is_string())
                    {
                        out_evt.text_delta += blk["text"].get<std::string>();
                    }
                    else if ((btype == "tool_use" || btype == "tool_call") && out_evt.tool_name.empty())
                    {
                        out_evt.tool_name = blk.value("name", "");
                    }
                }
            }
        }
    };

    if (j.contains("step_update") && j["step_update"].is_object())
    {
        extractContentBlocks(j["step_update"]);
    }
    extractContentBlocks(j);
    if (j.contains("message") && j["message"].is_object())
    {
        extractContentBlocks(j["message"]);
    }

    if ((evtType == "tool_use" || evtType == "tool_call" || evtType == "tool_result") &&
        out_evt.tool_name.empty())
    {
        out_evt.tool_name = j.value("name", j.value("tool", ""));
    }

    if (evtType == "result" || evtType == "done" || evtType == "final")
    {
        out_evt.is_result = true;
        if (j.contains("result") && j["result"].is_string())
        {
            out_evt.final_result_text = j["result"].get<std::string>();
        }
        else if (j.contains("response") && j["response"].is_string())
        {
            out_evt.final_result_text = j["response"].get<std::string>();
        }
        else if (j.contains("output") && j["output"].is_string())
        {
            out_evt.final_result_text = j["output"].get<std::string>();
        }
        else if (j.contains("text") && j["text"].is_string())
        {
            out_evt.final_result_text = j["text"].get<std::string>();
        }
    }

    if (evtType == "error" || j.value("is_error", false))
    {
        out_evt.is_error = true;
        if (j.contains("error"))
        {
            out_evt.error_message = j["error"].is_string() ? j["error"].get<std::string>() : j["error"].dump();
        }
        else if (j.contains("message") && j["message"].is_string())
        {
            out_evt.error_message = j["message"].get<std::string>();
        }
    }
    return true;
}


AntigravityCliRunResult RunAntigravityCliPrompt(
    const AntigravityCliRunRequest& req,
    const std::atomic<bool>* cancel_flag,
    const AntigravityCliStreamCallback& stream_cb)
{
    AntigravityCliRunResult out;
    out.cli_path = FindAntigravityCliExePath(req.cli_path_override);
    if (out.cli_path.empty())
    {
        out.error_message =
            "未检测到 Antigravity CLI (agy)。请点击发送栏右侧齿轮或设置页中的「一键安装 Antigravity CLI」，"
            "安装并登录账号后即可直接在 Lixteen 侧栏复用 Antigravity 套餐对话与改图。";
        return out;
    }

#ifdef _WIN32
    const auto caps = ProbeAntigravityCliCapabilities(out.cli_path);
    const std::string initialModelTrimmed = TrimCliCopy(req.model_tier);
    const std::string initialEffortTrimmed =
        TrimCliCopy(req.reasoning_effort).empty()
            ? std::string{}
            : NormalizeAntigravityCliEffort(req.reasoning_effort, initialModelTrimmed);

    std::vector<std::pair<std::wstring, std::wstring>> extraEnv;
    if (!req.mcp_session_file_path.empty())
    {
        extraEnv.emplace_back(L"LIXTEEN_MCP_SESSION_FILE", req.mcp_session_file_path.wstring());
    }

    auto executeOnce = [&](const std::string& resumeId, const std::string& modelArg,
                           const std::string& effortArg, ProcessRunOutput& rawRun,
                           std::string& streamedReply, std::string& finalResultText,
                           std::string& capturedSessionId, std::string& streamErr,
                           std::string& plainStdoutAccum) {
        std::vector<std::string> args;
        const std::string promptArg = TruncateCliPromptUtf8Safe(req.prompt, 26000);
        args.push_back(caps.has_print_p ? "-p" : (caps.has_prompt_long ? "--prompt" : "-p"));
        args.push_back(promptArg);
        if (caps.has_output_fmt)
        {
            args.push_back("--output-format");
            args.push_back(caps.has_stream_json ? "stream-json" : "json");
        }
        const std::string lowerM = ToLowerAscii(TrimCliCopy(modelArg));
        const bool isExplicit =
            !lowerM.empty() && lowerM != "auto" && lowerM != "antigravity-desktop" && lowerM != "default";
        if (caps.has_model && isExplicit)
        {
            args.push_back("--model");
            args.push_back(TrimCliCopy(modelArg));
        }
        if (caps.has_effort && !effortArg.empty())
        {
            args.push_back("--effort");
            args.push_back(effortArg);
        }
        if (caps.has_resume && !resumeId.empty())
        {
            args.push_back(caps.resume_flag);
            args.push_back(resumeId);
        }
        if (!caps.auto_approve_flag.empty())
        {
            const bool isBypassFlag = caps.auto_approve_flag == "--dangerously-skip-permissions" ||
                                      caps.auto_approve_flag == "--yolo";
            if (isBypassFlag && !req.allow_unrestricted_autonomy && !caps.has_sandbox)
            {
                // No terminal sandbox flag available: fall back to --mode accept-edits when supported
                // so headless MCP canvas edits still run without granting unrestricted shell bypass.
                if (caps.has_mode)
                {
                    args.push_back("--mode");
                    args.push_back(caps.has_mode_accept_edits ? "accept-edits" : "auto");
                }
            }
            else
            {
                args.push_back(caps.auto_approve_flag);
                if (!caps.auto_approve_arg.empty())
                {
                    args.push_back(caps.auto_approve_arg);
                }
            }
        }
        else if (caps.has_mode)
        {
            args.push_back("--mode");
            args.push_back(caps.has_mode_accept_edits ? "accept-edits" : "auto");
        }
        if (caps.has_sandbox && !req.allow_unrestricted_autonomy)
        {
            // Terminal restrictions stay on so injected prompt text cannot run arbitrary shell commands.
            args.push_back("--sandbox");
        }

        const int timeoutMs = (std::max)(15, req.timeout_seconds) * 1000;
        rawRun = RunCliProcessWin32(
            out.cli_path,
            args,
            req.working_dir,
            extraEnv,
            false,
            timeoutMs,
            cancel_flag,
            [&](std::string_view line) {
                AntigravityCliStreamEvent evt;
                if (ParseAntigravityStreamJsonLine(line, evt))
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
            });
    };

    return ExecuteCliWithSessionRetryAndFallback<ProcessRunOutput>(
        req, out.cli_path, initialModelTrimmed, initialEffortTrimmed,
        "Antigravity CLI",
        "本机 Antigravity CLI 尚未登录账号或登录态已过期。请点击「登录 Antigravity 账号 (agy login)」完成授权后重试。",
        "antigravity-desktop",
        "gemini-4-hydrogen",
        NormalizeAntigravityCliEffort,
        [](std::string_view errLow) {
            return errLow.find("not available") != std::string_view::npos ||
                   errLow.find("model not found") != std::string_view::npos ||
                   errLow.find("unknown model") != std::string_view::npos ||
                   errLow.find("unsupported model") != std::string_view::npos ||
                   errLow.find("invalid model") != std::string_view::npos ||
                   errLow.find("plan does not") != std::string_view::npos ||
                   errLow.find("upgrade your plan") != std::string_view::npos ||
                   errLow.find("quota exceeded") != std::string_view::npos;
        },
        executeOnce);
#else
    (void)req;
    (void)cancel_flag;
    (void)stream_cb;
    out.error_message = "仅支持 Windows。";
    return out;
#endif
}

std::string FindAntigravityDesktopExePath(std::string_view custom_override)
{
#ifdef _WIN32
    std::vector<std::filesystem::path> candidates;
    const std::string                  ov = TrimAscii(custom_override);
    if (!ov.empty())
    {
        const std::filesystem::path ovPath(Utf8ToWide(ov));
        candidates.push_back(ovPath);
        candidates.push_back(ovPath / L"Antigravity.exe");
    }

    auto readEnvPath = [](const wchar_t* name) -> std::filesystem::path
    {
        wchar_t buf[MAX_PATH]{};
        const DWORD len = GetEnvironmentVariableW(name, buf, MAX_PATH);
        if (len > 0 && len < MAX_PATH)
        {
            return std::filesystem::path(std::wstring_view(buf, len));
        }
        return {};
    };

    const std::filesystem::path localApp   = readEnvPath(L"LOCALAPPDATA");
    const std::filesystem::path progFiles  = readEnvPath(L"ProgramFiles");
    const std::filesystem::path progFiles86 = readEnvPath(L"ProgramFiles(x86)");
    if (!localApp.empty())
    {
        candidates.push_back(localApp / L"Programs" / L"antigravity" / L"Antigravity.exe");
        candidates.push_back(localApp / L"Antigravity" / L"Antigravity.exe");
    }
    if (!progFiles.empty())
    {
        candidates.push_back(progFiles / L"Antigravity" / L"Antigravity.exe");
    }
    if (!progFiles86.empty())
    {
        candidates.push_back(progFiles86 / L"Antigravity" / L"Antigravity.exe");
    }

    for (const auto& cand : candidates)
    {
        if (IsExistingRegularFile(cand))
        {
            return WideToUtf8(cand.wstring());
        }
    }

    wchar_t pathBuf[MAX_PATH]{};
    const DWORD spLen = SearchPathW(nullptr, L"Antigravity.exe", nullptr, MAX_PATH, pathBuf, nullptr);
    if (spLen > 0 && spLen < MAX_PATH)
    {
        const std::filesystem::path spPath(std::wstring_view(pathBuf, spLen));
        if (IsExistingRegularFile(spPath))
        {
            return WideToUtf8(spPath.wstring());
        }
    }

    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
    {
        const std::string ap = TryReadRegistryString(
            root, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\Antigravity.exe", nullptr);
        if (!ap.empty())
        {
            const std::filesystem::path regPath(Utf8ToWide(ap));
            if (IsExistingRegularFile(regPath))
            {
                return WideToUtf8(regPath.wstring());
            }
        }
    }

    const wchar_t* uninstallRoots[] = {
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        L"Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
    };
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
    {
        for (const wchar_t* uninstKey : uninstallRoots)
        {
            HKEY hParent = nullptr;
            if (RegOpenKeyExW(root, uninstKey, 0, KEY_READ, &hParent) != ERROR_SUCCESS || !hParent)
            {
                continue;
            }
            for (DWORD idx = 0;; ++idx)
            {
                wchar_t subName[256]{};
                DWORD   subLen = static_cast<DWORD>(std::size(subName));
                if (RegEnumKeyExW(hParent, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr) !=
                    ERROR_SUCCESS)
                {
                    break;
                }
                const std::wstring fullSub = std::wstring(uninstKey) + L"\\" + subName;
                const std::string  disp    = TryReadRegistryString(root, fullSub.c_str(), L"DisplayName");
                if (ToLowerAscii(disp).find("antigravity") == std::string::npos)
                {
                    continue;
                }
                const std::string loc = TryReadRegistryString(root, fullSub.c_str(), L"InstallLocation");
                if (!loc.empty())
                {
                    const std::filesystem::path p = std::filesystem::path(Utf8ToWide(loc)) / L"Antigravity.exe";
                    if (IsExistingRegularFile(p))
                    {
                        RegCloseKey(hParent);
                        return WideToUtf8(p.wstring());
                    }
                }
                std::string icon = TryReadRegistryString(root, fullSub.c_str(), L"DisplayIcon");
                if (const std::size_t comma = icon.find(','); comma != std::string::npos)
                {
                    icon.resize(comma);
                }
                icon = TrimAscii(icon);
                if (icon.size() >= 2 && icon.front() == '"' && icon.back() == '"')
                {
                    icon = icon.substr(1, icon.size() - 2);
                }
                if (!icon.empty())
                {
                    const std::filesystem::path ip(Utf8ToWide(icon));
                    if (IsExistingRegularFile(ip))
                    {
                        RegCloseKey(hParent);
                        return WideToUtf8(ip.wstring());
                    }
                }
            }
            RegCloseKey(hParent);
        }
    }
#else
    (void)custom_override;
#endif
    return {};
}

bool LaunchOrFocusAntigravityDesktop(
    std::string_view desktop_exe_utf8,
    const std::filesystem::path& workspace_dir,
    std::string* out_error)
{
    if (out_error)
    {
        out_error->clear();
    }
#ifndef _WIN32
    (void)desktop_exe_utf8;
    (void)workspace_dir;
    if (out_error)
    {
        *out_error = "Antigravity Desktop integration requires Windows";
    }
    return false;
#else
    const std::string resolvedExe = FindAntigravityDesktopExePath(desktop_exe_utf8);
    if (resolvedExe.empty())
    {
        if (out_error)
        {
            *out_error = "未检测到本机 Antigravity 桌面端 (Antigravity.exe)，请确认已安装 Antigravity 或在设置中手动指定程序路径。";
        }
        return false;
    }

    const std::wstring exeW = Utf8ToWide(resolvedExe);
    std::error_code    ec;
    const bool         hasWorkspace =
        !workspace_dir.empty() && std::filesystem::exists(workspace_dir, ec) &&
        std::filesystem::is_directory(workspace_dir, ec);

    // If no specific workspace is requested and desktop window is already open, focus it cleanly.
    if (!hasWorkspace)
    {
        FocusDesktopEnumCtx ctx;
        ctx.target_exe_lower = NormalizeWin32PathLower(exeW);
        EnumWindows(EnumAntigravityDesktopProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.matched_hwnd != nullptr)
        {
            if (IsIconic(ctx.matched_hwnd))
            {
                ShowWindow(ctx.matched_hwnd, SW_RESTORE);
            }
            SetForegroundWindow(ctx.matched_hwnd);
            return true;
        }
    }

    AllowSetForegroundWindow(ASFW_ANY);
    std::wstring cmdLine = QuoteWin32Arg(exeW);
    if (hasWorkspace)
    {
        cmdLine += L" " + QuoteWin32Arg(workspace_dir.wstring());
    }

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;

    PROCESS_INFORMATION pi{};
    const BOOL          ok = CreateProcessW(
        exeW.c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NEW_PROCESS_GROUP,
        nullptr,
        hasWorkspace ? workspace_dir.c_str() : nullptr,
        &si,
        &pi);
    if (!ok)
    {
        if (out_error)
        {
            *out_error = "启动 Antigravity 桌面端失败 (Win32 err=" + std::to_string(GetLastError()) + ")";
        }
        return false;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    // Also restore an existing top-level Antigravity window if single-instance forwarding keeps it iconic.
    FocusDesktopEnumCtx ctx;
    ctx.target_exe_lower = NormalizeWin32PathLower(exeW);
    EnumWindows(EnumAntigravityDesktopProc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.matched_hwnd != nullptr)
    {
        if (IsIconic(ctx.matched_hwnd))
        {
            ShowWindow(ctx.matched_hwnd, SW_RESTORE);
        }
        SetForegroundWindow(ctx.matched_hwnd);
    }
    return true;
#endif
}


}  // namespace lixteen::ai
