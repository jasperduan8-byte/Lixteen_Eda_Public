#include "ai/ai_cli_internal.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <bcrypt.h>
#include <winhttp.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <CFNetwork/CFNetwork.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <crt_externs.h>
#else
extern "C" {
extern char** environ;
}
#endif
#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
#include <curl/curl.h>
#endif
#endif

namespace lixteen::ai
{
#ifdef _WIN32
namespace
{
using namespace lixteen::ai::detail;
using lixteen::ai::cli_detail::TrimCliCopy;

std::string NormalizeProxyValue(std::string_view raw)
{
    std::string s = TrimCliCopy(raw);
    if (s.empty())
    {
        return {};
    }
    if (s.find(';') != std::string::npos)
    {
        std::string httpsVal;
        std::string httpVal;
        std::string firstNonSocks;
        std::size_t pos = 0;
        while (pos <= s.size())
        {
            const std::size_t semi = s.find(';', pos);
            const std::string part = TrimCliCopy(
                semi == std::string::npos ? std::string_view(s).substr(pos)
                                          : std::string_view(s).substr(pos, semi - pos));
            pos = (semi == std::string::npos) ? (s.size() + 1) : (semi + 1);
            if (part.empty())
            {
                continue;
            }
            const std::string low = ToLowerAscii(part);
            if (low.rfind("https=", 0) == 0)
            {
                httpsVal = TrimCliCopy(std::string_view(part).substr(6));
            }
            else if (low.rfind("http=", 0) == 0)
            {
                httpVal = TrimCliCopy(std::string_view(part).substr(5));
            }
            else if (low.rfind("socks=", 0) != 0 && firstNonSocks.empty())
            {
                firstNonSocks = part;
            }
        }
        s = !httpsVal.empty() ? httpsVal : (!httpVal.empty() ? httpVal : firstNonSocks);
    }
    else
    {
        const std::string low = ToLowerAscii(s);
        if (low.rfind("https=", 0) == 0)
        {
            s = TrimCliCopy(std::string_view(s).substr(6));
        }
        else if (low.rfind("http=", 0) == 0)
        {
            s = TrimCliCopy(std::string_view(s).substr(5));
        }
    }
    if (s.empty())
    {
        return {};
    }
    if (s.find("://") == std::string::npos)
    {
        s = "http://" + s;
    }
    return s;
}

}  // namespace
#endif

std::string DetectWindowsSystemHttpProxyUrl()
{
#ifdef _WIN32
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ieCfg{};
    if (WinHttpGetIEProxyConfigForCurrentUser(&ieCfg))
    {
        std::string rawProxy;
        if (ieCfg.lpszProxy)
        {
            rawProxy = WideToUtf8(ieCfg.lpszProxy);
        }
        if (ieCfg.lpszAutoConfigUrl) GlobalFree(ieCfg.lpszAutoConfigUrl);
        if (ieCfg.lpszProxy) GlobalFree(ieCfg.lpszProxy);
        if (ieCfg.lpszProxyBypass) GlobalFree(ieCfg.lpszProxyBypass);
        const std::string normalized = NormalizeProxyValue(rawProxy);
        if (!normalized.empty())
        {
            return normalized;
        }
    }

    DWORD proxyEnable = 0;
    DWORD dwSize      = sizeof(proxyEnable);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            L"ProxyEnable",
            RRF_RT_REG_DWORD,
            nullptr,
            &proxyEnable,
            &dwSize) == ERROR_SUCCESS &&
        proxyEnable == 1)
    {
        wchar_t buf[1024]{};
        DWORD   bufBytes = sizeof(buf);
        if (RegGetValueW(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                L"ProxyServer",
                RRF_RT_REG_SZ,
                nullptr,
                buf,
                &bufBytes) == ERROR_SUCCESS)
        {
            return NormalizeProxyValue(WideToUtf8(buf));
        }
    }
