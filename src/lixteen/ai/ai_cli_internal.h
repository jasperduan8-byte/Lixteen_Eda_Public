#pragma once

#include "ai/ai_internal.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winhttp.h>
#endif

namespace lixteen::ai::cli_detail
{

inline std::string TrimCliCopy(std::string_view sv)
{
    return detail::TrimAscii(sv);
}

std::string TruncateCliPromptUtf8Safe(std::string_view prompt, std::size_t max_bytes);

struct ProcessRunOutput
{
    bool        launched  = false;
    bool        cancelled = false;
    bool        timed_out = false;
    int         exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
    std::string error_message;
};

bool IsExistingRegularFile(const std::filesystem::path& p);
bool IsValidHexSha512(std::string_view s);
bool IsValidHexSha256(std::string_view s);

std::string ComputeFileSha512Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError);

std::string ComputeFileSha256Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError);

ProcessRunOutput RunCliProcessUtf8(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::string, std::string>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag = nullptr,
    const std::function<void(std::string_view)>& on_stdout_line = {},
    const std::vector<std::string>& extra_env_removals = {});

#ifdef _WIN32

struct ActiveWinHttpReqSlot
{
    std::mutex mutex;
    HINTERNET  hReq    = nullptr;
    bool       aborted = false;
};

class WinHttpCancelRegistry
{
public:
    std::shared_ptr<ActiveWinHttpReqSlot> Register(HINTERNET hReq)
    {
        auto slot  = std::make_shared<ActiveWinHttpReqSlot>();
        slot->hReq = hReq;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_slots.erase(
            std::remove_if(m_slots.begin(), m_slots.end(), [](const std::weak_ptr<ActiveWinHttpReqSlot>& w) {
                return w.expired();
            }),
            m_slots.end());
        m_slots.push_back(slot);
        return slot;
    }

    void AbortAll()
    {
        std::vector<std::shared_ptr<ActiveWinHttpReqSlot>> active;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (const auto& w : m_slots)
            {
                if (auto s = w.lock())
                {
                    active.push_back(std::move(s));
                }
            }
        }
        for (const auto& s : active)
        {
            HINTERNET toClose = nullptr;
            {
                std::lock_guard<std::mutex> sl(s->mutex);
                s->aborted = true;
                toClose    = std::exchange(s->hReq, nullptr);
            }
            if (toClose)
            {
                WinHttpCloseHandle(toClose);
            }
        }
    }

private:
    std::mutex                                       m_mutex;
    std::vector<std::weak_ptr<ActiveWinHttpReqSlot>> m_slots;
};

struct HttpRequestOutcome
{
    bool          ok                 = false;
    bool          cancelled          = false;
    int           status_code        = 0;
    std::string   body;
    std::string   content_range;
    std::uint64_t content_length     = 0;
    bool          has_content_length = false;
    std::string   final_url;
    std::string   error_message;
};

std::wstring NormalizeWin32PathLower(std::wstring_view p);
std::string TryReadRegistryString(HKEY root, const wchar_t* subKey, const wchar_t* valueName);
std::string GetEnvVarUtf8Local(const wchar_t* name);
std::wstring QuoteWin32Arg(const std::wstring& arg);

ProcessRunOutput RunCliProcessWin32(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::wstring, std::wstring>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag = nullptr,
    const std::function<void(std::string_view)>& on_stdout_line = {},
    const std::vector<std::wstring>& extra_env_removals = {});

HttpRequestOutcome ExecuteWinHttpGet(
    const std::string& urlUtf8,
    const std::string& rangeHeaderUtf8,
    int stallTimeoutMs,
    bool headersOnly,
    const std::function<bool(const char* data, DWORD len)>& onChunk,
    const std::atomic<bool>* cancelFlag,
    WinHttpCancelRegistry* cancelReg);

void EnsureDirectoryInProcessAndUserPath(const std::filesystem::path& dirPath);

bool WriteDownloadMetaJsonAtomic(
    const std::filesystem::path& metaPath,
    const nlohmann::json& j,
    std::string* outErr = nullptr);

bool QueryStagingCachedDownloadInternal(
    const std::filesystem::path& partPath,
    const std::filesystem::path& metaPath,
    std::uint64_t* out_cached_bytes,
    std::uint64_t* out_total_bytes,
    std::string* out_version);

