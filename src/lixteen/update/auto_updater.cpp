#include "lixteen/update/auto_updater.h"
#include "update_public_key.h"
#include "lixteen/util/str.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#ifdef _MSC_VER
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#endif
#endif
namespace lixteen::update
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

#ifdef _WIN32
std::wstring Utf8ToWide(std::string_view aUtf8)
{
    if (aUtf8.empty())
    {
        return {};
    }
    const int n = ::MultiByteToWideChar(
        CP_UTF8, 0, aUtf8.data(), static_cast<int>(aUtf8.size()), nullptr, 0);
    if (n <= 0)
    {
        return {};
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, aUtf8.data(), static_cast<int>(aUtf8.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(std::wstring_view aWide)
{
    if (aWide.empty())
    {
        return {};
    }
    const int n = ::WideCharToMultiByte(
        CP_UTF8, 0, aWide.data(), static_cast<int>(aWide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
    {
        return {};
    }
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, aWide.data(), static_cast<int>(aWide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string DetectProxyHostPortForWinHttp()
{
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
            0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD enabled = 0;
        DWORD sz      = sizeof(enabled);
        if (::RegQueryValueExW(hKey, L"ProxyEnable", nullptr, nullptr,
                               reinterpret_cast<LPBYTE>(&enabled), &sz) == ERROR_SUCCESS &&
            enabled != 0)
        {
            wchar_t buf[1024]{};
            DWORD   bufSz = sizeof(buf);
            if (::RegQueryValueExW(hKey, L"ProxyServer", nullptr, nullptr,
                                   reinterpret_cast<LPBYTE>(buf), &bufSz) == ERROR_SUCCESS)
            {
                ::RegCloseKey(hKey);
                std::string proxy = TrimAscii(WideToUtf8(buf));
                if (!proxy.empty())
                {
                    return proxy;
                }
            }
        }
        ::RegCloseKey(hKey);
    }

    for (const wchar_t* envName : {L"HTTPS_PROXY", L"https_proxy", L"HTTP_PROXY", L"http_proxy"})
    {
        if (const wchar_t* val = _wgetenv(envName))
        {
            std::string trimmed = TrimAscii(WideToUtf8(val));
            if (!trimmed.empty())
            {
                return trimmed;
            }
        }
    }
    return {};
}

bool IsLocalHostName(const std::wstring& aHost)
{
    return aHost == L"127.0.0.1" || _wcsicmp(aHost.c_str(), L"localhost") == 0 ||
           aHost == L"::1" || aHost == L"[::1]";
}

bool IsDirectPreferredHost(const std::wstring& aHost)
{
    if (IsLocalHostName(aHost))
    {
        return true;
    }
    const size_t n = aHost.size();
    if (n == 11 && _wcsicmp(aHost.c_str(), L"lixteen.com") == 0)
    {
        return true;
    }
    if (n > 12 && _wcsicmp(aHost.c_str() + (n - 12), L".lixteen.com") == 0)
    {
        return true;
    }
    return false;
}

enum class ProxyMode
{
    NoProxy,
    AutoProxy,
    NamedProxy
};

std::vector<ProxyMode> BuildProxyAttempts(const std::wstring& aHost,
                                          const std::string&  aNamedProxy)
{
    std::vector<ProxyMode> attempts;
    if (IsLocalHostName(aHost))
    {
        attempts.push_back(ProxyMode::NoProxy);
        return attempts;
    }
    if (IsDirectPreferredHost(aHost))
    {
        attempts.push_back(ProxyMode::NoProxy);
        if (!aNamedProxy.empty())
        {
            attempts.push_back(ProxyMode::NamedProxy);
        }
        attempts.push_back(ProxyMode::AutoProxy);
        return attempts;
    }
    if (!aNamedProxy.empty())
    {
        attempts.push_back(ProxyMode::NamedProxy);
    }
    attempts.push_back(ProxyMode::NoProxy);
    attempts.push_back(ProxyMode::AutoProxy);
    return attempts;
}

struct ParsedWinHttpUrl
{
    std::wstring  host;
    std::wstring  path_and_query;
    INTERNET_PORT port     = INTERNET_DEFAULT_HTTPS_PORT;
    bool          is_https = true;
};

bool ParseWinHttpUrl(const std::string& aUrlUtf8,
                     ParsedWinHttpUrl&  aOutUrl,
                     std::string*       aOutError)
{
    const std::wstring wurl = Utf8ToWide(aUrlUtf8);
    if (wurl.empty())
    {
        if (aOutError)
        {
            *aOutError = "无效的更新 URL";
        }
        return false;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwSchemeLength    = static_cast<DWORD>(-1);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!::WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc))
    {
        if (aOutError)
        {
            *aOutError = "解析更新地址失败";
        }
        return false;
    }

    aOutUrl.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    aOutUrl.path_and_query =
        (uc.dwUrlPathLength > 0) ? std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength)
                                 : std::wstring(L"/");
    if (uc.dwExtraInfoLength > 0)
    {
        aOutUrl.path_and_query.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    aOutUrl.port     = uc.nPort;
    aOutUrl.is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return true;
}

bool OpenWinHttpSessionAndConnect(const ParsedWinHttpUrl& aUrl,
                                  ProxyMode               aProxyMode,
                                  const std::string&      aNamedProxy,
                                  int                     aTimeoutMs,
                                  HINTERNET&              aOutSession,
                                  HINTERNET&              aOutConnect,
                                  std::string*            aOutError,
                                  int                     aRecvTimeoutMs = -1)
{
    aOutSession = nullptr;
    aOutConnect = nullptr;

    DWORD        accessType     = WINHTTP_ACCESS_TYPE_NO_PROXY;
    std::wstring proxyNameW;
    LPCWSTR      proxyNamePtr   = WINHTTP_NO_PROXY_NAME;
    LPCWSTR      proxyBypassPtr = WINHTTP_NO_PROXY_BYPASS;
    if (aProxyMode == ProxyMode::AutoProxy)
    {
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
        accessType = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
#else
        accessType = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
    }
    else if (aProxyMode == ProxyMode::NamedProxy)
    {
        accessType     = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        proxyNameW     = Utf8ToWide(aNamedProxy);
        proxyNamePtr   = proxyNameW.c_str();
        proxyBypassPtr = L"<local>";
    }

    HINTERNET hSession = ::WinHttpOpen(
        L"LixteenEDA-Updater/1.0", accessType, proxyNamePtr, proxyBypassPtr, 0);
    if (!hSession)
    {
        if (aOutError)
        {
            *aOutError = "初始化网络会话失败";
        }
        return false;
    }

    const int clampedTimeout = std::max(2500, aTimeoutMs);
    const int recvTimeout    = (aRecvTimeoutMs > 0) ? std::max(2000, aRecvTimeoutMs) : clampedTimeout;
    ::WinHttpSetTimeouts(hSession, clampedTimeout, clampedTimeout, clampedTimeout, recvTimeout);

#ifdef WINHTTP_OPTION_SECURE_PROTOCOLS
    DWORD secProt = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    secProt |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    ::WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &secProt, sizeof(secProt));
#endif

    HINTERNET hConnect = ::WinHttpConnect(hSession, aUrl.host.c_str(), aUrl.port, 0);
    if (!hConnect)
    {
        if (aOutError)
        {
            *aOutError = "无法连接更新服务器";
        }
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    aOutSession = hSession;
    aOutConnect = hConnect;
    return true;
}

std::mutex& TestUpdateHostOverrideMutex()
{
    static std::mutex m;
    return m;
}

std::wstring& TestUpdateHostOverrideValue()
{
    static std::wstring host;
    return host;
}

bool IsOfficialAllowlistedUpdateHost(const std::wstring& aHost)
{
    if (aHost.empty())
    {
        return false;
    }
    static constexpr const wchar_t* kOfficialUpdateHosts[] = {
        L"eda.lixteen.com",
        L"dl.lixteen.com",
        L"cdn.lixteen.com",
        L"api.lixteen.com",
        L"lixteen.com",
    };
    for (const wchar_t* allowed : kOfficialUpdateHosts)
    {
        if (_wcsicmp(aHost.c_str(), allowed) == 0)
        {
            return true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(TestUpdateHostOverrideMutex());
        const std::wstring&         overrideHost = TestUpdateHostOverrideValue();
        if (!overrideHost.empty() && _wcsicmp(aHost.c_str(), overrideHost.c_str()) == 0)
        {
            return true;
        }
    }
    return false;
}

std::string NormalizeHexThumbprint(std::string_view aRaw)
{
    std::string out;
    out.reserve(aRaw.size());
    for (unsigned char ch : aRaw)
    {
        if (ch == ':' || ch == '-' || ch <= 0x20U)
        {
            continue;
        }
        if (!std::isxdigit(ch))
        {
            return {};
        }
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool IsAllowedManifestOrDownloadUrlImpl(std::string_view aUrl,
                                        bool             aAllowLoopbackForTesting,
                                        std::string*     aOutReason)
{
    const std::string  trimmed = TrimAscii(aUrl);
    const std::wstring wurl    = Utf8ToWide(trimmed);
    if (wurl.empty())
    {
        if (aOutReason)
        {
            *aOutReason = "URL 不能为空";
        }
        return false;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize     = sizeof(uc);
    uc.dwSchemeLength   = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUserNameLength = static_cast<DWORD>(-1);
    uc.dwPasswordLength = static_cast<DWORD>(-1);
    if (!::WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc) ||
        uc.dwHostNameLength == 0 || !uc.lpszHostName)
    {
        if (aOutReason)
        {
            *aOutReason = "URL 格式无效";
        }
        return false;
    }

    if (uc.dwUserNameLength > 0 || uc.dwPasswordLength > 0)
    {
        if (aOutReason)
        {
            *aOutReason = "更新地址不允许内嵌用户凭据";
        }
        return false;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    if (IsLocalHostName(host))
    {
        if (aAllowLoopbackForTesting &&
            (uc.nScheme == INTERNET_SCHEME_HTTP || uc.nScheme == INTERNET_SCHEME_HTTPS))
        {
            return true;
        }
        if (aOutReason)
        {
            *aOutReason = "当前策略未开启本地回环测试更新源";
        }
        return false;
    }

    if (uc.nScheme != INTERNET_SCHEME_HTTPS)
    {
        if (aOutReason)
        {
            *aOutReason = "更新地址必须使用 HTTPS 安全协议";
        }
        return false;
    }

    if (!IsOfficialAllowlistedUpdateHost(host))
    {
        if (aOutReason)
        {
            *aOutReason = "更新下载地址不在官方受信域名白名单内";
        }
        return false;
    }

    return true;
}

bool IsAllowedManifestOrDownloadUrl(const std::string& aUrl, std::string* aOutReason = nullptr)
{
    return IsAllowedManifestOrDownloadUrlImpl(aUrl, true, aOutReason);
}

struct WinHttpGetOutcome
{
    bool          ok              = false;
    bool          cancelled       = false;
    DWORD         status_code     = 0;
    std::uint64_t content_length  = 0;
    ProxyMode     used_proxy_mode = ProxyMode::NoProxy;
    std::string   error_message;
};

WinHttpGetOutcome ExecuteWinHttpRequestOnConnect(
    HINTERNET                                               aConnect,
    const ParsedWinHttpUrl&                                 aUrl,
    const std::string&                                      aRangeHeaderUtf8,
    const std::function<bool(DWORD statusCode,
                             std::uint64_t contentLength)>& aOnHeaders,
    const std::function<bool(const char* data, DWORD len)>& aOnChunk,
    const std::atomic<bool>*                                aCancelFlag,
    bool                                                    aSendNoCache,
    const std::atomic<bool>*                                aExtraAbortFlag = nullptr)
{
    WinHttpGetOutcome out;
    auto isAborted = [&]() {
        return (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed)) ||
               (aExtraAbortFlag && aExtraAbortFlag->load(std::memory_order_relaxed));
    };
    if (isAborted())
    {
        out.cancelled     = (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed));
        out.error_message = out.cancelled ? "已取消请求" : "请求已提前结束";
        return out;
    }

    DWORD reqFlags = aUrl.is_https ? WINHTTP_FLAG_SECURE : 0;
    if (aSendNoCache)
    {
        reqFlags |= WINHTTP_FLAG_REFRESH;
    }
    HINTERNET   hRequest = ::WinHttpOpenRequest(
        aConnect, L"GET", aUrl.path_and_query.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hRequest)
    {
        out.error_message = "创建 HTTP 请求失败";
        return out;
    }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    ::WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    std::wstring extraHeaders = L"Accept-Encoding: identity\r\n";
    if (aSendNoCache)
    {
        extraHeaders += L"Cache-Control: no-cache, no-store, max-age=0\r\nPragma: no-cache\r\n";
    }
    if (!aRangeHeaderUtf8.empty())
    {
        extraHeaders += L"Range: " + Utf8ToWide(aRangeHeaderUtf8) + L"\r\n";
    }

    BOOL sent = ::WinHttpSendRequest(
        hRequest,
        extraHeaders.c_str(),
        static_cast<DWORD>(extraHeaders.size()),
        WINHTTP_NO_REQUEST_DATA,
        0,
        0,
        0);
    if (!sent || !::WinHttpReceiveResponse(hRequest, nullptr))
    {
        const DWORD err = ::GetLastError();
        out.error_message = "网络请求失败 (err=" + std::to_string(err) + ")";
        ::WinHttpCloseHandle(hRequest);
        return out;
    }

    DWORD statusCode = 0;
    DWORD scSz       = sizeof(statusCode);
    ::WinHttpQueryHeaders(
        hRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &statusCode,
        &scSz,
        WINHTTP_NO_HEADER_INDEX);
    out.status_code = statusCode;

    wchar_t lenBuf[64]{};
    DWORD   lenBufSz = sizeof(lenBuf);
    if (::WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_CONTENT_LENGTH,
            WINHTTP_HEADER_NAME_BY_INDEX,
            lenBuf,
            &lenBufSz,
            WINHTTP_NO_HEADER_INDEX))
    {
        out.content_length = _wcstoui64(lenBuf, nullptr, 10);
    }

    if (aOnHeaders && !aOnHeaders(statusCode, out.content_length))
    {
        ::WinHttpCloseHandle(hRequest);
        out.ok = true;
        return out;
    }

    std::vector<char> chunk(262144);
    bool              readOk = true;
    while (true)
    {
        if (isAborted())
        {
            out.cancelled     = (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed));
            out.error_message = out.cancelled ? "下载已取消" : "分片已由更快速通道完成";
            readOk            = false;
            break;
        }

        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest, &avail))
        {
            out.error_message = "读取响应流失败";
            readOk            = false;
            break;
        }
        if (avail == 0)
        {
            break;
        }

        while (avail > 0)
        {
            if (isAborted())
            {
                out.cancelled     = (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed));
                out.error_message = out.cancelled ? "下载已取消" : "分片已由更快速通道完成";
                readOk            = false;
                break;
            }
            const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(chunk.size()));
            DWORD       got    = 0;
            if (!::WinHttpReadData(hRequest, chunk.data(), toRead, &got))
            {
                out.error_message = "接收响应数据失败";
                readOk            = false;
                break;
            }
            if (got == 0)
            {
                avail = 0;
                break;
            }
            if (aOnChunk && !aOnChunk(chunk.data(), got))
            {
                out.error_message = "写入更新包失败";
                readOk            = false;
                break;
            }
            avail -= got;
        }
        if (!readOk)
        {
            break;
        }
    }

    ::WinHttpCloseHandle(hRequest);
    if (readOk)
    {
        out.ok = true;
    }
    return out;
}

WinHttpGetOutcome ExecuteWinHttpGet(
    const std::string&                                      aUrlUtf8,
    const std::string&                                      aRangeHeaderUtf8,
    int                                                     aTimeoutMs,
    const std::function<bool(DWORD statusCode,
                             std::uint64_t contentLength)>& aOnHeaders,
    const std::function<bool(const char* data, DWORD len)>& aOnChunk,
    const std::atomic<bool>*                                aCancelFlag,
    bool                                                    aSendNoCache = false)
{
    WinHttpGetOutcome out;
    if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
    {
        out.cancelled     = true;
        out.error_message = "已取消请求";
        return out;
    }

    ParsedWinHttpUrl parsed;
    if (!ParseWinHttpUrl(aUrlUtf8, parsed, &out.error_message))
    {
        return out;
    }

    const std::string            namedProxy =
        IsLocalHostName(parsed.host) ? std::string() : DetectProxyHostPortForWinHttp();
    const std::vector<ProxyMode> attempts   = BuildProxyAttempts(parsed.host, namedProxy);

    for (ProxyMode pmode : attempts)
    {
        if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
        {
            out.cancelled     = true;
            out.error_message = "已取消请求";
            return out;
        }

        HINTERNET   hSession = nullptr;
        HINTERNET   hConnect = nullptr;
        std::string connErr;
        if (!OpenWinHttpSessionAndConnect(
                parsed, pmode, namedProxy, aTimeoutMs, hSession, hConnect, &connErr))
        {
            out.error_message = std::move(connErr);
            continue;
        }

        out = ExecuteWinHttpRequestOnConnect(
            hConnect, parsed, aRangeHeaderUtf8, aOnHeaders, aOnChunk, aCancelFlag, aSendNoCache);
        out.used_proxy_mode = pmode;

        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);

        if (out.ok || out.cancelled)
        {
            return out;
        }
    }

    return out;
}
#else
std::mutex& TestUpdateHostOverrideMutex()
{
    static std::mutex m;
    return m;
}