#elif defined(__APPLE__)
    CFDictionaryRef proxies = CFNetworkCopySystemProxySettings();
    if (proxies)
    {
        auto readProxy = [&](CFStringRef enableKey, CFStringRef hostKey, CFStringRef portKey,
                             const char* scheme) -> std::string {
            const void* enVal   = CFDictionaryGetValue(proxies, enableKey);
            int         enabled = 0;
            if (!enVal || CFGetTypeID(enVal) != CFNumberGetTypeID() ||
                !CFNumberGetValue(static_cast<CFNumberRef>(enVal), kCFNumberIntType, &enabled) ||
                enabled == 0)
            {
                return {};
            }
            const void* hostVal = CFDictionaryGetValue(proxies, hostKey);
            if (!hostVal || CFGetTypeID(hostVal) != CFStringGetTypeID())
            {
                return {};
            }
            char hostBuf[512]{};
            if (!CFStringGetCString(static_cast<CFStringRef>(hostVal), hostBuf, sizeof(hostBuf),
                                    kCFStringEncodingUTF8) ||
                hostBuf[0] == '\0')
            {
                return {};
            }
            int         port    = 0;
            const void* portVal = CFDictionaryGetValue(proxies, portKey);
            if (portVal && CFGetTypeID(portVal) == CFNumberGetTypeID())
            {
                CFNumberGetValue(static_cast<CFNumberRef>(portVal), kCFNumberIntType, &port);
            }
            std::string out = std::string(scheme) + hostBuf;
            if (port > 0 && port <= 65535)
            {
                out += ":" + std::to_string(port);
            }
            return out;
        };

        std::string found = readProxy(
            kCFNetworkProxiesHTTPSEnable, kCFNetworkProxiesHTTPSProxy, kCFNetworkProxiesHTTPSPort, "http://");
        if (found.empty())
        {
            found = readProxy(
                kCFNetworkProxiesHTTPEnable, kCFNetworkProxiesHTTPProxy, kCFNetworkProxiesHTTPPort, "http://");
        }
        if (found.empty())
        {
            found = readProxy(
                kCFNetworkProxiesSOCKSEnable, kCFNetworkProxiesSOCKSProxy, kCFNetworkProxiesSOCKSPort, "socks5h://");
        }
        CFRelease(proxies);
        if (!found.empty())
        {
            return found;
        }
    }
    for (const char* env : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
    {
        if (const char* v = std::getenv(env); v && *v)
        {
            return cli_detail::TrimCliCopy(v);
        }
    }
#else
    for (const char* env : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
    {
        if (const char* v = std::getenv(env); v && *v)
        {
            return cli_detail::TrimCliCopy(v);
        }
    }
#endif
    return {};
}

namespace cli_detail
{
using namespace lixteen::ai::detail;

namespace
{
#ifdef _WIN32
std::string SanitizeArgForCmdWrapper(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char ch : s)
    {
        if (ch == '\r')
        {
            continue;
        }
        if (ch == '\n')
        {
            out.push_back(' ');
            continue;
        }
        out.push_back(ch);
    }
    return out;
}

// Caret-escapes every cmd.exe metacharacter (including quotes and spaces) so that cmd never
// enters a quoted state and treats every byte of the argument literally. Applied twice for
// batch files because the batch re-parses %* once more (same approach as cross-spawn).
std::wstring CaretEscapeForCmd(const std::wstring& s)
{
    static constexpr std::wstring_view kMeta = L"()[]%!^\"`<>&|;, *?=\t";
    std::wstring out;
    out.reserve(s.size() * 2);
    for (wchar_t ch : s)
    {
        if (kMeta.find(ch) != std::wstring_view::npos)
        {
            out.push_back(L'^');
        }
        out.push_back(ch);
    }
    return out;
}

std::wstring QuoteWin32ArgAlways(const std::wstring& arg)
{
    std::wstring quoted = QuoteWin32Arg(arg);
    if (quoted.empty() || quoted.front() != L'"')
    {
        quoted = L"\"" + quoted + L"\"";
    }
    return quoted;
}

std::wstring EscapeArgForBatchFile(const std::string& arg_utf8)
{
    return CaretEscapeForCmd(CaretEscapeForCmd(QuoteWin32ArgAlways(Utf8ToWide(SanitizeArgForCmdWrapper(arg_utf8)))));
}

// Searches PATH (only PATH, never the current directory) for an executable.
std::filesystem::path FindExecutableOnPathOnly(const wchar_t* exeName)
{
    const DWORD need = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (need == 0)
    {
        return {};
    }
    std::wstring pathVar(need, L'\0');
    const DWORD got = GetEnvironmentVariableW(L"PATH", pathVar.data(), need);
    pathVar.resize(got);
    std::size_t start = 0;
    while (start <= pathVar.size())
    {
        std::size_t end = pathVar.find(L';', start);
        if (end == std::wstring::npos)
        {
            end = pathVar.size();
        }
        std::wstring dir = pathVar.substr(start, end - start);
        if (!dir.empty() && dir.front() == L'"' && dir.back() == L'"' && dir.size() >= 2)
        {
            dir = dir.substr(1, dir.size() - 2);
        }
        if (!dir.empty() && !(dir.size() >= 2 && dir[0] == L'\\' && dir[1] == L'\\'))
        {
            std::error_code ec;
            const std::filesystem::path cand = std::filesystem::path(dir) / exeName;
            if (std::filesystem::is_regular_file(cand, ec) && !ec)
            {
                return cand;
            }
        }
        start = end + 1;
    }
    return {};
}

// Resolves an npm cmd-shim (e.g. %APPDATA%\npm\codex.cmd) OR an Electron CLI cmd-wrapper
// (e.g. %LOCALAPPDATA%\Programs\Antigravity\bin\agy.cmd -> Antigravity.exe + cli.js with
// ELECTRON_RUN_AS_NODE=1) directly to its native executable + JS entry so the CLI can be
// launched directly via CreateProcessW(CREATE_NO_WINDOW) without spawning cmd.exe.
bool ResolveNpmOrElectronCmdShim(const std::filesystem::path& shim,
                                 std::filesystem::path&       runnerExe,
                                 std::filesystem::path&       scriptPath,
                                 bool&                        needsElectronRunAsNode)
{
    needsElectronRunAsNode = false;
    std::ifstream in(shim, std::ios::binary);
    if (!in)
    {
        return false;
    }
    std::string text(64 * 1024, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(in.gcount()));

    // Case A: Electron CLI wrapper (e.g. agy.cmd: "%~dp0..\Antigravity.exe" "%~dp0..\resources\app\out\cli.js" %*)
    if (text.find("ELECTRON_RUN_AS_NODE=1") != std::string::npos)
    {
        const std::string_view pfx = "\"%~dp0";
        const std::size_t e1 = text.find(pfx);
        if (e1 != std::string::npos)
        {
            const std::size_t e1End = text.find('"', e1 + pfx.size());
            if (e1End != std::string::npos)
            {
                const std::string relExe = text.substr(e1 + pfx.size(), e1End - (e1 + pfx.size()));
                const std::size_t s1     = text.find(pfx, e1End + 1);
                if (s1 != std::string::npos)
                {
                    const std::size_t s1End = text.find('"', s1 + pfx.size());
                    if (s1End != std::string::npos)
                    {
                        const std::string relJs = text.substr(s1 + pfx.size(), s1End - (s1 + pfx.size()));
                        std::size_t after = s1End + 1;
                        while (after < text.size() && (text[after] == ' ' || text[after] == '\t'))
                            ++after;
                        if (text.compare(after, 2, "%*") == 0 &&
                            EndsWithInsensitiveAscii(relExe, ".exe") &&
                            EndsWithInsensitiveAscii(relJs, ".js") &&
                            relExe.find('%') == std::string::npos &&
                            relJs.find('%') == std::string::npos)
                        {
                            std::error_code ec;
                            const auto candExe = std::filesystem::weakly_canonical(
                                shim.parent_path() / std::filesystem::path(Utf8ToWide(relExe)), ec);
                            const auto candJs = std::filesystem::weakly_canonical(
                                shim.parent_path() / std::filesystem::path(Utf8ToWide(relJs)), ec);
                            if (std::filesystem::is_regular_file(candExe, ec) &&
                                std::filesystem::is_regular_file(candJs, ec))
                            {
                                runnerExe              = candExe;
                                scriptPath             = candJs;
                                needsElectronRunAsNode = true;
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }

    // Case B: npm shims referencing "%dp0%\rel\path.js" %* (or "%~dp0\rel\path.js" %*).
    for (const std::string_view marker : {std::string_view("\"%dp0%\\"), std::string_view("\"%~dp0\\")})
    {
        std::size_t pos = 0;
        while ((pos = text.find(marker, pos)) != std::string::npos)
        {
            const std::size_t relBegin = pos + marker.size();
            const std::size_t relEnd   = text.find('"', relBegin);
            if (relEnd == std::string::npos)
            {
                break;
            }
            const std::string rel = text.substr(relBegin, relEnd - relBegin);
            std::size_t       after = relEnd + 1;
            while (after < text.size() && (text[after] == ' ' || text[after] == '\t'))
            {
                ++after;
            }
            const bool forwardsAllArgs = text.compare(after, 2, "%*") == 0;
            const bool isJs = EndsWithInsensitiveAscii(rel, ".js") || EndsWithInsensitiveAscii(rel, ".cjs") ||
                              EndsWithInsensitiveAscii(rel, ".mjs");
            if (forwardsAllArgs && isJs && rel.find("%") == std::string::npos)
            {
                std::error_code ec;
                const std::filesystem::path cand =
                    std::filesystem::weakly_canonical(shim.parent_path() / std::filesystem::path(Utf8ToWide(rel)), ec);
                if (!ec && std::filesystem::is_regular_file(cand, ec) && !ec)
                {
                    const std::filesystem::path localNode = shim.parent_path() / L"node.exe";
                    if (std::filesystem::is_regular_file(localNode, ec) && !ec)
                    {
                        runnerExe = localNode;
                    }
                    else
                    {
                        runnerExe = FindExecutableOnPathOnly(L"node.exe");
                    }
                    if (!runnerExe.empty())
                    {
                        scriptPath = cand;
                        return true;
                    }
                }
            }
            pos = relEnd;
        }
    }
    return false;
}

std::vector<wchar_t> BuildChildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides,
    const std::vector<std::wstring>& removals = {L"ELECTRON_RUN_AS_NODE"})
{
    struct EnvEntry
    {
        std::wstring key;
        std::wstring val;
    };
    std::vector<EnvEntry> entries;
    auto keyEqualsCI = [](const std::wstring& a, const std::wstring& b) {
        return a.size() == b.size() && _wcsicmp(a.c_str(), b.c_str()) == 0;
    };

    if (LPWCH rawEnv = GetEnvironmentStringsW())
    {
        const wchar_t* cur = rawEnv;
        while (*cur != L'\0')
        {
            const std::wstring item(cur);
            cur += item.size() + 1;
            // Skip pseudo drive-directory keys starting with '=' except if needed; preserve normal keys
            const std::size_t eq = item.find(L'=', (!item.empty() && item[0] == L'=') ? 1 : 0);
            if (eq == std::wstring::npos || eq == 0)
            {
                continue;
            }
            const std::wstring k = item.substr(0, eq);
            const std::wstring v = item.substr(eq + 1);
            bool skip = false;
            for (const auto& rem : removals)
            {
                if (keyEqualsCI(k, rem))
                {
                    skip = true;
                    break;
                }
            }
            if (!skip)
            {
                entries.push_back({k, v});
            }
        }
        FreeEnvironmentStringsW(rawEnv);
    }

    for (const auto& [ok, ov] : overrides)
    {
        bool replaced = false;
        for (auto& e : entries)
        {
            if (keyEqualsCI(e.key, ok))
            {
                e.val = ov;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            entries.push_back({ok, ov});
        }
    }

    std::vector<wchar_t> block;
    for (const auto& e : entries)
    {
        block.insert(block.end(), e.key.begin(), e.key.end());
        block.push_back(L'=');
        block.insert(block.end(), e.val.begin(), e.val.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}
std::string FormatHumanSizeBytes(std::uint64_t bytes)
{
    std::ostringstream oss;
    if (bytes >= 1024ULL * 1024ULL)
    {
        oss << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
    }
    else if (bytes >= 1024ULL)
    {
        oss << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / 1024.0) << " KB";
    }
    else
    {
        oss << bytes << " B";
    }
    return oss.str();
}

std::string FormatHumanSpeed(double bytesPerSec)
{
    if (bytesPerSec <= 1.0)
    {
        return "0 KB/s";
    }
    std::ostringstream oss;
    if (bytesPerSec >= 1024.0 * 1024.0)
    {
        oss << std::fixed << std::setprecision(2) << (bytesPerSec / (1024.0 * 1024.0)) << " MB/s";
    }
    else
    {
        oss << std::fixed << std::setprecision(0) << (bytesPerSec / 1024.0) << " KB/s";
    }
    return oss.str();
}

std::string FormatHumanEta(double remainSec)
{
    if (remainSec <= 0.5 || remainSec > 86400.0 || !std::isfinite(remainSec))
    {
        return {};
    }
    const std::uint64_t totalSec = static_cast<std::uint64_t>(std::llround(remainSec));
    if (totalSec < 60ULL)
    {
        return "剩余约 " + std::to_string(totalSec) + "秒";
    }
    const std::uint64_t mins = totalSec / 60ULL;
    const std::uint64_t secs = totalSec % 60ULL;
    return "剩余约 " + std::to_string(mins) + "分" + (secs < 10ULL ? "0" : "") + std::to_string(secs) + "秒";
}

std::string FormatWinHttpNamedProxy(std::string_view proxyUrl)
{
    std::string s = TrimCliCopy(proxyUrl);
    if (s.empty())
    {
        return {};
    }
    const std::size_t schemePos = s.find("://");
    if (schemePos != std::string::npos)
    {
        s = s.substr(schemePos + 3);
    }
    while (!s.empty() && s.back() == '/')
    {
        s.pop_back();
    }
    return s;
}

std::string DetectProxyHostPortForWinHttp()
{
    std::string p = DetectWindowsSystemHttpProxyUrl();
    if (p.empty()) p = GetEnvVarUtf8Local(L"HTTPS_PROXY");
    if (p.empty()) p = GetEnvVarUtf8Local(L"https_proxy");
    if (p.empty()) p = GetEnvVarUtf8Local(L"HTTP_PROXY");
    if (p.empty()) p = GetEnvVarUtf8Local(L"http_proxy");
    return FormatWinHttpNamedProxy(p);
}

std::string ComputeFileHashHex(
    const std::filesystem::path& filePath,
    LPCWSTR algId,
    const char* algLabel,
    const std::atomic<bool>* cancelFlag,
    std::string* outError)
{
    HANDLE hFile = CreateFileW(
        filePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        if (outError) *outError = "无法打开待校验文件 (Win32 err=" + std::to_string(GetLastError()) + ")";
        return {};
    }

    BCRYPT_ALG_HANDLE  hAlg  = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::vector<BYTE>  hashObj;
    std::vector<BYTE>  hashVal;

    auto cleanup = [&]() {
        if (hHash)
        {
            BCryptDestroyHash(hHash);
            hHash = nullptr;
        }
        if (hAlg)
        {
            BCryptCloseAlgorithmProvider(hAlg, 0);
            hAlg = nullptr;
        }
        if (hFile != INVALID_HANDLE_VALUE)
        {
            CloseHandle(hFile);
            hFile = INVALID_HANDLE_VALUE;
        }
    };

    if (BCryptOpenAlgorithmProvider(&hAlg, algId, nullptr, 0) < 0)
    {
        cleanup();
        if (outError) *outError = std::string("初始化 Win32 BCrypt ") + algLabel + " 提供程序失败";
        return {};
    }

    DWORD cbHashObj = 0;
    DWORD cbData    = 0;
    DWORD cbHashVal = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&cbHashObj), sizeof(cbHashObj), &cbData, 0) < 0 ||
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&cbHashVal), sizeof(cbHashVal), &cbData, 0) < 0 ||
        cbHashVal == 0)
    {
        cleanup();
        if (outError) *outError = std::string("读取 ") + algLabel + " 算法属性失败";
        return {};
    }

    hashObj.resize(cbHashObj);
    hashVal.resize(cbHashVal);
    if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), cbHashObj, nullptr, 0, 0) < 0)
    {
        cleanup();
        if (outError) *outError = std::string("创建 ") + algLabel + " 哈希上下文失败";
        return {};
    }

    std::vector<BYTE> ioBuf(512 * 1024);
    while (true)
    {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
        {
            cleanup();
            if (outError) *outError = "已暂停校验";
            return {};
        }
        DWORD got = 0;
        if (!ReadFile(hFile, ioBuf.data(), static_cast<DWORD>(ioBuf.size()), &got, nullptr))
        {
            const DWORD err = GetLastError();
            cleanup();
            if (outError) *outError = "读取待校验文件失败 (Win32 err=" + std::to_string(err) + ")";
            return {};
        }
        if (got == 0)
        {
            break;
        }
        if (BCryptHashData(hHash, ioBuf.data(), got, 0) < 0)
        {
            cleanup();
            if (outError) *outError = std::string("计算 ") + algLabel + " 摘要失败";
            return {};
        }
    }

    if (BCryptFinishHash(hHash, hashVal.data(), cbHashVal, 0) < 0)
    {
        cleanup();
        if (outError) *outError = std::string("完成 ") + algLabel + " 摘要计算失败";
        return {};
    }

    cleanup();
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(hashVal.size() * 2);
    for (BYTE b : hashVal)
    {
        hex.push_back(kHex[(b >> 4) & 0x0f]);
        hex.push_back(kHex[b & 0x0f]);
    }
    return hex;
}

bool ParseContentRangeTotal(std::string_view crHeader, std::uint64_t& outTotal)
{
    const std::size_t slashPos = crHeader.rfind('/');
    if (slashPos == std::string_view::npos)
    {
        return false;
    }
    std::string tail = TrimCliCopy(crHeader.substr(slashPos + 1));
    if (tail.empty() || tail == "*")
    {
        return false;
    }
    try
    {
        std::size_t consumed = 0;
        const std::uint64_t v = std::stoull(tail, &consumed);
        if (consumed == 0)
        {
            return false;
        }
        outTotal = v;
        return outTotal > 0;
    }
    catch (...)
    {
        return false;
    }
}

#endif  // _WIN32
}  // namespace

std::string TruncateCliPromptUtf8Safe(std::string_view prompt, std::size_t max_bytes)
{
    if (prompt.size() <= max_bytes)
    {
        return std::string(prompt);
    }
    std::size_t cut = max_bytes;
    // Walk back past UTF-8 continuation bytes (10xxxxxx) so we never split a multibyte character.
    while (cut > 0 && (static_cast<unsigned char>(prompt[cut]) & 0xC0u) == 0x80u)
    {
        --cut;
    }
    std::string out(prompt.substr(0, cut));
    out += "\n...[尾部附加背景上下文已按命令行长度上限截断，上方用户指令完整保留；请按需调用 lixteen-eda MCP 工具操作工程]";
    return out;
}


#ifdef _WIN32
bool IsExistingRegularFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return !p.empty() && std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec);
}

std::wstring NormalizeWin32PathLower(std::wstring_view p)
{
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(std::filesystem::path(p), ec);
    std::wstring s = ec ? std::wstring(p) : norm.wstring();
    for (wchar_t& ch : s)
    {
        if (ch == L'/')
        {
            ch = L'\\';
        }
        else if (ch >= L'A' && ch <= L'Z')
        {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    return s;
}

std::string TryReadRegistryString(HKEY root, const wchar_t* subKey, const wchar_t* valueName)
{
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS || !hKey)
    {
        return {};
    }
    DWORD type = 0;
    DWORD sizeBytes = 0;
    std::string out;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &sizeBytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && sizeBytes > 0)
    {
        std::wstring buf(sizeBytes / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(hKey, valueName, nullptr, &type,
                             reinterpret_cast<LPBYTE>(buf.data()), &sizeBytes) == ERROR_SUCCESS)
        {
            while (!buf.empty() && buf.back() == L'\0')
            {
                buf.pop_back();
            }
            if (type == REG_EXPAND_SZ)
            {
                const DWORD need = ExpandEnvironmentStringsW(buf.c_str(), nullptr, 0);
                if (need > 0)
                {
                    std::wstring expBuf(need, L'\0');
                    ExpandEnvironmentStringsW(buf.c_str(), expBuf.data(), need);
                    while (!expBuf.empty() && expBuf.back() == L'\0')
                    {
                        expBuf.pop_back();
                    }
                    buf = std::move(expBuf);
                }
            }
            out = WideToUtf8(buf);
        }
    }
    RegCloseKey(hKey);
    return out;
}

std::string GetEnvVarUtf8Local(const wchar_t* name)
{
    if (!name)
    {
        return {};
    }
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0)
    {
        return {};
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0)
    {
        return {};
    }
    buf.resize(written);
    return WideToUtf8(buf);
}

