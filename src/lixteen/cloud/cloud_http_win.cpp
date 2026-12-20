#include "lixteen/cloud/cloud_account.h"
#include "lixteen/cloud/cloud_sync.h"
#include "lixteen/util/str.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace lixteen::cloud
{
namespace
{

using lixteen::util::TrimAscii;

std::mutex& TransportOverrideMutex()
{
    static std::mutex m;
    return m;
}

CloudHttpTransportFn& TransportOverrideSlot()
{
    static CloudHttpTransportFn fn;
    return fn;
}

#ifdef _WIN32
std::wstring Utf8ToWide(std::string_view aUtf8)
{
    if (aUtf8.empty()) return {};
    const int n = ::MultiByteToWideChar(
        CP_UTF8, 0, aUtf8.data(), static_cast<int>(aUtf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, aUtf8.data(), static_cast<int>(aUtf8.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(std::wstring_view aWide)
{
    if (aWide.empty()) return {};
    const int n = ::WideCharToMultiByte(
        CP_UTF8, 0, aWide.data(), static_cast<int>(aWide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, aWide.data(), static_cast<int>(aWide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

bool IsLocalHostName(const std::wstring& aHost)
{
    return aHost == L"127.0.0.1" || _wcsicmp(aHost.c_str(), L"localhost") == 0 ||
           aHost == L"::1" || aHost == L"[::1]";
}

bool IsDirectPreferredHost(const std::wstring& aHost)
{
    if (IsLocalHostName(aHost)) return true;
    const size_t n = aHost.size();
    if (n == 11 && _wcsicmp(aHost.c_str(), L"lixteen.com") == 0) return true;
    if (n > 12 && _wcsicmp(aHost.c_str() + (n - 12), L".lixteen.com") == 0) return true;
    return false;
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
                if (!proxy.empty()) return proxy;
            }
        }
        ::RegCloseKey(hKey);
    }

    for (const wchar_t* envName : {L"HTTPS_PROXY", L"https_proxy", L"HTTP_PROXY", L"http_proxy"})
    {
        if (const wchar_t* val = _wgetenv(envName))
        {
            std::string trimmed = TrimAscii(WideToUtf8(val));
            if (!trimmed.empty()) return trimmed;
        }
    }
    return {};
}

std::wstring NormalizeWinHttpProxyString(const std::string& aRaw)
{
    std::string s = TrimAscii(aRaw);
    if (s.empty()) return {};
    if (s.rfind("https://", 0) == 0) s = s.substr(8);
    else if (s.rfind("http://", 0) == 0) s = s.substr(7);
    const size_t slash = s.find('/');
    if (slash != std::string::npos) s.resize(slash);
    return Utf8ToWide(s);
}

enum class ProxyMode
{
    NoProxy,
    AutoProxy,
    NamedProxy
};

std::vector<ProxyMode> BuildProxyAttempts(const std::wstring& aHost, bool aHasNamedProxy)
{
    if (IsLocalHostName(aHost)) return {ProxyMode::NoProxy};
    if (IsDirectPreferredHost(aHost))
    {
        if (aHasNamedProxy) return {ProxyMode::NoProxy, ProxyMode::NamedProxy, ProxyMode::AutoProxy};
        return {ProxyMode::NoProxy, ProxyMode::AutoProxy};
    }
    if (aHasNamedProxy) return {ProxyMode::NamedProxy, ProxyMode::AutoProxy, ProxyMode::NoProxy};
    return {ProxyMode::AutoProxy, ProxyMode::NoProxy};
}

std::string QueryHeaderString(HINTERNET hReq, const wchar_t* headerName)
{
    DWORD size = 0;
    ::WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, headerName, WINHTTP_NO_OUTPUT_BUFFER,
                          &size, WINHTTP_NO_HEADER_INDEX);
    if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0 || size > 4096)
    {
        return {};
    }
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (!::WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, headerName, buf.data(),
                               &size, WINHTTP_NO_HEADER_INDEX))
    {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return TrimAscii(WideToUtf8(buf));
}

struct ScopedWinHttpHandle
{
    HINTERNET h = nullptr;
    ~ScopedWinHttpHandle()
    {
        if (h) ::WinHttpCloseHandle(h);
    }
};

CloudHttpResponse ExecuteOnceWithProxyMode(const CloudHttpRequest& aReq,
                                           const std::wstring&     aHost,
                                           INTERNET_PORT           aPort,
                                           const std::wstring&     aPathAndQuery,
                                           bool                    aUseHttps,
                                           ProxyMode               aProxyMode,
                                           const std::wstring&     aNamedProxy)
{
    CloudHttpResponse resp;
    DWORD             accessType = WINHTTP_ACCESS_TYPE_NO_PROXY;
    LPCWSTR           proxyName  = WINHTTP_NO_PROXY_NAME;
    LPCWSTR           proxyBypass = WINHTTP_NO_PROXY_BYPASS;
    if (aProxyMode == ProxyMode::AutoProxy)
    {
        accessType = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
    }
    else if (aProxyMode == ProxyMode::NamedProxy && !aNamedProxy.empty())
    {
        accessType  = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        proxyName   = aNamedProxy.c_str();
        proxyBypass = L"localhost;127.0.0.1;<local>";
    }

    ScopedWinHttpHandle hSession;
    hSession.h = ::WinHttpOpen(L"Lixteen-EDA-CloudSync/1.0", accessType, proxyName, proxyBypass, 0);
    if (!hSession.h)
    {
        resp.error_message = "无法初始化 WinHTTP 网络会话。";
        return resp;
    }

    const int timeoutMs = std::clamp(aReq.timeout_ms, 2000, 60000);
    ::WinHttpSetTimeouts(hSession.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    ScopedWinHttpHandle hConnect;
    hConnect.h = ::WinHttpConnect(hSession.h, aHost.c_str(), aPort, 0);
    if (!hConnect.h)
    {
        resp.error_message = "无法连接 Lixteen 云端服务器。";
        return resp;
    }

    const std::wstring wMethod = Utf8ToWide(aReq.method.empty() ? "POST" : aReq.method);
    const DWORD        flags   = aUseHttps ? WINHTTP_FLAG_SECURE : 0;

    ScopedWinHttpHandle hRequest;
    hRequest.h = ::WinHttpOpenRequest(
        hConnect.h,
        wMethod.c_str(),
        aPathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);
    if (!hRequest.h)
    {
        resp.error_message = "无法创建云端 HTTPS 请求。";
        return resp;
    }

    // Do not auto-send browser cookies; strictly Bearer token auth
    DWORD disableFlags = WINHTTP_DISABLE_COOKIES;
    ::WinHttpSetOption(hRequest.h, WINHTTP_OPTION_DISABLE_FEATURE, &disableFlags, sizeof(disableFlags));

    std::string headers;
    if (!aReq.content_type.empty() && (!aReq.body.empty() || aReq.method == "POST" || aReq.method == "PUT"))
    {
        headers += "Content-Type: " + aReq.content_type + "\r\n";
    }
    headers += "Accept: application/json\r\n";
    headers += "Cache-Control: no-store\r\n";
    headers += "X-Lixteen-App: eda\r\n";
    if (!aReq.bearer_token.empty())
    {
        headers += "Authorization: Bearer " + TrimAscii(aReq.bearer_token) + "\r\n";
    }
    for (const auto& [k, v] : aReq.extra_headers)
    {
        if (!k.empty())
        {
            headers += k + ": " + v + "\r\n";
        }
    }

    const std::wstring wHeaders = Utf8ToWide(headers);
    if (!wHeaders.empty())
    {
        ::WinHttpAddRequestHeaders(hRequest.h, wHeaders.c_str(), static_cast<DWORD>(wHeaders.size()),
                                   WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    const DWORD bodyLen = static_cast<DWORD>(aReq.body.size());
    LPVOID      bodyPtr = bodyLen > 0 ? const_cast<char*>(aReq.body.data()) : WINHTTP_NO_REQUEST_DATA;

    if (!::WinHttpSendRequest(hRequest.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                              bodyPtr, bodyLen, bodyLen, 0))
    {
        const DWORD err = ::GetLastError();
        resp.error_message = "无法发送云端请求（WinHTTP 错误码 " + std::to_string(err) + "）。";
        return resp;
    }

    if (!::WinHttpReceiveResponse(hRequest.h, nullptr))
    {
        const DWORD err = ::GetLastError();
        resp.error_message = "等待云端服务器响应超时或连接中断（错误码 " + std::to_string(err) + "）。";
        return resp;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (::WinHttpQueryHeaders(hRequest.h,
                              WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX,
                              &statusCode,
                              &statusSize,
                              WINHTTP_NO_HEADER_INDEX))
    {
        resp.http_status = static_cast<int>(statusCode);
    }

    resp.etag            = QueryHeaderString(hRequest.h, L"ETag");
    resp.server_revision = QueryHeaderString(hRequest.h, L"X-Lixteen-Revision");

    constexpr size_t kMaxRespBytes = kEdaSyncMaxEnvelopeBytes + (256 * 1024);
    for (;;)
    {
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest.h, &avail))
        {
            resp.error_message = "读取云端响应数据失败。";
            return resp;
        }
        if (avail == 0) break;
        if (resp.body.size() + avail > kMaxRespBytes)
        {
            resp.error_message = "云端返回数据包体积超出安全上限（2 MB）。";
            return resp;
        }
        const size_t oldSz = resp.body.size();
        resp.body.resize(oldSz + avail);
        DWORD readBytes = 0;
        if (!::WinHttpReadData(hRequest.h, resp.body.data() + oldSz, avail, &readBytes))
        {
            resp.error_message = "读取云端响应流中断。";
            return resp;
        }
        resp.body.resize(oldSz + readBytes);
    }

    resp.transport_ok = true;
    return resp;
}
#endif

}  // namespace

ScopedCloudHttpTransportOverride::ScopedCloudHttpTransportOverride(CloudHttpTransportFn fn)
{
    std::lock_guard<std::mutex> lock(TransportOverrideMutex());
    m_prev                  = std::move(TransportOverrideSlot());
    TransportOverrideSlot() = std::move(fn);
}

ScopedCloudHttpTransportOverride::~ScopedCloudHttpTransportOverride()
{
    std::lock_guard<std::mutex> lock(TransportOverrideMutex());
    TransportOverrideSlot() = std::move(m_prev);
}

CloudHttpResponse ExecuteCloudHttpRequest(const CloudHttpRequest& request)
{
    std::string normalizedUrl;
    std::string urlErr;
    if (!IsAllowedCloudEndpointUrl(request.url, normalizedUrl, &urlErr))
    {
        CloudHttpResponse r;
        r.transport_ok  = false;
        r.http_status   = 400;
        r.error_message = urlErr.empty() ? "云端请求地址不符合 HTTPS 安全规范。" : urlErr;
        return r;
    }

    CloudHttpRequest sanitizedReq = request;
    sanitizedReq.url              = normalizedUrl;

    {
        CloudHttpTransportFn fn;
        {
            std::lock_guard<std::mutex> lock(TransportOverrideMutex());
            fn = TransportOverrideSlot();
        }
        if (fn)
        {
            return fn(sanitizedReq);
        }
    }

#ifdef _WIN32
    const std::wstring wUrl = Utf8ToWide(sanitizedReq.url);
    URL_COMPONENTSW    uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    wchar_t extraBuf[2048]{};
    uc.lpszHostName      = hostBuf;
    uc.dwHostNameLength  = static_cast<DWORD>(std::size(hostBuf));
    uc.lpszUrlPath       = pathBuf;
    uc.dwUrlPathLength   = static_cast<DWORD>(std::size(pathBuf));
    uc.lpszExtraInfo     = extraBuf;
    uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extraBuf));

    if (!::WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc))
    {
        CloudHttpResponse r;
        r.error_message = "无法解析云端服务 URL。";
        return r;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring       path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (path.empty()) path = L"/";
    if (uc.dwExtraInfoLength > 0)
    {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    const bool          useHttps    = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    const std::wstring  namedProxy  = NormalizeWinHttpProxyString(DetectProxyHostPortForWinHttp());
    const auto          attempts    = BuildProxyAttempts(host, !namedProxy.empty());

    CloudHttpResponse lastResp;
    for (ProxyMode pm : attempts)
    {
        lastResp = ExecuteOnceWithProxyMode(sanitizedReq, host, uc.nPort, path, useHttps, pm, namedProxy);
        if (lastResp.transport_ok)
        {
            return lastResp;
        }
    }
    return lastResp;
#else
    CloudHttpResponse r;
    r.error_message = "当前平台未启用 WinHTTP 网络传输。";
    return r;
#endif
}

}  // namespace lixteen::cloud