std::string& TestUpdateHostOverrideAscii()
{
    static std::string host;
    return host;
}

std::string NormalizeHexThumbprint(std::string_view aRaw)
{
    std::string out;
    out.reserve(aRaw.size());
    for (unsigned char ch : aRaw)
    {
        if (ch == ':' || ch == '-' || ch <= 0x20U)
        {
            continue;
        }
        if (!std::isxdigit(ch))
        {
            return {};
        }
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool IsAllowedManifestOrDownloadUrlImpl(std::string_view aUrl,
                                        bool             aAllowLoopbackForTesting,
                                        std::string*     aOutReason)
{
    const std::string trimmed = TrimAscii(aUrl);
    if (trimmed.empty())
    {
        if (aOutReason)
        {
            *aOutReason = "URL 不能为空";
        }
        return false;
    }

    const std::string low = ToLowerAscii(trimmed);
    bool isHttps = false;
    bool isHttp  = false;
    std::size_t hostStart = 0;
    if (low.rfind("https://", 0) == 0)
    {
        isHttps   = true;
        hostStart = 8;
    }
    else if (low.rfind("http://", 0) == 0)
    {
        isHttp    = true;
        hostStart = 7;
    }
    else
    {
        if (aOutReason)
        {
            *aOutReason = "URL 格式无效";
        }
        return false;
    }

    const std::size_t slashPos = low.find('/', hostStart);
    const std::string authority =
        (slashPos == std::string::npos) ? low.substr(hostStart) : low.substr(hostStart, slashPos - hostStart);
    if (authority.find('@') != std::string::npos)
    {
        if (aOutReason)
        {
            *aOutReason = "更新地址不允许内嵌用户凭据";
        }
        return false;
    }

    std::string host = authority;
    if (!host.empty() && host.front() == '[')
    {
        const std::size_t rb = host.find(']');
        if (rb != std::string::npos)
        {
            host = host.substr(1, rb - 1);
        }
    }
    else
    {
        const std::size_t colon = host.find(':');
        if (colon != std::string::npos)
        {
            host = host.substr(0, colon);
        }
    }
    if (host.empty())
    {
        if (aOutReason)
        {
            *aOutReason = "URL 格式无效";
        }
        return false;
    }

    if (host == "localhost" || host == "127.0.0.1" || host == "::1")
    {
        if (aAllowLoopbackForTesting && (isHttp || isHttps))
        {
            return true;
        }
        if (aOutReason)
        {
            *aOutReason = "当前策略未开启本地回环测试更新源";
        }
        return false;
    }

    if (!isHttps)
    {
        if (aOutReason)
        {
            *aOutReason = "更新地址必须使用 HTTPS 安全协议";
        }
        return false;
    }

    static constexpr std::string_view kOfficialUpdateHosts[] = {
        "eda.lixteen.com",
        "dl.lixteen.com",
        "cdn.lixteen.com",
        "api.lixteen.com",
        "lixteen.com",
    };
    for (std::string_view allowed : kOfficialUpdateHosts)
    {
        if (host == allowed)
        {
            return true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(TestUpdateHostOverrideMutex());
        if (!TestUpdateHostOverrideAscii().empty() && host == TestUpdateHostOverrideAscii())
        {
            return true;
        }
    }
    if (aOutReason)
    {
        *aOutReason = "更新下载地址不在官方受信域名白名单内";
    }
    return false;
}

bool IsAllowedManifestOrDownloadUrl(const std::string& aUrl, std::string* aOutReason = nullptr)
{
    return IsAllowedManifestOrDownloadUrlImpl(aUrl, true, aOutReason);
}
#endif

bool ParseNonNegIntStrict(std::string_view aText, int& aOutVal)
{
    if (aText.empty())
    {
        return false;
    }
    std::uint64_t val = 0;
    for (unsigned char ch : aText)
    {
        if (!std::isdigit(ch))
        {
            return false;
        }
        val = val * 10 + static_cast<unsigned>(ch - '0');
        if (val > 1000000ULL)
        {
            return false;
        }
    }
    aOutVal = static_cast<int>(val);
    return true;
}

int ComparePreReleaseStrings(std::string_view aA, std::string_view aB)
{
    size_t i = 0;
    size_t j = 0;
    while (i < aA.size() && j < aB.size())
    {
        const size_t ni = aA.find('.', i);
        const size_t nj = aB.find('.', j);
        const std::string_view tokA =
            (ni == std::string_view::npos) ? aA.substr(i) : aA.substr(i, ni - i);
        const std::string_view tokB =
            (nj == std::string_view::npos) ? aB.substr(j) : aB.substr(j, nj - j);

        int numA = 0;
        int numB = 0;
        const bool isNumA = ParseNonNegIntStrict(tokA, numA);
        const bool isNumB = ParseNonNegIntStrict(tokB, numB);
        if (isNumA && isNumB)
        {
            if (numA != numB)
            {
                return (numA < numB) ? -1 : 1;
            }
        }
        else if (isNumA != isNumB)
        {
            return isNumA ? -1 : 1;
        }
        else
        {
            const int cmp = tokA.compare(tokB);
            if (cmp != 0)
            {
                return (cmp < 0) ? -1 : 1;
            }
        }

        i = (ni == std::string_view::npos) ? aA.size() : ni + 1;
        j = (nj == std::string_view::npos) ? aB.size() : nj + 1;
    }

    if (i < aA.size())
    {
        return 1;
    }
    if (j < aB.size())
    {
        return -1;
    }
    return 0;
}

std::string EscapePowerShellSingleQuoted(std::string_view aText)
{
    // PowerShell treats U+2018..U+201B as single-quote characters too, so they must be doubled
    // exactly like ASCII '\'' or a crafted path (e.g. a project folder named  a’;calc;’ ) would
    // terminate the literal and inject code into the generated update bootstrap script.
    static constexpr std::string_view kUnicodeQuotes[] = {
        "\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\x9A", "\xE2\x80\x9B"};
    std::string out;
    out.reserve(aText.size() + 8);
    for (std::size_t i = 0; i < aText.size(); ++i)
    {
        const char ch = aText[i];
        if (ch == '\'')
        {
            out += "''";
            continue;
        }
        if (ch == '\r' || ch == '\n' || ch == '\0')
        {
            continue;
        }
        bool matchedUnicodeQuote = false;
        for (const auto q : kUnicodeQuotes)
        {
            if (aText.substr(i, q.size()) == q)
            {
                out.append(q);
                out.append(q);
                i += q.size() - 1;
                matchedUnicodeQuote = true;
                break;
            }
        }
        if (!matchedUnicodeQuote)
        {
            out.push_back(ch);
        }
    }
    return out;
}

std::string SanitizeVersionForFileName(std::string_view aVer)
{
    std::string out;
    out.reserve(aVer.size());
    for (unsigned char ch : aVer)
    {
        if (std::isalnum(ch) || ch == '.' || ch == '-' || ch == '_')
        {
            out.push_back(static_cast<char>(ch));
        }
        else
        {
            out.push_back('_');
        }
    }
    return out.empty() ? std::string("latest") : out;
}

} // namespace

SemVer ParseSemVer(std::string_view aText)
{
    SemVer out;
    std::string s = TrimAscii(aText);
    if (!s.empty() && (s.front() == 'v' || s.front() == 'V'))
    {
        s.erase(s.begin());
    }
    if (const size_t plusPos = s.find('+'); plusPos != std::string::npos)
    {
        s.resize(plusPos);
    }

    std::string core = s;
    if (const size_t dashPos = s.find('-'); dashPos != std::string::npos)
    {
        out.prerelease = TrimAscii(s.substr(dashPos + 1));
        core           = s.substr(0, dashPos);
    }

    std::vector<std::string_view> parts;
    size_t                        start = 0;
    while (start <= core.size())
    {
        const size_t dot = core.find('.', start);
        if (dot == std::string::npos)
        {
            parts.push_back(std::string_view(core).substr(start));
            break;
        }
        parts.push_back(std::string_view(core).substr(start, dot - start));
        start = dot + 1;
    }

    if (parts.size() < 2 || parts.size() > 3)
    {
        return out;
    }

    if (!ParseNonNegIntStrict(parts[0], out.major) ||
        !ParseNonNegIntStrict(parts[1], out.minor))
    {
        return SemVer{};
    }
    if (parts.size() == 3)
    {
        if (!ParseNonNegIntStrict(parts[2], out.patch))
        {
            return SemVer{};
        }
    }
    else
    {
        out.patch = 0;
    }

    out.valid = true;
    return out;
}

int CompareSemVer(const SemVer& aA, const SemVer& aB)
{
    if (aA.major != aB.major)
    {
        return (aA.major < aB.major) ? -1 : 1;
    }
    if (aA.minor != aB.minor)
    {
        return (aA.minor < aB.minor) ? -1 : 1;
    }
    if (aA.patch != aB.patch)
    {
        return (aA.patch < aB.patch) ? -1 : 1;
    }
    if (aA.prerelease.empty() && aB.prerelease.empty())
    {
        return 0;
    }
    if (aA.prerelease.empty())
    {
        return 1;
    }
    if (aB.prerelease.empty())
    {
        return -1;
    }
    return ComparePreReleaseStrings(aA.prerelease, aB.prerelease);
}

std::string FormatUpdateReleaseKey(std::string_view aVersion, int aHotfixRev)
{
    std::string ver = TrimAscii(aVersion);
    if (!ver.empty() && (ver.front() == 'v' || ver.front() == 'V'))
    {
        ver.erase(ver.begin());
    }
    if (ver.empty())
    {
        return {};
    }
    if (aHotfixRev > 0)
    {
        return ver + "+r" + std::to_string(aHotfixRev);
    }
    return ver;
}

bool IsRemoteUpdateNewer(std::string_view aCurrentVersion,
                         int              aCurrentHotfixRev,
                         std::string_view aRemoteVersion,
                         int              aRemoteHotfixRev,
                         bool*            aOutIsHotfix)
{
    if (aOutIsHotfix)
    {
        *aOutIsHotfix = false;
    }
    const SemVer curVer    = ParseSemVer(aCurrentVersion);
    const SemVer remoteVer = ParseSemVer(aRemoteVersion);
    if (!curVer.valid || !remoteVer.valid)
    {
        return false;
    }

    const int cmp = CompareSemVer(remoteVer, curVer);
    if (cmp > 0)
    {
        return true;
    }
    if (cmp == 0 && std::max(0, aRemoteHotfixRev) > std::max(0, aCurrentHotfixRev))
    {
        if (aOutIsHotfix)
        {
            *aOutIsHotfix = true;
        }
        return true;
    }
    return false;
}

int ReadInstalledHotfixRev(const std::filesystem::path& aAppDir,
                           std::string_view             aExpectedVersion)
{
    std::error_code ec;
    if (aAppDir.empty())
    {
        return 0;
    }
    const std::filesystem::path manifestPath = aAppDir / "BUILD_MANIFEST.json";
    if (!std::filesystem::is_regular_file(manifestPath, ec))
    {
        return 0;
    }
    std::ifstream ifs(manifestPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return 0;
    }
    const auto j = nlohmann::json::parse(ifs, nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return 0;
    }

    if (!aExpectedVersion.empty())
    {
        const SemVer expectedVer = ParseSemVer(aExpectedVersion);
        const SemVer fileVer     = ParseSemVer(j.value("version", std::string()));
        if (!expectedVer.valid || !fileVer.valid || CompareSemVer(fileVer, expectedVer) != 0)
        {
            return 0;
        }
    }

    if (j.contains("hotfix_rev") && j["hotfix_rev"].is_number_integer())
    {
        const auto rev = j["hotfix_rev"].get<std::int64_t>();
        if (rev > 0 && rev <= 1000000LL)
        {
            return static_cast<int>(rev);
        }
    }
    return 0;
}

int DetectCurrentProcessHotfixRev(std::string_view aExpectedVersion)
{
#ifdef _WIN32
    std::wstring selfPath(1024, L'\0');
    const DWORD  len =
        ::GetModuleFileNameW(nullptr, selfPath.data(), static_cast<DWORD>(selfPath.size()));
    if (len > 0 && len < selfPath.size())
    {
        selfPath.resize(len);
        const std::filesystem::path exeDir = std::filesystem::path(selfPath).parent_path();
        std::error_code             ec;
        if (std::filesystem::is_regular_file(exeDir / "BUILD_MANIFEST.json", ec))
        {
            return ReadInstalledHotfixRev(exeDir, aExpectedVersion);
        }
        const std::filesystem::path parentDir = exeDir.parent_path();
        if (!parentDir.empty() &&
            std::filesystem::is_regular_file(parentDir / "BUILD_MANIFEST.json", ec))
        {
            return ReadInstalledHotfixRev(parentDir, aExpectedVersion);
        }
    }
#else
    (void)aExpectedVersion;
#endif
    return 0;
}

std::string ResolveUpdateManifestUrl(std::string_view aOverrideUrl)
{
    const std::string trimmed = TrimAscii(aOverrideUrl);
    if (!trimmed.empty())
    {
        return trimmed;
    }
#ifdef _WIN32
    if (const wchar_t* envUrl = _wgetenv(L"LIXTEEN_UPDATE_MANIFEST_URL"))
    {
        const std::string fromEnv = TrimAscii(WideToUtf8(envUrl));
        if (!fromEnv.empty())
        {
            return fromEnv;
        }
    }
#else
    if (const char* envUrl = std::getenv("LIXTEEN_UPDATE_MANIFEST_URL"))
    {
        const std::string fromEnv = TrimAscii(envUrl);
        if (!fromEnv.empty())
        {
            return fromEnv;
        }
    }
#endif
    return std::string(kDefaultUpdateManifestUrl);
}

bool IsAllowedUpdateUrl(std::string_view aUrl,
                        bool             aAllowLoopbackForTesting,
                        std::string*     aOutReason)
{
    return IsAllowedManifestOrDownloadUrlImpl(aUrl, aAllowLoopbackForTesting, aOutReason);
}

void SetAllowedUpdateTestHostOverride(std::string_view aHost)
{
#ifdef _WIN32
    const std::wstring wideHost = Utf8ToWide(TrimAscii(aHost));
    std::lock_guard<std::mutex> lk(TestUpdateHostOverrideMutex());
    TestUpdateHostOverrideValue() = wideHost;
#else
    const std::string asciiHost = ToLowerAscii(TrimAscii(aHost));
    std::lock_guard<std::mutex> lk(TestUpdateHostOverrideMutex());
    TestUpdateHostOverrideAscii() = asciiHost;
#endif
}

AuthenticodeVerifyResult VerifyPeAuthenticodeSignature(
    const std::filesystem::path& aPePath,
    std::string_view             aExpectedThumbprintHex)
{
    AuthenticodeVerifyResult res;
    std::error_code          ec;
    if (aPePath.empty() || !std::filesystem::is_regular_file(aPePath, ec) || ec)
    {
        res.status_message = "待校验安装包文件不存在";
        return res;
    }

    const std::string expectedThumb = NormalizeHexThumbprint(aExpectedThumbprintHex);
    if (!TrimAscii(aExpectedThumbprintHex).empty() &&
        expectedThumb.size() != 40 && expectedThumb.size() != 64)
    {
        res.status_message = "配置的发布者证书指纹格式无效（需为 40 位 SHA-1 或 64 位 SHA-256 十六进制）";
        return res;
    }

#ifdef _WIN32
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct      = sizeof(fileInfo);
    fileInfo.pcwszFilePath = aPePath.c_str();

    WINTRUST_DATA wtd{};
    wtd.cbStruct            = sizeof(wtd);
    wtd.dwUIChoice          = WTD_UI_NONE;
    wtd.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    wtd.dwUnionChoice       = WTD_CHOICE_FILE;
    wtd.pFile               = &fileInfo;
    wtd.dwStateAction       = WTD_STATEACTION_VERIFY;
    wtd.dwProvFlags         = WTD_SAFER_FLAG | WTD_CACHE_ONLY_URL_RETRIEVAL |
                              WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;

    GUID       policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status     = ::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &policyGuid, &wtd);
    res.win_verify_trust_hr = static_cast<long>(status);

    auto closeState = [&]()
    {
        wtd.dwStateAction = WTD_STATEACTION_CLOSE;
        (void)::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &policyGuid, &wtd);
    };

    if (status != ERROR_SUCCESS)
    {
        closeState();
        res.signature_valid = false;
        if (status == TRUST_E_NOSIGNATURE)
        {
            res.status_message = "安装包未包含 Authenticode 数字签名";
        }
        else if (status == TRUST_E_BAD_DIGEST)
        {
            res.status_message = "安装包数字签名摘要校验失败（文件可能已被篡改）";
        }
        else if (status == TRUST_E_EXPLICIT_DISTRUST || status == TRUST_E_SUBJECT_NOT_TRUSTED)
        {
            res.status_message = "安装包签名证书不受系统信任";
        }
        else
        {
            char hrBuf[32]{};
            std::snprintf(hrBuf, sizeof(hrBuf), "0x%08lX", static_cast<unsigned long>(status));
            res.status_message = std::string("WinVerifyTrust 数字签名校验失败 (") + hrBuf + ")";
        }
        return res;
    }

    CRYPT_PROVIDER_DATA* provData = ::WTHelperProvDataFromStateData(wtd.hWVTStateData);
    CRYPT_PROVIDER_SGNR* provSgnr =
        provData ? ::WTHelperGetProvSignerFromChain(provData, 0, FALSE, 0) : nullptr;
    PCCERT_CONTEXT pCert =
        (provSgnr && provSgnr->csCertChain > 0 && provSgnr->pasCertChain)
            ? provSgnr->pasCertChain[0].pCert
            : nullptr;

    if (!pCert)
    {
        closeState();
        res.signature_valid = false;
        res.status_message  = "无法从签名链提取发布者证书";
        return res;
    }

    wchar_t subjBuf[256]{};
    const DWORD subjLen = ::CertGetNameStringW(
        pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, subjBuf, 256);
    if (subjLen > 1)
    {
        res.signer_subject = WideToUtf8(subjBuf);
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string           sha1Hex;
    {
        std::array<BYTE, 20> sha1Buf{};
        DWORD                cbSha1 = static_cast<DWORD>(sha1Buf.size());
        if (::CertGetCertificateContextProperty(
                pCert, CERT_SHA1_HASH_PROP_ID, sha1Buf.data(), &cbSha1) &&
            cbSha1 == 20)
        {
            sha1Hex.reserve(40);
            for (BYTE b : sha1Buf)
            {
                sha1Hex.push_back(kHex[(b >> 4) & 0xF]);
                sha1Hex.push_back(kHex[b & 0xF]);
            }
        }
    }

    std::string sha256Hex;
    if (pCert->pbCertEncoded && pCert->cbCertEncoded > 0)
    {
        BCRYPT_ALG_HANDLE hAlg = nullptr;
        if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
        {
            std::array<UCHAR, 32> digest{};
            if (::BCryptHash(hAlg,
                             nullptr,
                             0,
                             pCert->pbCertEncoded,
                             pCert->cbCertEncoded,
                             digest.data(),
                             static_cast<ULONG>(digest.size())) == 0)
            {
                sha256Hex.reserve(64);
                for (UCHAR b : digest)
                {
                    sha256Hex.push_back(kHex[(b >> 4) & 0xF]);
                    sha256Hex.push_back(kHex[b & 0xF]);
                }
            }
            ::BCryptCloseAlgorithmProvider(hAlg, 0);
        }
    }

    closeState();

    res.signer_thumbprint_hex = !sha256Hex.empty() ? sha256Hex : sha1Hex;
    if (expectedThumb.empty())
    {
        res.signature_valid    = true;
        res.thumbprint_matched = true;
        res.status_message     = "Authenticode 数字签名校验通过";
        return res;
    }

    if (expectedThumb.size() == 40)
    {
        res.signer_thumbprint_hex = sha1Hex;
        res.thumbprint_matched    = (!sha1Hex.empty() && sha1Hex == expectedThumb);
    }
    else
    {
        res.signer_thumbprint_hex = sha256Hex;
        res.thumbprint_matched    = (!sha256Hex.empty() && sha256Hex == expectedThumb);
    }

    if (!res.thumbprint_matched)
    {
        res.signature_valid = false;
        res.status_message  = "安装包签名证书指纹与官方发布者不匹配";
        return res;
    }

    res.signature_valid = true;
    res.status_message  = "Authenticode 数字签名与发布者证书指纹校验通过";
    return res;
#else
    (void)expectedThumb;
    res.status_message = "当前平台不支持 WinVerifyTrust 校验";
    return res;
#endif
}

bool ParseUpdateManifestJson(std::string_view aJsonText,
                             UpdateManifest&  aOutManifest,
                             std::string*     aOutError)
{
    const nlohmann::json j = nlohmann::json::parse(aJsonText, nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        if (aOutError)
        {
            *aOutError = "更新清单 JSON 格式无效";
        }
        return false;
    }

    // A malformed field must fail the request, never throw from the worker thread.
    for (const char* name : {"version", "url", "download_url", "patch_url", "sha256",
                             "notes", "hotfix_notes", "build_id", "published_at", "channel",
                             "publisher_thumbprint", "manifest_signature"})
    {
        if (j.contains(name) && !j[name].is_string())
        {
            if (aOutError)
                *aOutError = std::string("更新清单字段格式无效：") + name;
            return false;
        }
    }
    if ((j.contains("require_authenticode") && !j["require_authenticode"].is_boolean()) ||
        (j.contains("signed") && !j["signed"].is_boolean()) ||
        (j.contains("manifest_signature") && j.contains("hotfix_rev") &&
         (!j["hotfix_rev"].is_number_integer() ||
          j["hotfix_rev"] < 0 || j["hotfix_rev"] > 1000000)))
    {
        if (aOutError)
            *aOutError = "更新清单的签名策略或热补丁编号无效";
        return false;
    }

    UpdateManifest m;
    m.version = TrimAscii(j.value("version", std::string()));
    if (!m.version.empty() && (m.version.front() == 'v' || m.version.front() == 'V'))
    {
        m.version.erase(m.version.begin());
    }
    const SemVer parsedVer = ParseSemVer(m.version);
    if (!parsedVer.valid)
    {
        if (aOutError)
        {
            *aOutError = "更新清单中的版本号无效";
        }
        return false;
    }

    const std::string rawUrl      = TrimAscii(j.value("url", std::string()));
    const std::string rawDlUrl    = TrimAscii(j.value("download_url", std::string()));
    m.url                         = !rawUrl.empty() ? rawUrl : rawDlUrl;
    std::string urlReason;
    if (!IsAllowedManifestOrDownloadUrl(m.url, &urlReason))
    {
        if (aOutError)
        {
            *aOutError = urlReason;
        }
        return false;
    }
    if (!rawUrl.empty() && !rawDlUrl.empty() &&
        !IsAllowedManifestOrDownloadUrl(rawDlUrl, &urlReason))
    {
        if (aOutError)
        {
            *aOutError = urlReason;
        }
        return false;
    }

    m.patch_url = TrimAscii(j.value("patch_url", std::string()));
    if (!m.patch_url.empty() && !IsAllowedManifestOrDownloadUrl(m.patch_url, &urlReason))
    {
        if (aOutError)
        {
            *aOutError = urlReason;
        }
        return false;
    }

    m.sha256 = ToLowerAscii(TrimAscii(j.value("sha256", std::string())));
    const bool shaValid = (m.sha256.size() == 64) &&
                          std::all_of(m.sha256.begin(), m.sha256.end(), [](unsigned char c) {
                              return std::isxdigit(c) != 0;
                          });
    if (!shaValid)
    {
        if (aOutError)
        {
            *aOutError = "更新清单缺少有效 SHA-256 校验值";
        }
        return false;
    }

    if (j.contains("size") && j["size"].is_number_unsigned())
    {
        m.size = j["size"].get<std::uint64_t>();
    }
    else if (j.contains("size") && j["size"].is_number_integer())
    {
        const auto s = j["size"].get<std::int64_t>();
        m.size       = (s > 0) ? static_cast<std::uint64_t>(s) : 0ULL;
    }
    if (m.size == 0)
    {
        if (aOutError)
        {
            *aOutError = "更新清单安装包大小无效";
        }
        return false;
    }

    m.notes        = j.value("notes", std::string());
    m.hotfix_notes = j.value("hotfix_notes", std::string());
    m.build_id     = TrimAscii(j.value("build_id", std::string()));
    if (j.contains("hotfix_rev") && j["hotfix_rev"].is_number_integer())
    {
        const auto rev = j["hotfix_rev"].get<std::int64_t>();
        if (rev > 0 && rev <= 1000000LL)
        {
            m.hotfix_rev = static_cast<int>(rev);
        }
    }
    m.published_at         = TrimAscii(j.value("published_at", std::string()));
    m.channel              = TrimAscii(j.value("channel", std::string("stable")));
    m.require_authenticode =
        j.value("require_authenticode", false) || j.value("signed", false);
    m.publisher_thumbprint =
        NormalizeHexThumbprint(j.value("publisher_thumbprint", std::string()));

    m.manifest_signature = j.value("manifest_signature", std::string());

    aOutManifest = std::move(m);
    return true;
}

#ifdef _WIN32
namespace
{
template <std::size_t N>
bool DecodeUpdateHex(std::string_view text, std::array<UCHAR, N>& out)
{
    if (text.size() != N * 2)
        return false;

    auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < N; ++i)
    {
        const int hi = digit(text[2 * i]), lo = digit(text[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<UCHAR>((hi << 4) | lo);
    }
    return true;
}

// The signer uses the same ordered, length-prefixed UTF-8 fields. JSON formatting,
// escaping and member order don't affect the bytes verified here.
std::string ManifestSigningPayload(const UpdateManifest& m)
{
    std::string payload = "Lixteen-EDA/Windows-x64/update/v1\n";
    auto append = [&](std::string_view value) {
        payload += std::to_string(value.size());
        payload += ':';
        payload += value;
    };
    append(m.version);
    append(std::to_string(m.hotfix_rev));
    append(m.build_id);
    append(m.channel);
    append(m.published_at);
    append(m.url);
    append(m.sha256);
    append(std::to_string(m.size));
    append(m.patch_url);
    append(m.notes);
    append(m.hotfix_notes);
    append(m.require_authenticode ? "1" : "0");
    append(m.publisher_thumbprint);
    return payload;
}
}

bool VerifyUpdateManifestSignature(const UpdateManifest& m)
{
    std::array<UCHAR, 72> publicKey{};
    std::array<UCHAR, 64> signature{};
    std::array<UCHAR, 32> digest{};
    if (!DecodeUpdateHex(kUpdatePublicKeyHex, publicKey) ||
        !DecodeUpdateHex(m.manifest_signature, signature) ||
        ((m.require_authenticode || !m.publisher_thumbprint.empty()) &&
         !DecodeUpdateHex(m.publisher_thumbprint, digest)))
        return false;

    auto payload = ManifestSigningPayload(m);
    if (payload.size() > UINT32_MAX ||
        !BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                                   reinterpret_cast<PUCHAR>(payload.data()),
                                   static_cast<ULONG>(payload.size()), digest.data(),
                                   static_cast<ULONG>(digest.size()))))
        return false;

    BCRYPT_KEY_HANDLE key = nullptr;
    if (!BCRYPT_SUCCESS(BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr,
                                            BCRYPT_ECCPUBLIC_BLOB, &key, publicKey.data(),
                                            static_cast<ULONG>(publicKey.size()), 0)))
        return false;

    const NTSTATUS status = BCryptVerifySignature(key, nullptr, digest.data(),
                                                  static_cast<ULONG>(digest.size()),
                                                  signature.data(),
                                                  static_cast<ULONG>(signature.size()), 0);
    BCryptDestroyKey(key);
    return BCRYPT_SUCCESS(status);
}
std::string ComputeFileSha256Hex(const std::filesystem::path& aFilePath,
                                 std::string*                 aOutError)
{
    HANDLE hFile = ::CreateFileW(
        aFilePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        if (aOutError)
        {
            *aOutError = "无法打开校验文件";
        }
        return {};
    }

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    DWORD hashObjSize = 0;
    DWORD hashLen     = 0;
    DWORD cbData      = 0;

    auto cleanup = [&]() {
        if (hHash)
        {
            ::BCryptDestroyHash(hHash);
        }
        if (hAlg)
        {
            ::BCryptCloseAlgorithmProvider(hAlg, 0);
        }
        ::CloseHandle(hFile);
    };

    if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
    {
        cleanup();
        if (aOutError)
        {
            *aOutError = "无法初始化 SHA-256 校验引擎";
        }
        return {};
    }

    if (::BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjSize),
                            sizeof(hashObjSize), &cbData, 0) != 0 ||
        ::BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen),
                            sizeof(hashLen), &cbData, 0) != 0 ||
        hashLen != 32)
    {
        cleanup();
        if (aOutError)
        {
            *aOutError = "获取 SHA-256 属性失败";
        }
        return {};
    }

    std::vector<UCHAR> hashObj(hashObjSize);
    if (::BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjSize, nullptr, 0, 0) != 0)
    {
        cleanup();
        if (aOutError)
        {
            *aOutError = "创建 SHA-256 哈希句柄失败";
        }
        return {};
    }

    std::array<char, 65536> buf{};
    DWORD                   bytesRead = 0;
    while (::ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr))
    {
        if (bytesRead == 0)
        {
            break;
        }
        if (::BCryptHashData(hHash, reinterpret_cast<PUCHAR>(buf.data()), bytesRead, 0) != 0)
        {
            cleanup();
            if (aOutError)
            {
                *aOutError = "计算文件哈希失败";
            }
            return {};
        }
    }

    std::array<UCHAR, 32> digest{};
    if (::BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) != 0)
    {
        cleanup();
        if (aOutError)
        {
            *aOutError = "完成文件 SHA-256 校验失败";
        }
        return {};
    }

    cleanup();

    static constexpr char kHex[] = "0123456789abcdef";
    std::string           hex;
    hex.reserve(64);
    for (UCHAR b : digest)
    {
        hex.push_back(kHex[(b >> 4) & 0xF]);
        hex.push_back(kHex[b & 0xF]);
    }
    return hex;
}