bool DownloadArtifactWithResumeWinHttp(
    const std::string& downloadUrl,
    const std::string& versionStr,
    const std::string& displayCliName,
    const std::string& hashFieldName,
    const std::string& expectedHashHex,
    const std::filesystem::path& stagingDir,
    const std::filesystem::path& partPath,
    const std::filesystem::path& metaPath,
    const AntigravityCliInstallOptions& opts,
    const std::atomic<bool>* cancel_flag,
    WinHttpCancelRegistry& cancelReg,
    const AntigravityCliInstallProgressCallback& progress_cb,
    std::uint64_t& outTotalBytes,
    std::string* outError);

#else

std::string GetEnvVarUtf8Posix(const char* name);
std::filesystem::path ResolvePosixHomeDir();
std::filesystem::path ExpandPosixUserPath(std::string_view raw_utf8);
bool IsExistingExecutableFilePosix(const std::filesystem::path& p);
std::string FindExecutableOnPosixPath(
    std::string_view bin_name,
    const std::vector<std::filesystem::path>& extra_dirs = {});

ProcessRunOutput RunCliProcessPosix(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::string, std::string>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag = nullptr,
    const std::function<void(std::string_view)>& on_stdout_line = {},
    const std::vector<std::string>& extra_env_removals = {});

bool FetchUrlTextCurlPosix(
    const std::string& url,
    int timeout_ms,
    std::string& out_body,
    int* out_http_status,
    const std::atomic<bool>* cancel_flag,
    std::string* out_error);

bool DownloadFileCurlPosix(
    const std::string& url,
    const std::filesystem::path& dest_part,
    std::uint64_t& out_total_bytes,
    int stall_timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, double speed_bps)>& on_progress,
    std::string* out_error);

#endif  // _WIN32

template <typename FindExeFn, typename CheckAuthFn>
bool RunCliInteractiveLoginCommon(
    std::string_view                cli_path_override,
    const char*                     not_found_err,
    const char*                     login_fallback_err,
    const std::vector<std::string>& env_removals,
    FindExeFn&&                     find_exe_fn,
    CheckAuthFn&&                   check_auth_fn,
    std::string*                    out_status,
    std::string*                    out_error,
    int                             timeout_ms)
{
    const std::string cliPath = find_exe_fn(cli_path_override);
    if (cliPath.empty())
    {
        if (out_error)
        {
            *out_error = not_found_err;
        }
        return false;
    }

    const auto run = RunCliProcessUtf8(
        cliPath, {"login"}, {}, {}, true, timeout_ms, nullptr, {}, env_removals);
    if (!run.launched)
    {
        if (out_error) *out_error = run.error_message;
        return false;
    }
    const auto postStatus = check_auth_fn(cliPath, 10000);
    if (out_status)
    {
        const bool needTier = !postStatus.tier_label.empty() &&
                              postStatus.account_label.find(postStatus.tier_label) == std::string::npos;
        *out_status = !postStatus.account_label.empty()
                          ? (postStatus.account_label + (needTier ? (" · " + postStatus.tier_label) : std::string{}))
                          : postStatus.raw_status;
    }
    if (!postStatus.authenticated)
    {
        if (out_error)
        {
            *out_error = !postStatus.error_message.empty() ? postStatus.error_message : login_fallback_err;
        }
        return false;
    }
    return true;
}