std::wstring QuoteWin32Arg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    for (std::size_t i = 0; i < arg.size(); ++i)
    {
        std::size_t numBackslashes = 0;
        while (i < arg.size() && arg[i] == L'\\')
        {
            ++numBackslashes;
            ++i;
        }
        if (i == arg.size())
        {
            out.append(numBackslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"')
        {
            out.append(numBackslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        }
        else
        {
            out.append(numBackslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

ProcessRunOutput RunCliProcessWin32(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::wstring, std::wstring>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::string_view)>& on_stdout_line,
    const std::vector<std::wstring>& extra_env_removals)
{
    ProcessRunOutput res;
    std::error_code  ec;
    const std::filesystem::path exePath(Utf8ToWide(exe_utf8));
    if (exe_utf8.empty() || !std::filesystem::exists(exePath, ec))
    {
        res.error_message = "CLI executable not found: " + std::string(exe_utf8);
        return res;
    }

    const bool isCmdScript =
        EndsWithInsensitiveAscii(exe_utf8, ".cmd") || EndsWithInsensitiveAscii(exe_utf8, ".bat");

    std::vector<std::pair<std::wstring, std::wstring>> envOverrides = extra_env;
    const std::string sysProxy = DetectWindowsSystemHttpProxyUrl();
    if (!sysProxy.empty())
    {
        auto maybeAddProxy = [&](const wchar_t* varName) {
            if (GetEnvVarUtf8Local(varName).empty())
            {
                envOverrides.emplace_back(varName, Utf8ToWide(sysProxy));
            }
        };
        maybeAddProxy(L"HTTP_PROXY");
        maybeAddProxy(L"HTTPS_PROXY");
        maybeAddProxy(L"http_proxy");
        maybeAddProxy(L"https_proxy");
        if (GetEnvVarUtf8Local(L"NO_PROXY").empty() && GetEnvVarUtf8Local(L"no_proxy").empty())
        {
            envOverrides.emplace_back(L"NO_PROXY", L"localhost,127.0.0.1,::1,\\\\.\\pipe\\*");
        }
    }
    std::vector<std::wstring> removals = {L"ELECTRON_RUN_AS_NODE"};
    for (const auto& r : extra_env_removals)
    {
        if (!r.empty())
        {
            removals.push_back(r);
        }
    }

    std::wstring          appNameW;
    std::wstring          cmdLineW;
    std::filesystem::path shimRunner;
    std::filesystem::path shimScript;
    bool                  shimElectronNode = false;
    if (isCmdScript && ResolveNpmOrElectronCmdShim(exePath, shimRunner, shimScript, shimElectronNode))
    {
        // Bypass cmd.exe entirely: prompt text never reaches a shell parser and zero cmd.exe spawns.
        if (shimElectronNode)
        {
            envOverrides.emplace_back(L"ELECTRON_RUN_AS_NODE", L"1");
        }
        appNameW = shimRunner.wstring();
        cmdLineW = QuoteWin32Arg(appNameW) + L" " + QuoteWin32Arg(shimScript.wstring());
        for (const auto& a : args_utf8)
        {
            cmdLineW.push_back(L' ');
            cmdLineW += QuoteWin32Arg(Utf8ToWide(a));
        }
    }
    else if (isCmdScript)
    {
        wchar_t sysDir[MAX_PATH]{};
        const UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
        appNameW = (sysLen > 0 && sysLen < MAX_PATH) ? (std::wstring(sysDir, sysLen) + L"\\cmd.exe")
                                                      : std::wstring(L"C:\\Windows\\System32\\cmd.exe");
        // The script path cannot contain '"', so a single quoted pair is safe; every argument is
        // fully caret-escaped (twice, because the batch file re-parses %*), so cmd never sees an
        // unescaped metacharacter or enters a quoted state.
        std::wstring inner = QuoteWin32ArgAlways(exePath.wstring());
        for (const auto& a : args_utf8)
        {
            inner.push_back(L' ');
            inner += EscapeArgForBatchFile(a);
        }
        cmdLineW = QuoteWin32Arg(appNameW) + L" /d /v:off /s /c \"" + inner + L"\"";
        if (cmdLineW.size() > 8000)
        {
            res.error_message = "CLI 为 .cmd 脚本且参数过长（cmd.exe 上限 8191 字符），请改用 .exe 版本的 CLI。";
            return res;
        }
    }
    else
    {
        appNameW = exePath.wstring();
        cmdLineW = QuoteWin32Arg(appNameW);
        for (const auto& a : args_utf8)
        {
            cmdLineW.push_back(L' ');
            cmdLineW += QuoteWin32Arg(Utf8ToWide(a));
        }
    }

    std::vector<wchar_t> envBlock = BuildChildEnvBlock(envOverrides, removals);

    const std::wstring cwdW = (!working_dir.empty() && std::filesystem::exists(working_dir, ec))
                                  ? working_dir.wstring()
                                  : exePath.parent_path().wstring();

    if (interactive_console)
    {
        STARTUPINFOW si{};
        si.cb          = sizeof(si);
        si.dwFlags     = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(
                appNameW.c_str(),
                cmdLineW.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                envBlock.data(),
                cwdW.empty() ? nullptr : cwdW.c_str(),
                &si,
                &pi))
        {
            res.error_message = "启动命令失败 (Win32 err=" + std::to_string(GetLastError()) + ")";
            return res;
        }
        res.launched = true;
        const auto start = std::chrono::steady_clock::now();
        while (true)
        {
            if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
            {
                TerminateProcess(pi.hProcess, 1);
                res.cancelled = true;
                res.error_message = "已取消执行";
                break;
            }
            const DWORD waitRc = WaitForSingleObject(pi.hProcess, 100);
            if (waitRc == WAIT_OBJECT_0)
            {
                DWORD ecProc = 1;
                GetExitCodeProcess(pi.hProcess, &ecProc);
                res.exit_code = static_cast<int>(ecProc);
                break;
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - start)
                                     .count();
            if (timeout_ms > 0 && elapsed > timeout_ms)
            {
                TerminateProcess(pi.hProcess, 1);
                res.timed_out = true;
                res.error_message = "交互命令执行超时";
                break;
            }
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return res;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&errRead, &errWrite, &sa, 0))
    {
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (errRead) CloseHandle(errRead);
        if (errWrite) CloseHandle(errWrite);
        res.error_message = "创建子进程输出管道失败";
        return res;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulIn = CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput   = (nulIn != INVALID_HANDLE_VALUE) ? nulIn : nullptr;
    si.hStdOutput  = outWrite;
    si.hStdError   = errWrite;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        appNameW.c_str(),
        cmdLineW.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        envBlock.data(),
        cwdW.empty() ? nullptr : cwdW.c_str(),
        &si,
        &pi);

    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (nulIn != INVALID_HANDLE_VALUE)
    {
        CloseHandle(nulIn);
    }

    if (!created)
    {
        const DWORD lastErr = GetLastError();
        CloseHandle(outRead);
        CloseHandle(errRead);
        res.error_message = "启动 CLI 进程失败 (Win32 err=" + std::to_string(lastErr) + ")";
        return res;
    }

    res.launched = true;
    std::string lineBuffer;
    auto drainPipe = [&](HANDLE pipe, std::string& target, bool emitLines) -> bool {
        bool readAny = false;
        while (true)
        {
            DWORD avail = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0)
            {
                break;
            }
            char buf[4096];
            DWORD got = 0;
            const DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buf)));
            if (!ReadFile(pipe, buf, toRead, &got, nullptr) || got == 0)
            {
                break;
            }
            readAny = true;
            target.append(buf, got);
            if (emitLines && on_stdout_line)
            {
                lineBuffer.append(buf, got);
                std::size_t nlPos = 0;
                while ((nlPos = lineBuffer.find('\n')) != std::string::npos)
                {
                    std::string line = lineBuffer.substr(0, nlPos);
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.pop_back();
                    }
                    lineBuffer.erase(0, nlPos + 1);
                    on_stdout_line(line);
                }
            }
        }
        return readAny;
    };

    auto lastActivity = std::chrono::steady_clock::now();
    const std::string exeLower = ToLowerAscii([&]() {
        const auto u8 = exePath.filename().u8string();
        return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    }());
    const bool isCodexExe = (exeLower.find("codex") != std::string::npos);
    bool terminated = false;
    while (true)
    {
        const bool gotOut = drainPipe(outRead, res.stdout_text, true);
        const bool gotErr = drainPipe(errRead, res.stderr_text, false);
        const auto now    = std::chrono::steady_clock::now();
        if (gotOut || gotErr)
        {
            lastActivity = now;
        }

        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            TerminateProcess(pi.hProcess, 1);
            res.cancelled = true;
            res.error_message = "已由用户停止执行";
            terminated = true;
            break;
        }

        const DWORD waitRc = WaitForSingleObject(pi.hProcess, (gotOut || gotErr) ? 0 : 25);
        if (waitRc == WAIT_OBJECT_0)
        {
            break;
        }

        // For active agent / design review turns (timeout_ms >= 60s), measure idle inactivity
        // rather than total wall-clock duration so multi-step tool sessions are never aborted mid-stream.
        const long long effectiveTimeoutMs =
            (timeout_ms >= 60000) ? (std::max<long long>)(timeout_ms, 900000LL) : timeout_ms;
        const auto idleElapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastActivity).count();
        if (timeout_ms > 0 && idleElapsed > effectiveTimeoutMs)
        {
            TerminateProcess(pi.hProcess, 1);
            res.timed_out = true;
            res.error_message =
                isCodexExe ? "Codex CLI 长时间无输出响应超时" : "Antigravity CLI 长时间无输出响应超时";
            terminated = true;
            break;
        }
    }

    drainPipe(outRead, res.stdout_text, true);
    drainPipe(errRead, res.stderr_text, false);
    if (!lineBuffer.empty() && on_stdout_line)
    {
        if (lineBuffer.back() == '\r')
        {
            lineBuffer.pop_back();
        }
        on_stdout_line(lineBuffer);
        lineBuffer.clear();
    }

    if (!terminated)
    {
        DWORD ecProc = 1;
        GetExitCodeProcess(pi.hProcess, &ecProc);
        res.exit_code = static_cast<int>(ecProc);
    }
    CloseHandle(outRead);
    CloseHandle(errRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}

bool IsValidHexSha512(std::string_view s)
{
    if (s.size() != 128)
    {
        return false;
    }
    for (unsigned char ch : s)
    {
        if (!std::isxdigit(ch))
        {
            return false;
        }
    }
    return true;
}

bool IsValidHexSha256(std::string_view s)
{
    if (s.size() != 64)
    {
        return false;
    }
    for (unsigned char ch : s)
    {
        if (!std::isxdigit(ch))
        {
            return false;
        }
    }
    return true;
}

std::string ComputeFileSha512Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError)
{
    return ComputeFileHashHex(filePath, BCRYPT_SHA512_ALGORITHM, "SHA-512", cancelFlag, outError);
}

std::string ComputeFileSha256Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError)
{
    return ComputeFileHashHex(filePath, BCRYPT_SHA256_ALGORITHM, "SHA-256", cancelFlag, outError);
}

HttpRequestOutcome ExecuteWinHttpGet(
    const std::string& urlUtf8,
    const std::string& rangeHeaderUtf8,
    int stallTimeoutMs,
    bool headersOnly,
    const std::function<bool(const char* data, DWORD len)>& onChunk,
    const std::atomic<bool>* cancelFlag,
    WinHttpCancelRegistry* cancelReg)
{
    HttpRequestOutcome out;
    if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
    {
        out.cancelled     = true;
        out.error_message = "已取消请求";
        return out;
    }

    const std::wstring wurl = Utf8ToWide(urlUtf8);
    if (wurl.empty())
    {
        out.error_message = "无效的空 URL";
        return out;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwSchemeLength    = static_cast<DWORD>(-1);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc))
    {
        out.error_message = "解析 URL 失败: " + urlUtf8;
        return out;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring       pathAndQuery =
        (uc.dwUrlPathLength > 0) ? std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) : std::wstring(L"/");
    if (uc.dwExtraInfoLength > 0)
    {
        pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }

    const bool isLocalhost =
        (host == L"127.0.0.1" || _wcsicmp(host.c_str(), L"localhost") == 0 || host == L"::1");
    const std::string namedProxy = isLocalhost ? std::string() : DetectProxyHostPortForWinHttp();

    enum class ProxyTry
    {
        NoProxy,
        AutoProxy,
        NamedProxy
    };
    std::vector<ProxyTry> attempts;
    if (isLocalhost)
    {
        attempts.push_back(ProxyTry::NoProxy);
    }
    else
    {
        attempts.push_back(ProxyTry::AutoProxy);
        if (!namedProxy.empty())
        {
            attempts.push_back(ProxyTry::NamedProxy);
        }
    }

    for (std::size_t attemptIdx = 0; attemptIdx < attempts.size(); ++attemptIdx)
    {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
        {
            out.cancelled     = true;
            out.error_message = "已取消请求";
            return out;
        }

        const ProxyTry pmode = attempts[attemptIdx];
        DWORD          accessType = WINHTTP_ACCESS_TYPE_NO_PROXY;
        std::wstring   proxyNameW;
        LPCWSTR        proxyNamePtr   = WINHTTP_NO_PROXY_NAME;
        LPCWSTR        proxyBypassPtr = WINHTTP_NO_PROXY_BYPASS;
        if (pmode == ProxyTry::AutoProxy)
        {
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
            accessType = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
#else
            accessType = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
        }
        else if (pmode == ProxyTry::NamedProxy)
        {
            accessType     = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
            proxyNameW     = Utf8ToWide(namedProxy);
            proxyNamePtr   = proxyNameW.c_str();
            proxyBypassPtr = L"<local>";
        }

        HINTERNET hSession = WinHttpOpen(
            L"LixteenEDA-2.0/CLI-Installer", accessType, proxyNamePtr, proxyBypassPtr, 0);
        if (!hSession)
        {
            out.error_message = "WinHttpOpen 失败 (err=" + std::to_string(GetLastError()) + ")";
            continue;
        }

        const int clampedTimeout = (std::max)(5000, stallTimeoutMs);
        WinHttpSetTimeouts(hSession, 15000, 20000, clampedTimeout, clampedTimeout);
#ifdef WINHTTP_OPTION_SECURE_PROTOCOLS
        DWORD secProt = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        secProt |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &secProt, sizeof(secProt));