UpdateCheckResult CheckForUpdates(std::string_view aCurrentVersion,
                                  std::string_view aManifestUrlOverride,
                                  int              aTimeoutMs,
                                  int              aCurrentHotfixRev)
{
    UpdateCheckResult res;
    res.current_version       = TrimAscii(aCurrentVersion);
    res.current_hotfix_rev    = std::max(0, aCurrentHotfixRev);
    res.resolved_manifest_url = ResolveUpdateManifestUrl(aManifestUrlOverride);

    std::string urlErr;
    if (!IsAllowedManifestOrDownloadUrl(res.resolved_manifest_url, &urlErr))
    {
        res.error_message = urlErr;
        return res;
    }

    std::string fetchUrl = res.resolved_manifest_url;
    {
        ParsedWinHttpUrl parsedManifestUrl;
        if (ParseWinHttpUrl(fetchUrl, parsedManifestUrl, nullptr) &&
            !IsLocalHostName(parsedManifestUrl.host))
        {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::system_clock::now().time_since_epoch())
                                .count();
            const size_t hashPos = fetchUrl.find('#');
            const std::string base =
                (hashPos == std::string::npos) ? fetchUrl : fetchUrl.substr(0, hashPos);
            const std::string frag =
                (hashPos == std::string::npos) ? std::string() : fetchUrl.substr(hashPos);
            const char sep = (base.find('?') == std::string::npos) ? '?' : '&';
            fetchUrl = base + sep + "_=" + std::to_string(ms) + frag;
        }
    }

    std::string body;
    DWORD       httpStatus = 0;
    const auto  httpRes    = ExecuteWinHttpGet(
        fetchUrl,
        {},
        aTimeoutMs,
        [&](DWORD sc, std::uint64_t) {
            httpStatus = sc;
            return sc == 200;
        },
        [&](const char* data, DWORD len) {
            body.append(data, len);
            return body.size() <= 1048576ULL;
        },
        nullptr,
        true);

    if (!httpRes.ok)
    {
        res.error_message = httpRes.error_message.empty() ? "无法获取更新信息" : httpRes.error_message;
        return res;
    }

    if (httpStatus == 204 || httpStatus == 404)
    {
        res.ok               = true;
        res.update_available = false;
        return res;
    }

    if (httpStatus != 200)
    {
        res.error_message = "更新服务器返回状态 HTTP " + std::to_string(httpStatus);
        return res;
    }

    std::string parseErr;
    if (!ParseUpdateManifestJson(body, res.manifest, &parseErr))
    {
        res.error_message = parseErr;
        return res;
    }

    if (!VerifyUpdateManifestSignature(res.manifest))
    {
        res.manifest = {};
        res.error_message = "更新清单缺少签名或签名验证失败，已停止自动更新。";
        return res;
    }

    res.ok               = true;
    res.update_available = IsRemoteUpdateNewer(res.current_version,
                                               res.current_hotfix_rev,
                                               res.manifest.version,
                                               res.manifest.hotfix_rev,
                                               &res.is_hotfix);
    return res;
}

