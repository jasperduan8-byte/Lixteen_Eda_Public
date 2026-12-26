#include "kicad_wb/lixteen_ai_http_curl.h"
#include "lixteen/util/str.h"
#include "lixteen/workspace/git_server_manager.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#endif

#include <curl/curl.h>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#include <json_common.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>

namespace
{

using json = nlohmann::json;

struct CurlWriteContext
{
    std::string*                                 body = nullptr;
    const std::function<void(std::string_view)>* on_stream_chunk = nullptr;
    bool                                         overflow = false;
};

size_t CurlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp)
{
    const size_t total = size * nmemb;
    auto*        ctx   = static_cast<CurlWriteContext*>(userp);
    if (ctx && contents && total > 0)
    {
        const auto* data = static_cast<const char*>(contents);
        if (ctx->body)
        {
            if (ctx->body->size() + total > 256u * 1024u * 1024u)
            {
                ctx->overflow = true;
                return 0;  // abort oversized responses (CURLE_WRITE_ERROR)
            }
            ctx->body->append(data, total);
        }
        if (ctx->on_stream_chunk && *ctx->on_stream_chunk)
        {
            (*ctx->on_stream_chunk)(std::string_view(data, total));
        }
    }
    return total;
}

int CurlXferInfoCallback(
    void* clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    const auto* cancel_flag = static_cast<const std::atomic<bool>*>(clientp);
    if (cancel_flag && cancel_flag->load())
    {
        return 1;
    }
    return 0;
}

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