template <typename ProcessRunOutT>
AntigravityCliRunResult ExecuteCliWithSessionRetryAndFallback(
    const AntigravityCliRunRequest& req,
    const std::string&              cli_path,
    const std::string&              initial_model,
    const std::string&              initial_effort,
    const char*                     cli_display_name,
    const char*                     login_prompt_hint,
    const char*                     implicit_model_alias,
    const char*                     fallback_model,
    const std::function<std::string(std::string_view, std::string_view)>& normalize_effort_fn,
    const std::function<bool(std::string_view err_low)>&                  is_plan_unavail_fn,
    const std::function<void(const std::string& resume_id,
                             const std::string& model_arg,
                             const std::string& effort_arg,
                             ProcessRunOutT&    raw_run,
                             std::string&       streamed_reply,
                             std::string&       final_result_text,
                             std::string&       captured_session_id,
                             std::string&       stream_err,
                             std::string&       plain_stdout)>& execute_once)
{
    using detail::ToLowerAscii;

    AntigravityCliRunResult out;
    out.cli_path = cli_path;

    ProcessRunOutT rawRun;
    std::string    streamedReply;
    std::string    finalResultText;
    std::string    capturedSessionId;
    std::string    streamErr;
    std::string    plainStdoutAccum;

    auto resetRunBuffers = [&]() {
        streamedReply.clear();
        finalResultText.clear();
        capturedSessionId.clear();
        streamErr.clear();
        plainStdoutAccum.clear();
    };

    execute_once(req.resume_session_id, initial_model, initial_effort,
                 rawRun, streamedReply, finalResultText, capturedSessionId, streamErr, plainStdoutAccum);

    // Retry once without `--resume` if stale session fails (and it wasn't an auth failure).
    if (!req.resume_session_id.empty() && !rawRun.cancelled && !rawRun.timed_out && rawRun.exit_code != 0)
    {
        const std::string errLow =
            ToLowerAscii(streamErr + "\n" + rawRun.stderr_text + "\n" + plainStdoutAccum);
        if (errLow.find("not logged") == std::string::npos &&
            errLow.find("unauthenticated") == std::string::npos)
        {
            resetRunBuffers();
            execute_once("", initial_model, initial_effort,
                         rawRun, streamedReply, finalResultText, capturedSessionId, streamErr, plainStdoutAccum);
            if (rawRun.exit_code != 0)
            {
                out.resume_failed = true;
            }
        }
    }

    // Transparent single fallback when explicit flagship tier is unavailable on current plan.
    {
        const std::string initialLow = ToLowerAscii(initial_model);
        const bool wasExplicit = !initialLow.empty() && initialLow != "auto" &&
                                 initialLow != implicit_model_alias && initialLow != "default";
        if (wasExplicit && initialLow != fallback_model &&
            !rawRun.cancelled && !rawRun.timed_out && rawRun.exit_code != 0)
        {
            const std::string errLow =
                ToLowerAscii(streamErr + "\n" + rawRun.stderr_text + "\n" + plainStdoutAccum);
            const bool isAuthErr = errLow.find("not logged") != std::string::npos ||
                                   errLow.find("unauthenticated") != std::string::npos ||
                                   errLow.find("login required") != std::string::npos;
            if (!isAuthErr && is_plan_unavail_fn(errLow))
            {
                const std::string fbEff =
                    initial_effort.empty() ? std::string{} : normalize_effort_fn(initial_effort, fallback_model);
                resetRunBuffers();
                execute_once("", fallback_model, fbEff,
                             rawRun, streamedReply, finalResultText, capturedSessionId, streamErr, plainStdoutAccum);
            }
        }
    }

    out.cancelled       = rawRun.cancelled;
    out.exit_code       = rawRun.exit_code;
    out.session_id      = capturedSessionId;
    out.raw_stderr      = TrimCliCopy(rawRun.stderr_text);
    out.assistant_reply = !finalResultText.empty()
                              ? finalResultText
                              : (!streamedReply.empty() ? streamedReply : TrimCliCopy(plainStdoutAccum));

    if (out.cancelled)
    {
        out.error_message = std::string("已取消本轮 ") + cli_display_name + " 执行";
        return out;
    }
    if (!rawRun.launched || rawRun.timed_out)
    {
        out.error_message = rawRun.error_message;
        return out;
    }

    const std::string diagLow =
        ToLowerAscii(streamErr + "\n" + out.raw_stderr + "\n" + out.assistant_reply);
    if (rawRun.exit_code != 0 &&
        (diagLow.find("not logged") != std::string::npos ||
         diagLow.find("unauthenticated") != std::string::npos ||
         diagLow.find("login required") != std::string::npos ||
         diagLow.find("unauthorized") != std::string::npos))
    {
        out.error_message = login_prompt_hint;
        return out;
    }

    if (rawRun.exit_code != 0 || (!streamErr.empty() && out.assistant_reply.empty()))
    {
        out.error_message =
            !streamErr.empty()
                ? streamErr
                : (!out.raw_stderr.empty()
                       ? out.raw_stderr
                       : (!out.assistant_reply.empty()
                              ? out.assistant_reply
                              : (std::string(cli_display_name) + " 执行失败 (exit=" +
                                 std::to_string(rawRun.exit_code) + ")")));
        return out;
    }

    out.ok = !out.assistant_reply.empty() || rawRun.exit_code == 0;
    if (!out.ok && out.error_message.empty())
    {
        out.error_message = std::string(cli_display_name) + " 未返回有效响应内容。";
    }
    return out;
}

}  // namespace lixteen::ai::cli_detail