std::filesystem::path ResolveCachedInstallerPath(const UpdateManifest&        aManifest,
                                                 const std::filesystem::path& aCacheDir)
{
    const std::string safeVer = SanitizeVersionForFileName(aManifest.version);
    if (aManifest.hotfix_rev > 0)
    {
        return aCacheDir /
               ("LixteenEDA-Setup-" + safeVer + "-r" + std::to_string(aManifest.hotfix_rev) + ".exe");
    }
    return aCacheDir / ("LixteenEDA-Setup-" + safeVer + ".exe");
}

static DownloadVerifyResult DownloadPayload(
    const UpdateManifest&                               aManifest,
    const std::filesystem::path&                        aCacheDir,
    const std::function<void(const DownloadProgress&)>& aOnProgress,
    const std::atomic<bool>*                            aCancelFlag,
    bool                                                aCheckPublisher);

DownloadVerifyResult DownloadAndVerifyInstaller(
    const UpdateManifest&                               aManifest,
    const std::filesystem::path&                        aCacheDir,
    const std::function<void(const DownloadProgress&)>& aOnProgress,
    const std::atomic<bool>*                            aCancelFlag)
{
    if (!VerifyUpdateManifestSignature(aManifest))
    {
        DownloadVerifyResult rejected;
        rejected.signature_checked = true;
        rejected.signature_status = "invalid_manifest_signature";
        rejected.error_message = "更新清单缺少签名或签名验证失败，已停止下载。";
        return rejected;
    }
    auto result = DownloadPayload(aManifest, aCacheDir, aOnProgress, aCancelFlag,
                                  aManifest.require_authenticode ||
                                  !aManifest.publisher_thumbprint.empty());
    if (result.ok)
    {
        result.signature_checked = true;
        result.signature_verified = true;
        if (result.signature_status.empty())
            result.signature_status = "manifest_signature_verified";
    }
    return result;
}