#endif
#ifdef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
        DWORD httpProto = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(hSession, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &httpProto, sizeof(httpProto));
#endif

        HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
        if (!hConnect)
        {
            out.error_message = "WinHttpConnect 失败 (err=" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hSession);
            continue;
        }

        const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET   hRequest = WinHttpOpenRequest(
            hConnect, L"GET", pathAndQuery.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
        if (!hRequest)
        {
            out.error_message = "WinHttpOpenRequest 失败 (err=" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            continue;
        }

        DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

        std::shared_ptr<ActiveWinHttpReqSlot> cancelSlot;
        if (cancelReg)
        {
            cancelSlot = cancelReg->Register(hRequest);
        }

        auto closeRequestSafely = [&]() {
            HINTERNET toClose = nullptr;
            if (cancelSlot)
            {
                std::lock_guard<std::mutex> sl(cancelSlot->mutex);
                toClose = std::exchange(cancelSlot->hReq, nullptr);
            }
            else
            {
                toClose = hRequest;
            }
            hRequest = nullptr;
            if (toClose)
            {
                WinHttpCloseHandle(toClose);
            }
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
        };

        std::wstring extraHeaders;
        if (!rangeHeaderUtf8.empty())
        {
            extraHeaders += L"Range: " + Utf8ToWide(rangeHeaderUtf8) + L"\r\n";
        }
        extraHeaders += L"Accept-Encoding: identity\r\n";

        if (!WinHttpSendRequest(
                hRequest,
                extraHeaders.c_str(),
                static_cast<DWORD>(extraHeaders.size()),
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0) ||
            !WinHttpReceiveResponse(hRequest, nullptr))
        {
            const DWORD err = GetLastError();
            closeRequestSafely();
            if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
            {
                out.cancelled     = true;
                out.error_message = "已取消下载";
                return out;
            }
            out.error_message = "HTTP 连接失败 (WinHTTP err=" + std::to_string(err) + ")";
            continue;
        }

        DWORD statusCode = 0;
        DWORD scSize     = sizeof(statusCode);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &scSize,
            WINHTTP_NO_HEADER_INDEX);
        out.status_code = static_cast<int>(statusCode);

        {
            wchar_t crBuf[512]{};
            DWORD   crBytes = sizeof(crBuf);
            if (WinHttpQueryHeaders(
                    hRequest,
                    WINHTTP_QUERY_CONTENT_RANGE,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    crBuf,
                    &crBytes,
                    WINHTTP_NO_HEADER_INDEX))
            {
                out.content_range = TrimCliCopy(WideToUtf8(std::wstring(crBuf, crBytes / sizeof(wchar_t))));
            }
        }
        {
            wchar_t clBuf[64]{};
            DWORD   clBytes = sizeof(clBuf);
            if (WinHttpQueryHeaders(
                    hRequest,
                    WINHTTP_QUERY_CONTENT_LENGTH,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    clBuf,
                    &clBytes,
                    WINHTTP_NO_HEADER_INDEX))
            {
                const std::string clStr = TrimCliCopy(WideToUtf8(std::wstring(clBuf, clBytes / sizeof(wchar_t))));
                try
                {
                    out.content_length     = std::stoull(clStr);
                    out.has_content_length = true;
                }
                catch (...)
                {
                }
            }
        }
        {
            wchar_t finalUrlBuf[2048]{};
            DWORD   finalUrlBytes = sizeof(finalUrlBuf);
            if (WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, finalUrlBuf, &finalUrlBytes))
            {
                out.final_url = WideToUtf8(std::wstring(finalUrlBuf, finalUrlBytes / sizeof(wchar_t)));
            }
        }

        if (headersOnly)
        {
            closeRequestSafely();
            out.ok = true;
            return out;
        }

        std::string ioBuf(32 * 1024, '\0');
        bool        readFailed = false;
        while (true)
        {
            if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
            {
                out.cancelled     = true;
                out.error_message = "已取消下载";
                readFailed        = true;
                break;
            }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail))
            {
                const DWORD err = GetLastError();
                if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
                {
                    out.cancelled     = true;
                    out.error_message = "已取消下载";
                }
                else
                {
                    out.error_message = "读取响应可用字节失败 (WinHTTP err=" + std::to_string(err) + ")";
                }
                readFailed = true;
                break;
            }
            if (avail == 0)
            {
                break;
            }
            if (avail > ioBuf.size())
            {
                ioBuf.resize(avail);
            }
            DWORD got = 0;
            if (!WinHttpReadData(hRequest, ioBuf.data(), avail, &got))
            {
                const DWORD err = GetLastError();
                if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
                {
                    out.cancelled     = true;
                    out.error_message = "已取消下载";
                }
                else
                {
                    out.error_message = "读取网络数据流失败 (WinHTTP err=" + std::to_string(err) + ")";
                }
                readFailed = true;
                break;
            }
            if (got == 0)
            {
                break;
            }
            if (onChunk)
            {
                if (!onChunk(ioBuf.data(), got))
                {
                    out.cancelled = (cancelFlag && cancelFlag->load(std::memory_order_relaxed));
                    if (out.error_message.empty())
                    {
                        out.error_message = out.cancelled ? "已暂停下载" : "写入本地临时文件失败";
                    }
                    readFailed = true;
                    break;
                }
            }
            else
            {
                out.body.append(ioBuf.data(), got);
            }
        }

        closeRequestSafely();
        if (out.cancelled)
        {
            return out;
        }
        if (!readFailed)
        {
            out.ok = true;
            return out;
        }
        // Do not retry proxy modes after receiving response headers and failing mid-stream
        return out;
    }

    return out;
}

void EnsureDirectoryInProcessAndUserPath(const std::filesystem::path& dirPath)
{
    static std::mutex s_pathEnvMutex;
    std::lock_guard<std::mutex> pathLock(s_pathEnvMutex);
    if (dirPath.empty())
    {
        return;
    }
    std::error_code ec;
    const std::wstring targetW = std::filesystem::weakly_canonical(dirPath, ec).wstring();
    const std::wstring dirW    = targetW.empty() ? dirPath.wstring() : targetW;

    auto containsDirCI = [](const std::wstring& pathList, const std::wstring& needle) -> bool {
        std::size_t pos = 0;
        while (pos <= pathList.size())
        {
            const std::size_t semi = pathList.find(L';', pos);
            const std::wstring seg =
                (semi == std::wstring::npos) ? pathList.substr(pos) : pathList.substr(pos, semi - pos);
            std::wstring sTrim = seg;
            while (!sTrim.empty() && (sTrim.back() == L'\\' || sTrim.back() == L'/' || sTrim.back() == L' '))
                sTrim.pop_back();
            std::wstring nTrim = needle;
            while (!nTrim.empty() && (nTrim.back() == L'\\' || nTrim.back() == L'/' || nTrim.back() == L' '))
                nTrim.pop_back();
            if (!sTrim.empty() && _wcsicmp(sTrim.c_str(), nTrim.c_str()) == 0)
            {
                return true;
            }
            if (semi == std::wstring::npos)
                break;
            pos = semi + 1;
        }
        return false;
    };

    // 1. Current process PATH
    wchar_t procBuf[32768]{};
    const DWORD procLen = GetEnvironmentVariableW(L"PATH", procBuf, static_cast<DWORD>(std::size(procBuf)));
    const std::wstring procPath(procBuf, (procLen < std::size(procBuf)) ? procLen : 0);
    if (!containsDirCI(procPath, dirW))
    {
        std::wstring nextPath = procPath;
        if (!nextPath.empty() && nextPath.back() != L';')
        {
            nextPath.push_back(L';');
        }
        nextPath += dirW;
        SetEnvironmentVariableW(L"PATH", nextPath.c_str());
    }

    // 2. HKCU\Environment Path
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Environment", 0, KEY_READ | KEY_WRITE, &hKey) == ERROR_SUCCESS)
    {
        wchar_t regBuf[32768]{};
        DWORD   regBytes = sizeof(regBuf) - sizeof(wchar_t);
        DWORD   regType  = REG_EXPAND_SZ;
        std::wstring curUserPath;
        const LSTATUS qRc = RegQueryValueExW(
            hKey, L"Path", nullptr, &regType, reinterpret_cast<LPBYTE>(regBuf), &regBytes);
        if (qRc == ERROR_SUCCESS && regBytes >= sizeof(wchar_t))
        {
            curUserPath.assign(regBuf);
        }
        if (qRc == ERROR_SUCCESS || qRc == ERROR_FILE_NOT_FOUND)
        {
            if (!containsDirCI(curUserPath, dirW))
            {
                std::wstring nextUser = curUserPath;
                if (!nextUser.empty() && nextUser.back() != L';')
                {
                    nextUser.push_back(L';');
                }
                nextUser += dirW;
                const DWORD outBytes = static_cast<DWORD>((nextUser.size() + 1) * sizeof(wchar_t));
                if (RegSetValueExW(
                        hKey,
                        L"Path",
                        0,
                        REG_EXPAND_SZ,
                        reinterpret_cast<const BYTE*>(nextUser.c_str()),
                        outBytes) == ERROR_SUCCESS)
                {
                    SendMessageTimeoutW(
                        HWND_BROADCAST,
                        WM_SETTINGCHANGE,
                        0,
                        reinterpret_cast<LPARAM>(L"Environment"),
                        SMTO_ABORTIFHUNG,
                        400,
                        nullptr);
                }
            }
        }
        RegCloseKey(hKey);
    }
}

bool WriteDownloadMetaJsonAtomic(
    const std::filesystem::path& metaPath,
    const nlohmann::json& j,
    std::string* outErr)
{
    std::error_code ec;
    std::filesystem::path tmpPath = metaPath;
    tmpPath += L".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
        {
            if (outErr) *outErr = "无法写入下载断点元数据文件";
            return false;
        }
        const std::string dumpStr = j.dump(2);
        ofs.write(dumpStr.data(), static_cast<std::streamsize>(dumpStr.size()));
        ofs.flush();
        if (!ofs.good())
        {
            if (outErr) *outErr = "刷新下载断点元数据失败";
            return false;
        }
    }
    if (!MoveFileExW(tmpPath.c_str(), metaPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::filesystem::rename(tmpPath, metaPath, ec);
        if (ec)
        {
            if (outErr) *outErr = "更新断点元数据文件失败";
            return false;
        }
    }
    return true;
}