bool IsLoopbackUrl(std::string_view url)
{
    const std::string lower = ToLowerAscii(url);
    const std::size_t scheme_pos = lower.find("://");
    const std::size_t host_start = (scheme_pos == std::string::npos) ? 0 : (scheme_pos + 3);
    const std::size_t path_pos   = lower.find('/', host_start);
    const std::string authority =
        (path_pos == std::string::npos) ? lower.substr(host_start)
                                        : lower.substr(host_start, path_pos - host_start);
    std::string host = authority;
    if (!host.empty() && host.front() == '[')
    {
        const std::size_t close = host.find(']');
        if (close != std::string::npos)
        {
            host = host.substr(1, close - 1);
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
    return host == "127.0.0.1" || host == "localhost" || host == "::1";
}

#ifdef _WIN32
std::string WideToUtf8(const wchar_t* wstr)
{
    if (!wstr || *wstr == L'\0')
    {
        return {};
    }
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1)
    {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed - 1, nullptr, nullptr);
    return out;
}

bool HasProxyEnvOverride()
{
    static constexpr const wchar_t* kVars[] = {
        L"HTTPS_PROXY", L"https_proxy", L"HTTP_PROXY", L"http_proxy", L"ALL_PROXY", L"all_proxy",
    };
    for (const wchar_t* var : kVars)
    {
        wchar_t buf[8]{};
        if (::GetEnvironmentVariableW(var, buf, 8) > 0)
        {
            return true;
        }
    }
    return false;
}

std::string ResolveWindowsSystemProxyForUrl(std::string_view url)
{
    if (IsLoopbackUrl(url) || HasProxyEnvOverride())
    {
        return {};
    }

    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ieCfg{};
    if (!::WinHttpGetIEProxyConfigForCurrentUser(&ieCfg))
    {
        return {};
    }

    std::string proxyRaw;
    if (ieCfg.lpszProxy)
    {
        proxyRaw = WideToUtf8(ieCfg.lpszProxy);
    }
    if (ieCfg.lpszAutoConfigUrl)
    {
        ::GlobalFree(ieCfg.lpszAutoConfigUrl);
    }
    if (ieCfg.lpszProxy)
    {
        ::GlobalFree(ieCfg.lpszProxy);
    }
    if (ieCfg.lpszProxyBypass)
    {
        ::GlobalFree(ieCfg.lpszProxyBypass);
    }

    proxyRaw = TrimAscii(proxyRaw);
    if (proxyRaw.empty())
    {
        return {};
    }

    const bool isHttps = ToLowerAscii(url).rfind("https://", 0) == 0;
    std::string chosen;
    if (proxyRaw.find('=') != std::string::npos)
    {
        std::size_t pos = 0;
        std::string httpFallback;
        while (pos < proxyRaw.size())
        {
            const std::size_t semi = proxyRaw.find(';', pos);
            const std::string token = TrimAscii(
                semi == std::string::npos ? std::string_view(proxyRaw).substr(pos)
                                          : std::string_view(proxyRaw).substr(pos, semi - pos));
            const std::size_t eq = token.find('=');
            if (eq != std::string::npos)
            {
                const std::string scheme = ToLowerAscii(TrimAscii(std::string_view(token).substr(0, eq)));
                const std::string addr   = TrimAscii(std::string_view(token).substr(eq + 1));
                if (isHttps && scheme == "https")
                {
                    chosen = addr;
                    break;
                }
                if (scheme == "http" && httpFallback.empty())
                {
                    httpFallback = addr;
                }
            }
            if (semi == std::string::npos)
            {
                break;
            }
            pos = semi + 1;
        }
        if (chosen.empty())
        {
            chosen = httpFallback;
        }
    }
    else
    {
        chosen = proxyRaw;
    }

    chosen = TrimAscii(chosen);
    if (!chosen.empty() && chosen.find("://") == std::string::npos)
    {
        chosen = "http://" + chosen;
    }
    return chosen;
}
#endif

void EnsureCurlGlobalInit()
{
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

void CloseSocketHandle(std::uintptr_t sock)
{
#ifdef _WIN32
    if (sock != static_cast<std::uintptr_t>(INVALID_SOCKET))
    {
        ::closesocket(static_cast<SOCKET>(sock));
    }
#else
    (void)sock;
#endif
}

}  // namespace

namespace
{

struct CurlPrereqContext
{
    bool        block_non_public = false;
    bool        allow_trusted_internal_hosts = false;
    std::string request_url;
    std::string blocked_ip;
};

// Runs after the TCP connection is established and before the request is sent, so it sees the
// actually-connected IP (defeats DNS rebinding and hostnames that resolve to internal hosts).
int CurlPrereqCallback(void* clientp, char* conn_primary_ip, char*, int, int)
{
    auto* ctx = static_cast<CurlPrereqContext*>(clientp);
    if (ctx && ctx->block_non_public && conn_primary_ip &&
        lixteen::ai::IsNonPublicIpAddressLiteral(conn_primary_ip))
    {
        if (ctx->allow_trusted_internal_hosts &&
            lixteen::workspace::IsHttpConnectedIpAllowedForTrustedUrl(ctx->request_url, conn_primary_ip))
        {
            return CURL_PREREQFUNC_OK;
        }
        ctx->blocked_ip = conn_primary_ip;
        return CURL_PREREQFUNC_ABORT;
    }
    return CURL_PREREQFUNC_OK;
}

bool HasCredentialHeader(const lixteen::ai::AiHttpRequest& req)
{
    for (const auto& [name, value] : req.headers)
    {
        const std::string low = ToLowerAscii(name);
        if (low == "authorization" || low == "x-api-key" || low == "x-goog-api-key" || low == "api-key" ||
            low == "cookie")
        {
            return true;
        }
    }
    return false;
}

lixteen::ai::AiHttpResponse PerformCurlRequestOnce(
    const lixteen::ai::AiHttpRequest& req,
    const std::string&                url,
    bool                              follow_redirects,
    std::string*                      out_redirect_url,
    const std::atomic<bool>*          cancel_flag)
{
    lixteen::ai::AiHttpResponse resp;

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        resp.error_message = "curl_easy_init failed";
        return resp;
    }

    struct curl_slist* header_list = nullptr;
    for (const auto& [name, value] : req.headers)
    {
        const std::string line = name + ": " + value;
        header_list            = curl_slist_append(header_list, line.c_str());
    }

    std::string      response_body;
    CurlWriteContext write_ctx{&response_body, &req.on_stream_chunk, false};
    char             errbuf[CURL_ERROR_SIZE] = {};

    const bool is_get = (req.method == "GET" || req.method == "get");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#endif
    if (is_get)
    {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    }
    else
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.body.size()));
    }
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA-2.0/M4");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    if (!is_get && req.timeout_seconds >= 60)
    {
        // Use activity-based stall timeout for long AI/streaming sessions instead of cutting off active turns.
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME,
                         static_cast<long>((std::max)(600, req.timeout_seconds)));
    }
    else
    {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>((std::max)(5, req.timeout_seconds)));
    }
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, follow_redirects ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "127.0.0.1,localhost,::1");
#ifdef CURLSSLOPT_NATIVE_CA
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    bool usingProxy = false;
#ifdef _WIN32
    const std::string sysProxy = ResolveWindowsSystemProxyForUrl(url);
    if (!sysProxy.empty())
    {
        curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
        usingProxy = true;
    }