static DownloadVerifyResult DownloadPayload(
    const UpdateManifest&                               aManifest,
    const std::filesystem::path&                        aCacheDir,
    const std::function<void(const DownloadProgress&)>& aOnProgress,
    const std::atomic<bool>*                            aCancelFlag,
    bool                                                aCheckPublisher)
{
    DownloadVerifyResult out;
    std::string          urlReason;
    if (!IsAllowedManifestOrDownloadUrl(aManifest.url, &urlReason))
    {
        out.error_message = urlReason;
        return out;
    }
    if (!aManifest.patch_url.empty() &&
        !IsAllowedManifestOrDownloadUrl(aManifest.patch_url, &urlReason))
    {
        out.error_message = urlReason;
        return out;
    }

    auto verifyAuthenticodeIfRequired = [&](const std::filesystem::path& candidatePath) -> bool
    {
        if (!aCheckPublisher)
            return true;
        std::array<UCHAR, 32> thumbprint{};
        if (!DecodeUpdateHex(aManifest.publisher_thumbprint, thumbprint))
        {
            out.error_message = "更新清单中的发布者证书指纹无效。";
            return false;
        }
        const AuthenticodeVerifyResult sigRes =
            VerifyPeAuthenticodeSignature(candidatePath, aManifest.publisher_thumbprint);
        out.signature_checked  = true;
        out.signature_verified = sigRes.signature_valid;
        out.signature_status   = sigRes.status_message;
        if (!sigRes.signature_valid)
        {
            out.error_message = sigRes.status_message.empty()
                                    ? "安装包 Authenticode 数字签名校验未通过"
                                    : sigRes.status_message;
            return false;
        }
        return true;
    };

    std::error_code      ec;
    std::filesystem::create_directories(aCacheDir, ec);
    if (ec)
    {
        out.error_message = "无法创建更新缓存目录";
        return out;
    }

    const std::filesystem::path finalPath = ResolveCachedInstallerPath(aManifest, aCacheDir);
    const std::filesystem::path partPath(finalPath.wstring() + L".part");

    // Reuse cached installer if complete & verified
    if (std::filesystem::exists(finalPath, ec) &&
        std::filesystem::file_size(finalPath, ec) == aManifest.size)
    {
        const std::string existingSha = ComputeFileSha256Hex(finalPath);
        if (existingSha == aManifest.sha256 && verifyAuthenticodeIfRequired(finalPath))
        {
            if (aOnProgress)
            {
                aOnProgress(DownloadProgress{aManifest.size, aManifest.size, 100});
            }
            out.ok             = true;
            out.installer_path = finalPath;
            out.actual_sha256  = existingSha;
            return out;
        }
        std::filesystem::remove(finalPath, ec);
    }

    std::uint64_t existingPartSize = 0;
    if (std::filesystem::exists(partPath, ec))
    {
        existingPartSize = std::filesystem::file_size(partPath, ec);
        if (existingPartSize >= aManifest.size)
        {
            std::filesystem::remove(partPath, ec);
            existingPartSize = 0;
        }
    }

    // Adaptive 2->6 worker Range downloader (256 KiB - 8 MiB chunks; expands to 6 streams only when
    // warm CDN throughput >= 900 KiB/s is confirmed, keeping cold-origin transfers at 2 streams with
    // stall-only eviction to avoid competing against narrow origin uplinks).
    bool                parallelDone = false;
    const std::uint64_t remainingBytes =
        (existingPartSize < aManifest.size) ? (aManifest.size - existingPartSize) : 0ULL;
    double completedSpeedBps = 0.0;

    if (remainingBytes >= 2ULL * 1024ULL * 1024ULL)
    {
        bool       probeSupportsRange = false;
        const auto probeRes           = ExecuteWinHttpGet(
            aManifest.url,
            "bytes=0-0",
            12000,
            [&](DWORD sc, std::uint64_t) {
                probeSupportsRange = (sc == 206);
                return false;
            },
            nullptr,
            aCancelFlag,
            false);

        if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
        {
            out.cancelled     = true;
            out.error_message = "下载已取消";
            return out;
        }

        ParsedWinHttpUrl parsedUrl;
        const bool       parsedOk =
            probeSupportsRange && ParseWinHttpUrl(aManifest.url, parsedUrl, nullptr);
        if (probeSupportsRange && parsedOk)
        {
            const std::string            namedProxy =
                IsLocalHostName(parsedUrl.host) ? std::string() : DetectProxyHostPortForWinHttp();
            const std::vector<ProxyMode> proxyPool  =
                BuildProxyAttempts(parsedUrl.host, namedProxy);
            const ProxyMode winningProxy = probeRes.used_proxy_mode;

            HANDLE hAlloc = ::CreateFileW(
                partPath.c_str(),
                GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                existingPartSize > 0 ? OPEN_ALWAYS : CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hAlloc != INVALID_HANDLE_VALUE)
            {
                LARGE_INTEGER li{};
                li.QuadPart      = static_cast<LONGLONG>(aManifest.size);
                const bool sized = ::SetFilePointerEx(hAlloc, li, nullptr, FILE_BEGIN) &&
                                   ::SetEndOfFile(hAlloc);
                ::CloseHandle(hAlloc);

                if (sized)
                {
                    constexpr int       kMinWorkerCount = 2;
                    constexpr int       kMaxWorkerCount = 6;
                    const std::uint64_t chunkSize       = std::clamp<std::uint64_t>(
                        (remainingBytes + 13ULL) / 14ULL,
                        262144ULL,
                        8ULL * 1024ULL * 1024ULL);

                    struct ChunkSlot
                    {
                        std::uint64_t            start_off = 0;
                        std::uint64_t            end_off   = 0;
                        std::atomic<bool>        completed{false};
                        std::atomic<int>         active_racers{0};
                        std::atomic<std::int64_t> first_claim_ms{0};
                    };

                    std::deque<ChunkSlot> slots;
                    for (std::uint64_t off = existingPartSize; off < aManifest.size; off += chunkSize)
                    {
                        ChunkSlot& s = slots.emplace_back();
                        s.start_off  = off;
                        s.end_off    = std::min<std::uint64_t>(off + chunkSize - 1ULL, aManifest.size - 1ULL);
                    }

                    const std::size_t          totalSlots = slots.size();
                    std::atomic<std::size_t>   nextSlotIdx{0};
                    std::atomic<std::size_t>   completedSlots{0};
                    std::atomic<std::uint64_t> committedBytes{existingPartSize};
                    std::atomic<std::uint64_t> liveStreamBytes{0};
                    std::atomic<std::uint64_t> maxFastWorkerBps{0};
                    std::atomic<int>           targetWorkerCount{kMinWorkerCount};
                    std::atomic<int>           slowEvictCount{0};
                    std::atomic<int>           hedgeBudget{2};
                    std::atomic<bool>          rateLimited{false};
                    std::atomic<bool>          allDone{false};
                    std::atomic<bool>          anyFailed{false};
                    std::atomic<bool>          anyCancelled{false};
                    std::mutex                 errMtx;
                    std::string                firstErr;
                    std::mutex                 progMtx;
                    const auto                 startTp    = std::chrono::steady_clock::now();
                    auto                       lastEmitTp = startTp - std::chrono::milliseconds(200);
                    std::deque<std::pair<std::chrono::steady_clock::time_point, std::uint64_t>>
                        speedWindow;

                    auto updateAtomicMax = [](std::atomic<std::uint64_t>& aTarget,
                                              std::uint64_t               aCandidate) {
                        std::uint64_t prev = aTarget.load(std::memory_order_relaxed);
                        while (aCandidate > prev &&
                               !aTarget.compare_exchange_weak(
                                   prev, aCandidate, std::memory_order_relaxed))
                        {
                        }
                    };

                    auto recordObservedThroughput = [&](std::uint64_t aBytes, std::int64_t aElapsedMs) {
                        if (aBytes == 0)
                        {
                            return;
                        }
                        const std::int64_t safeMs = std::max<std::int64_t>(1, aElapsedMs);
                        const std::uint64_t instBps =
                            (aBytes * 1000ULL) / static_cast<std::uint64_t>(safeMs);
                        if (aBytes >= 262144ULL || aElapsedMs >= 250)
                        {
                            updateAtomicMax(maxFastWorkerBps, instBps);
                            if (instBps >= 921600ULL &&
                                targetWorkerCount.load(std::memory_order_relaxed) < kMaxWorkerCount)
                            {
                                targetWorkerCount.store(kMaxWorkerCount, std::memory_order_release);
                            }
                        }
                        const auto totalMs =
                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - startTp)
                                .count();
                        if (totalMs >= 400 &&
                            targetWorkerCount.load(std::memory_order_relaxed) < kMaxWorkerCount)
                        {
                            const std::uint64_t totalLive =
                                liveStreamBytes.load(std::memory_order_relaxed);
                            if (totalLive * 1000ULL >=
                                static_cast<std::uint64_t>(totalMs) * 1258291ULL)
                            {
                                updateAtomicMax(maxFastWorkerBps, 1258291ULL);
                                targetWorkerCount.store(kMaxWorkerCount, std::memory_order_release);
                            }
                        }
                    };

                    auto emitSpeedProgress = [&](bool aForce) {
                        if (!aOnProgress)
                        {
                            return;
                        }
                        std::lock_guard<std::mutex> lk(progMtx);
                        const auto now = std::chrono::steady_clock::now();
                        if (!aForce &&
                            std::chrono::duration<double>(now - lastEmitTp).count() < 0.08)
                        {
                            return;
                        }
                        lastEmitTp = now;

                        const std::uint64_t totalLive =
                            liveStreamBytes.load(std::memory_order_relaxed);
                        speedWindow.emplace_back(now, totalLive);
                        while (speedWindow.size() > 2 &&
                               std::chrono::duration<double>(now - speedWindow.front().first)
                                       .count() > 1.5)
                        {
                            speedWindow.pop_front();
                        }

                        double spd = 0.0;
                        if (speedWindow.size() >= 2)
                        {
                            const double winDt = std::chrono::duration<double>(
                                                     speedWindow.back().first -
                                                     speedWindow.front().first)
                                                     .count();
                            const std::uint64_t winBytes =
                                (speedWindow.back().second >= speedWindow.front().second)
                                    ? (speedWindow.back().second - speedWindow.front().second)
                                    : 0ULL;
                            if (winDt >= 0.08 && winBytes > 0)
                            {
                                spd = static_cast<double>(winBytes) / winDt;
                            }
                        }
                        if (spd <= 0.0)
                        {
                            const double elapsed = std::max(
                                0.05, std::chrono::duration<double>(now - startTp).count());
                            spd = static_cast<double>(totalLive) / elapsed;
                        }

                        const std::uint64_t committed =
                            committedBytes.load(std::memory_order_relaxed);
                        const std::uint64_t approxDisplay = std::min<std::uint64_t>(
                            aManifest.size,
                            (completedSlots.load(std::memory_order_relaxed) >= totalSlots)
                                ? aManifest.size
                                : std::max<std::uint64_t>(
                                      committed,
                                      std::min<std::uint64_t>(
                                          aManifest.size > 65536ULL ? (aManifest.size - 65536ULL)
                                                                    : aManifest.size,
                                          existingPartSize + totalLive)));
                        const int pct = static_cast<int>(std::min<std::uint64_t>(
                            100ULL, (approxDisplay * 100ULL) / aManifest.size));
                        aOnProgress(DownloadProgress{approxDisplay, aManifest.size, pct, spd});
                    };

                    if (aOnProgress)
                    {
                        const int initPct = static_cast<int>(
                            std::min<std::uint64_t>(100ULL, (existingPartSize * 100ULL) / aManifest.size));
                        aOnProgress(DownloadProgress{existingPartSize, aManifest.size, initPct, 0.0});
                    }

                    std::vector<std::thread> workers;
                    workers.reserve(kMaxWorkerCount);
                    for (int wi = 0; wi < kMaxWorkerCount; ++wi)
                    {
                        workers.emplace_back([&, wi]() {
                            if (wi >= kMinWorkerCount)
                            {
                                while (!allDone.load(std::memory_order_relaxed) &&
                                       !anyFailed.load(std::memory_order_relaxed) &&
                                       !anyCancelled.load(std::memory_order_relaxed) &&
                                       targetWorkerCount.load(std::memory_order_acquire) <= wi)
                                {
                                    if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
                                    {
                                        anyCancelled.store(true, std::memory_order_relaxed);
                                        return;
                                    }
                                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                                }
                                if (allDone.load(std::memory_order_relaxed) ||
                                    anyFailed.load(std::memory_order_relaxed) ||
                                    anyCancelled.load(std::memory_order_relaxed))
                                {
                                    return;
                                }
                            }

                            HANDLE hWrite = ::CreateFileW(
                                partPath.c_str(),
                                GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr,
                                OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL,
                                nullptr);
                            if (hWrite == INVALID_HANDLE_VALUE)
                            {
                                anyFailed.store(true, std::memory_order_relaxed);
                                std::lock_guard<std::mutex> lk(errMtx);
                                if (firstErr.empty())
                                    firstErr = "无法打开并行写入缓存文件";
                                return;
                            }

                            HINTERNET hSession = nullptr;
                            HINTERNET hConnect = nullptr;
                            ProxyMode activeProxy = winningProxy;
                            const int initDelayMs = wi * 10;
                            if (initDelayMs > 0)
                            {
                                std::this_thread::sleep_for(std::chrono::milliseconds(initDelayMs));
                            }

                            auto resetConnection = [&](bool aAllowProxyRotate, bool aForceNewSession = false) {
                                if (hConnect)
                                {
                                    ::WinHttpCloseHandle(hConnect);
                                    hConnect = nullptr;
                                }
                                if (aForceNewSession && hSession)
                                {
                                    ::WinHttpCloseHandle(hSession);
                                    hSession = nullptr;
                                }
                                if (aAllowProxyRotate && !proxyPool.empty())
                                {
                                    const int ev = slowEvictCount.load(std::memory_order_relaxed);
                                    if (ev >= 2 && proxyPool.size() > 1)
                                    {
                                        const ProxyMode prevProxy = activeProxy;
                                        activeProxy = proxyPool[static_cast<std::size_t>(ev) %
                                                                proxyPool.size()];
                                        if (activeProxy != prevProxy && hSession)
                                        {
                                            ::WinHttpCloseHandle(hSession);
                                            hSession = nullptr;
                                        }
                                    }
                                    else
                                    {
                                        activeProxy = winningProxy;
                                    }
                                }
                                if (hSession)
                                {
                                    hConnect = ::WinHttpConnect(hSession, parsedUrl.host.c_str(), parsedUrl.port, 0);
                                    if (hConnect)
                                    {
                                        return;
                                    }
                                    ::WinHttpCloseHandle(hSession);
                                    hSession = nullptr;
                                }
                                (void)OpenWinHttpSessionAndConnect(
                                    parsedUrl,
                                    activeProxy,
                                    namedProxy,
                                    10000,
                                    hSession,
                                    hConnect,
                                    nullptr,
                                    20000);
                            };

                            resetConnection(false, true);

                            auto downloadSlot = [&](std::size_t slotIdx, bool isHedge) -> bool {
                                ChunkSlot&          slot = slots[slotIdx];
                                const std::uint64_t startOff = slot.start_off;
                                const std::uint64_t endOff   = slot.end_off;
                                const std::uint64_t expectedChunkBytes =
                                    (endOff - startOff) + 1ULL;
                                const std::string chunkRange =
                                    "bytes=" + std::to_string(startOff) + "-" +
                                    std::to_string(endOff);

                                const auto claimMs =
                                    std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - startTp)
                                        .count();
                                std::int64_t expectedZero = 0;
                                (void)slot.first_claim_ms.compare_exchange_strong(
                                    expectedZero, claimMs, std::memory_order_relaxed);
                                slot.active_racers.fetch_add(1, std::memory_order_relaxed);

                                struct RacerGuard
                                {
                                    std::atomic<int>& counter;
                                    ~RacerGuard()
                                    {
                                        counter.fetch_sub(1, std::memory_order_relaxed);
                                    }
                                } racerGuard{slot.active_racers};

                                const int maxAttempts = isHedge ? 2 : 5;
                                std::vector<char> chunkBuf;

                                for (int attempt = 0; attempt < maxAttempts; ++attempt)
                                {
                                    if (slot.completed.load(std::memory_order_relaxed) ||
                                        allDone.load(std::memory_order_relaxed) ||
                                        anyFailed.load(std::memory_order_relaxed) ||
                                        anyCancelled.load(std::memory_order_relaxed))
                                    {
                                        return true;
                                    }
                                    if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
                                    {
                                        anyCancelled.store(true, std::memory_order_relaxed);
                                        return false;
                                    }

                                    if (!hConnect || attempt > 0)
                                    {
                                        resetConnection(attempt > 0);
                                        if (!hConnect)
                                        {
                                            continue;
                                        }
                                    }

                                    chunkBuf.clear();
                                    chunkBuf.reserve(static_cast<std::size_t>(expectedChunkBytes));
                                    DWORD chunkStatus = 0;
                                    std::atomic<bool> abortReq{false};
                                    const auto        reqStartTp = std::chrono::steady_clock::now();

                                    auto onHdr = [&](DWORD sc, std::uint64_t contentLen) {
                                        chunkStatus = sc;
                                        if (sc != 206)
                                        {
                                            return false;
                                        }
                                        if (contentLen > 0 && contentLen != expectedChunkBytes)
                                        {
                                            return false;
                                        }
                                        return true;
                                    };

                                    bool hitSlowSocket = false;
                                    auto onChunk = [&](const char* data, DWORD len) {
                                        if (slot.completed.load(std::memory_order_relaxed) ||
                                            allDone.load(std::memory_order_relaxed))
                                        {
                                            abortReq.store(true, std::memory_order_relaxed);
                                            return false;
                                        }
                                        if (len == 0)
                                        {
                                            return true;
                                        }
                                        if (chunkBuf.size() + len > expectedChunkBytes)
                                        {
                                            return false;
                                        }
                                        chunkBuf.insert(chunkBuf.end(), data, data + len);
                                        liveStreamBytes.fetch_add(len, std::memory_order_relaxed);
                                        emitSpeedProgress(false);

                                        const auto elapsedMs =
                                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                                std::chrono::steady_clock::now() - reqStartTp)
                                                .count();
                                        recordObservedThroughput(
                                            static_cast<std::uint64_t>(chunkBuf.size()), elapsedMs);

                                        // Evict slow sockets only when another path proved CDN edge
                                        // speed (>= 1 MiB/s), or when a connection appears hung
                                        // (< 32 KiB/s after >= 10s), so cold-origin transfers never
                                        // abort healthy origin slices.
                                        if (!slot.completed.load(std::memory_order_relaxed) &&
                                            slowEvictCount.load(std::memory_order_relaxed) < 2)
                                        {
                                            const bool edgeHasFastRoute =
                                                (maxFastWorkerBps.load(std::memory_order_relaxed) >=
                                                 1048576ULL);
                                            const bool severeRelativeSlow =
                                                edgeHasFastRoute && elapsedMs >= 3000 &&
                                                static_cast<std::uint64_t>(chunkBuf.size()) *
                                                        1000ULL <
                                                    static_cast<std::uint64_t>(elapsedMs) *
                                                        327680ULL;
                                            const bool stalledDeadSocket =
                                                elapsedMs >= 10000 &&
                                                static_cast<std::uint64_t>(chunkBuf.size()) *
                                                        1000ULL <
                                                    static_cast<std::uint64_t>(elapsedMs) *
                                                        32768ULL;
                                            if (severeRelativeSlow || stalledDeadSocket)
                                            {
                                                if (slowEvictCount.fetch_add(1, std::memory_order_relaxed) < 2)
                                                {
                                                    hitSlowSocket = true;
                                                    abortReq.store(true, std::memory_order_relaxed);
                                                    return false;
                                                }
                                            }
                                        }
                                        return true;
                                    };

                                    const WinHttpGetOutcome hr = ExecuteWinHttpRequestOnConnect(
                                        hConnect,
                                        parsedUrl,
                                        chunkRange,
                                        onHdr,
                                        onChunk,
                                        aCancelFlag,
                                        false,
                                        &abortReq);

                                    const auto reqElapsedMs =
                                        std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now() - reqStartTp)
                                            .count();
                                    if (hr.ok)
                                    {
                                        recordObservedThroughput(
                                            static_cast<std::uint64_t>(chunkBuf.size()),
                                            reqElapsedMs);
                                    }

                                    if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
                                    {
                                        anyCancelled.store(true, std::memory_order_relaxed);
                                        return false;
                                    }

                                    if (chunkStatus == 403 || chunkStatus == 429)
                                    {
                                        rateLimited.store(true, std::memory_order_relaxed);
                                        anyFailed.store(true, std::memory_order_relaxed);
                                        std::lock_guard<std::mutex> lk(errMtx);
                                        firstErr = "下载服务器触发临时频控 (HTTP " +
                                                   std::to_string(chunkStatus) + ")，请 1–2 分钟后重试";
                                        return false;
                                    }

                                    if (slot.completed.load(std::memory_order_relaxed) ||
                                        allDone.load(std::memory_order_relaxed))
                                    {
                                        if (hitSlowSocket)
                                        {
                                            resetConnection(false, true);
                                        }
                                        return true;
                                    }

                                    if (hr.ok && chunkStatus == 206 &&
                                        chunkBuf.size() == expectedChunkBytes)
                                    {
                                        if (!slot.completed.exchange(true, std::memory_order_acq_rel))
                                        {
                                            DWORD      writtenNow = 0;
                                            OVERLAPPED ov{};
                                            ov.Offset = static_cast<DWORD>(startOff & 0xFFFFFFFFULL);
                                            ov.OffsetHigh = static_cast<DWORD>(startOff >> 32);
                                            if (!::WriteFile(hWrite,
                                                             chunkBuf.data(),
                                                             static_cast<DWORD>(expectedChunkBytes),
                                                             &writtenNow,
                                                             &ov) ||
                                                writtenNow != expectedChunkBytes)
                                            {
                                                slot.completed.store(false, std::memory_order_release);
                                                anyFailed.store(true, std::memory_order_relaxed);
                                                std::lock_guard<std::mutex> lk(errMtx);
                                                if (firstErr.empty())
                                                    firstErr = "写入更新分片失败";
                                                return false;
                                            }
                                            committedBytes.fetch_add(expectedChunkBytes,
                                                                     std::memory_order_relaxed);
                                            const std::size_t doneCnt =
                                                completedSlots.fetch_add(1, std::memory_order_acq_rel) +
                                                1;
                                            if (doneCnt >= totalSlots)
                                            {
                                                allDone.store(true, std::memory_order_release);
                                            }
                                            emitSpeedProgress(doneCnt >= totalSlots);
                                        }
                                        return true;
                                    }

                                    // Drop the slow/broken socket so the next retry opens a clean path
                                    resetConnection(true, hitSlowSocket);
                                }

                                return slot.completed.load(std::memory_order_relaxed) || isHedge;
                            };

                            // Phase 1: Work-stealing main queue
                            while (!allDone.load(std::memory_order_relaxed) &&
                                   !anyFailed.load(std::memory_order_relaxed) &&
                                   !anyCancelled.load(std::memory_order_relaxed))
                            {
                                const std::size_t slotIdx =
                                    nextSlotIdx.fetch_add(1, std::memory_order_relaxed);
                                if (slotIdx >= totalSlots)
                                {
                                    break;
                                }
                                if (!downloadSlot(slotIdx, false))
                                {
                                    if (!anyCancelled.load(std::memory_order_relaxed))
                                    {
                                        anyFailed.store(true, std::memory_order_relaxed);
                                        std::lock_guard<std::mutex> lk(errMtx);
                                        if (firstErr.empty())
                                        {
                                            firstErr = "并行分片下载失败，请检查网络连接";
                                        }
                                    }
                                    break;
                                }
                            }

                            // Phase 2: Tail-chunk hedging (fast workers race remaining slow tail slots)
                            while (!allDone.load(std::memory_order_relaxed) &&
                                   !anyFailed.load(std::memory_order_relaxed) &&
                                   !anyCancelled.load(std::memory_order_relaxed))
                            {
                                if (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed))
                                {
                                    anyCancelled.store(true, std::memory_order_relaxed);
                                    break;
                                }

                                const auto nowMs =
                                    std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - startTp)
                                        .count();
                                std::size_t hedgeIdx = totalSlots;
                                for (std::size_t si = 0; si < totalSlots; ++si)
                                {
                                    ChunkSlot& cand = slots[si];
                                    if (cand.completed.load(std::memory_order_relaxed))
                                    {
                                        continue;
                                    }
                                    const int racers = cand.active_racers.load(std::memory_order_relaxed);
                                    const std::int64_t claimMs =
                                        cand.first_claim_ms.load(std::memory_order_relaxed);
                                    const bool allowSpeculativeHedge =
                                        (maxFastWorkerBps.load(std::memory_order_relaxed) >=
                                         1048576ULL);
                                    if (racers == 0 ||
                                        (allowSpeculativeHedge && racers < 2 && claimMs > 0 &&
                                         (nowMs - claimMs) >= 4000 &&
                                         hedgeBudget.fetch_sub(1, std::memory_order_relaxed) > 0))
                                    {
                                        hedgeIdx = si;
                                        break;
                                    }
                                }
                                if (hedgeIdx < totalSlots)
                                {
                                    (void)downloadSlot(hedgeIdx, true);
                                    continue;
                                }

                                if (completedSlots.load(std::memory_order_relaxed) >= totalSlots)
                                {
                                    allDone.store(true, std::memory_order_release);
                                    break;
                                }
                                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                            }

                            if (hConnect) ::WinHttpCloseHandle(hConnect);
                            if (hSession) ::WinHttpCloseHandle(hSession);
                            ::CloseHandle(hWrite);
                        });
                    }

                    for (auto& w : workers)
                    {
                        if (w.joinable()) w.join();
                    }

                    const double finalElapsed = std::max(
                        0.05, std::chrono::duration<double>(std::chrono::steady_clock::now() - startTp)
                                  .count());
                    completedSpeedBps = static_cast<double>(remainingBytes) / finalElapsed;

                    if (anyCancelled.load(std::memory_order_relaxed) ||
                        (aCancelFlag && aCancelFlag->load(std::memory_order_relaxed)))
                    {
                        std::filesystem::remove(partPath, ec);
                        out.cancelled     = true;
                        out.error_message = "下载已取消";
                        return out;
                    }
                    if (!anyFailed.load(std::memory_order_relaxed) &&
                        completedSlots.load(std::memory_order_relaxed) >= totalSlots &&
                        committedBytes.load(std::memory_order_relaxed) == aManifest.size)
                    {
                        parallelDone = true;
                    }
                    else if (rateLimited.load(std::memory_order_relaxed))
                    {
                        std::filesystem::remove(partPath, ec);
                        out.error_message = firstErr;
                        return out;
                    }
                    else
                    {
                        std::filesystem::remove(partPath, ec);
                        existingPartSize = 0;
                    }
                }
                else
                {
                    std::filesystem::remove(partPath, ec);
                    existingPartSize = 0;
                }
            }
        }
    }

    if (!parallelDone)
    {
        std::string rangeHdr;
        if (existingPartSize > 0)
        {
            rangeHdr = "bytes=" + std::to_string(existingPartSize) + "-";
        }

        std::ofstream fileStream;
        std::uint64_t writtenBytes   = 0;
        std::uint64_t expectedTotal  = aManifest.size;
        DWORD         httpStatus     = 0;
        const auto    singleStart    = std::chrono::steady_clock::now();
        auto          lastSingleEmit = singleStart - std::chrono::milliseconds(200);
        std::uint64_t sessionBytes   = 0;

        const auto httpRes = ExecuteWinHttpGet(
            aManifest.url,
            rangeHdr,
            20000,
            [&](DWORD sc, std::uint64_t contentLen) {
                httpStatus = sc;
                if (sc == 206 && existingPartSize > 0)
                {
                    fileStream.open(partPath, std::ios::binary | std::ios::app);
                    writtenBytes = existingPartSize;
                    if (expectedTotal == 0 && contentLen > 0)
                    {
                        expectedTotal = existingPartSize + contentLen;
                    }
                    return fileStream.is_open();
                }
                if (sc == 200)
                {
                    fileStream.open(partPath, std::ios::binary | std::ios::trunc);
                    writtenBytes = 0;
                    if (expectedTotal == 0 && contentLen > 0)
                    {
                        expectedTotal = contentLen;
                    }
                    return fileStream.is_open();
                }
                return false;
            },
            [&](const char* data, DWORD len) {
                if (!fileStream.is_open())
                {
                    return false;
                }
                fileStream.write(data, len);
                if (!fileStream.good())
                {
                    return false;
                }
                writtenBytes += len;
                sessionBytes += len;
                if (aOnProgress)
                {
                    const auto now = std::chrono::steady_clock::now();
                    if (std::chrono::duration<double>(now - lastSingleEmit).count() >= 0.08)
                    {
                        lastSingleEmit            = now;
                        const std::uint64_t denom = (expectedTotal > 0) ? expectedTotal : writtenBytes;
                        const int           pct   = denom > 0
                                                        ? static_cast<int>(std::min<std::uint64_t>(
                                                              100ULL, (writtenBytes * 100ULL) / denom))
                                                        : 0;
                        const double elapsed =
                            std::max(0.001,
                                     std::chrono::duration<double>(now - singleStart).count());
                        const double spd = static_cast<double>(sessionBytes) / elapsed;
                        aOnProgress(DownloadProgress{writtenBytes, expectedTotal, pct, spd});
                    }
                }
                return true;
            },
            aCancelFlag,
            false);

        if (fileStream.is_open())
        {
            fileStream.flush();
            fileStream.close();
        }

        if (httpRes.cancelled)
        {
            out.cancelled     = true;
            out.error_message = "下载已取消";
            return out;
        }
        if (!httpRes.ok || (httpStatus != 200 && httpStatus != 206))
        {
            out.error_message = httpRes.error_message.empty()
                                    ? ("安装包下载失败 (HTTP " + std::to_string(httpStatus) + ")")
                                    : httpRes.error_message;
            return out;
        }
    }

    const std::uint64_t actualSize = std::filesystem::file_size(partPath, ec);
    if (actualSize != aManifest.size)
    {
        std::filesystem::remove(partPath, ec);
        out.error_message = "安装包文件大小校验失败";
        return out;
    }

    std::string hashErr;
    out.actual_sha256 = ComputeFileSha256Hex(partPath, &hashErr);
    if (out.actual_sha256.empty() || out.actual_sha256 != aManifest.sha256)
    {
        std::filesystem::remove(partPath, ec);
        out.error_message = "安装包 SHA-256 安全校验未通过，已自动丢弃";
        return out;
    }

    if (!verifyAuthenticodeIfRequired(partPath))
    {
        std::filesystem::remove(partPath, ec);
        return out;
    }

    std::filesystem::remove(finalPath, ec);
    std::filesystem::rename(partPath, finalPath, ec);
    if (ec)
    {
        out.error_message = "保存已校验安装包失败";
        return out;
    }

    for (const auto& entry : std::filesystem::directory_iterator(aCacheDir, ec))
    {
        std::error_code rmEc;
        if (!entry.is_regular_file(rmEc))
        {
            continue;
        }
        const std::filesystem::path ep    = entry.path();
        const std::string           fname = WideToUtf8(ep.filename().wstring());
        if (fname.rfind("LixteenEDA-Setup-", 0) == 0 && ep.filename() != finalPath.filename())
        {
            std::filesystem::remove(ep, rmEc);
        }
    }

    if (aOnProgress)
    {
        aOnProgress(DownloadProgress{aManifest.size, aManifest.size, 100, completedSpeedBps});
    }
    out.ok             = true;
    out.installer_path = finalPath;
    return out;
}