bool QueryStagingCachedDownloadInternal(
    const std::filesystem::path& partPath,
    const std::filesystem::path& metaPath,
    std::uint64_t* out_cached_bytes,
    std::uint64_t* out_total_bytes,
    std::string* out_version)
{
    if (out_cached_bytes) *out_cached_bytes = 0;
    if (out_total_bytes) *out_total_bytes = 0;
    if (out_version) out_version->clear();

    std::error_code ec;
    if (!std::filesystem::exists(partPath, ec) || !std::filesystem::exists(metaPath, ec))
    {
        return false;
    }

    std::ifstream ifs(metaPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    const auto j = nlohmann::json::parse(ifs, nullptr, false);
    if (!j.is_object())
    {
        return false;
    }

    const std::uint64_t totalBytes = j.value("total_bytes", std::uint64_t(0));
    const std::uint64_t chunkSize  = j.value("chunk_size_bytes", std::uint64_t(0));
    const std::size_t   numChunks  = j.value("num_chunks", std::size_t(0));
    const std::string   ver        = j.value("version", std::string());
    const std::uint64_t fileSize   = std::filesystem::file_size(partPath, ec);
    if (ec || totalBytes == 0 || chunkSize == 0 || numChunks == 0 || fileSize != totalBytes)
    {
        return false;
    }

    std::uint64_t cachedBytes = 0;
    if (j.contains("completed_chunks") && j["completed_chunks"].is_array())
    {
        std::vector<bool> seen(numChunks, false);
        for (const auto& el : j["completed_chunks"])
        {
            if (!el.is_number_unsigned() && !el.is_number_integer())
            {
                continue;
            }
            const std::int64_t idxSigned = el.get<std::int64_t>();
            if (idxSigned < 0 || static_cast<std::size_t>(idxSigned) >= numChunks)
            {
                continue;
            }
            const std::size_t idx = static_cast<std::size_t>(idxSigned);
            if (seen[idx])
            {
                continue;
            }
            seen[idx] = true;
            const std::uint64_t cStart = static_cast<std::uint64_t>(idx) * chunkSize;
            const std::uint64_t cEnd   = (std::min)(cStart + chunkSize, totalBytes);
            if (cEnd > cStart)
            {
                cachedBytes += (cEnd - cStart);
            }
        }
    }
    if (cachedBytes == 0)
    {
        return false;
    }
    if (out_cached_bytes) *out_cached_bytes = cachedBytes;
    if (out_total_bytes) *out_total_bytes = totalBytes;
    if (out_version) *out_version = ver;
    return true;
}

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
    std::string* outError)
{
    auto emitProgress = [&](const AntigravityCliInstallProgress& p) {
        if (progress_cb)
        {
            progress_cb(p);
        }
    };

    const HttpRequestOutcome probeHttp = ExecuteWinHttpGet(
        downloadUrl, "bytes=0-0", (std::min)(opts.stall_timeout_ms, 20000), true, {}, cancel_flag, &cancelReg);
    if (probeHttp.cancelled || (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
    {
        if (outError) *outError = "已暂停下载（可在设置页继续断点续传）。";
        return false;
    }

    std::uint64_t totalBytes    = 0;
    bool          supportsRange = false;
    std::string   resolvedUrl   = !probeHttp.final_url.empty() ? probeHttp.final_url : downloadUrl;
    if (probeHttp.ok && probeHttp.status_code == 206)
    {
        supportsRange = ParseContentRangeTotal(probeHttp.content_range, totalBytes);
    }
    else if (probeHttp.ok && probeHttp.status_code >= 200 && probeHttp.status_code < 300)
    {
        if (probeHttp.has_content_length)
        {
            totalBytes = probeHttp.content_length;
        }
    }
    else if (!probeHttp.ok)
    {
        if (outError)
        {
            *outError = "探测 CLI 安装包大小失败：" + probeHttp.error_message;
        }
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(stagingDir, ec);
    if (ec)
    {
        if (outError) *outError = "无法创建临时缓存目录：" + WideToUtf8(stagingDir.wstring());
        return false;
    }

    const std::uint64_t chunkSize  = (std::max)(std::uint64_t(16384), opts.chunk_size_bytes);
    const int           numStreams = std::clamp(opts.parallel_streams, 1, 16);

    if (supportsRange && totalBytes > chunkSize)
    {
        const std::size_t numChunks =
            static_cast<std::size_t>((totalBytes + chunkSize - 1ULL) / chunkSize);
        std::vector<bool> completed(numChunks, false);
        std::uint64_t     alreadyDoneBytes = 0;
        bool              resumed          = false;

        if (std::filesystem::exists(partPath, ec) && std::filesystem::exists(metaPath, ec) &&
            std::filesystem::file_size(partPath, ec) == totalBytes)
        {
            std::ifstream ifs(metaPath, std::ios::binary);
            const auto    metaJson = nlohmann::json::parse(ifs, nullptr, false);
            if (metaJson.is_object() &&
                ToLowerAscii(metaJson.value(hashFieldName, std::string())) == expectedHashHex &&
                metaJson.value("total_bytes", std::uint64_t(0)) == totalBytes &&
                metaJson.value("chunk_size_bytes", std::uint64_t(0)) == chunkSize &&
                metaJson.value("num_chunks", std::size_t(0)) == numChunks &&
                metaJson.contains("completed_chunks") && metaJson["completed_chunks"].is_array())
            {
                for (const auto& el : metaJson["completed_chunks"])
                {
                    if (el.is_number_integer())
                    {
                        const std::int64_t idxS = el.get<std::int64_t>();
                        if (idxS >= 0 && static_cast<std::size_t>(idxS) < numChunks)
                        {
                            const std::size_t idx = static_cast<std::size_t>(idxS);
                            if (!completed[idx])
                            {
                                completed[idx] = true;
                                const std::uint64_t cs = static_cast<std::uint64_t>(idx) * chunkSize;
                                const std::uint64_t ce = (std::min)(cs + chunkSize, totalBytes);
                                alreadyDoneBytes += (ce - cs);
                            }
                        }
                    }
                }
                resumed = (alreadyDoneBytes > 0);
            }
        }

        if (!resumed)
        {
            HANDLE hPre = CreateFileW(
                partPath.c_str(),
                GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hPre == INVALID_HANDLE_VALUE)
            {
                if (outError)
                {
                    *outError = "无法创建断点缓存文件 (Win32 err=" + std::to_string(GetLastError()) + ")";
                }
                return false;
            }
            LARGE_INTEGER li{};
            li.QuadPart = static_cast<LONGLONG>(totalBytes);
            const BOOL sizedOk = SetFilePointerEx(hPre, li, nullptr, FILE_BEGIN) && SetEndOfFile(hPre);
            CloseHandle(hPre);
            if (!sizedOk)
            {
                if (outError)
                {
                    *outError = "预分配下载缓存文件失败 (Win32 err=" + std::to_string(GetLastError()) + ")";
                }
                return false;
            }
            nlohmann::json initMeta = {
                {"version", versionStr},
                {"url", downloadUrl},
                {hashFieldName, expectedHashHex},
                {"total_bytes", totalBytes},
                {"chunk_size_bytes", chunkSize},
                {"num_chunks", numChunks},
                {"completed_chunks", nlohmann::json::array()},
            };
            WriteDownloadMetaJsonAtomic(metaPath, initMeta);
        }

        std::deque<std::size_t> pendingQueue;
        for (std::size_t idx = 0; idx < numChunks; ++idx)
        {
            if (!completed[idx])
            {
                pendingQueue.push_back(idx);
            }
        }

        std::mutex                 queueMutex;
        std::mutex                 metaMutex;
        std::mutex                 errMutex;
        std::atomic<std::uint64_t> liveDownloadedBytes{alreadyDoneBytes};
        std::atomic<std::uint64_t> sessionTransferredBytes{0};
        std::atomic<int>           activeWorkerCount{0};
        std::atomic<bool>          fatalError{false};
        std::string                firstFatalErr;

        auto persistCompleted = [&]() {
            std::vector<std::size_t> doneList;
            doneList.reserve(numChunks);
            for (std::size_t k = 0; k < numChunks; ++k)
            {
                if (completed[k])
                {
                    doneList.push_back(k);
                }
            }
            nlohmann::json mj = {
                {"version", versionStr},
                {"url", downloadUrl},
                {hashFieldName, expectedHashHex},
                {"total_bytes", totalBytes},
                {"chunk_size_bytes", chunkSize},
                {"num_chunks", numChunks},
                {"completed_chunks", doneList},
            };
            WriteDownloadMetaJsonAtomic(metaPath, mj);
        };

        const int actualWorkers =
            pendingQueue.empty() ? 0 : static_cast<int>((std::min)(static_cast<std::size_t>(numStreams), pendingQueue.size()));

        std::vector<std::thread> workers;
        workers.reserve(actualWorkers);
        for (int w = 0; w < actualWorkers; ++w)
        {
            workers.emplace_back([&]() {
                HANDLE hPart = CreateFileW(
                    partPath.c_str(),
                    GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr);
                if (hPart == INVALID_HANDLE_VALUE)
                {
                    const DWORD err = GetLastError();
                    std::lock_guard<std::mutex> el(errMutex);
                    if (!fatalError.exchange(true))
                    {
                        firstFatalErr = "打开缓存文件写入失败 (Win32 err=" + std::to_string(err) + ")";
                    }
                    return;
                }
                struct FileCloser
                {
                    HANDLE h;
                    ~FileCloser()
                    {
                        if (h != INVALID_HANDLE_VALUE)
                        {
                            FlushFileBuffers(h);
                            CloseHandle(h);
                        }
                    }
                } fileCloser{hPart};

                activeWorkerCount.fetch_add(1, std::memory_order_relaxed);
                while (!fatalError.load(std::memory_order_relaxed) &&
                       !(cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
                {
                    std::size_t chunkIdx = numChunks;
                    {
                        std::lock_guard<std::mutex> ql(queueMutex);
                        if (pendingQueue.empty())
                        {
                            break;
                        }
                        chunkIdx = pendingQueue.front();
                        pendingQueue.pop_front();
                    }

                    const std::uint64_t startOff  = static_cast<std::uint64_t>(chunkIdx) * chunkSize;
                    const std::uint64_t endIncl   = (std::min)(startOff + chunkSize, totalBytes) - 1ULL;
                    const std::uint64_t expectLen = (endIncl - startOff) + 1ULL;
                    const std::string   rangeVal  =
                        "bytes=" + std::to_string(startOff) + "-" + std::to_string(endIncl);

                    bool        chunkSuccess = false;
                    std::string lastChunkErr;
                    for (int retry = 0; retry < 5; ++retry)
                    {
                        if (fatalError.load(std::memory_order_relaxed) ||
                            (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
                        {
                            break;
                        }
                        if (retry > 0)
                        {
                            for (int sl = 0; sl < retry * 8; ++sl)
                            {
                                if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) break;
                                ::Sleep(50);
                            }
                            if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) break;
                        }

                        std::uint64_t writeCursor  = startOff;
                        std::uint64_t attemptBytes = 0;
                        bool          writeErr     = false;
                        const HttpRequestOutcome hr = ExecuteWinHttpGet(
                            resolvedUrl,
                            rangeVal,
                            opts.stall_timeout_ms,
                            false,
                            [&](const char* data, DWORD len) -> bool {
                                const std::uint64_t rem = expectLen - attemptBytes;
                                const DWORD         toWrite =
                                    (len > rem) ? static_cast<DWORD>(rem) : len;
                                if (toWrite == 0)
                                {
                                    return true;
                                }
                                OVERLAPPED ov{};
                                ov.Offset     = static_cast<DWORD>(writeCursor & 0xFFFFFFFFULL);
                                ov.OffsetHigh = static_cast<DWORD>((writeCursor >> 32) & 0xFFFFFFFFULL);
                                DWORD written = 0;
                                if (!WriteFile(hPart, data, toWrite, &written, &ov) || written != toWrite)
                                {
                                    writeErr = true;
                                    return false;
                                }
                                writeCursor += written;
                                attemptBytes += written;
                                liveDownloadedBytes.fetch_add(written, std::memory_order_relaxed);
                                sessionTransferredBytes.fetch_add(written, std::memory_order_relaxed);
                                return true;
                            },
                            cancel_flag,
                            &cancelReg);

                        if (hr.cancelled || (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
                        {
                            if (attemptBytes > 0)
                            {
                                liveDownloadedBytes.fetch_sub(attemptBytes, std::memory_order_relaxed);
                            }
                            break;
                        }

                        if (!writeErr && hr.ok && hr.status_code == 206 && attemptBytes == expectLen)
                        {
                            chunkSuccess = true;
                            break;
                        }

                        if (attemptBytes > 0)
                        {
                            liveDownloadedBytes.fetch_sub(attemptBytes, std::memory_order_relaxed);
                        }
                        if (writeErr)
                        {
                            lastChunkErr = "写入本地缓存文件失败";
                            break;
                        }
                        lastChunkErr = !hr.error_message.empty()
                                           ? hr.error_message
                                           : ("分片下载不完整 (HTTP " + std::to_string(hr.status_code) + ", " +
                                              std::to_string(attemptBytes) + "/" + std::to_string(expectLen) + ")");
                    }

                    if (chunkSuccess)
                    {
                        std::lock_guard<std::mutex> ml(metaMutex);
                        completed[chunkIdx] = true;
                        persistCompleted();
                    }
                    else if (!(cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
                    {
                        std::lock_guard<std::mutex> el(errMutex);
                        if (!fatalError.exchange(true))
                        {
                            firstFatalErr = lastChunkErr.empty() ? "下载分片重试多次后仍失败" : lastChunkErr;
                        }
                        break;
                    }
                }
                activeWorkerCount.fetch_sub(1, std::memory_order_relaxed);
            });
        }

        const auto    startTp         = std::chrono::steady_clock::now();
        auto          lastSampleTp    = startTp;
        std::uint64_t lastSampleBytes = 0;
        double        smoothedSpeed   = 0.0;

        auto emitDownloadTick = [&](bool forceFinal) {
            const auto          nowTp   = std::chrono::steady_clock::now();
            const std::uint64_t sessNow = sessionTransferredBytes.load(std::memory_order_relaxed);
            const double        dt      = std::chrono::duration<double>(nowTp - lastSampleTp).count();
            if (dt >= 0.25)
            {
                const double instSpeed =
                    static_cast<double>(sessNow - lastSampleBytes) / (std::max)(0.05, dt);
                smoothedSpeed   = (smoothedSpeed <= 1.0) ? instSpeed : (smoothedSpeed * 0.65 + instSpeed * 0.35);
                lastSampleTp    = nowTp;
                lastSampleBytes = sessNow;
            }
            const std::uint64_t doneNow = (std::min)(liveDownloadedBytes.load(std::memory_order_relaxed), totalBytes);
            const double        pct     = totalBytes > 0 ? (100.0 * static_cast<double>(doneNow) / totalBytes) : 0.0;
            const double        etaSec =
                (smoothedSpeed > 1024.0 && totalBytes > doneNow)
                    ? (static_cast<double>(totalBytes - doneNow) / smoothedSpeed)
                    : 0.0;

            std::ostringstream pctSs;
            pctSs << std::fixed << std::setprecision(1) << pct;

            AntigravityCliInstallProgress p;
            p.phase              = "downloading";
            p.version            = versionStr;
            p.downloaded_bytes   = doneNow;
            p.total_bytes        = totalBytes;
            p.speed_bytes_sec    = smoothedSpeed;
            p.active_streams     = activeWorkerCount.load(std::memory_order_relaxed);
            p.resumed_from_cache = resumed;
            std::string status =
                (resumed ? "续传下载 " : "多线程下载 ") + displayCliName + " v" +
                versionStr + "：" + FormatHumanSizeBytes(doneNow) + " / " + FormatHumanSizeBytes(totalBytes) +
                " (" + pctSs.str() + "%)";
            if (!forceFinal && smoothedSpeed > 1.0)
            {
                status += " · " + FormatHumanSpeed(smoothedSpeed);
                const std::string eta = FormatHumanEta(etaSec);
                if (!eta.empty())
                {
                    status += " · " + eta;
                }
            }
            p.status_text = std::move(status);
            emitProgress(p);
        };

        emitDownloadTick(false);
        while (true)
        {
            const bool anyLeft = [&]() {
                if (fatalError.load(std::memory_order_relaxed) ||
                    (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
                {
                    return false;
                }
                std::lock_guard<std::mutex> ml(metaMutex);
                for (bool b : completed)
                {
                    if (!b) return true;
                }
                return false;
            }();
            if (!anyLeft)
            {
                break;
            }
            emitDownloadTick(false);
            ::Sleep(120);
        }

        for (auto& t : workers)
        {
            if (t.joinable()) t.join();
        }

        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (outError) *outError = "已暂停下载（断点缓存已保存，再次点击即可继续续传）。";
            return false;
        }
        if (fatalError.load(std::memory_order_relaxed))
        {
            if (outError) *outError = firstFatalErr;
            return false;
        }
        emitDownloadTick(true);
        outTotalBytes = totalBytes;
        return true;
    }

    // Single-stream fallback when Range is not supported or file is smaller than 1 chunk
    bool        singleOk = false;
    std::string lastSingleErr;
    for (int retry = 0; retry < 3 && !singleOk; ++retry)
    {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (outError) *outError = "已暂停下载。";
            return false;
        }
        std::filesystem::remove(metaPath, ec);
        std::ofstream ofs(partPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
        {
            lastSingleErr = "无法打开本地临时文件进行下载。";
            break;
        }
        std::uint64_t gotBytes = 0;
        auto          lastEmit = std::chrono::steady_clock::now();
        auto          lastTp   = lastEmit;
        std::uint64_t lastGot  = 0;
        double        spd      = 0.0;

        const HttpRequestOutcome hr = ExecuteWinHttpGet(
            resolvedUrl,
            {},
            opts.stall_timeout_ms,
            false,
            [&](const char* data, DWORD len) -> bool {
                ofs.write(data, static_cast<std::streamsize>(len));
                if (!ofs.good()) return false;
                gotBytes += len;
                const auto now = std::chrono::steady_clock::now();
                if (std::chrono::duration<double>(now - lastEmit).count() >= 0.12)
                {
                    const double dt = std::chrono::duration<double>(now - lastTp).count();
                    if (dt >= 0.2)
                    {
                        spd     = static_cast<double>(gotBytes - lastGot) / dt;
                        lastTp  = now;
                        lastGot = gotBytes;
                    }
                    lastEmit = now;
                    AntigravityCliInstallProgress p;
                    p.phase            = "downloading";
                    p.version          = versionStr;
                    p.downloaded_bytes = gotBytes;
                    p.total_bytes      = totalBytes;
                    p.speed_bytes_sec  = spd;
                    p.active_streams   = 1;
                    p.status_text      = "正在下载 " + displayCliName + " v" + versionStr + "：" +
                                    FormatHumanSizeBytes(gotBytes) +
                                    (totalBytes > 0 ? (" / " + FormatHumanSizeBytes(totalBytes)) : "") +
                                    " · " + FormatHumanSpeed(spd);
                    emitProgress(p);
                }
                return true;
            },
            cancel_flag,
            &cancelReg);
        ofs.flush();
        ofs.close();

        if (hr.cancelled || (cancel_flag && cancel_flag->load(std::memory_order_relaxed)))
        {
            std::filesystem::remove(partPath, ec);
            if (outError) *outError = "已暂停下载。";
            return false;
        }
        if (hr.ok && hr.status_code >= 200 && hr.status_code < 300 && gotBytes > 0)
        {
            singleOk      = true;
            outTotalBytes = gotBytes;
            break;
        }
        lastSingleErr = hr.error_message.empty()
                            ? ("下载失败 (HTTP " + std::to_string(hr.status_code) + ")")
                            : hr.error_message;
    }
    if (!singleOk)
    {
        std::filesystem::remove(partPath, ec);
        if (outError) *outError = lastSingleErr;
        return false;
    }
    return true;
}

ProcessRunOutput RunCliProcessUtf8(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::string, std::string>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::string_view)>& on_stdout_line,
    const std::vector<std::string>& extra_env_removals)
{
    std::vector<std::pair<std::wstring, std::wstring>> wEnv;
    wEnv.reserve(extra_env.size());
    for (const auto& [k, v] : extra_env)
    {
        wEnv.emplace_back(Utf8ToWide(k), Utf8ToWide(v));
    }
    std::vector<std::wstring> wRemovals;
    wRemovals.reserve(extra_env_removals.size());
    for (const auto& k : extra_env_removals)
    {
        wRemovals.push_back(Utf8ToWide(k));
    }
    return RunCliProcessWin32(
        exe_utf8, args_utf8, working_dir, wEnv, interactive_console,
        timeout_ms, cancel_flag, on_stdout_line, wRemovals);
}

#else

namespace
{

char** GetPosixEnviron()
{
#ifdef __APPLE__
    char*** envPtr = _NSGetEnviron();
    return envPtr ? *envPtr : nullptr;
#else
    return ::environ;
#endif
}

std::vector<std::filesystem::path> StandardPosixCliSearchDirs()
{
    std::vector<std::filesystem::path> dirs;
    const std::filesystem::path        home = ResolvePosixHomeDir();
    if (!home.empty())
    {
        dirs.push_back(home / ".local" / "bin");
        dirs.push_back(home / "bin");
        dirs.push_back(home / ".npm-global" / "bin");
        dirs.push_back(home / ".bun" / "bin");
        dirs.push_back(home / ".cargo" / "bin");
    }
    dirs.push_back("/opt/homebrew/bin");
    dirs.push_back("/opt/homebrew/sbin");
    dirs.push_back("/usr/local/bin");
    dirs.push_back("/usr/bin");
    dirs.push_back("/bin");
    dirs.push_back("/usr/sbin");
    dirs.push_back("/sbin");
    return dirs;
}

std::string BuildAugmentedPosixPath(const std::string& currentPath, const std::filesystem::path& exeDir)
{
    std::vector<std::string> parts;
    auto                     addUnique = [&](const std::string& dir) {
        if (dir.empty())
        {
            return;
        }
        if (std::find(parts.begin(), parts.end(), dir) == parts.end())
        {
            parts.push_back(dir);
        }
    };

    if (!exeDir.empty())
    {
        addUnique(PathToUtf8(exeDir));
    }

    std::size_t start = 0;
    while (start <= currentPath.size())
    {
        const std::size_t colon = currentPath.find(':', start);
        const std::string item =
            (colon == std::string::npos) ? currentPath.substr(start) : currentPath.substr(start, colon - start);
        addUnique(item);
        if (colon == std::string::npos)
        {
            break;
        }
        start = colon + 1;
    }

    for (const auto& d : StandardPosixCliSearchDirs())
    {
        addUnique(PathToUtf8(d));
    }

    std::string joined;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
        {
            joined.push_back(':');
        }
        joined += parts[i];
    }
    return joined;
}

void EmitCompleteLines(std::string& lineBuf,
                       const char* data,
                       std::size_t len,
                       const std::function<void(std::string_view)>& onLine)
{
    if (!onLine || len == 0)
    {
        return;
    }
    lineBuf.append(data, len);
    std::size_t pos = 0;
    while (true)
    {
        const std::size_t nl = lineBuf.find('\n', pos);
        if (nl == std::string::npos)
        {
            break;
        }
        std::size_t end = nl;
        if (end > pos && lineBuf[end - 1] == '\r')
        {
            --end;
        }
        onLine(std::string_view(lineBuf.data() + pos, end - pos));
        pos = nl + 1;
    }
    if (pos > 0)
    {
        lineBuf.erase(0, pos);
    }
}

void TerminatePosixProcessGroup(pid_t pid)
{
    if (pid <= 0)
    {
        return;
    }
    (void)::kill(-pid, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    int        status   = 0;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno == ECHILD))
        {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    (void)::kill(-pid, SIGKILL);
    (void)::waitpid(pid, &status, 0);
}

#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
void EnsureCurlGlobalInitialized()
{
    struct CurlGlobalGuard
    {
        CurlGlobalGuard() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    };
    static CurlGlobalGuard s_guard;
}
#endif

}  // namespace

bool IsExistingRegularFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return !p.empty() && std::filesystem::exists(p, ec) && !ec &&
           std::filesystem::is_regular_file(p, ec) && !ec;
}

bool IsValidHexSha512(std::string_view s)
{
    if (s.size() != 128)
    {
        return false;
    }
    for (unsigned char ch : s)
    {
        if (!std::isxdigit(ch))
        {
            return false;
        }
    }
    return true;
}

bool IsValidHexSha256(std::string_view s)
{
    if (s.size() != 64)
    {
        return false;
    }
    for (unsigned char ch : s)
    {
        if (!std::isxdigit(ch))
        {
            return false;
        }
    }
    return true;
}

std::string GetEnvVarUtf8Posix(const char* name)
{
    if (!name || !*name)
    {
        return {};
    }
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string();
}

std::filesystem::path ResolvePosixHomeDir()
{
    if (const std::string envHome = TrimCliCopy(GetEnvVarUtf8Posix("HOME")); !envHome.empty())
    {
        return PathFromUtf8(envHome);
    }
    if (const struct passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_dir && *pw->pw_dir)
    {
        return PathFromUtf8(pw->pw_dir);
    }
    return {};
}

std::filesystem::path ExpandPosixUserPath(std::string_view raw_utf8)
{
    const std::string s = TrimCliCopy(raw_utf8);
    if (s.empty())
    {
        return {};
    }
    if (s == "~")
    {
        return ResolvePosixHomeDir();
    }
    if (s.size() >= 2 && s[0] == '~' && s[1] == '/')
    {
        const std::filesystem::path home = ResolvePosixHomeDir();
        if (!home.empty())
        {
            return home / PathFromUtf8(std::string_view(s).substr(2));
        }
    }
    return PathFromUtf8(s);
}

bool IsExistingExecutableFilePosix(const std::filesystem::path& p)
{
    std::error_code ec;
    if (p.empty() || !std::filesystem::exists(p, ec) || ec)
    {
        return false;
    }
    if (!std::filesystem::is_regular_file(p, ec) || ec)
    {
        return false;
    }
    return ::access(p.c_str(), X_OK) == 0;
}

std::string FindExecutableOnPosixPath(
    std::string_view bin_name,
    const std::vector<std::filesystem::path>& extra_dirs)
{
    const std::string binStr = TrimCliCopy(bin_name);
    if (binStr.empty())
    {
        return {};
    }

    std::vector<std::filesystem::path> dirs = extra_dirs;
    const std::string                  pathEnv = GetEnvVarUtf8Posix("PATH");
    std::size_t                        start   = 0;
    while (start <= pathEnv.size())
    {
        const std::size_t colon = pathEnv.find(':', start);
        const std::string item =
            (colon == std::string::npos) ? pathEnv.substr(start) : pathEnv.substr(start, colon - start);
        if (!item.empty())
        {
            dirs.push_back(ExpandPosixUserPath(item));
        }
        if (colon == std::string::npos)
        {
            break;
        }
        start = colon + 1;
    }
    for (const auto& stdDir : StandardPosixCliSearchDirs())
    {
        dirs.push_back(stdDir);
    }

    for (const auto& d : dirs)
    {
        if (d.empty())
        {
            continue;
        }
        const std::filesystem::path cand = d / PathFromUtf8(binStr);
        if (IsExistingExecutableFilePosix(cand))
        {
            return PathToUtf8(cand);
        }
    }
    return {};
}

std::string ComputeFileSha512Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError)
{
    if (outError) outError->clear();
#ifdef __APPLE__
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (outError) *outError = "无法读取待校验文件：" + PathToUtf8(filePath);
        return {};
    }
    CC_SHA512_CTX ctx;
    CC_SHA512_Init(&ctx);
    std::vector<char> buf(64 * 1024);
    while (ifs)
    {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
        {
            if (outError) *outError = "已取消 SHA-512 校验。";
            return {};
        }
        ifs.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = ifs.gcount();
        if (got > 0)
        {
            CC_SHA512_Update(&ctx, buf.data(), static_cast<CC_LONG>(got));
        }
    }
    unsigned char digest[CC_SHA512_DIGEST_LENGTH]{};
    CC_SHA512_Final(digest, &ctx);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string           hex;
    hex.reserve(CC_SHA512_DIGEST_LENGTH * 2);
    for (unsigned char b : digest)
    {
        hex.push_back(kHex[(b >> 4) & 0x0F]);
        hex.push_back(kHex[b & 0x0F]);
    }
    return hex;
#else
    std::string              tool = FindExecutableOnPosixPath("sha512sum");
    std::vector<std::string> args;
    if (!tool.empty())
    {
        args = {PathToUtf8(filePath)};
    }
    else
    {
        tool = FindExecutableOnPosixPath("shasum");
        args = {"-a", "512", PathToUtf8(filePath)};
    }
    if (tool.empty())
    {
        if (outError) *outError = "系统未找到 sha512sum / shasum 工具。";
        return {};
    }
    const auto run = RunCliProcessPosix(tool, args, {}, {}, false, 30000, cancelFlag);
    if (!run.launched || run.exit_code != 0)
    {
        if (outError) *outError = run.error_message.empty() ? "计算 SHA-512 校验失败。" : run.error_message;
        return {};
    }
    const std::string trimmed = TrimCliCopy(run.stdout_text);
    const std::size_t sp      = trimmed.find_first_of(" \t\r\n");
    const std::string token   = ToLowerAscii(sp == std::string::npos ? trimmed : trimmed.substr(0, sp));
    if (!IsValidHexSha512(token))
    {
        if (outError) *outError = "SHA-512 校验输出格式无效。";
        return {};
    }
    return token;
#endif
}

std::string ComputeFileSha256Hex(
    const std::filesystem::path& filePath,
    const std::atomic<bool>* cancelFlag,
    std::string* outError)
{
    if (outError) outError->clear();
#ifdef __APPLE__
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (outError) *outError = "无法读取待校验文件：" + PathToUtf8(filePath);
        return {};
    }
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    std::vector<char> buf(64 * 1024);
    while (ifs)
    {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
        {
            if (outError) *outError = "已取消 SHA-256 校验。";
            return {};
        }
        ifs.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = ifs.gcount();
        if (got > 0)
        {
            CC_SHA256_Update(&ctx, buf.data(), static_cast<CC_LONG>(got));
        }
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH]{};
    CC_SHA256_Final(digest, &ctx);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string           hex;
    hex.reserve(CC_SHA256_DIGEST_LENGTH * 2);
    for (unsigned char b : digest)
    {
        hex.push_back(kHex[(b >> 4) & 0x0F]);
        hex.push_back(kHex[b & 0x0F]);
    }
    return hex;
#else
    std::string              tool = FindExecutableOnPosixPath("sha256sum");
    std::vector<std::string> args;
    if (!tool.empty())
    {
        args = {PathToUtf8(filePath)};
    }
    else
    {
        tool = FindExecutableOnPosixPath("shasum");
        args = {"-a", "256", PathToUtf8(filePath)};
    }
    if (tool.empty())
    {
        if (outError) *outError = "系统未找到 sha256sum / shasum 工具。";
        return {};
    }
    const auto run = RunCliProcessPosix(tool, args, {}, {}, false, 30000, cancelFlag);
    if (!run.launched || run.exit_code != 0)
    {
        if (outError) *outError = run.error_message.empty() ? "计算 SHA-256 校验失败。" : run.error_message;
        return {};
    }
    const std::string trimmed = TrimCliCopy(run.stdout_text);
    const std::size_t sp      = trimmed.find_first_of(" \t\r\n");
    const std::string token   = ToLowerAscii(sp == std::string::npos ? trimmed : trimmed.substr(0, sp));
    if (!IsValidHexSha256(token))
    {
        if (outError) *outError = "SHA-256 校验输出格式无效。";
        return {};
    }
    return token;
#endif
}

ProcessRunOutput RunCliProcessPosix(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::string, std::string>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::string_view)>& on_stdout_line,
    const std::vector<std::string>& extra_env_removals)
{
    (void)interactive_console;
    ProcessRunOutput res;

    const std::filesystem::path exePath = ExpandPosixUserPath(exe_utf8);
    if (!IsExistingExecutableFilePosix(exePath))
    {
        res.error_message = "未找到可执行文件或缺少执行权限：" + std::string(exe_utf8);
        return res;
    }

    const std::string exeStr = PathToUtf8(exePath);

    std::vector<std::string> argvStorage;
    argvStorage.reserve(1 + args_utf8.size());
    argvStorage.push_back(exeStr);
    for (const auto& a : args_utf8)
    {
        argvStorage.push_back(a);
    }
    std::vector<char*> argvPtrs;
    argvPtrs.reserve(argvStorage.size() + 1);
    for (auto& s : argvStorage)
    {
        argvPtrs.push_back(s.data());
    }
    argvPtrs.push_back(nullptr);

    // Prepare child environment before fork() so the child executes only async-signal-safe syscalls.
    std::vector<std::pair<std::string, std::string>> envMap;
    if (char** envpRaw = GetPosixEnviron())
    {
        for (char** p = envpRaw; *p != nullptr; ++p)
        {
            const std::string_view entry(*p);
            const std::size_t      eq = entry.find('=');
            if (eq == std::string_view::npos || eq == 0)
            {
                continue;
            }
            const std::string key(entry.substr(0, eq));
            if (key == "ELECTRON_RUN_AS_NODE" ||
                std::find(extra_env_removals.begin(), extra_env_removals.end(), key) != extra_env_removals.end())
            {
                continue;
            }
            envMap.emplace_back(key, std::string(entry.substr(eq + 1)));
        }
    }

    auto hasEnvKey = [&](std::string_view k) -> bool {
        for (const auto& kv : envMap)
        {
            if (kv.first == k && !kv.second.empty())
            {
                return true;
            }
        }
        return false;
    };

    auto setEnvKey = [&](const std::string& k, const std::string& v) {
        for (auto& kv : envMap)
        {
            if (kv.first == k)
            {
                kv.second = v;
                return;
            }
        }
        envMap.emplace_back(k, v);
    };

    // Inherit macOS/POSIX system proxy for GUI-launched apps when no explicit proxy env is set
    if (!hasEnvKey("HTTPS_PROXY") && !hasEnvKey("https_proxy") &&
        !hasEnvKey("HTTP_PROXY") && !hasEnvKey("http_proxy") &&
        !hasEnvKey("ALL_PROXY") && !hasEnvKey("all_proxy"))
    {
        const std::string sysProxy = DetectWindowsSystemHttpProxyUrl();
        if (!sysProxy.empty())
        {
            setEnvKey("HTTPS_PROXY", sysProxy);
            setEnvKey("HTTP_PROXY", sysProxy);
            setEnvKey("https_proxy", sysProxy);
            setEnvKey("http_proxy", sysProxy);
            if (!hasEnvKey("NO_PROXY") && !hasEnvKey("no_proxy"))
            {
                setEnvKey("NO_PROXY", "127.0.0.1,localhost,::1");
                setEnvKey("no_proxy", "127.0.0.1,localhost,::1");
            }
        }
    }

    for (const auto& [k, v] : extra_env)
    {
        setEnvKey(k, v);
    }

    std::string curPath;
    for (const auto& [k, v] : envMap)
    {
        if (k == "PATH")
        {
            curPath = v;
            break;
        }
    }
    setEnvKey("PATH", BuildAugmentedPosixPath(curPath, exePath.parent_path()));

    std::vector<std::string> envStorage;
    envStorage.reserve(envMap.size());
    for (const auto& [k, v] : envMap)
    {
        envStorage.push_back(k + "=" + v);
    }
    std::vector<char*> envPtrs;
    envPtrs.reserve(envStorage.size() + 1);
    for (auto& s : envStorage)
    {
        envPtrs.push_back(s.data());
    }
    envPtrs.push_back(nullptr);

    std::string workDirStr;
    if (!working_dir.empty())
    {
        std::error_code ec;
        if (std::filesystem::exists(working_dir, ec) && std::filesystem::is_directory(working_dir, ec))
        {
            workDirStr = PathToUtf8(working_dir);
        }
    }

    int outPipe[2]{-1, -1};
    int errPipe[2]{-1, -1};
    if (::pipe(outPipe) != 0)
    {
        res.error_message = "创建子进程 stdout 管道失败。";
        return res;
    }
    if (::pipe(errPipe) != 0)
    {
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        res.error_message = "创建子进程 stderr 管道失败。";
        return res;
    }

    (void)::fcntl(outPipe[0], F_SETFD, FD_CLOEXEC);
    (void)::fcntl(errPipe[0], F_SETFD, FD_CLOEXEC);

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        ::close(errPipe[0]);
        ::close(errPipe[1]);
        res.error_message = std::string("启动子进程失败 (fork errno=") + std::to_string(errno) + ")。";
        return res;
    }

    if (pid == 0)
    {
        (void)::setpgid(0, 0);
        const int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0)
        {
            (void)::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO)
            {
                ::close(devNull);
            }
        }
        (void)::dup2(outPipe[1], STDOUT_FILENO);
        (void)::dup2(errPipe[1], STDERR_FILENO);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        ::close(errPipe[0]);
        ::close(errPipe[1]);

        if (!workDirStr.empty())
        {
            (void)::chdir(workDirStr.c_str());
        }
        ::execve(exeStr.c_str(), argvPtrs.data(), envPtrs.data());
        ::_exit(127);
    }

    // Parent process
    ::close(outPipe[1]);
    ::close(errPipe[1]);
    (void)::setpgid(pid, pid);

    auto setNonBlock = [](int fd) {
        const int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
        {
            (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        }
    };
    setNonBlock(outPipe[0]);
    setNonBlock(errPipe[0]);

    res.launched = true;

    const auto startTp           = std::chrono::steady_clock::now();
    auto       lastActivityTp    = startTp;
    const bool useIdleTimeout    = (timeout_ms >= 60000);
    const long long effectiveMs  = useIdleTimeout
                                       ? (std::max)(static_cast<long long>(timeout_ms), 900000LL)
                                       : static_cast<long long>(timeout_ms);
    bool       outOpen = true;
    bool       errOpen = true;
    bool       reaped  = false;
    int        status  = 0;
    std::string lineBuf;
    char        readBuf[4096];
    static constexpr std::size_t kMaxCaptureBytes = 4 * 1024 * 1024;

    auto drainFd = [&](int fd, bool isStdout, bool& openFlag) {
        while (openFlag)
        {
            const ssize_t n = ::read(fd, readBuf, sizeof(readBuf));
            if (n > 0)
            {
                lastActivityTp        = std::chrono::steady_clock::now();
                const std::size_t cnt = static_cast<std::size_t>(n);
                if (isStdout)
                {
                    if (res.stdout_text.size() < kMaxCaptureBytes)
                    {
                        const std::size_t take = (std::min)(cnt, kMaxCaptureBytes - res.stdout_text.size());
                        res.stdout_text.append(readBuf, take);
                    }
                    EmitCompleteLines(lineBuf, readBuf, cnt, on_stdout_line);
                }
                else if (res.stderr_text.size() < kMaxCaptureBytes)
                {
                    const std::size_t take = (std::min)(cnt, kMaxCaptureBytes - res.stderr_text.size());
                    res.stderr_text.append(readBuf, take);
                }
            }
            else if (n == 0)
            {
                openFlag = false;
            }
            else
            {
                if (errno == EINTR)
                {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                {
                    break;
                }
                openFlag = false;
            }
        }
    };

    while (outOpen || errOpen)
    {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            res.cancelled     = true;
            res.error_message = "已取消外部 CLI 执行。";
            TerminatePosixProcessGroup(pid);
            reaped = true;
            break;
        }
        if (effectiveMs > 0)
        {
            const auto refTp = useIdleTimeout ? lastActivityTp : startTp;
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - refTp).count();
            if (elapsedMs >= effectiveMs)
            {
                res.timed_out     = true;
                res.error_message = "外部 CLI 执行超时。";
                TerminatePosixProcessGroup(pid);
                reaped = true;
                break;
            }
        }

        struct pollfd fds[2]{};
        nfds_t        nfds    = 0;
        int           outIdx  = -1;
        int           errIdx  = -1;
        if (outOpen)
        {
            outIdx          = static_cast<int>(nfds);
            fds[nfds].fd    = outPipe[0];
            fds[nfds].events = POLLIN;
            ++nfds;
        }
        if (errOpen)
        {
            errIdx          = static_cast<int>(nfds);
            fds[nfds].fd    = errPipe[0];
            fds[nfds].events = POLLIN;
            ++nfds;
        }

        const int pr = ::poll(fds, nfds, 50);
        if (pr > 0)
        {
            if (outIdx >= 0 && (fds[outIdx].revents & (POLLIN | POLLHUP | POLLERR)))
            {
                drainFd(outPipe[0], true, outOpen);
            }
            if (errIdx >= 0 && (fds[errIdx].revents & (POLLIN | POLLHUP | POLLERR)))
            {
                drainFd(errPipe[0], false, errOpen);
            }
        }
        else if (pr < 0 && errno != EINTR)
        {
            break;
        }
    }

    ::close(outPipe[0]);
    ::close(errPipe[0]);

    if (!lineBuf.empty() && on_stdout_line)
    {
        while (!lineBuf.empty() && (lineBuf.back() == '\r' || lineBuf.back() == '\n'))
        {
            lineBuf.pop_back();
        }
        if (!lineBuf.empty())
        {
            on_stdout_line(lineBuf);
        }
    }

    if (!reaped)
    {
        while (true)
        {
            const pid_t wr = ::waitpid(pid, &status, 0);
            if (wr == pid)
            {
                reaped = true;
                break;
            }
            if (wr < 0 && errno == EINTR)
            {
                continue;
            }
            break;
        }
    }

    if (reaped && !res.cancelled && !res.timed_out)
    {
        if (WIFEXITED(status))
        {
            res.exit_code = WEXITSTATUS(status);
        }
        else if (WIFSIGNALED(status))
        {
            res.exit_code = 128 + WTERMSIG(status);
        }
    }
    return res;
}