#else
    if (!IsLoopbackUrl(url))
    {
        bool hasEnvProxy = false;
        for (const char* k : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
        {
            if (const char* v = std::getenv(k); v && *v)
            {
                hasEnvProxy = true;
                break;
            }
        }
        if (hasEnvProxy)
        {
            usingProxy = true;
        }
        else
        {
            const std::string sysProxy = lixteen::ai::DetectWindowsSystemHttpProxyUrl();
            if (!sysProxy.empty())
            {
                curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
                usingProxy = true;
            }
        }
    }
#endif
    // With a proxy the connected IP is the proxy itself, so only the per-hop hostname check applies.
    CurlPrereqContext prereq{
        req.public_internet_only && !usingProxy,
        req.allow_trusted_internal_hosts,
        url,
        {}};
    if (prereq.block_non_public)
    {
        curl_easy_setopt(curl, CURLOPT_PREREQFUNCTION, CurlPrereqCallback);
        curl_easy_setopt(curl, CURLOPT_PREREQDATA, &prereq);
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &write_ctx);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, CurlXferInfoCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(cancel_flag));

    const CURLcode rc = curl_easy_perform(curl);
    long           http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    if (out_redirect_url)
    {
        char* redir = nullptr;
        if (curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redir) == CURLE_OK && redir)
        {
            *out_redirect_url = redir;
        }
    }

    curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);

    if (!prereq.blocked_ip.empty())
    {
        resp.transport_ok  = false;
        resp.error_message = "安全策略已阻止访问本机/内网地址 (" + prereq.blocked_ip + ")。";
        return resp;
    }
    if (rc == CURLE_WRITE_ERROR && write_ctx.overflow)
    {
        resp.transport_ok  = false;
        resp.error_message = "响应体超过上限 (256 MiB)，已中止。";
        return resp;
    }
    if (rc == CURLE_ABORTED_BY_CALLBACK || (cancel_flag && cancel_flag->load()))
    {
        resp.cancelled     = true;
        resp.error_message = "cancelled";
        return resp;
    }

    if (rc != CURLE_OK)
    {
        resp.transport_ok  = false;
        resp.error_message = (errbuf[0] != '\0') ? std::string(errbuf)
                                                 : std::string(curl_easy_strerror(rc));
        return resp;
    }

    resp.transport_ok = true;
    resp.status_code  = static_cast<int>(http_code);
    resp.body         = std::move(response_body);
    return resp;
}

}  // namespace

lixteen::ai::AiHttpResponse LixteenLibCurlHttpTransport(
    const lixteen::ai::AiHttpRequest& req,
    const std::atomic<bool>* cancel_flag)
{
    EnsureCurlGlobalInit();

    lixteen::ai::AiHttpResponse resp;
    if (cancel_flag && cancel_flag->load())
    {
        resp.cancelled     = true;
        resp.error_message = "cancelled";
        return resp;
    }

    if (!req.public_internet_only)
    {
        // Custom credential headers would be replayed to a redirect target on another host.
        return PerformCurlRequestOnce(req, req.url, !HasCredentialHeader(req), nullptr, cancel_flag);
    }

    // Model-chosen URL: follow redirects manually so every hop passes the SSRF host check.
    std::string url = req.url;
    bool        initialTrustedInternal = req.allow_trusted_internal_hosts;
    for (int hop = 0; hop <= 8; ++hop)
    {
        std::string urlErr;
        bool        hopTrustedInternal = false;
        const bool  allowThisHop =
            lixteen::ai::IsAllowedHttpUrlForAiFetch(url, &hopTrustedInternal, &urlErr);
        // Never allow an untrusted public internet webpage to redirect into a private trusted server!
        const bool  fenceViolation = (hop > 0 && !initialTrustedInternal && hopTrustedInternal);
        if (!allowThisHop || fenceViolation)
        {
            resp.transport_ok  = false;
            resp.error_message = (hop == 0 ? std::string() : std::string("重定向目标被拒绝: ")) +
                                 (fenceViolation ? std::string("不允许公网页面重定向到可信内网服务。") : urlErr);
            return resp;
        }
        if (hop == 0)
        {
            initialTrustedInternal = hopTrustedInternal;
        }
        lixteen::ai::AiHttpRequest hopReq = req;
        hopReq.allow_trusted_internal_hosts = hopTrustedInternal;
        std::string redirect;
        resp = PerformCurlRequestOnce(hopReq, url, false, &redirect, cancel_flag);
        if (!resp.transport_ok || resp.cancelled || resp.status_code < 300 || resp.status_code >= 400 ||
            redirect.empty())
        {
            return resp;
        }
        url = redirect;
    }
    resp.transport_ok  = false;
    resp.error_message = "重定向次数过多。";
    return resp;
}