std::string EscapePlanValue(std::string_view aVal)
{
    std::string out;
    out.reserve(aVal.size());
    for (char ch : aVal)
    {
        if (ch == '\\')
        {
            out += "\\\\";
        }
        else if (ch == '\r')
        {
            out += "\\r";
        }
        else if (ch == '\n')
        {
            out += "\\n";
        }
        else
        {
            out.push_back(ch);
        }
    }
    return out;
}

std::string BuildUpdatePlanFileText(const UpdateInstallPlan& aPlan)
{
    std::ostringstream oss;
    oss << "version=1\n";
    oss << "installer_path=" << EscapePlanValue(WideToUtf8(aPlan.installer_path.wstring())) << "\n";
    oss << "app_dir=" << EscapePlanValue(WideToUtf8(aPlan.app_dir.wstring())) << "\n";
    oss << "relaunch_exe=" << EscapePlanValue(WideToUtf8(aPlan.relaunch_exe.wstring())) << "\n";
    oss << "log_path=" << EscapePlanValue(WideToUtf8(aPlan.log_path.wstring())) << "\n";
    oss << "reopen_project=" << EscapePlanValue(WideToUtf8(aPlan.reopen_project.wstring())) << "\n";
    oss << "expected_sha256=" << EscapePlanValue(ToLowerAscii(TrimAscii(aPlan.expected_sha256))) << "\n";
    oss << "target_version=" << EscapePlanValue(TrimAscii(aPlan.target_version)) << "\n";
    oss << "target_hotfix_rev=" << std::max(0, aPlan.target_hotfix_rev) << "\n";
    oss << "wait_pid=" << aPlan.wait_pid << "\n";
    oss << "is_installed_mode=" << (aPlan.is_installed_mode ? "1" : "0") << "\n";
    return oss.str();
}