ProcessRunOutput RunCliProcessUtf8(
    std::string_view exe_utf8,
    const std::vector<std::string>& args_utf8,
    const std::filesystem::path& working_dir,
    const std::vector<std::pair<std::string, std::string>>& extra_env,
    bool interactive_console,
    int timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::string_view)>& on_stdout_line,
    const std::vector<std::string>& extra_env_removals)
{
    return RunCliProcessPosix(
        exe_utf8, args_utf8, working_dir, extra_env, interactive_console,
        timeout_ms, cancel_flag, on_stdout_line, extra_env_removals);
}

bool FetchUrlTextCurlPosix(
    const std::string& url,
    int timeout_ms,
    std::string& out_body,
    int* out_http_status,
    const std::atomic<bool>* cancel_flag,
    std::string* out_error)
{
    out_body.clear();
    if (out_http_status) *out_http_status = 0;
    if (out_error) out_error->clear();

#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
    EnsureCurlGlobalInitialized();
    CURL* curl = curl_easy_init();
    if (!curl)
    {
        if (out_error) *out_error = "初始化 libcurl 失败。";
        return false;
    }

    struct MemCtx
    {
        std::string*             body = nullptr;
        const std::atomic<bool>* cancel = nullptr;
    } ctx{&out_body, cancel_flag};

    auto writeCb = +[](char* ptr, std::size_t size, std::size_t nmemb, void* userdata) -> std::size_t {
        auto* c = static_cast<MemCtx*>(userdata);
        if (c->cancel && c->cancel->load(std::memory_order_relaxed))
        {
            return 0;
        }
        const std::size_t total = size * nmemb;
        if (c->body->size() + total > 4 * 1024 * 1024)
        {
            return 0;
        }
        c->body->append(ptr, total);
        return total;
    };

    auto xferCb = +[](void* clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
        auto* c = static_cast<MemCtx*>(clientp);
        return (c->cancel && c->cancel->load(std::memory_order_relaxed)) ? 1 : 0;
    };

    const long timeoutSec = static_cast<long>((std::max)(5, (timeout_ms + 999) / 1000));
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA-CLI-Installer/1.0 (macOS/POSIX)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSec);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef CURLSSLOPT_NATIVE_CA
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    {
        bool hasEnvProxy = false;
        for (const char* k : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
        {
            if (!GetEnvVarUtf8Posix(k).empty())
            {
                hasEnvProxy = true;
                break;
            }
        }
        if (!hasEnvProxy)
        {
            const std::string sysProxy = DetectWindowsSystemHttpProxyUrl();
            if (!sysProxy.empty())
            {
                curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
            }
        }
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

    const CURLcode cc       = curl_easy_perform(curl);
    long           httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);

    if (out_http_status) *out_http_status = static_cast<int>(httpCode);
    if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
    {
        if (out_error) *out_error = "已取消请求。";
        return false;
    }
    if (cc != CURLE_OK)
    {
        if (out_error) *out_error = std::string("网络请求失败：") + curl_easy_strerror(cc);
        return false;
    }
    if (httpCode < 200 || httpCode >= 300)
    {
        if (out_error) *out_error = "HTTP 状态异常 (" + std::to_string(httpCode) + ")";
        return false;
    }
    return true;
#else
    (void)url;
    (void)timeout_ms;
    (void)cancel_flag;
    if (out_error) *out_error = "当前构建未启用 libcurl，无法自动下载。";
    return false;
#endif
}

bool DownloadFileCurlPosix(
    const std::string& url,
    const std::filesystem::path& dest_part,
    std::uint64_t& out_total_bytes,
    int stall_timeout_ms,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::uint64_t downloaded, std::uint64_t total, double speed_bps)>& on_progress,
    std::string* out_error)
{
    out_total_bytes = 0;
    if (out_error) out_error->clear();

#if defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
    EnsureCurlGlobalInitialized();
    std::error_code ec;
    if (!dest_part.parent_path().empty())
    {
        std::filesystem::create_directories(dest_part.parent_path(), ec);
    }

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (out_error) *out_error = "已暂停下载。";
            return false;
        }

        std::uint64_t resumeFrom = 0;
        if (attempt == 0 && std::filesystem::exists(dest_part, ec) && !ec)
        {
            resumeFrom = std::filesystem::file_size(dest_part, ec);
            if (ec) resumeFrom = 0;
        }
        else if (attempt > 0)
        {
            std::filesystem::remove(dest_part, ec);
        }

        std::ofstream ofs(dest_part,
                          std::ios::binary | (resumeFrom > 0 ? std::ios::app : std::ios::trunc));
        if (!ofs.is_open())
        {
            if (out_error) *out_error = "无法打开本地缓存文件：" + PathToUtf8(dest_part);
            return false;
        }

        CURL* curl = curl_easy_init();
        if (!curl)
        {
            if (out_error) *out_error = "初始化 libcurl 失败。";
            return false;
        }

        struct DlCtx
        {
            std::ofstream*                                                               ofs       = nullptr;
            const std::atomic<bool>*                                                     cancel    = nullptr;
            std::uint64_t                                                                baseOff   = 0;
            std::uint64_t                                                                sessionDl = 0;
            std::uint64_t                                                                totalEst  = 0;
            std::chrono::steady_clock::time_point                                        lastEmit;
            std::chrono::steady_clock::time_point                                        lastTp;
            std::uint64_t                                                                lastBytes = 0;
            double                                                                       speedBps  = 0.0;
            const std::function<void(std::uint64_t, std::uint64_t, double)>*             cb        = nullptr;
        } ctx;
        ctx.ofs      = &ofs;
        ctx.cancel   = cancel_flag;
        ctx.baseOff  = resumeFrom;
        ctx.lastEmit = std::chrono::steady_clock::now();
        ctx.lastTp   = ctx.lastEmit;
        ctx.cb       = &on_progress;

        auto writeCb = +[](char* ptr, std::size_t size, std::size_t nmemb, void* userdata) -> std::size_t {
            auto* c = static_cast<DlCtx*>(userdata);
            if (c->cancel && c->cancel->load(std::memory_order_relaxed))
            {
                return 0;
            }
            const std::size_t total = size * nmemb;
            c->ofs->write(ptr, static_cast<std::streamsize>(total));
            if (!c->ofs->good())
            {
                return 0;
            }
            c->sessionDl += total;
            return total;
        };

        auto xferCb = +[](void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) -> int {
            auto* c = static_cast<DlCtx*>(clientp);
            if (c->cancel && c->cancel->load(std::memory_order_relaxed))
            {
                return 1;
            }
            const std::uint64_t done = c->baseOff + (dlnow > 0 ? static_cast<std::uint64_t>(dlnow) : c->sessionDl);
            const std::uint64_t tot  = (dltotal > 0) ? (c->baseOff + static_cast<std::uint64_t>(dltotal)) : 0;
            if (tot > 0) c->totalEst = tot;
            const auto now = std::chrono::steady_clock::now();
            if (c->cb && *c->cb && std::chrono::duration<double>(now - c->lastEmit).count() >= 0.12)
            {
                const double dt = std::chrono::duration<double>(now - c->lastTp).count();
                if (dt >= 0.2)
                {
                    c->speedBps  = static_cast<double>(done > c->lastBytes ? (done - c->lastBytes) : 0) / dt;
                    c->lastTp    = now;
                    c->lastBytes = done;
                }
                c->lastEmit = now;
                (*c->cb)(done, c->totalEst, c->speedBps);
            }
            return 0;
        };

        const long lowSpeedSec = static_cast<long>((std::max)(15, (stall_timeout_ms + 999) / 1000));
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA-CLI-Installer/1.0 (macOS/POSIX)");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, lowSpeedSec);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef CURLSSLOPT_NATIVE_CA
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
        {
            bool hasEnvProxy = false;
            for (const char* k : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
            {
                if (!GetEnvVarUtf8Posix(k).empty())
                {
                    hasEnvProxy = true;
                    break;
                }
            }
            if (!hasEnvProxy)
            {
                const std::string sysProxy = DetectWindowsSystemHttpProxyUrl();
                if (!sysProxy.empty())
                {
                    curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
                }
            }
        }
        if (resumeFrom > 0)
        {
            curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(resumeFrom));
        }
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferCb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

        const CURLcode cc       = curl_easy_perform(curl);
        long           httpCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        curl_easy_cleanup(curl);
        ofs.flush();
        ofs.close();

        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed))
        {
            if (out_error) *out_error = "已暂停下载（断点缓存已保留）。";
            return false;
        }

        // If server rejected Range (416) or returned full 200 on an append resume, retry cleanly from 0.
        if (resumeFrom > 0 && (httpCode == 416 || httpCode == 200))
        {
            continue;
        }

        if (cc == CURLE_OK && httpCode >= 200 && httpCode < 300)
        {
            const std::uint64_t finalSz = std::filesystem::file_size(dest_part, ec);
            out_total_bytes             = ec ? (resumeFrom + ctx.sessionDl) : finalSz;
            if (on_progress)
            {
                on_progress(out_total_bytes, out_total_bytes, ctx.speedBps);
            }
            return out_total_bytes > 0;
        }

        if (out_error)
        {
            *out_error = (cc != CURLE_OK)
                             ? (std::string("下载失败：") + curl_easy_strerror(cc))
                             : ("下载失败 (HTTP " + std::to_string(httpCode) + ")");
        }
        if (resumeFrom == 0)
        {
            break;
        }
    }
    return false;
#else
    (void)url;
    (void)dest_part;
    (void)stall_timeout_ms;
    (void)cancel_flag;
    (void)on_progress;
    if (out_error) *out_error = "当前构建未启用 libcurl，无法自动下载。";
    return false;
#endif
}

#endif  // _WIN32

}  // namespace cli_detail
}  // namespace lixteen::ai