bool TryGetExeProductOrFileSemVer(const std::filesystem::path& aExePath, SemVer& aOutVer)
{
    aOutVer = SemVer{};
#ifdef _WIN32
    std::error_code ec;
    if (aExePath.empty() || !std::filesystem::is_regular_file(aExePath, ec))
    {
        return false;
    }
    DWORD dummy = 0;
    const DWORD sz = ::GetFileVersionInfoSizeW(aExePath.c_str(), &dummy);
    if (sz == 0)
    {
        return false;
    }
    std::vector<BYTE> buf(sz);
    if (!::GetFileVersionInfoW(aExePath.c_str(), 0, sz, buf.data()))
    {
        return false;
    }
    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT              ffiLen = 0;
    if (::VerQueryValueW(buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &ffiLen) &&
        ffi && ffiLen >= sizeof(VS_FIXEDFILEINFO))
    {
        aOutVer.major = static_cast<int>(HIWORD(ffi->dwFileVersionMS));
        aOutVer.minor = static_cast<int>(LOWORD(ffi->dwFileVersionMS));
        aOutVer.patch = static_cast<int>(HIWORD(ffi->dwFileVersionLS));
        aOutVer.valid = true;
        return true;
    }
#else
    (void)aExePath;
#endif
    return false;
}

std::filesystem::path FindNativeUpdateHelperSourceExe(const UpdateInstallPlan& aPlan)
{
    std::error_code ec;
    const SemVer    minHelperVer = ParseSemVer("1.0.9");
    auto            isValidHelper = [&](const std::filesystem::path& p) -> bool {
        if (p.empty() || !std::filesystem::is_regular_file(p, ec))
        {
            return false;
        }
        // Only the lightweight static root launcher (< 2 MiB) supports --lixteen-apply-update.
        const auto fsz = std::filesystem::file_size(p, ec);
        if (ec || fsz == 0 || fsz > 4ULL * 1024ULL * 1024ULL)
        {
            return false;
        }
        SemVer fv;
        return TryGetExeProductOrFileSemVer(p, fv) && CompareSemVer(fv, minHelperVer) >= 0;
    };

    if (!aPlan.app_dir.empty())
    {
        const std::filesystem::path cand = aPlan.app_dir / "Lixteen-EDA.exe";
        if (isValidHelper(cand))
        {
            return cand;
        }
    }

#ifdef _WIN32
    std::wstring selfPath(1024, L'\0');
    DWORD        len = ::GetModuleFileNameW(nullptr, selfPath.data(), static_cast<DWORD>(selfPath.size()));
    if (len > 0 && len < selfPath.size())
    {
        selfPath.resize(len);
        const std::filesystem::path selfDir = std::filesystem::path(selfPath).parent_path();
        for (const auto& cand : {selfDir / "Lixteen-EDA.exe", selfDir.parent_path() / "Lixteen-EDA.exe"})
        {
            if (isValidHelper(cand))
            {
                return cand;
            }
        }
    }
#endif
    return {};
}

std::string BuildUpdateBootstrapPowerShellScript(const UpdateInstallPlan& aPlan)
{
    std::ostringstream oss;
    oss << "$ErrorActionPreference = 'Stop'\n";
    oss << "$parentPid = " << aPlan.wait_pid << "\n";
    oss << "$installerPath = '" << EscapePowerShellSingleQuoted(WideToUtf8(aPlan.installer_path.wstring()))
        << "'\n";
    oss << "$appDir = '" << EscapePowerShellSingleQuoted(WideToUtf8(aPlan.app_dir.wstring())) << "'\n";
    oss << "$relaunchExe = '" << EscapePowerShellSingleQuoted(WideToUtf8(aPlan.relaunch_exe.wstring()))
        << "'\n";
    oss << "$logPath = '" << EscapePowerShellSingleQuoted(WideToUtf8(aPlan.log_path.wstring())) << "'\n";
    oss << "$reopenProject = '" << EscapePowerShellSingleQuoted(WideToUtf8(aPlan.reopen_project.wstring()))
        << "'\n";
    oss << "$expectedSha256 = '" << EscapePowerShellSingleQuoted(ToLowerAscii(TrimAscii(aPlan.expected_sha256)))
        << "'\n";
    oss << "$targetVersion = '" << EscapePowerShellSingleQuoted(TrimAscii(aPlan.target_version))
        << "'\n";
    oss << "$targetHotfixRev = " << std::max(0, aPlan.target_hotfix_rev) << "\n";
    oss << "$portableMode = " << (aPlan.is_installed_mode ? "$false" : "$true") << "\n";
    oss << "$bootLogPath = $logPath + '.bootstrap.log'\n\n";

    oss << "function Write-BootLog([string]$msg) {\n";
    oss << "    try {\n";
    oss << "        $line = '[' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + '] ' + $msg\n";
    oss << "        [System.IO.File]::AppendAllText($bootLogPath, $line + \"`r`n\", [System.Text.UTF8Encoding]::new($false))\n";
    oss << "    } catch {}\n";
    oss << "}\n\n";

    oss << "Write-BootLog ('Bootstrap started pid=' + $PID + ' parentPid=' + $parentPid + ' appDir=' + $appDir + ' installer=' + $installerPath + ' targetVer=' + $targetVersion)\n\n";

    oss << "$appDirPrefix = $appDir.TrimEnd('\\') + '\\'\n";
    oss << "if ($parentPid -gt 0) {\n";
    oss << "    for ($i = 0; $i -lt 80; $i++) {\n";
    oss << "        $p = Get-Process -Id $parentPid -ErrorAction SilentlyContinue\n";
    oss << "        $stillInDir = $false\n";
    oss << "        foreach ($cand in (Get-Process -Name 'Lixteen-EDA' -ErrorAction SilentlyContinue)) {\n";
    oss << "            try {\n";
    oss << "                if ($cand.Path -and $cand.Path.StartsWith($appDirPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {\n";
    oss << "                    $stillInDir = $true\n";
    oss << "                    break\n";
    oss << "                }\n";
    oss << "            } catch {}\n";
    oss << "        }\n";
    oss << "        if ((-not $p) -and (-not $stillInDir)) { break }\n";
    oss << "        Start-Sleep -Milliseconds 100\n";
    oss << "    }\n";
    oss << "}\n\n";

    oss << "foreach ($cand in (Get-Process -ErrorAction SilentlyContinue)) {\n";
    oss << "    try {\n";
    oss << "        if ($cand.Id -ne $PID -and $cand.Path -and $cand.Path.StartsWith($appDirPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {\n";
    oss << "            Write-BootLog ('Stopping lingering process id=' + $cand.Id + ' path=' + $cand.Path)\n";
    oss << "            Stop-Process -Id $cand.Id -Force -ErrorAction SilentlyContinue\n";
    oss << "            try { $cand.WaitForExit(3000) | Out-Null } catch {}\n";
    oss << "        }\n";
    oss << "    } catch {}\n";
    oss << "}\n";
    oss << "Start-Sleep -Milliseconds 200\n\n";

    oss << "$canWriteAppDir = $true\n";
    oss << "if (Test-Path -LiteralPath $appDir) {\n";
    oss << "    try {\n";
    oss << "        $probeFile = Join-Path $appDir ('.lixteen_upd_probe_' + $PID)\n";
    oss << "        [System.IO.File]::WriteAllText($probeFile, 'ok')\n";
    oss << "        Remove-Item -LiteralPath $probeFile -Force -ErrorAction SilentlyContinue\n";
    oss << "    } catch {\n";
    oss << "        $canWriteAppDir = $false\n";
    oss << "    }\n";
    oss << "}\n";
    oss << "$isMachineInstall = Test-Path -LiteralPath 'HKLM:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{8E4C7A2D-53F1-4B9E-A6D3-200053116EDA}_is1'\n";
    oss << "Write-BootLog ('Writable=' + $canWriteAppDir + ' machineInstall=' + $isMachineInstall + ' portable=' + $portableMode)\n\n";

    oss << "$setupArgs = @(\n";
    oss << "    '/SILENT',\n";
    oss << "    '/SP-',\n";
    oss << "    '/SUPPRESSMSGBOXES',\n";
    oss << "    '/NORESTART',\n";
    oss << "    '/CLOSEAPPLICATIONS',\n";
    oss << "    '/FORCECLOSEAPPLICATIONS',\n";
    oss << "    (\"/LOG=\" + '\"' + $logPath + '\"'),\n";
    oss << "    (\"/DIR=\" + '\"' + $appDir + '\"')\n";
    oss << ")\n\n";

    oss << "$exitCode = -1\n";
    oss << "$errDetail = ''\n";
    oss << "$lockStream = $null\n";
    oss << "try {\n";
    oss << "    $lockStream = [System.IO.File]::Open($installerPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::Read)\n";
    oss << "    if (-not [string]::IsNullOrWhiteSpace($expectedSha256)) {\n";
    oss << "        $sha = [System.Security.Cryptography.SHA256]::Create()\n";
    oss << "        try {\n";
    oss << "            $actualHash = ([System.BitConverter]::ToString($sha.ComputeHash($lockStream))).Replace('-', '').ToLowerInvariant()\n";
    oss << "        } finally {\n";
    oss << "            $sha.Dispose()\n";
    oss << "        }\n";
    oss << "        if ($actualHash -ne $expectedSha256) {\n";
    oss << "            throw ('Installer SHA-256 mismatch before launch: expected ' + $expectedSha256 + ', got ' + $actualHash)\n";
    oss << "        }\n";
    oss << "    }\n";
    oss << "    $lockStream.Dispose(); $lockStream = $null\n";
    oss << "    if ($portableMode) {\n";
    oss << "        $runArgs = @($setupArgs) + '/CURRENTUSER' + '/NOICONS'\n";
    oss << "        $proc = Start-Process -FilePath $installerPath -ArgumentList $runArgs -WindowStyle Normal -Wait -PassThru\n";
    oss << "        $exitCode = $proc.ExitCode\n";
    oss << "    } elseif ((-not $canWriteAppDir) -or $isMachineInstall) {\n";
    oss << "        $runArgs = @($setupArgs) + '/ALLUSERS'\n";
    oss << "        $proc = Start-Process -FilePath $installerPath -ArgumentList $runArgs -Verb RunAs -WindowStyle Normal -Wait -PassThru\n";
    oss << "        $exitCode = $proc.ExitCode\n";
    oss << "    } else {\n";
    oss << "        $runArgs = @($setupArgs) + '/CURRENTUSER'\n";
    oss << "        $proc = Start-Process -FilePath $installerPath -ArgumentList $runArgs -WindowStyle Normal -Wait -PassThru\n";
    oss << "        $exitCode = $proc.ExitCode\n";
    oss << "        if ($exitCode -ne 0) {\n";
    oss << "            Write-BootLog ('CURRENTUSER install exited ' + $exitCode + '; retrying ALLUSERS with RunAs')\n";
    oss << "            $elevArgs = @($setupArgs) + '/ALLUSERS'\n";
    oss << "            $proc2 = Start-Process -FilePath $installerPath -ArgumentList $elevArgs -Verb RunAs -WindowStyle Normal -Wait -PassThru\n";
    oss << "            $exitCode = $proc2.ExitCode\n";
    oss << "        }\n";
    oss << "    }\n";
    oss << "    Write-BootLog ('Installer finished exitCode=' + $exitCode)\n";
    oss << "} catch {\n";
    oss << "    $errDetail = $_.Exception.Message\n";
    oss << "    Write-BootLog ('ERROR: ' + $errDetail)\n";
    oss << "} finally {\n";
    oss << "    if ($lockStream) {\n";
    oss << "        try { $lockStream.Dispose() } catch {}\n";
    oss << "    }\n";
    oss << "}\n\n";

    oss << "$verMismatch = $false\n";
    oss << "$actualInstalledVer = ''\n";
    oss << "$actualInstalledHotfixRev = 0\n";
    oss << "if ($exitCode -eq 0 -and -not [string]::IsNullOrWhiteSpace($targetVersion)) {\n";
    oss << "    $manifestJsonPath = Join-Path $appDir 'BUILD_MANIFEST.json'\n";
    oss << "    if (Test-Path -LiteralPath $manifestJsonPath) {\n";
    oss << "        try {\n";
    oss << "            $mObj = Get-Content -LiteralPath $manifestJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json\n";
    oss << "            if ($mObj -and $mObj.version) { $actualInstalledVer = [string]$mObj.version }\n";
    oss << "            if ($mObj -and $null -ne $mObj.hotfix_rev) { $actualInstalledHotfixRev = [int]$mObj.hotfix_rev }\n";
    oss << "        } catch {}\n";
    oss << "    }\n";
    oss << "    if (-not [string]::IsNullOrWhiteSpace($actualInstalledVer) -and $actualInstalledVer -ne $targetVersion) {\n";
    oss << "        $verMismatch = $true\n";
    oss << "        Write-BootLog ('VERSION_MISMATCH expected=' + $targetVersion + ' actual=' + $actualInstalledVer)\n";
    oss << "    } elseif ($targetHotfixRev -gt 0 -and $actualInstalledHotfixRev -lt $targetHotfixRev) {\n";
    oss << "        $verMismatch = $true\n";
    oss << "        Write-BootLog ('HOTFIX_REV_MISMATCH expected=' + $targetHotfixRev + ' actual=' + $actualInstalledHotfixRev)\n";
    oss << "    }\n";
    oss << "}\n\n";

    oss << "if ($exitCode -ne 0 -or $verMismatch) {\n";
    oss << "    try {\n";
    oss << "        Add-Type -AssemblyName System.Windows.Forms\n";
    oss << "        $msgText = if ($verMismatch) { \"更新程序未能覆盖旧版本文件（当前仍为 v$actualInstalledVer，目标为 v$targetVersion），可能有文件被占用或需重启系统。`r`n`r`n\" } else { \"ViaLeap 自动更新安装未能完成（退出码：$exitCode）。`r`n`r`n\" }\n";
    oss << "        if (-not [string]::IsNullOrWhiteSpace($errDetail)) { $msgText += \"原因：$errDetail`r`n`r`n\" }\n";
    oss << "        $msgText += \"请前往 ViaLeap 官网下载最新安装包，手动完成更新。`r`nhttps://eda.lixteen.com/#download`r`n`r`n点击确定打开官网下载页。\"\n";
    oss << "        $dr = [System.Windows.Forms.MessageBox]::Show($msgText, 'ViaLeap 更新提示', [System.Windows.Forms.MessageBoxButtons]::OKCancel, [System.Windows.Forms.MessageBoxIcon]::Warning)\n";
    oss << "        if ($dr -eq [System.Windows.Forms.DialogResult]::OK) { Start-Process -FilePath 'https://eda.lixteen.com/#download' }\n";
    oss << "    } catch {}\n";
    oss << "    exit 1\n";
    oss << "}\n\n";

    oss << "if (Test-Path -LiteralPath $relaunchExe) {\n";
    oss << "    $workDir = if (Test-Path -LiteralPath $appDir) { $appDir } else { Split-Path -Parent $relaunchExe }\n";
    oss << "    if (-not [string]::IsNullOrWhiteSpace($reopenProject) -and (Test-Path -LiteralPath $reopenProject)) {\n";
    oss << "        Start-Process -FilePath $relaunchExe -WorkingDirectory $workDir -ArgumentList @($reopenProject) | Out-Null\n";
    oss << "    } else {\n";
    oss << "        Start-Process -FilePath $relaunchExe -WorkingDirectory $workDir | Out-Null\n";
    oss << "    }\n";
    oss << "    Write-BootLog ('RELAUNCH_OK exe=' + $relaunchExe)\n";
    oss << "}\n";
    return oss.str();
}

bool LaunchSeamlessUpdateAndRestart(const UpdateInstallPlan&     aPlan,
                                    const std::filesystem::path& aScriptDir,
                                    std::string*                 aOutError)
{
    std::error_code ec;
    std::filesystem::create_directories(aScriptDir, ec);

    // Primary path: native C++ static updater helper (--lixteen-apply-update) copied outside app_dir.
    // Eliminates PowerShell ExecutionPolicy / ASR / 360 blocks, holds zero lock during ShellExecuteEx,
    // cleanly terminates lingering processes, and verifies target_version on disk before relaunching.
    const std::filesystem::path helperSrc = FindNativeUpdateHelperSourceExe(aPlan);
    if (!helperSrc.empty())
    {
        const std::filesystem::path planCfgPath = aScriptDir / "lixteen_update_plan.cfg";
        const std::filesystem::path helperDst   = aScriptDir / "lixteen-updater-helper.exe";

        std::ofstream pofs(planCfgPath, std::ios::binary | std::ios::trunc);
        if (pofs.is_open())
        {
            const std::string planBody = BuildUpdatePlanFileText(aPlan);
            pofs.write(planBody.data(), static_cast<std::streamsize>(planBody.size()));
            const bool wrotePlan = pofs.good();
            pofs.close();

            if (wrotePlan && ::CopyFileW(helperSrc.c_str(), helperDst.c_str(), FALSE) != FALSE)
            {
                const std::wstring cmdLine =
                    L"\"" + helperDst.wstring() + L"\" --lixteen-apply-update \"" +
                    planCfgPath.wstring() + L"\"";
                std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
                mutableCmd.push_back(L'\0');

                STARTUPINFOW        si{};
                si.cb = sizeof(si);
                PROCESS_INFORMATION pi{};
                const BOOL launched = ::CreateProcessW(
                    helperDst.c_str(),
                    mutableCmd.data(),
                    nullptr,
                    nullptr,
                    FALSE,
                    CREATE_NEW_PROCESS_GROUP,
                    nullptr,
                    aScriptDir.c_str(),
                    &si,
                    &pi);
                if (launched)
                {
                    ::CloseHandle(pi.hThread);
                    ::CloseHandle(pi.hProcess);
                    return true;
                }
            }
        }
    }

    // Fallback path: PowerShell 5.1 bootstrapper script (used when invoked without static root launcher).
    const std::filesystem::path scriptPath = aScriptDir / "run_lixteen_update.ps1";

    {
        std::ofstream ofs(scriptPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open())
        {
            if (aOutError)
            {
                *aOutError = "无法写入更新安装引导脚本";
            }
            return false;
        }
        const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        ofs.write(reinterpret_cast<const char*>(bom), 3);
        const std::string body = BuildUpdateBootstrapPowerShellScript(aPlan);
        ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
        if (!ofs.good())
        {
            if (aOutError)
            {
                *aOutError = "保存更新安装脚本失败";
            }
            return false;
        }
    }

    wchar_t               sysDirBuf[MAX_PATH]{};
    const UINT            sysLen = ::GetSystemDirectoryW(sysDirBuf, MAX_PATH);
    std::filesystem::path psExePath;
    if (sysLen > 0 && sysLen < MAX_PATH)
    {
        std::filesystem::path cand =
            std::filesystem::path(std::wstring(sysDirBuf, sysLen)) /
            L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
        if (std::filesystem::exists(cand, ec))
        {
            psExePath = std::move(cand);
        }
    }

    const std::wstring psCmdProg =
        psExePath.empty() ? L"powershell.exe" : (L"\"" + psExePath.wstring() + L"\"");
    const std::wstring cmdLine =
        psCmdProg + L" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
        scriptPath.wstring() + L"\"";
    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    // IMPORTANT: Never combine CREATE_NO_WINDOW with DETACHED_PROCESS — PowerShell 5.1
    // exits immediately without running -File when DETACHED_PROCESS strips console handles.
    const BOOL launched = ::CreateProcessW(
        psExePath.empty() ? nullptr : psExePath.c_str(),
        mutableCmd.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
        nullptr,
        aScriptDir.c_str(),
        &si,
        &pi);
    if (!launched)
    {
        if (aOutError)
        {
            *aOutError = "启动后台更新安装器失败 (err=" + std::to_string(::GetLastError()) + ")";
        }
        return false;
    }

    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return true;
}
#else
bool VerifyUpdateManifestSignature(const UpdateManifest& aManifest)
{
    (void)aManifest;
    return false;
}

std::string ComputeFileSha256Hex(const std::filesystem::path& aFilePath,
                                 std::string*                 aOutError)
{
    (void)aFilePath;
    if (aOutError)
    {
        *aOutError = "SHA-256 verification on POSIX uses CommonCrypto (macOS) / OpenSSL (Linux) via platform adapter";
    }
    return {};
}

UpdateCheckResult CheckForUpdates(std::string_view aCurrentVersion,
                                  std::string_view aManifestUrlOverride,
                                  int              aTimeoutMs,
                                  int              aCurrentHotfixRev)
{
    (void)aTimeoutMs;
    (void)aCurrentHotfixRev;
    UpdateCheckResult res;
    res.current_version       = TrimAscii(aCurrentVersion);
    res.resolved_manifest_url = ResolveUpdateManifestUrl(aManifestUrlOverride);
    res.error_message         = "Use Sparkle (macOS) or Colab/package updater on POSIX";
    return res;
}

std::filesystem::path ResolveCachedInstallerPath(const UpdateManifest&        aManifest,
                                                 const std::filesystem::path& aCacheDir)
{
    const std::string safeVer = SanitizeVersionForFileName(aManifest.version);
#if defined(__APPLE__)
    return aCacheDir / ("LixteenEDA-" + safeVer + ".dmg");
#else
    return aCacheDir / ("LixteenEDA-" + safeVer + ".tar.gz");
#endif
}

DownloadVerifyResult DownloadAndVerifyInstaller(
    const UpdateManifest&                               aManifest,
    const std::filesystem::path&                        aCacheDir,
    const std::function<void(const DownloadProgress&)>& aOnProgress,
    const std::atomic<bool>*                            aCancelFlag)
{
    (void)aManifest;
    (void)aCacheDir;
    (void)aOnProgress;
    (void)aCancelFlag;
    DownloadVerifyResult out;
    out.error_message = "Installer download is handled by Sparkle on macOS and package scripts on Linux";
    return out;
}

std::string BuildUpdateBootstrapPowerShellScript(const UpdateInstallPlan& aPlan)
{
    (void)aPlan;
    return {};
}

bool LaunchSeamlessUpdateAndRestart(const UpdateInstallPlan&     aPlan,
                                    const std::filesystem::path& aScriptDir,
                                    std::string*                 aOutError)
{
    (void)aPlan;
    (void)aScriptDir;
    if (aOutError)
    {
        *aOutError = "Windows PowerShell updater is not applicable on POSIX";
    }
    return false;
}
#endif

} // namespace lixteen::update
