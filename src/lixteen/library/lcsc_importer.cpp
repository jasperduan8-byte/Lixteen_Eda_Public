#include "library/lcsc_importer_internal.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/symbol_table_wizard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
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
#include <winhttp.h>
#elif defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
#include <curl/curl.h>
#endif

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace lixteen::library
{

namespace
{

using namespace lixteen::library::lcsc_detail;

std::string JsonStr(const nlohmann::json& obj, const char* key, std::string def = {})
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::move(def);
}

int JsonInt(const nlohmann::json& obj, const char* key, int def = 0)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_number_integer()) ? it->get<int>() : def;
}

bool JsonBool(const nlohmann::json& obj, const char* key, bool def = false)
{
    if (!obj.is_object()) return def;
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
}

std::string UrlEncodeUtf8(std::string_view s)
{
    std::ostringstream oss;
    for (unsigned char c : s)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
        {
            oss << static_cast<char>(c);
        }
        else
        {
            char buf[8]{};
            std::snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned>(c));
            oss << buf;
        }
    }
    return oss.str();
}

#ifdef _WIN32
std::wstring Utf8ToWide(std::string_view s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

struct SimpleHttpResult
{
    bool        ok          = false;
    int         status_code = 0;
    std::string body;
    std::string content_type;
    std::string error;
};

SimpleHttpResult HttpRequestWinHttp(const wchar_t*     method,
                                    const std::string& url,
                                    const wchar_t*     content_type,
                                    const std::string& post_body,
                                    int                timeout_ms,
                                    std::size_t        max_bytes = 24ULL * 1024ULL * 1024ULL)
{
    SimpleHttpResult res;
#ifdef _WIN32
    std::string ssrfErr;
    if (!lixteen::ai::IsPublicHttpUrlForAiFetch(url, &ssrfErr))
    {
        res.error = ssrfErr.empty() ? "安全策略已阻止不安全的网络地址" : ssrfErr;
        return res;
    }

    const std::wstring wUrl = Utf8ToWide(url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS)
    {
        res.error = "仅允许使用安全 HTTPS 地址: " + url;
        return res;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring pathAndQuery;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) pathAndQuery.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (pathAndQuery.empty()) pathAndQuery = L"/";

#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
    const DWORD accessType = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
#else
    const DWORD accessType = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
    HINTERNET hSession = WinHttpOpen(
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36",
        accessType, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession)
    {
        hSession = WinHttpOpen(L"LixteenEDA/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession)
    {
        res.error = "WinHttpOpen 失败";
        return res;
    }

    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        res.error = "连接远端服务器失败";
        return res;
    }

    const DWORD flags = WINHTTP_FLAG_SECURE;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, method, pathAndQuery.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        res.error = "创建 HTTP 请求失败";
        return res;
    }

    DWORD disableRedir = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_DISABLE_FEATURE, &disableRedir, sizeof(disableRedir));

    std::wstring hdrs = L"Accept: application/json, text/plain, */*\r\nAccept-Encoding: identity\r\n";
    if (content_type && content_type[0] != L'\0')
    {
        hdrs += L"Content-Type: ";
        hdrs += content_type;
        hdrs += L"\r\n";
    }
    LPVOID bodyPtr = post_body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(post_body.data());
    const DWORD bodyLen = static_cast<DWORD>(post_body.size());
    if (!WinHttpSendRequest(hReq, hdrs.c_str(), static_cast<DWORD>(hdrs.size()),
                            bodyPtr, bodyLen, bodyLen, 0) ||
        !WinHttpReceiveResponse(hReq, nullptr))
    {
        res.error = "网络请求超时或无法访问服务器";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return res;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    res.status_code = static_cast<int>(status);

    wchar_t ctBuf[128]{};
    DWORD ctBytes = sizeof(ctBuf);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                            ctBuf, &ctBytes, WINHTTP_NO_HEADER_INDEX))
    {
        const int ulen = WideCharToMultiByte(CP_UTF8, 0, ctBuf, -1, nullptr, 0, nullptr, nullptr);
        if (ulen > 1)
        {
            res.content_type.resize(static_cast<std::size_t>(ulen - 1));
            WideCharToMultiByte(CP_UTF8, 0, ctBuf, -1, res.content_type.data(), ulen, nullptr, nullptr);
        }
    }

    std::string body;
    bool        oversized = false;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0)
    {
        if (body.size() >= max_bytes || avail > max_bytes - body.size())
        {
            oversized = true;
            break;
        }
        const std::size_t oldSz = body.size();
        body.resize(oldSz + avail);
        DWORD readN = 0;
        if (!WinHttpReadData(hReq, body.data() + oldSz, avail, &readN)) break;
        body.resize(oldSz + readN);
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (oversized)
    {
        res.error = "服务器响应体积超出限制";
        return res;
    }

    res.body = std::move(body);
    res.ok   = (res.status_code >= 200 && res.status_code < 300);
    if (!res.ok) res.error = "HTTP " + std::to_string(res.status_code);
    return res;
#elif defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
    std::string ssrfErr;
    if (!lixteen::ai::IsPublicHttpUrlForAiFetch(url, &ssrfErr))
    {
        res.error = ssrfErr.empty() ? "安全策略已阻止不安全的网络地址" : ssrfErr;
        return res;
    }
    if (url.rfind("https://", 0) != 0)
    {
        res.error = "仅允许使用安全 HTTPS 地址: " + url;
        return res;
    }

    struct CurlGlobalInit
    {
        CurlGlobalInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    };
    static CurlGlobalInit s_curlInit;

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        res.error = "curl_easy_init 失败";
        return res;
    }

    struct WriteCtx
    {
        std::string* body      = nullptr;
        std::size_t  max_bytes = 0;
        bool         oversized = false;
    };
    std::string body;
    WriteCtx    wctx{&body, max_bytes, false};

    auto writeCb = +[](char* ptr, std::size_t size, std::size_t nmemb, void* userdata) -> std::size_t
    {
        const std::size_t bytes = size * nmemb;
        auto* ctx = static_cast<WriteCtx*>(userdata);
        if (!ctx || !ctx->body) return 0;
        if (ctx->body->size() >= ctx->max_bytes || bytes > ctx->max_bytes - ctx->body->size())
        {
            ctx->oversized = true;
            return 0;
        }
        ctx->body->append(ptr, bytes);
        return bytes;
    };

    curl_slist* hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Accept: application/json, text/plain, */*");
    hdrs = curl_slist_append(hdrs, "Accept-Encoding: identity");
    if (content_type && content_type[0] != L'\0')
    {
        std::string ct;
        for (const wchar_t* p = content_type; *p; ++p)
        {
            ct.push_back(static_cast<char>(*p & 0x7F));
        }
        hdrs = curl_slist_append(hdrs, ("Content-Type: " + ct).c_str());
    }

    const bool isPost = (method && method[0] == L'P');
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA/1.0 (macOS/Linux)");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(std::max(1000, timeout_ms)));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::max(1000, std::min(timeout_ms, 15000))));
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);
    if (isPost)
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(post_body.size()));
    }

    const CURLcode cc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    char* respCt = nullptr;
    if (curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &respCt) == CURLE_OK && respCt)
    {
        res.content_type = respCt;
    }

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (wctx.oversized)
    {
        res.error = "服务器响应体积超出限制";
        return res;
    }
    if (cc != CURLE_OK)
    {
        res.error = std::string("libcurl 请求失败: ") + curl_easy_strerror(cc);
        return res;
    }

    res.status_code = static_cast<int>(httpCode);
    res.body        = std::move(body);
    res.ok          = (res.status_code >= 200 && res.status_code < 300);
    if (!res.ok) res.error = "HTTP " + std::to_string(res.status_code);
    return res;
#else
    (void)method; (void)url; (void)content_type; (void)post_body; (void)timeout_ms; (void)max_bytes;
    res.error = "当前平台未启用 WinHTTP 或 libcurl";
    return res;
#endif
}

SimpleHttpResult HttpGetWinHttp(const std::string& url, int timeout_ms, std::size_t max_bytes = 24ULL * 1024ULL * 1024ULL)
{
    return HttpRequestWinHttp(L"GET", url, nullptr, {}, timeout_ms, max_bytes);
}

SimpleHttpResult HttpPostJsonWinHttp(const std::string& url, const std::string& json_body, int timeout_ms)
{
    return HttpRequestWinHttp(L"POST", url, L"application/json; charset=utf-8", json_body, timeout_ms);
}

std::string NormalizeAlnumLower(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s)
    {
        if (std::isalnum(ch)) out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

double ParseFirstPriceFromTierString(std::string_view s)
{
    // Format from jlcsearch: "1-9:1.2523,10-29:1.0687,..."
    const std::size_t colon = s.find(':');
    if (colon == std::string_view::npos) return ParseNum(s, 0.0);
    const std::size_t comma = s.find(',', colon + 1);
    const std::string_view numPart = (comma == std::string_view::npos)
                                         ? s.substr(colon + 1)
                                         : s.substr(colon + 1, comma - colon - 1);
    return ParseNum(numPart, 0.0);
}

bool WriteBinaryFile(const std::filesystem::path& p, std::string_view data, std::string* out_err)
{
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_err) *out_err = "无法写入文件: " + PathToUtf8(p);
        return false;
    }
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

}  // namespace

std::string ExtractLcscCodeFromInput(std::string_view raw_input)
{
    const std::string s = Trim(raw_input);
    if (s.empty()) return {};

    // Case 1: Pure LCSC code ("C2040", "c2911197") — real LCSC codes start with C[1-9] (never C0603/C0402)
    if ((s[0] == 'C' || s[0] == 'c') && s.size() >= 4 && s.size() <= 10 &&
        s[1] >= '1' && s[1] <= '9')
    {
        bool allDigits = true;
        for (std::size_t i = 1; i < s.size(); ++i)
        {
            if (!std::isdigit(static_cast<unsigned char>(s[i])))
            {
                allDigits = false;
                break;
            }
        }
        if (allDigits) return "C" + s.substr(1);
    }

    // Case 2: URL or explicit LCSC link/query (e.g. "..._C2040.html", "productCode=C25804", "k=C2911197")
    const std::string low = Lower(s);
    const bool looksLikeUrlOrLcscRef =
        (low.find("://") != std::string::npos) || (low.find("lcsc.com") != std::string::npos) ||
        (low.find("szlcsc.com") != std::string::npos) || (low.find(".html") != std::string::npos) ||
        (low.find("productcode=") != std::string::npos) || (low.find("?k=") != std::string::npos) ||
        (low.find("lcsc:") != std::string::npos);
    if (!looksLikeUrlOrLcscRef)
    {
        return {};
    }

    // Scan for C[1-9][0-9]{2,8} bounded by non-alnum chars inside URL/reference
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != 'C' && s[i] != 'c') continue;
        const bool leftOk = (i == 0) || !std::isalnum(static_cast<unsigned char>(s[i - 1]));
        if (!leftOk) continue;
        if (i + 1 >= s.size() || s[i + 1] < '1' || s[i + 1] > '9') continue;
        std::size_t j = i + 1;
        while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
        const std::size_t digits = j - (i + 1);
        const bool rightOk = (j >= s.size()) || !std::isalnum(static_cast<unsigned char>(s[j]));
        if (digits >= 3 && digits <= 9 && rightOk)
        {
            return "C" + s.substr(i + 1, digits);
        }
    }
    return {};
}


std::string NormalizePassiveElectricalValue(std::string_view category, std::string_view raw)
{
    std::string s = Trim(raw);
    if (s.empty()) return {};

    auto replaceAll = [&](std::string_view from, std::string_view to)
    {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll("\xC2\xB5", "u");  // µ
    replaceAll("\xCE\xBC", "u");  // μ
    replaceAll("\xCE\xA9", "R");  // Ω
    replaceAll("\xE2\x84\xA6", "R");  // Ω
    replaceAll("Ohms", "R");
    replaceAll("ohms", "R");
    replaceAll("Ohm", "R");
    replaceAll("ohm", "R");
    replaceAll(" ", "");

    if (category == "capacitor")
    {
        const std::string low = Lower(s);
        if (low == "0.1uf" || low == "0.1u") return "100nF";
        if (low == "0.01uf" || low == "0.01u") return "10nF";
        if (low == "0.001uf" || low == "0.001u") return "1nF";
        if (low == "0.22uf" || low == "0.22u") return "220nF";
        if (low == "0.47uf" || low == "0.47u") return "470nF";
        if (low == "0.33uf" || low == "0.33u") return "330nF";
        if (low == "0.68uf" || low == "0.68u") return "680nF";
        if (low == "0.022uf") return "22nF";
        if (low == "0.047uf") return "47nF";
        // Canonicalize unit casing: pF / nF / uF / mF
        if (s.size() >= 2 && (s.back() == 'f' || s.back() == 'F'))
        {
            s.back() = 'F';
            const char p = s[s.size() - 2];
            if (p == 'P' || p == 'N' || p == 'U' || p == 'M')
            {
                s[s.size() - 2] = static_cast<char>(std::tolower(static_cast<unsigned char>(p)));
            }
        }
        return s;
    }

    if (category == "resistor")
    {
        // Strip redundant trailing R after k / M (e.g. "10kR" -> "10k", "1MR" -> "1M", "10mR" stays)
        if (s.size() >= 2 && (s.back() == 'R' || s.back() == 'r'))
        {
            const char prev = s[s.size() - 2];
            if (prev == 'k' || prev == 'K' || prev == 'M' || prev == 'G')
            {
                s.pop_back();
            }
            else if (prev == 'm')
            {
                s.back() = 'R';
            }
            else
            {
                s.back() = 'R';
            }
        }
        if (!s.empty() && s.back() == 'K') s.back() = 'k';
        if (s == "0" || s == "0.0" || s == "0.0R") return "0R";
        return s;
    }

    if (category == "inductor")
    {
        if (s.size() >= 2 && (s.back() == 'h' || s.back() == 'H'))
        {
            s.back() = 'H';
            const char p = s[s.size() - 2];
            if (p == 'N' || p == 'U' || p == 'M')
            {
                s[s.size() - 2] = static_cast<char>(std::tolower(static_cast<unsigned char>(p)));
            }
        }
        return s;
    }

    return s;
}

bool LooksLikeElectricalValueForCategory(std::string_view category, std::string_view val)
{
    const std::string t = Trim(val);
    if (t.empty() || t.size() > 16) return false;
    static const std::regex kCapRe(R"(^[0-9]+(?:\.[0-9]+)?\s*(?:p|n|u|µ|μ|m)?F$)", std::regex::icase);
    static const std::regex kResRe(R"(^[0-9]+(?:\.[0-9]+)?\s*(?:m|k|M|G)?(?:Ω|Ω|Ohm|R)?$)", std::regex::icase);
    static const std::regex kIndRe(R"(^[0-9]+(?:\.[0-9]+)?\s*(?:(?:n|u|µ|μ|m)H|(?:k|M)?(?:Ω|Ω|Ohm|R)(?:@[0-9.]+[kMG]?Hz?)?)$)", std::regex::icase);
    static const std::regex kClkRe(R"(^[0-9]+(?:\.[0-9]+)?\s*(?:k|M|G)Hz$)", std::regex::icase);
    if (category == lixteen::contracts::kCatCapacitor) return std::regex_match(t, kCapRe);
    if (category == lixteen::contracts::kCatResistor)  return std::regex_match(t, kResRe);
    if (category == lixteen::contracts::kCatInductor)  return std::regex_match(t, kIndRe);
    if (category == lixteen::contracts::kCatCrystalClock) return std::regex_match(t, kClkRe);
    return true;
}

std::string ExtractCanonicalElectricalValue(
    std::string_view category,
    const nlohmann::json& paramObj,
    std::string_view specs,
    std::string_view title,
    std::string_view rawSymbolName,
    std::string_view currentValue,
    std::string_view mpn)
{
    auto tryParamByKey = [&](std::initializer_list<const char*> needles) -> std::string
    {
        if (!paramObj.is_object()) return {};
        for (auto it = paramObj.begin(); it != paramObj.end(); ++it)
        {
            if (!it.value().is_string()) continue;
            const std::string kLow = Lower(it.key());
            for (const char* nd : needles)
            {
                if (kLow.find(nd) != std::string::npos)
                {
                    const std::string v = Trim(it.value().get<std::string>());
                    if (!v.empty()) return v;
                }
            }
        }
        return {};
    };

    const std::string hay = std::string(specs) + " " + std::string(title) + " " + std::string(rawSymbolName);
    auto regexFirst = [&](const std::regex& re) -> std::string
    {
        std::smatch m;
        if (std::regex_search(hay, m, re)) return m.str(0);
        return {};
    };

    if (category == "capacitor")
    {
        std::string cand = tryParamByKey({"capacitance", "容值", "电容量"});
        if (cand.empty())
        {
            static const std::regex kRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:pF|nF|uF|µF|μF|mF)\b)", std::regex::icase);
            cand = regexFirst(kRe);
        }
        if (!cand.empty()) return NormalizePassiveElectricalValue(category, cand);
    }
    else if (category == "resistor")
    {
        std::string cand = tryParamByKey({"resistance", "阻值", "电阻值"});
        if (cand.empty())
        {
            static const std::regex kRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:mΩ|mOhm|kΩ|KΩ|kOhm|MΩ|MOhm|Ω|Ohm)\b)", std::regex::icase);
            cand = regexFirst(kRe);
        }
        if (cand.empty())
        {
            static const std::regex kReShort(R"(\b[0-9]+(?:\.[0-9]+)?(?:k|M|R)\b)");
            cand = regexFirst(kReShort);
        }
        if (!cand.empty()) return NormalizePassiveElectricalValue(category, cand);
    }
    else if (category == "inductor")
    {
        const std::string lowHay = Lower(hay);
        const bool isBead = (lowHay.find("ferrite") != std::string::npos || lowHay.find("bead") != std::string::npos ||
                             lowHay.find("磁珠") != std::string::npos);
        if (isBead)
        {
            std::string cand = tryParamByKey({"impedance", "阻抗"});
            if (cand.empty())
            {
                static const std::regex kRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:k)?(?:Ω|Ohm|R)(?:@[0-9.]+[kMG]?Hz)?\b)", std::regex::icase);
                cand = regexFirst(kRe);
            }
            if (!cand.empty()) return NormalizePassiveElectricalValue(category, cand);
        }
        else
        {
            std::string cand = tryParamByKey({"inductance", "感值", "电感量"});
            if (cand.empty())
            {
                static const std::regex kRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:nH|uH|µH|μH|mH)\b)", std::regex::icase);
                cand = regexFirst(kRe);
            }
            if (!cand.empty()) return NormalizePassiveElectricalValue(category, cand);
        }
    }
    else if (category == lixteen::contracts::kCatCrystalClock)
    {
        std::string cand = tryParamByKey({"frequency", "频率"});
        if (cand.empty())
        {
            static const std::regex kRe(R"(\b[0-9]+(?:\.[0-9]+)?\s*(?:kHz|MHz|GHz)\b)", std::regex::icase);
            cand = regexFirst(kRe);
        }
        if (!cand.empty())
        {
            std::string c = Trim(cand);
            c.erase(std::remove(c.begin(), c.end(), ' '), c.end());
            return c;
        }
    }

    if (LooksLikeElectricalValueForCategory(category, currentValue) && Lower(currentValue) != Lower(mpn))
    {
        return NormalizePassiveElectricalValue(category, currentValue);
    }
    return Trim(currentValue);
}

std::string BuildUnifiedLcscPartTitle(const LcscFetchedComponent& c)
{
    const std::string pkg = NormalizeBomBasePackage(c.standardized_fp.base_fp_name, true);
    const std::string low = Lower(c.specs + " " + c.raw_symbol_name + " " + c.title + " " + c.params_json);

    auto firstMatch = [&](const std::regex& re) -> std::string
    {
        std::smatch m;
        if (std::regex_search(c.specs, m, re)) return m.str(0);
        return {};
    };

    if (c.category == "capacitor" && LooksLikeElectricalValueForCategory("capacitor", c.value))
    {
        std::string capKind = "贴片电容";
        if (low.find("tantalum") != std::string::npos || low.find("钽") != std::string::npos ||
            Lower(c.reused_symbol_lib_id).find("c_tantalum") != std::string::npos)
        {
            capKind = "贴片钽电容";
        }
        else if (low.find("electrolytic") != std::string::npos || low.find("铝电解") != std::string::npos ||
                 low.find("电解") != std::string::npos || low.find("solid") != std::string::npos ||
                 low.find("polymer") != std::string::npos ||
                 Lower(c.reused_symbol_lib_id).find("c_electrolytic") != std::string::npos)
        {
            capKind = "贴片铝电解电容";
        }
        static const std::regex kVoltRe(R"(\b[0-9]+(?:\.[0-9]+)?V\b)", std::regex::icase);
        static const std::regex kDielRe(R"(\b(?:C0G|NP0|X7R|X5R|X7S|X6S|Y5V)\b)", std::regex::icase);
        const std::string volt = firstMatch(kVoltRe);
        const std::string diel = firstMatch(kDielRe);
        std::string tail;
        if (!pkg.empty()) tail += pkg;
        if (!volt.empty() || !diel.empty())
        {
            if (!tail.empty()) tail += " · ";
            if (!volt.empty()) tail += volt;
            if (!diel.empty()) tail += (volt.empty() ? "" : " ") + Upper(diel);
        }
        return capKind + " " + c.value + (tail.empty() ? "" : (" (" + tail + ")"));
    }

    if (c.category == "resistor" && LooksLikeElectricalValueForCategory("resistor", c.value))
    {
        static const std::regex kTolRe(R"(±?[0-9]+(?:\.[0-9]+)?%)");
        const std::string tol = firstMatch(kTolRe);
        std::string tail = pkg;
        if (!tol.empty()) tail += (tail.empty() ? "" : " · ") + tol;
        return "贴片电阻 " + c.value + (tail.empty() ? "" : (" (" + tail + ")"));
    }

    if (c.category == "inductor" && LooksLikeElectricalValueForCategory("inductor", c.value))
    {
        const bool isBead = (low.find("ferrite") != std::string::npos || low.find("bead") != std::string::npos ||
                             low.find("磁珠") != std::string::npos ||
                             Lower(c.reused_symbol_lib_id).find(":fb") != std::string::npos);
        return std::string(isBead ? "滤波磁珠 " : "贴片电感 ") + c.value +
               (pkg.empty() ? "" : (" (" + pkg + ")"));
    }

    if (c.category == lixteen::contracts::kCatCrystalClock &&
        LooksLikeElectricalValueForCategory(lixteen::contracts::kCatCrystalClock, c.value))
    {
        return "无源贴片晶振 " + c.value + (pkg.empty() ? "" : (" (" + pkg + ")"));
    }

    return !c.mpn.empty() ? c.mpn : c.title;
}

bool ResolveCanonicalStandardSymbolForLcsc(
    const LcscFetchedComponent&       c,
    const std::vector<TabularPinRow>& symPins,
    std::string&                      outLibNick,
    std::string&                      outSymName)
{
    const std::size_t nPins = symPins.size();
    const std::string low = Lower(c.specs + " " + c.title + " " + c.raw_symbol_name + " " +
                                  c.raw_footprint_name + " " + c.standardized_fp.fp_name + " " + c.params_json);

    auto pin1NameUpper = [&]() -> std::string {
        for (const auto& p : symPins)
        {
            if (Trim(p.number) == "1") return Upper(Trim(p.name));
        }
        return !symPins.empty() ? Upper(Trim(symPins.front().name)) : std::string();
    };

    if (c.category == "resistor" && (nPins == 0 || nPins == 2))
    {
        outLibNick = kLxSymPassive;
        outSymName = "R";
        return true;
    }

    if (c.category == "capacitor" && (nPins == 0 || nPins == 2))
    {
        const std::string p1 = pin1NameUpper();
        const bool p1ExplicitNeg = (p1 == "-" || p1 == "K" || p1 == "NEG" || p1 == "MINUS" || p1 == "CATHODE");
        if (low.find("tantalum") != std::string::npos || low.find("钽") != std::string::npos ||
            low.find("cp_tant") != std::string::npos || low.find("case-a") != std::string::npos ||
            low.find("case-b") != std::string::npos || low.find("case-c") != std::string::npos ||
            low.find("case-d") != std::string::npos)
        {
            if (!p1ExplicitNeg)
            {
                outLibNick = kLxSymPassive;
                outSymName = "C_Tantalum";
                return true;
            }
            return false;
        }
        if (low.find("electrolytic") != std::string::npos || low.find("铝电解") != std::string::npos ||
            low.find("电解") != std::string::npos || low.find("polymer") != std::string::npos ||
            low.find("固态") != std::string::npos || low.find("cp_elec") != std::string::npos)
        {
            if (!p1ExplicitNeg)
            {
                outLibNick = kLxSymPassive;
                outSymName = "C_Electrolytic";
                return true;
            }
            return false;
        }
        outLibNick = kLxSymPassive;
        outSymName = "C";
        return true;
    }

    if (c.category == "inductor" && (nPins == 0 || nPins == 2))
    {
        const bool isBead = (low.find("ferrite") != std::string::npos || low.find("bead") != std::string::npos ||
                             low.find("磁珠") != std::string::npos);
        outLibNick = kLxSymPassive;
        outSymName = isBead ? "FB" : "L";
        return true;
    }

    if (c.category == "discrete" && nPins == 2)
    {
        // KiCad standard 2-pin diode polarity is Pin 1 = K (Cathode), Pin 2 = A (Anode).
        // Never silently flip polarity if EasyEDA explicitly defines Pin 1 as Anode (+)!
        const std::string p1 = pin1NameUpper();
        const bool p1IsAnode = (p1 == "A" || p1 == "ANODE" || p1 == "+");
        const bool isBidirTvs = (low.find("bidirectional") != std::string::npos || low.find("双向") != std::string::npos);
        if (low.find("tvs") != std::string::npos || low.find("esd") != std::string::npos)
        {
            if (isBidirTvs || !p1IsAnode)
            {
                outLibNick = kLxSymDiscrete;
                outSymName = "D_TVS";
                return true;
            }
        }
        else if (!p1IsAnode)
        {
            if (low.find("led") != std::string::npos || low.find("发光") != std::string::npos)
            {
                outLibNick = kLxSymDiscrete;
                outSymName = "LED";
                return true;
            }
            if (low.find("schottky") != std::string::npos || low.find("肖特基") != std::string::npos)
            {
                outLibNick = kLxSymDiscrete;
                outSymName = "D_Schottky";
                return true;
            }
            if (low.find("diode") != std::string::npos || low.find("二极管") != std::string::npos)
            {
                outLibNick = kLxSymDiscrete;
                outSymName = "D";
                return true;
            }
        }
    }

    if (c.category == lixteen::contracts::kCatCrystalClock && (nPins == 2 || nPins == 4))
    {
        outLibNick = kLxSymConnMech;
        outSymName = (nPins == 4) ? "Crystal_4Pin" : "Crystal";
        return true;
    }

    if (c.category == "switch_relay" && (nPins == 2 || nPins == 4) &&
        (low.find("tact") != std::string::npos || low.find("轻触") != std::string::npos ||
         low.find("push") != std::string::npos) &&
        low.find("relay") == std::string::npos && low.find("继电器") == std::string::npos)
    {
        outLibNick = kLxSymConnMech;
        outSymName = (nPins == 4) ? "SW_Push_4Pin" : "SW_Push";
        return true;
    }

    return false;
}

LcscFetchedComponent ParseEasyEdaComponentPayloads(
    std::string_view         lcsc_code,
    std::string_view         easyeda_component_json,
    std::string_view         lcsc_market_json,
    std::string_view         easyeda_3d_obj,
    const PartsDatabase*     existing_db,
    const LcscImportOptions& opts,
    std::string_view         easyeda_3d_step)
{
    LcscFetchedComponent out;
    out.lcsc_part = Upper(Trim(lcsc_code));
    if (!out.lcsc_part.empty())
    {
        out.purchase_url = "https://so.szlcsc.com/global.html?k=" + out.lcsc_part;
    }

    // 1. Parse EasyEDA component JSON
    const auto eeDoc = nlohmann::json::parse(easyeda_component_json, nullptr, false);
    if (!eeDoc.is_object() || !eeDoc.contains("result") || !eeDoc["result"].is_object())
    {
        out.error = "EasyEDA 组件数据解析失败（未找到有效 result 对象）";
        return out;
    }

    const auto& r = eeDoc["result"];
    auto sanitizeTrustedCdnImageUrl = [](std::string_view raw) -> std::string {
        std::string u = Trim(raw);
        if (u.rfind("//", 0) == 0) u = "https:" + u;
        const std::string low = Lower(u);
        if (low.rfind("https://", 0) != 0) return {};
        for (unsigned char c : u)
        {
            if (c <= 0x20 || c == 0x7F || c == '"' || c == '\\') return {};
        }
        const std::size_t hostStart = 8;
        const std::size_t hostEnd   = low.find_first_of(":/?#", hostStart);
        const std::string host      = (hostEnd == std::string::npos)
                                          ? low.substr(hostStart)
                                          : low.substr(hostStart, hostEnd - hostStart);
        auto hasSuffix = [&](std::string_view suf) {
            return host == suf ||
                   (host.size() > suf.size() + 1 &&
                    host.compare(host.size() - suf.size(), suf.size(), suf) == 0 &&
                    host[host.size() - suf.size() - 1] == '.');
        };
        if (hasSuffix("szlcsc.com") || hasSuffix("lcsc.com") || hasSuffix("easyeda.com") ||
            hasSuffix("lceda.cn") || hasSuffix("alicdn.com") || hasSuffix("aliyuncs.com"))
        {
            return u;
        }
        return {};
    };
    out.raw_symbol_name = JsonStr(r, "title");
    out.title           = out.raw_symbol_name;
    out.image_url       = sanitizeTrustedCdnImageUrl(JsonStr(r, "thumb"));

    const auto& symDataStr = (r.contains("dataStr") && r["dataStr"].is_object()) ? r["dataStr"] : nlohmann::json{};
    if (symDataStr.is_object() && symDataStr.contains("head") && symDataStr["head"].is_object() &&
        symDataStr["head"].contains("c_para") && symDataStr["head"]["c_para"].is_object())
    {
        const auto& cp = symDataStr["head"]["c_para"];
        if (cp.contains("Manufacturer Part") && cp["Manufacturer Part"].is_string())
            out.mpn = Trim(cp["Manufacturer Part"].get<std::string>());
        if (cp.contains("Manufacturer") && cp["Manufacturer"].is_string())
            out.manufacturer = Trim(cp["Manufacturer"].get<std::string>());
        if (cp.contains("package") && cp["package"].is_string())
            out.raw_footprint_name = Trim(cp["package"].get<std::string>());
        if (cp.contains("link") && cp["link"].is_string())
            out.datasheet_url = Trim(cp["link"].get<std::string>());
        if (out.lcsc_part.empty() && cp.contains("Supplier Part") && cp["Supplier Part"].is_string())
            out.lcsc_part = Upper(Trim(cp["Supplier Part"].get<std::string>()));
        if (cp.contains("name") && cp["name"].is_string() && out.value.empty())
            out.value = Trim(cp["name"].get<std::string>());
    }
    if (r.contains("packageDetail") && r["packageDetail"].is_object())
    {
        const auto& pd = r["packageDetail"];
        if (out.raw_footprint_name.empty()) out.raw_footprint_name = JsonStr(pd, "title");
    }
    if (out.mpn.empty()) out.mpn = out.raw_symbol_name;
    if (out.value.empty()) out.value = !out.mpn.empty() ? out.mpn : out.raw_symbol_name;

    // 2. Merge LCSC Market Data JSON (stock, price tiers, datasheet, real product image, category specs)
    nlohmann::json parsedMarketParams = nlohmann::json::object();
    if (!lcsc_market_json.empty())
    {
        const auto mkDoc = nlohmann::json::parse(lcsc_market_json, nullptr, false);
        const auto& mr = (mkDoc.is_object() && mkDoc.contains("result") && mkDoc["result"].is_object())
                             ? mkDoc["result"]
                             : mkDoc;
        if (mr.is_object())
        {
            if (mr.contains("stockNumber") && mr["stockNumber"].is_number_integer())
                out.lcsc_stock = mr["stockNumber"].get<int>();
            if (mr.contains("productModel") && mr["productModel"].is_string() && !mr["productModel"].get<std::string>().empty())
                out.mpn = Trim(mr["productModel"].get<std::string>());
            if (mr.contains("brandNameEn") && mr["brandNameEn"].is_string() && !mr["brandNameEn"].get<std::string>().empty())
                out.manufacturer = Trim(mr["brandNameEn"].get<std::string>());
            if (mr.contains("pdfUrl") && mr["pdfUrl"].is_string() && !mr["pdfUrl"].get<std::string>().empty())
                out.datasheet_url = Trim(mr["pdfUrl"].get<std::string>());
            if (mr.contains("productImages") && mr["productImages"].is_array() && !mr["productImages"].empty() && mr["productImages"][0].is_string())
            {
                const std::string cleanImg = sanitizeTrustedCdnImageUrl(mr["productImages"][0].get<std::string>());
                if (!cleanImg.empty()) out.image_url = cleanImg;
            }
            if (mr.contains("productIntroEn") && mr["productIntroEn"].is_string() && out.specs.empty())
                out.specs = Trim(mr["productIntroEn"].get<std::string>());
            if (mr.contains("isBasic") && mr["isBasic"].is_boolean() && mr["isBasic"].get<bool>())
                out.jlcpcb_class = "Basic";
            if (mr.contains("catalogName") && mr["catalogName"].is_string())
            {
                const std::string cn = Lower(mr["catalogName"].get<std::string>());
                if (cn.find("resistor") != std::string::npos || cn.find("电阻") != std::string::npos) out.category = std::string(lixteen::contracts::kCatResistor);
                else if (cn.find("capacitor") != std::string::npos || cn.find("电容") != std::string::npos) out.category = std::string(lixteen::contracts::kCatCapacitor);
                else if (cn.find("inductor") != std::string::npos || cn.find("ferrite") != std::string::npos || cn.find("电感") != std::string::npos || cn.find("磁珠") != std::string::npos) out.category = std::string(lixteen::contracts::kCatInductor);
                else if (cn.find("mosfet") != std::string::npos || cn.find("diode") != std::string::npos || cn.find("led") != std::string::npos || cn.find("tvs") != std::string::npos || cn.find("transistor") != std::string::npos) out.category = std::string(lixteen::contracts::kCatDiscrete);
                else if (cn.find("power") != std::string::npos || cn.find("regulator") != std::string::npos || cn.find("dc-dc") != std::string::npos || cn.find("ldo") != std::string::npos || cn.find("pmic") != std::string::npos) out.category = std::string(lixteen::contracts::kCatPowerIc);
                else if (cn.find("microcontroller") != std::string::npos || cn.find("mcu") != std::string::npos || cn.find("processor") != std::string::npos || cn.find("fpga") != std::string::npos) out.category = std::string(lixteen::contracts::kCatMcuMpu);
                else if (cn.find("memory") != std::string::npos || cn.find("flash") != std::string::npos || cn.find("eeprom") != std::string::npos || cn.find("dram") != std::string::npos || cn.find("sram") != std::string::npos) out.category = std::string(lixteen::contracts::kCatMemory);
                else if (cn.find("crystal") != std::string::npos || cn.find("oscillator") != std::string::npos || cn.find("clock") != std::string::npos || cn.find("晶振") != std::string::npos) out.category = std::string(lixteen::contracts::kCatCrystalClock);
                else if (cn.find("switch") != std::string::npos || cn.find("relay") != std::string::npos || cn.find("按键") != std::string::npos || cn.find("开关") != std::string::npos) out.category = std::string(lixteen::contracts::kCatSwitchRelay);
                else if (cn.find("sensor") != std::string::npos || cn.find("detector") != std::string::npos || cn.find("传感") != std::string::npos) out.category = std::string(lixteen::contracts::kCatSensor);
                else if (cn.find("opto") != std::string::npos || cn.find("isolator") != std::string::npos || cn.find("光耦") != std::string::npos) out.category = std::string(lixteen::contracts::kCatOptoIsolator);
                else if (cn.find("antenna") != std::string::npos || cn.find("rf") != std::string::npos || cn.find("天线") != std::string::npos) out.category = std::string(lixteen::contracts::kCatRfAntenna);
                else if (cn.find("motor") != std::string::npos || cn.find("buzzer") != std::string::npos || cn.find("audio") != std::string::npos) out.category = std::string(lixteen::contracts::kCatMotorAudio);
                else if (cn.find("connector") != std::string::npos || cn.find("usb") != std::string::npos || cn.find("header") != std::string::npos || cn.find("fpc") != std::string::npos) out.category = std::string(lixteen::contracts::kCatConnectorMech);
            }
            if (mr.contains("productPriceList") && mr["productPriceList"].is_array() && !mr["productPriceList"].empty())
            {
                nlohmann::json tiers = nlohmann::json::array();
                for (const auto& pt : mr["productPriceList"])
                {
                    if (!pt.is_object()) continue;
                    const int qty = JsonInt(pt, "ladder", 1);
                    double price = 0.0;
                    if (pt.contains("cnyPrice") && pt["cnyPrice"].is_number()) price = pt["cnyPrice"].get<double>();
                    else if (pt.contains("currencyPrice") && pt["currencyPrice"].is_number()) price = pt["currencyPrice"].get<double>();
                    else if (pt.contains("usdPrice") && pt["usdPrice"].is_number()) price = pt["usdPrice"].get<double>() * 7.25;
                    if (price > 0.0)
                    {
                        if (out.lcsc_price_cny <= 0.0) out.lcsc_price_cny = price;
                        tiers.push_back({{"qty", qty}, {"price", std::round(price * 10000.0) / 10000.0}});
                    }
                }
                if (!tiers.empty()) out.price_tiers_json = tiers.dump();
            }
            if (mr.contains("paramVOList") && mr["paramVOList"].is_array())
            {
                std::ostringstream sp;
                for (const auto& pv : mr["paramVOList"])
                {
                    if (!pv.is_object()) continue;
                    std::string k = Trim(JsonStr(pv, "paramNameEn"));
                    if (k.empty()) k = Trim(JsonStr(pv, "paramName"));
                    std::string v = Trim(JsonStr(pv, "paramValueEn"));
                    if (v.empty()) v = Trim(JsonStr(pv, "paramValue"));
                    if (!k.empty() && !v.empty())
                    {
                        if (!sp.str().empty()) sp << " ";
                        sp << v;
                        parsedMarketParams[k] = v;
                    }
                }
                if (!sp.str().empty() && out.specs.empty()) out.specs = sp.str();
                if (!parsedMarketParams.empty()) out.params_json = parsedMarketParams.dump();
            }
        }
    }

    if (out.category.empty())
    {
        out.category = NormalizePartCategory({}, out.raw_symbol_name, out.value + " " + out.specs);
    }

    // Extract canonical electrical value (e.g. "100nF" instead of MPN "FCC0603B104K500CT") for passives & crystals!
    {
        const std::string canonicalVal = ExtractCanonicalElectricalValue(
            out.category, parsedMarketParams, out.specs, out.title, out.raw_symbol_name, out.value, out.mpn);
        if (!canonicalVal.empty())
        {
            out.value = canonicalVal;
        }
    }

    // 3. Convert EasyEDA Footprint + DFM Sanitize + Standardize Naming + 3D Calibration
    std::string rawModText;
    EasyEda3dTransform m3dTx;
    if (r.contains("packageDetail") && r["packageDetail"].is_object() &&
        r["packageDetail"].contains("dataStr") && r["packageDetail"]["dataStr"].is_object())
    {
        ConvertEasyEdaFootprintDataStr(r["packageDetail"]["dataStr"],
                                       out.raw_footprint_name.empty() ? out.mpn : out.raw_footprint_name,
                                       rawModText, m3dTx);
        out.model_3d_uuid = m3dTx.uuid;
    }

    if (!rawModText.empty())
    {
        // Preliminary DFM geometry audit so naming standardizer receives exact pad count, pitch, body WxH, EP!
        const auto probeAudit = SanitizeKicadModAndAuditDfm(rawModText);
        out.standardized_fp = NormalizeFootprintNameToLixteenStandard(
            !opts.override_fp_name.empty() ? opts.override_fp_name : out.raw_footprint_name,
            out.category,
            probeAudit.pad_count,
            probeAudit.pitch_mm,
            probeAudit.body_w_mm,
            probeAudit.body_h_mm,
            probeAudit.ep_w_mm,
            probeAudit.ep_h_mm,
            (probeAudit.has_tht && !probeAudit.has_smd) ? "THT" : "SMD");

        if (!opts.override_fp_name.empty())
        {
            out.standardized_fp.fp_name      = opts.override_fp_name;
            out.standardized_fp.base_fp_name = StripFootprintDensitySuffix(opts.override_fp_name);
            out.standardized_fp.full_fpid    = out.standardized_fp.lib_nick + ":" + out.standardized_fp.fp_name;
        }

        FootprintGeometryHint gh;
        gh.mount_type = (probeAudit.has_tht && !probeAudit.has_smd) ? "THT" : "SMD";
        gh.pin_count  = probeAudit.pad_count;
        gh.pitch_mm   = probeAudit.pitch_mm;
        gh.body_w_mm  = probeAudit.body_w_mm;
        gh.body_h_mm  = probeAudit.body_h_mm;
        gh.has_ep     = probeAudit.has_ep;
        gh.ep_w_mm    = probeAudit.ep_w_mm;
        gh.ep_h_mm    = probeAudit.ep_h_mm;
        out.geom_fingerprint = ComputeFootprintGeometryFingerprint(gh);

        // Extract exact 3D height & calibrate offset/rotation from SVGNODE + OBJ mesh bounds
        const ObjBoundsMm objBounds = ComputeEasyEdaObjBoundsMm(easyeda_3d_obj);
        if (objBounds.valid)
        {
            const double h = objBounds.max_z - objBounds.min_z;
            if (h > 0.02 && h < 200.0) out.model_height_mm = std::round(h * 100.0) / 100.0;
        }

        double calOffX = m3dTx.has_origin ? m3dTx.origin_x_mm : 0.0;
        double calOffY = m3dTx.has_origin ? m3dTx.origin_y_mm : 0.0;
        double calOffZ = m3dTx.z_offset_mm;
        if (!m3dTx.has_origin && objBounds.valid)
        {
            const double meshCx = (objBounds.min_x + objBounds.max_x) * 0.5;
            const double meshCy = (objBounds.min_y + objBounds.max_y) * 0.5;
            if (std::hypot(meshCx - m3dTx.pad_cx_mm, meshCy - m3dTx.pad_cy_mm) > 0.25)
            {
                calOffX = m3dTx.pad_cx_mm - meshCx;
                calOffY = m3dTx.pad_cy_mm - meshCy;
            }
        }
        if (std::abs(calOffZ) < 0.01 && objBounds.valid &&
            (objBounds.min_z < -0.15 || objBounds.min_z > 0.15))
        {
            calOffZ = -objBounds.min_z;
        }
        out.model_offset_x_mm = std::round(calOffX * 1000.0) / 1000.0;
        out.model_offset_y_mm = std::round(calOffY * 1000.0) / 1000.0;
        out.model_offset_z_mm = std::round(calOffZ * 1000.0) / 1000.0;
        out.model_rot_x_deg   = m3dTx.rot_x_deg;
        out.model_rot_y_deg   = m3dTx.rot_y_deg;
        out.model_rot_z_deg   = m3dTx.rot_z_deg;

        // Official STEP AP214 preferred; companion 1:1 VRML2 generated from OBJ when provided
        if (!easyeda_3d_step.empty() && easyeda_3d_step.find("ISO-10303-21") != std::string_view::npos)
        {
            out.model_3d_step_text.assign(easyeda_3d_step.data(), easyeda_3d_step.size());
        }
        if (!easyeda_3d_obj.empty())
        {
            out.model_3d_wrl_text = ConvertEasyEdaObjToVrml2(easyeda_3d_obj, 0.0, 0.0, 0.0);
        }
        const bool hasStep = !out.model_3d_step_text.empty();
        const bool hasWrl  = !out.model_3d_wrl_text.empty();
        out.has_real_3d_model = hasStep || hasWrl;

        const std::string target3dExt = hasStep ? ".step" : ".wrl";
        const std::string target3dUri =
            "${KICAD10_3DMODEL_DIR}/LX_3D_User.3dshapes/" + out.standardized_fp.base_fp_name + target3dExt;
        FootprintDfmSanitizeOptions sopts;
        sopts.target_silk_width_mm      = 0.10;
        sopts.courtyard_excess_mm       = (out.standardized_fp.density_tier == "HD") ? 0.10 : 0.25;
        sopts.rewrite_footprint_name    = true;
        sopts.enforce_fine_silkscreen   = true;
        sopts.ensure_courtyard          = true;
        sopts.ensure_pin1_marker        = true;
        sopts.bind_3d_model_if_provided = out.has_real_3d_model;
        sopts.model_offset_x_mm         = out.model_offset_x_mm;
        sopts.model_offset_y_mm         = out.model_offset_y_mm;
        sopts.model_offset_z_mm         = out.model_offset_z_mm;
        sopts.model_rot_x_deg           = out.model_rot_x_deg;
        sopts.model_rot_y_deg           = out.model_rot_y_deg;
        sopts.model_rot_z_deg           = out.model_rot_z_deg;

        out.dfm_audit      = SanitizeKicadModAndAuditDfm(rawModText, out.standardized_fp.fp_name,
                                                         out.has_real_3d_model ? target3dUri : std::string_view{}, sopts);
        out.kicad_mod_text = out.dfm_audit.sanitized_mod_text;
    }
    else
    {
        out.standardized_fp = NormalizeFootprintNameToLixteenStandard(out.raw_footprint_name, out.category);
    }

    // 4. Tiered Deduplication & Reuse Check against PartsDatabase:
    //    - Standard small passive chip packages (0201~1206 / CP_Elec / CP_Tant / LED_0402~0805) reuse Lixteen's unified standard footprints.
    //    - ALL ICs, connectors, modules, MOSFETs/BJTs, power inductors, crystals, switches & special parts preserve
    //      the exact 1:1 EasyEDA/LCSC official footprint file (never substituted with a generic local footprint!).
    const bool allowFpReuse = opts.reuse_existing_footprint &&
                              (!opts.reuse_only_standard_small_fp ||
                               IsStandardSmallPassiveFootprint(out.category, out.standardized_fp));
    if (existing_db)
    {
        if (allowFpReuse)
        {
            auto existingFp = existing_db->FindFootprintCopy(out.standardized_fp.full_fpid);
            if (!existingFp) existingFp = existing_db->FindFootprintCopy(out.standardized_fp.fp_name);
            if (!existingFp && !out.geom_fingerprint.empty())
            {
                existingFp = existing_db->FindFootprintByGeometryFingerprintCopy(out.geom_fingerprint);
            }
            if (existingFp)
            {
                out.footprint_exists_in_db = true;
                out.existing_fp_id         = existingFp->kicad_fpid.empty() ? existingFp->footprint_id : existingFp->kicad_fpid;
            }
        }
        else if (opts.override_fp_name.empty() && !out.standardized_fp.fp_name.empty() && !out.lcsc_part.empty())
        {
            // When importing a 1:1 EasyEDA original IC/connector footprint whose generic name collides with a built-in
            // footprint (e.g. SOT-23-6 / SOIC-8), suffix with _<LCSC> so it stays 1:1 exact without hijacking the builtin!
            const auto existingBuiltin = existing_db->FindFootprintCopy(out.standardized_fp.fp_name);
            if (existingBuiltin && existingBuiltin->source_kind == "builtin")
            {
                const std::string disambig = out.standardized_fp.fp_name + "_" + out.lcsc_part;
                out.standardized_fp.fp_name      = disambig;
                out.standardized_fp.base_fp_name = StripFootprintDensitySuffix(disambig);
                out.standardized_fp.full_fpid    = std::string(kLxFpUser) + ":" + disambig;
                if (!out.kicad_mod_text.empty())
                {
                    const std::string target3dExt = !out.model_3d_step_text.empty() ? ".step" : ".wrl";
                    const std::string target3dUri =
                        "${KICAD10_3DMODEL_DIR}/LX_3D_User.3dshapes/" + out.standardized_fp.base_fp_name + target3dExt;
                    FootprintDfmSanitizeOptions sopts;
                    sopts.target_silk_width_mm      = 0.10;
                    sopts.courtyard_excess_mm       = (out.standardized_fp.density_tier == "HD") ? 0.10 : 0.25;
                    sopts.rewrite_footprint_name    = true;
                    sopts.enforce_fine_silkscreen   = true;
                    sopts.ensure_courtyard          = true;
                    sopts.ensure_pin1_marker        = true;
                    sopts.bind_3d_model_if_provided = out.has_real_3d_model;
                    sopts.model_offset_x_mm         = out.model_offset_x_mm;
                    sopts.model_offset_y_mm         = out.model_offset_y_mm;
                    sopts.model_offset_z_mm         = out.model_offset_z_mm;
                    sopts.model_rot_x_deg           = out.model_rot_x_deg;
                    sopts.model_rot_y_deg           = out.model_rot_y_deg;
                    sopts.model_rot_z_deg           = out.model_rot_z_deg;
                    out.dfm_audit      = SanitizeKicadModAndAuditDfm(rawModText, out.standardized_fp.fp_name,
                                                                     out.has_real_3d_model ? target3dUri : std::string_view{}, sopts);
                    out.kicad_mod_text = out.dfm_audit.sanitized_mod_text;
                }
            }
        }
        if (const auto existingPart = existing_db->FindPartByLcscOrMpnCopy(out.lcsc_part, out.mpn))
        {
            out.part_exists_in_db = true;
            out.existing_part_id  = existingPart->part_id;
        }
    }
    out.used_original_lcsc_footprint = (!out.kicad_mod_text.empty() && !out.footprint_exists_in_db);

    // 5. Symbol Conversion Policy:
    //    - Passives / verified 2-pin discretes / 2&4-pin crystals / tactile switches -> Reuse Lixteen clean built-in symbol!
    //    - ALL ICs, connectors, modules, MOSFETs/BJTs, special parts -> 1:1 Direct conversion of EasyEDA official symbol
    //      (preserving all original graphics, pin positions & multi-unit subparts!).
    std::vector<TabularPinRow> symPins = ExtractEasyEdaSymbolPins(symDataStr);

    std::string canonSymLib;
    std::string canonSymName;
    const bool hasMultiSubparts =
        r.contains("subparts") && r["subparts"].is_array() && r["subparts"].size() >= 2;
    if (opts.override_sym_name.empty() && !hasMultiSubparts &&
        ResolveCanonicalStandardSymbolForLcsc(out, symPins, canonSymLib, canonSymName))
    {
        out.reuse_builtin_symbol     = true;
        out.target_sym_lib_nick      = canonSymLib;
        out.standardized_symbol_name = canonSymName;
        out.reused_symbol_lib_id     = canonSymLib + ":" + canonSymName;
        out.symbol_pin_count         = static_cast<int>(symPins.size());
        out.symbol_unit_count        = 1;

        // Synthesize standard entry in-memory solely for LRC verification (commit binds canonical builtin symbol directly!)
        agent::SynthSymbolSpec builtinSp;
        if (agent::TryBuildBuiltinSymbolSpec(canonSymName, builtinSp))
        {
            builtinSp.default_value = out.value;
            out.kicad_sym_entry     = agent::SynthesizeKiCadSymbolEntry(builtinSp);
            if (out.symbol_pin_count <= 0) out.symbol_pin_count = static_cast<int>(builtinSp.pins.size());
        }
    }
    else
    {
        out.target_sym_lib_nick      = kLxSymUser;
        out.standardized_symbol_name = lixteen::util::SanitizeSafeFileStem(
            !opts.override_sym_name.empty()
                ? opts.override_sym_name
                : NormalizeSymbolNameToLixteenStandard(
                      out.raw_symbol_name, out.category, out.mpn, out.standardized_fp.fp_name),
            "LX_Component");

        const std::string refPfx = (out.category == lixteen::contracts::kCatResistor) ? "R" :
                                   (out.category == lixteen::contracts::kCatCapacitor) ? "C" :
                                   (out.category == lixteen::contracts::kCatInductor) ? "L" :
                                   (out.category == lixteen::contracts::kCatDiscrete) ? "D" :
                                   (out.category == lixteen::contracts::kCatConnectorMech) ? "J" :
                                   (out.category == lixteen::contracts::kCatCrystalClock) ? "Y" :
                                   (out.category == lixteen::contracts::kCatSwitchRelay) ? "SW" : "U";
        const std::string symFpFpid = (out.footprint_exists_in_db && allowFpReuse)
                                          ? out.existing_fp_id
                                          : (std::string(kLxFpUser) + ":" + out.standardized_fp.fp_name);

        // Preferred path: 1:1 Direct conversion of EasyEDA official symbol graphics & multi-unit subparts
        bool convertedOriginalSym = false;
        if (opts.preserve_original_lcsc_symbol)
        {
            int pCnt = 0, uCnt = 1;
            if (ConvertEasyEdaSymbolToKiCadEntry(
                    r, out.standardized_symbol_name, refPfx, out.value, symFpFpid, out,
                    out.kicad_sym_entry, pCnt, uCnt))
            {
                convertedOriginalSym        = true;
                out.used_original_lcsc_symbol = true;
                out.symbol_pin_count        = pCnt;
                out.symbol_unit_count       = uCnt;
            }
        }

        // Fallback path if user explicitly disabled original symbol preservation or EasyEDA symbol had no graphics
        if (!convertedOriginalSym && !symPins.empty())
        {
            SymbolTableSpec symSpec;
            symSpec.symbol_name      = out.standardized_symbol_name;
            symSpec.reference_prefix = refPfx;
            symSpec.default_value    = out.value;
            symSpec.footprint_fpid   = symFpFpid;
            symSpec.mpn              = out.mpn;
            symSpec.lcsc_part        = out.lcsc_part;
            symSpec.manufacturer     = out.manufacturer;
            symSpec.datasheet_url    = out.datasheet_url;
            symSpec.description      = out.title;
            symSpec.specs            = out.specs;
            symSpec.category         = out.category;
            symSpec.arrangement      = (symPins.size() > 8)
                                           ? PinArrangementStyle::LeftRightOnly
                                           : PinArrangementStyle::PowerTopGndBottom;
            symSpec.auto_partition_units = (symPins.size() >= 65);
            symSpec.pins             = opts.topology_arrange_symbol
                                           ? AutoGroupAndArrangePins(symPins, symSpec.arrangement, false)
                                           : symPins;
            const auto synSpec       = BuildSynthSymbolSpecFromTable(symSpec, nullptr);
            out.kicad_sym_entry      = agent::SynthesizeKiCadSymbolEntry(synSpec);
            out.symbol_pin_count     = static_cast<int>(symPins.size());
            out.symbol_unit_count    = symSpec.auto_partition_units ? 2 : 1;
        }
    }

    // Format unified display title matching Lixteen built-in library conventions
    out.title = BuildUnifiedLcscPartTitle(out);

    out.ok = !out.mpn.empty() || !out.kicad_mod_text.empty() || !out.kicad_sym_entry.empty();
    return out;
}

LcscFetchedComponent FetchLcscComponentFull(
    std::string_view         lcsc_input,
    const PartsDatabase*     existing_db,
    const LcscImportOptions& opts)
{
    LcscFetchedComponent out;
    const std::string code = ExtractLcscCodeFromInput(lcsc_input);
    if (code.empty())
    {
        out.error = "未能识别有效的立创商城编号（例如 C2040、C25804 或含编号的立创商品链接）";
        return out;
    }

    const std::string eeUrl = opts.easyeda_api_base + "/api/products/" + code + "/components?version=6.4.19.5";
    const auto eeResp = HttpGetWinHttp(eeUrl, opts.timeout_ms);
    if (!eeResp.ok || eeResp.body.empty())
    {
        out.error = "获取立创/EasyEDA 元件库数据失败 (" + code + "): " + eeResp.error;
        return out;
    }

    // Best-effort LCSC market data (live stock + price tiers + datasheet + HD photo)
    std::string marketJson;
    {
        const std::string mkUrl = opts.lcsc_api_base + "/ftps/wm/product/detail?productCode=" + code;
        const auto mkResp = HttpGetWinHttp(mkUrl, std::min(opts.timeout_ms, 8000));
        if (mkResp.ok && !mkResp.body.empty()) marketJson = mkResp.body;
    }

    // Preliminary parse to extract 3D model UUID & photo URL
    auto prelim = ParseEasyEdaComponentPayloads(code, eeResp.body, marketJson, {}, existing_db, opts);

    std::string stepText;
    std::string objText;
    const bool valid3dUuid = prelim.model_3d_uuid.size() >= 8 && prelim.model_3d_uuid.size() <= 64 &&
                             std::all_of(prelim.model_3d_uuid.begin(), prelim.model_3d_uuid.end(), [](unsigned char c) {
                                 return std::isxdigit(c) != 0 || c == '-' || c == '_';
                             });
    if (opts.download_3d && valid3dUuid)
    {
        // 1. Official CAD STEP AP214 first (1:1 mm accuracy, preferred for MCAD & KiCad 3D Viewer)
        const std::string stepUrl =
            opts.easyeda_3d_base + "/qAxj6KHrDKw4blvCG8QJPs7Y/" + prelim.model_3d_uuid;
        const auto stepResp =
            HttpGetWinHttp(stepUrl, std::max(opts.timeout_ms, 20000), 24ULL * 1024ULL * 1024ULL);
        if (stepResp.ok && stepResp.body.find("ISO-10303-21") != std::string::npos)
        {
            stepText = stepResp.body;
        }

        // 2. Also fetch lightweight OBJ mesh for exact height extraction, centroid calibration & VRML2 fallback
        const std::string m3dUrl = opts.easyeda_3d_base + "/3dmodel/" + prelim.model_3d_uuid;
        const auto m3dResp = HttpGetWinHttp(m3dUrl, opts.timeout_ms, 8ULL * 1024ULL * 1024ULL);
        if (m3dResp.ok && m3dResp.body.find("v ") != std::string::npos)
        {
            objText = m3dResp.body;
        }
    }

    out = ParseEasyEdaComponentPayloads(code, eeResp.body, marketJson, objText, existing_db, opts, stepText);

    if (opts.download_photo && !out.image_url.empty())
    {
        const auto imgResp = HttpGetWinHttp(out.image_url, std::min(opts.timeout_ms, 8000), 4ULL * 1024ULL * 1024ULL);
        if (imgResp.ok && imgResp.body.size() > 128)
        {
            out.image_bytes = imgResp.body;
            if (Lower(imgResp.content_type).find("png") != std::string::npos ||
                Lower(out.image_url).find(".png") != std::string::npos)
            {
                out.image_ext = ".png";
            }
            else
            {
                out.image_ext = ".jpg";
            }
        }
    }

    return out;
}

std::vector<LcscSearchItem> ParseLcscCatalogSearchPayload(
    std::string_view json_body,
    std::string_view query_hint)
{
    std::vector<LcscSearchItem> results;
    const auto doc = nlohmann::json::parse(json_body, nullptr, false);
    if (!doc.is_object()) return results;

    std::set<std::string> seenCodes;
    auto pushUnique = [&](LcscSearchItem&& item)
    {
        item.lcsc_part = Upper(Trim(item.lcsc_part));
        if (item.lcsc_part.empty() || item.lcsc_part[0] != 'C') return;
        if (!seenCodes.insert(item.lcsc_part).second) return;
        if (item.mpn.empty()) item.mpn = item.lcsc_part;
        if (item.title.empty()) item.title = item.mpn;
        results.push_back(std::move(item));
    };

    // Schema 1: Official JLCPCB / LCSC SMT Catalog (`data.componentPageInfo.list`)
    if (doc.contains("data") && doc["data"].is_object() &&
        doc["data"].contains("componentPageInfo") && doc["data"]["componentPageInfo"].is_object() &&
        doc["data"]["componentPageInfo"].contains("list") && doc["data"]["componentPageInfo"]["list"].is_array())
    {
        for (const auto& el : doc["data"]["componentPageInfo"]["list"])
        {
            if (!el.is_object()) continue;
            LcscSearchItem item;
            item.lcsc_part    = JsonStr(el, "componentCode");
            item.mpn          = Trim(JsonStr(el, "componentModelEn", JsonStr(el, "componentModel")));
            item.manufacturer = Trim(JsonStr(el, "componentBrandEn", JsonStr(el, "componentBrand")));
            item.package_raw  = Trim(JsonStr(el, "componentSpecificationEn", JsonStr(el, "componentSpecification")));
            item.category     = Trim(JsonStr(el, "componentTypeEn", JsonStr(el, "componentType")));
            item.title        = Trim(JsonStr(el, "describe", JsonStr(el, "erpComponentName", item.mpn)));
            item.stock        = JsonInt(el, "stockCount", -1);
            const std::string libType = Lower(Trim(JsonStr(el, "componentLibraryType")));
            const bool isBasic = (libType == "base" || libType == "basic" || JsonBool(el, "preferredComponentFlag", false));
            item.jlcpcb_class  = isBasic ? "Basic" : "Extended";
            item.datasheet_url = Trim(JsonStr(el, "dataManualUrl"));
            item.image_url     = Trim(JsonStr(el, "minImage", JsonStr(el, "componentImageUrl")));
            if (el.contains("componentPrices") && el["componentPrices"].is_array() && !el["componentPrices"].empty())
            {
                const auto& p0 = el["componentPrices"][0];
                if (p0.is_object())
                {
                    const double usd = JsonDoubleOrStr(p0, "productPrice", 0.0);
                    if (usd > 0.0) item.unit_price_cny = std::round(usd * 7.25 * 10000.0) / 10000.0;
                }
            }
            pushUnique(std::move(item));
            if (results.size() >= 30) break;
        }
    }
    // Schema 2: Open-source jlcsearch.tscircuit.com (`components[]`)
    else if (doc.contains("components") && doc["components"].is_array())
    {
        for (const auto& el : doc["components"])
        {
            if (!el.is_object()) continue;
            LcscSearchItem item;
            if (el.contains("lcsc") && el["lcsc"].is_number_integer())
            {
                item.lcsc_part = "C" + std::to_string(el["lcsc"].get<long long>());
            }
            else if (el.contains("lcsc") && el["lcsc"].is_string())
            {
                std::string raw = Upper(Trim(el["lcsc"].get<std::string>()));
                if (!raw.empty() && raw[0] != 'C') raw = "C" + raw;
                item.lcsc_part = std::move(raw);
            }
            item.mpn          = Trim(JsonStr(el, "mfr"));
            item.package_raw  = Trim(JsonStr(el, "package"));
            item.title        = Trim(JsonStr(el, "description", item.mpn));
            item.category     = Trim(JsonStr(el, "category"));
            item.stock        = JsonInt(el, "stock", -1);
            const bool isBasic = JsonBool(el, "is_basic", false) || JsonBool(el, "is_preferred", false);
            item.jlcpcb_class  = isBasic ? "Basic" : "Extended";
            if (el.contains("price"))
            {
                double usd = 0.0;
                if (el["price"].is_number()) usd = el["price"].get<double>();
                else if (el["price"].is_string()) usd = ParseFirstPriceFromTierString(el["price"].get<std::string>());
                if (usd > 0.0) item.unit_price_cny = std::round(usd * 7.25 * 10000.0) / 10000.0;
            }
            pushUnique(std::move(item));
            if (results.size() >= 30) break;
        }
    }
    // Schema 3: Legacy EasyEDA / LCSC productList (`result.productList` or `result[]`)
    else
    {
        const nlohmann::json* arr = nullptr;
        if (doc.contains("result") && doc["result"].is_object() &&
            doc["result"].contains("productList") && doc["result"]["productList"].is_array())
        {
            arr = &doc["result"]["productList"];
        }
        else if (doc.contains("result") && doc["result"].is_array())
        {
            arr = &doc["result"];
        }
        if (arr)
        {
            for (const auto& el : *arr)
            {
                if (!el.is_object()) continue;
                LcscSearchItem item;
                std::string code = JsonStr(el, "productCode");
                if (code.empty()) code = JsonStr(el, "number");
                item.lcsc_part    = Upper(Trim(code));
                item.mpn          = Trim(JsonStr(el, "productModel", JsonStr(el, "mpn")));
                item.manufacturer = Trim(JsonStr(el, "brandNameEn", JsonStr(el, "manufacturer")));
                item.package_raw  = Trim(JsonStr(el, "encapStandard", JsonStr(el, "package")));
                item.title        = Trim(JsonStr(el, "productIntroEn", JsonStr(el, "title", item.mpn)));
                item.stock        = JsonInt(el, "stockNumber", -1);
                item.jlcpcb_class = JsonBool(el, "isBasic", false) ? "Basic" : "Extended";
                item.datasheet_url = Trim(JsonStr(el, "pdfUrl"));
                if (el.contains("productPriceList") && el["productPriceList"].is_array() && !el["productPriceList"].empty())
                {
                    const auto& p0 = el["productPriceList"][0];
                    if (p0.is_object())
                    {
                        if (p0.contains("cnyPrice") && p0["cnyPrice"].is_number()) item.unit_price_cny = p0["cnyPrice"].get<double>();
                        else if (p0.contains("usdPrice") && p0["usdPrice"].is_number()) item.unit_price_cny = p0["usdPrice"].get<double>() * 7.25;
                    }
                }
                pushUnique(std::move(item));
                if (results.size() >= 30) break;
            }
        }
    }

    // Rank exact MPN matches, in-stock parts, and Basic parts cleanly to the top
    const std::string qLow   = Lower(Trim(query_hint));
    const std::string qAlnum = NormalizeAlnumLower(qLow);
    if (!qLow.empty() && results.size() > 1)
    {
        auto scoreItem = [&](const LcscSearchItem& it) -> long long
        {
            long long sc = 0;
            const std::string mLow   = Lower(it.mpn);
            const std::string mAlnum = NormalizeAlnumLower(mLow);
            if (mLow == qLow || Lower(it.lcsc_part) == qLow) sc += 100000;
            else if (!qAlnum.empty() && mAlnum == qAlnum)    sc += 50000;
            else if (mLow.rfind(qLow, 0) == 0)               sc += 20000;
            else if (mLow.find(qLow) != std::string::npos)   sc += 10000;
            if (it.stock > 0)                                sc += 5000;
            if (it.jlcpcb_class == "Basic")                  sc += 1000;
            if (it.stock > 0)                                sc += std::min<long long>(it.stock, 999);
            return sc;
        };
        std::stable_sort(results.begin(), results.end(), [&](const LcscSearchItem& a, const LcscSearchItem& b) {
            return scoreItem(a) > scoreItem(b);
        });
    }

    return results;
}

std::vector<LcscSearchItem> SearchLcscCatalog(
    std::string_view         query,
    std::string*             out_err,
    const LcscImportOptions& opts)
{
    std::vector<LcscSearchItem> results;
    const std::string q = Trim(query);
    if (q.empty()) return results;

    // 1. If user entered an exact LCSC code (or LCSC URL), fetch rich product detail directly
    const std::string directCode = ExtractLcscCodeFromInput(q);
    if (!directCode.empty())
    {
        const std::string mkUrl = opts.lcsc_api_base + "/ftps/wm/product/detail?productCode=" + directCode;
        const auto mkResp = HttpGetWinHttp(mkUrl, std::min(opts.timeout_ms, 10000));
        if (mkResp.ok && !mkResp.body.empty())
        {
            const auto doc = nlohmann::json::parse(mkResp.body, nullptr, false);
            const auto& mr = (doc.is_object() && doc.contains("result") && doc["result"].is_object()) ? doc["result"] : doc;
            if (mr.is_object())
            {
                LcscSearchItem it;
                it.lcsc_part     = directCode;
                it.mpn           = Trim(JsonStr(mr, "productModel", directCode));
                it.manufacturer  = Trim(JsonStr(mr, "brandNameEn"));
                it.package_raw   = Trim(JsonStr(mr, "encapStandard"));
                it.title         = Trim(JsonStr(mr, "productIntroEn", it.mpn));
                it.stock         = JsonInt(mr, "stockNumber", -1);
                it.jlcpcb_class  = JsonBool(mr, "isBasic", false) ? "Basic" : "Extended";
                it.datasheet_url = Trim(JsonStr(mr, "pdfUrl"));
                if (mr.contains("productImages") && mr["productImages"].is_array() &&
                    !mr["productImages"].empty() && mr["productImages"][0].is_string())
                {
                    it.image_url = Trim(mr["productImages"][0].get<std::string>());
                }
                if (mr.contains("productPriceList") && mr["productPriceList"].is_array() && !mr["productPriceList"].empty())
                {
                    const auto& p0 = mr["productPriceList"][0];
                    if (p0.is_object())
                    {
                        if (p0.contains("cnyPrice") && p0["cnyPrice"].is_number()) it.unit_price_cny = p0["cnyPrice"].get<double>();
                        else if (p0.contains("currencyPrice") && p0["currencyPrice"].is_number()) it.unit_price_cny = p0["currencyPrice"].get<double>();
                        else if (p0.contains("usdPrice") && p0["usdPrice"].is_number()) it.unit_price_cny = p0["usdPrice"].get<double>() * 7.25;
                    }
                }
                results.push_back(std::move(it));
                return results;
            }
        }
    }

    std::string lastErr;

    // 2. Primary: Official JLCPCB / LCSC SMT Catalog API (POST JSON, supports full MPN & keyword search)
    if (!opts.jlcpcb_search_url.empty())
    {
        nlohmann::json payload;
        payload["keyword"]     = q;
        payload["currentPage"] = 1;
        payload["pageSize"]    = 30;
        const auto resp = HttpPostJsonWinHttp(
            opts.jlcpcb_search_url,
            payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace),
            opts.timeout_ms);
        if (resp.ok && !resp.body.empty())
        {
            results = ParseLcscCatalogSearchPayload(resp.body, q);
            if (!results.empty()) return results;
        }
        else if (!resp.error.empty())
        {
            lastErr = "立创/JLCPCB目录(" + resp.error + ")";
        }
    }

    // 3. Secondary Fallback: Open-source jlcsearch.tscircuit.com JSON index
    if (!opts.jlcsearch_api_base.empty())
    {
        const std::string fbUrl = opts.jlcsearch_api_base + "/components/list.json?search=" + UrlEncodeUtf8(q);
        const auto fbResp = HttpGetWinHttp(fbUrl, std::min(opts.timeout_ms, 10000));
        if (fbResp.ok && !fbResp.body.empty())
        {
            results = ParseLcscCatalogSearchPayload(fbResp.body, q);
            if (!results.empty()) return results;
        }
        else if (!fbResp.error.empty())
        {
            if (!lastErr.empty()) lastErr += "；";
            lastErr += "备用检索镜像(" + fbResp.error + ")";
        }
    }

    if (out_err && !lastErr.empty())
    {
        *out_err = "搜索立创元件库失败: " + lastErr;
    }
    return results;
}

bool FetchLcscMarketQuote(
    std::string_view         lcsc_code,
    int&                     out_stock,
    double&                  out_unit_price_cny,
    std::string&             out_price_tiers_json,
    std::string&             out_datasheet_url,
    std::string&             out_image_url,
    std::string*             out_err,
    const LcscImportOptions& opts)
{
    out_stock = -1;
    out_unit_price_cny = 0.0;
    out_price_tiers_json.clear();
    out_datasheet_url.clear();
    out_image_url.clear();

    const std::string code = ExtractLcscCodeFromInput(lcsc_code);
    if (code.empty())
    {
        if (out_err) *out_err = "无效的立创编号";
        return false;
    }

    const std::string url = opts.lcsc_api_base + "/ftps/wm/product/detail?productCode=" + code;
    const auto resp = HttpGetWinHttp(url, std::min(opts.timeout_ms, 10000));
    if (!resp.ok || resp.body.empty())
    {
        if (out_err) *out_err = "拉取立创行情失败: " + resp.error;
        return false;
    }

    const auto doc = nlohmann::json::parse(resp.body, nullptr, false);
    if (doc.is_object() && doc.contains("result") && doc["result"].is_null())
    {
        if (out_err) *out_err = "立创商城未找到该物料编号: " + code;
        return false;
    }
    const auto& mr = (doc.is_object() && doc.contains("result") && doc["result"].is_object()) ? doc["result"] : doc;
    if (!mr.is_object())
    {
        if (out_err) *out_err = "行情 JSON 无效";
        return false;
    }
    if (mr.contains("stockNumber") && mr["stockNumber"].is_number_integer())
        out_stock = mr["stockNumber"].get<int>();
    if (mr.contains("pdfUrl") && mr["pdfUrl"].is_string())
        out_datasheet_url = Trim(mr["pdfUrl"].get<std::string>());
    if (mr.contains("productImages") && mr["productImages"].is_array() && !mr["productImages"].empty() && mr["productImages"][0].is_string())
        out_image_url = Trim(mr["productImages"][0].get<std::string>());
    if (mr.contains("productPriceList") && mr["productPriceList"].is_array())
    {
        nlohmann::json tiers = nlohmann::json::array();
        for (const auto& pt : mr["productPriceList"])
        {
            if (!pt.is_object()) continue;
            const int qty = JsonInt(pt, "ladder", 1);
            double price = 0.0;
            if (pt.contains("cnyPrice") && pt["cnyPrice"].is_number()) price = pt["cnyPrice"].get<double>();
            else if (pt.contains("currencyPrice") && pt["currencyPrice"].is_number()) price = pt["currencyPrice"].get<double>();
            else if (pt.contains("usdPrice") && pt["usdPrice"].is_number()) price = pt["usdPrice"].get<double>() * 7.25;
            if (price > 0.0)
            {
                if (out_unit_price_cny <= 0.0) out_unit_price_cny = price;
                tiers.push_back({{"qty", qty}, {"price", std::round(price * 10000.0) / 10000.0}});
            }
        }
        if (!tiers.empty()) out_price_tiers_json = tiers.dump();
    }
    return true;
}

LcscCommitResult CommitLcscImportToLibrary(
    const LcscFetchedComponent&  fetched,
    PartsDatabase&               db,
    const std::filesystem::path& user_lib_root,
    const LcscImportOptions&     opts)
{
    LcscCommitResult res;
    if (!fetched.ok)
    {
        res.error = fetched.error.empty() ? "无可入库的立创组件数据" : fetched.error;
        return res;
    }

    std::error_code ec;
    const std::filesystem::path symDir   = user_lib_root / "symbols";
    const std::filesystem::path fpDir    = user_lib_root / "footprints" / (std::string(kLxFpUser) + ".pretty");
    const std::filesystem::path m3dDir   = user_lib_root / "3dmodels" / "LX_3D_User.3dshapes";
    const std::filesystem::path photoDir = user_lib_root / "photos";
    std::filesystem::create_directories(symDir, ec);
    std::filesystem::create_directories(fpDir, ec);
    std::filesystem::create_directories(m3dDir, ec);
    std::filesystem::create_directories(photoDir, ec);

    // 1. Footprint + 3D model:
    //    - Reuse existing standard small passive footprint when matched & allowed.
    //    - For ICs, connectors, modules, and special parts: save the 1:1 EasyEDA/LCSC official footprint directly into LX_FP_User.pretty!
    std::string finalFpid;
    std::string finalFpId;
    const bool allowCommitReuse = opts.reuse_existing_footprint &&
                                  (!opts.reuse_only_standard_small_fp ||
                                   IsStandardSmallPassiveFootprint(fetched.category, fetched.standardized_fp));
    if (fetched.footprint_exists_in_db && allowCommitReuse && !fetched.existing_fp_id.empty())
    {
        finalFpid                     = fetched.existing_fp_id;
        finalFpId                     = fetched.existing_fp_id;
        res.reused_existing_footprint = true;
    }
    else
    {
        std::string rawFpStem = !opts.override_fp_name.empty() ? opts.override_fp_name : fetched.standardized_fp.fp_name;
        // Defensive anti-hijack guard: never overwrite a built-in generic footprint_id in SQLite with an LCSC IC footprint!
        if (opts.override_fp_name.empty() && !fetched.lcsc_part.empty())
        {
            if (const auto* ex = db.FindFootprint(rawFpStem); ex && ex->source_kind == "builtin")
            {
                rawFpStem += "_" + fetched.lcsc_part;
            }
        }
        const std::string fpStem    = lixteen::util::SanitizeSafeFileStem(rawFpStem, "LX_FP_Component");
        const std::string baseStem  = lixteen::util::SanitizeSafeFileStem(StripFootprintDensitySuffix(fpStem), "LX_FP_Component");
        finalFpId = fpStem;
        finalFpid = std::string(kLxFpUser) + ":" + fpStem;

        if (!fetched.model_3d_step_text.empty())
        {
            const std::filesystem::path stepPath = m3dDir / lixteen::util::PathFromUtf8(baseStem + ".step");
            if (lixteen::util::IsPathWithinDir(stepPath, m3dDir) &&
                WriteBinaryFile(stepPath, fetched.model_3d_step_text, &res.error))
            {
                res.saved_3d_path = stepPath;
            }
        }
        if (!fetched.model_3d_wrl_text.empty())
        {
            const std::filesystem::path wrlPath = m3dDir / lixteen::util::PathFromUtf8(baseStem + ".wrl");
            if (lixteen::util::IsPathWithinDir(wrlPath, m3dDir) &&
                WriteBinaryFile(wrlPath, fetched.model_3d_wrl_text, res.saved_3d_path.empty() ? &res.error : nullptr))
            {
                if (res.saved_3d_path.empty()) res.saved_3d_path = wrlPath;
            }
        }

        if (!fetched.kicad_mod_text.empty())
        {
            const std::filesystem::path modPath = fpDir / lixteen::util::PathFromUtf8(fpStem + ".kicad_mod");
            if (!lixteen::util::IsPathWithinDir(modPath, fpDir))
            {
                res.error = "封装文件路径越界";
                return res;
            }
            std::string modText = fetched.kicad_mod_text;
            if (const std::size_t fpHdrPos = modText.find("(footprint \""); fpHdrPos != std::string::npos)
            {
                const std::size_t qStart = fpHdrPos + 12;
                std::size_t qEnd = qStart;
                bool esc = false;
                for (; qEnd < modText.size(); ++qEnd)
                {
                    if (esc) { esc = false; continue; }
                    if (modText[qEnd] == '\\') { esc = true; continue; }
                    if (modText[qEnd] == '"') break;
                }
                const std::string escapedFp = lixteen::util::EscapeSexprString(fpStem);
                if (qEnd < modText.size() && modText.substr(qStart, qEnd - qStart) != escapedFp)
                {
                    modText.replace(qStart, qEnd - qStart, escapedFp);
                }
            }
            if (!WriteBinaryFile(modPath, modText, &res.error)) return res;
            res.saved_mod_path = modPath;

            FootprintRecord fpRec;
            fpRec.footprint_id      = fpStem;
            fpRec.standard_code     = NormalizeBomBasePackage(fpStem, true);
            fpRec.display_name      = fpStem;
            fpRec.package_family    = fetched.standardized_fp.package_family;
            fpRec.mount_type        = (fetched.dfm_audit.has_tht && !fetched.dfm_audit.has_smd) ? "THT" : "SMD";
            fpRec.pin_count         = fetched.dfm_audit.pad_count;
            fpRec.pitch_mm          = fetched.dfm_audit.pitch_mm;
            fpRec.body_w_mm         = fetched.dfm_audit.body_w_mm;
            fpRec.body_h_mm         = fetched.dfm_audit.body_h_mm;
            fpRec.body_z_mm         = fetched.model_height_mm;
            fpRec.ipc_density       = (fetched.standardized_fp.density_tier == "HD") ? "L" : "N";
            fpRec.density_tier      = fetched.standardized_fp.density_tier;
            fpRec.base_footprint_id = baseStem;
            fpRec.silk_width_mm     = 0.10;
            fpRec.geom_fingerprint  = fetched.geom_fingerprint;
            fpRec.kicad_fpid        = finalFpid;
            fpRec.source_kind       = "lcsc";
            fpRec.disk_mod_path     = modPath;
            fpRec.model_3d_path     = res.saved_3d_path;
            fpRec.keywords          = Lower(fpStem + " " + fetched.raw_footprint_name + " " + fetched.lcsc_part);
            fpRec.description       = fetched.raw_footprint_name.empty() ? fpStem : fetched.raw_footprint_name;
            if (!fetched.raw_footprint_name.empty())
            {
                fpRec.aliases_json = nlohmann::json::array({fetched.raw_footprint_name}).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            }
            const auto fpLrc = AuditLibraryItemLrc({}, modText, fpStem, fpRec.package_family, res.saved_3d_path, "lcsc");
            fpRec.verify_status = (fpLrc.error_count > 0) ? "error" : "unverified";
            fpRec.verified_note = fpLrc.summary;
            (void)db.UpsertCustomFootprint(fpRec, nullptr);
        }
    }

    // 2. Product photo cache
    std::string localPhotoStr;
    if (!fetched.image_bytes.empty())
    {
        const std::string safePhotoExt = (fetched.image_ext == ".png" || fetched.image_ext == ".jpg" ||
                                          fetched.image_ext == ".jpeg" || fetched.image_ext == ".webp")
                                             ? fetched.image_ext
                                             : std::string(".jpg");
        const std::string stem = lixteen::util::SanitizeSafeFileStem(
            !fetched.lcsc_part.empty() ? fetched.lcsc_part : fetched.standardized_symbol_name,
            "lcsc_part");
        const std::filesystem::path imgPath = photoDir / lixteen::util::PathFromUtf8(stem + safePhotoExt);
        if (lixteen::util::IsPathWithinDir(imgPath, photoDir) &&
            WriteBinaryFile(imgPath, fetched.image_bytes, nullptr))
        {
            res.saved_photo_path = imgPath;
            localPhotoStr        = PathToUtf8(imgPath);
        }
    }

    // 3. Symbol binding:
    //    - Standard passives / verified discretes / crystals / tactile switches REUSE canonical built-in LX_SYM_* symbols
    //      directly (never polluting LX_SYM_User.kicad_sym with yellow rectangular IC boxes!).
    //    - Complex ICs / custom symbols upsert into LX_SYM_User.kicad_sym cleanly without duplicates.
    const bool useReusedBuiltinSym =
        fetched.reuse_builtin_symbol && !fetched.reused_symbol_lib_id.empty() && opts.override_sym_name.empty();
    const std::string symName = lixteen::util::SanitizeSafeFileStem(
        !opts.override_sym_name.empty() ? opts.override_sym_name : fetched.standardized_symbol_name,
        "LX_Component");
    const std::filesystem::path symLibPath = symDir / (std::string(kLxSymUser) + ".kicad_sym");
    if (!useReusedBuiltinSym && !fetched.kicad_sym_entry.empty())
    {
        std::string existing;
        {
            std::ifstream ifs(symLibPath, std::ios::binary);
            if (ifs.is_open()) existing.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        }
        if (existing.find("(kicad_symbol_lib") == std::string::npos)
        {
            existing = "(kicad_symbol_lib\n\t(version 20251024)\n\t(generator \"lixteen_lcsc_importer\")\n\t(generator_version \"10.0\")\n)\n";
        }
        // Remove any prior top-level `(symbol "<symName>" ...)` block so re-imports cleanly overwrite instead of duplicating!
        const std::string needle = "(symbol \"" + symName + "\"";
        std::size_t pos = existing.find(needle);
        while (pos != std::string::npos)
        {
            int depth = 0;
            bool inQ = false, esc = false;
            std::size_t endPos = pos;
            for (; endPos < existing.size(); ++endPos)
            {
                const char ch = existing[endPos];
                if (inQ) { if (esc) esc = false; else if (ch == '\\') esc = true; else if (ch == '"') inQ = false; continue; }
                if (ch == '"') inQ = true;
                else if (ch == '(') ++depth;
                else if (ch == ')') { --depth; if (depth == 0) { ++endPos; break; } }
            }
            if (endPos > pos)
            {
                while (endPos < existing.size() && (existing[endPos] == '\r' || existing[endPos] == '\n')) ++endPos;
                while (pos > 0 && (existing[pos - 1] == '\t' || existing[pos - 1] == ' ')) --pos;
                existing.erase(pos, endPos - pos);
            }
            else
            {
                break;
            }
            pos = existing.find(needle);
        }

        const std::size_t lastP = existing.rfind(')');
        if (lastP == std::string::npos)
        {
            res.error = "目标符号库格式无效，无法追加符号: " + PathToUtf8(symLibPath);
            return res;
        }
        std::string symEntry = fetched.kicad_sym_entry;
        if (const std::size_t hdrPos = symEntry.find("(symbol \""); hdrPos != std::string::npos)
        {
            const std::size_t qStart = hdrPos + 9;
            std::size_t qEnd = qStart;
            bool esc = false;
            for (; qEnd < symEntry.size(); ++qEnd)
            {
                if (esc) { esc = false; continue; }
                if (symEntry[qEnd] == '\\') { esc = true; continue; }
                if (symEntry[qEnd] == '"') break;
            }
            const std::string escapedSym = lixteen::util::EscapeSexprString(symName);
            if (qEnd < symEntry.size())
            {
                const std::string origSym = symEntry.substr(qStart, qEnd - qStart);
                if (origSym != escapedSym)
                {
                    symEntry.replace(qStart, qEnd - qStart, escapedSym);
                    const std::string subFrom = "(symbol \"" + origSym + "_";
                    const std::string subTo   = "(symbol \"" + escapedSym + "_";
                    std::size_t subPos = hdrPos + 9 + escapedSym.size();
                    while ((subPos = symEntry.find(subFrom, subPos)) != std::string::npos)
                    {
                        symEntry.replace(subPos, subFrom.size(), subTo);
                        subPos += subTo.size();
                    }
                }
            }
        }
        {
            existing.insert(lastP, symEntry + "\n");
            if (WriteBinaryFile(symLibPath, existing, &res.error))
            {
                res.saved_sym_lib_path = symLibPath;

                // Register the new/updated symbol in the Global Symbol Database with proper functional category!
                SymbolRecord symRec;
                symRec.lib_nick             = kLxSymUser;
                symRec.symbol_name          = symName;
                symRec.symbol_id            = symRec.lib_nick + ":" + symName;
                symRec.display_name         = !fetched.mpn.empty() ? fetched.mpn : symName;
                const std::string pCat      = NormalizePartCategory(fetched.category, symName, fetched.value + " " + fetched.specs + " " + fetched.title);
                symRec.category             = (pCat == "resistor" || pCat == "capacitor" || pCat == "inductor") ? "passive"
                                              : (pCat == "connector_mech") ? "connector"
                                              : pCat;
                symRec.archetype            = (pCat == "resistor") ? "resistor"
                                              : (pCat == "capacitor") ? "capacitor"
                                              : (pCat == "inductor") ? "inductor"
                                              : (pCat == "connector_mech") ? "connector" : "ic";
                symRec.reference_prefix     = (pCat == "resistor") ? "R" :
                                              (pCat == "capacitor") ? "C" :
                                              (pCat == "inductor") ? "L" :
                                              (pCat == "discrete") ? "D" :
                                              (pCat == "connector_mech") ? "J" : "U";
                symRec.default_footprint_id = finalFpid;
                symRec.description          = "立创导入标准符号 · " + fetched.lcsc_part + " " + fetched.mpn;
                symRec.keywords             = Lower(symName + " " + fetched.mpn + " " + fetched.lcsc_part + " " + pCat + " lcsc 立创");
                symRec.source_kind          = "lcsc";
                symRec.disk_sym_lib_path    = symLibPath;
                // Count pins & strict KiCad `_<unit>_<style>` units from synthesized entry (never match `_0402`!)
                int pCnt = 0, uCnt = 1;
                std::size_t pp = 0;
                while ((pp = symEntry.find("(pin ", pp)) != std::string::npos) { ++pCnt; pp += 5; }
                std::size_t sp = 9;
                while ((sp = symEntry.find("(symbol \"", sp)) != std::string::npos)
                {
                    const std::size_t ns = sp + 9;
                    const std::size_t ne = symEntry.find('"', ns);
                    if (ne == std::string::npos) break;
                    const std::string_view subNm(symEntry.data() + ns, ne - ns);
                    const std::size_t u2 = subNm.rfind('_');
                    const std::size_t u1 = (u2 != std::string_view::npos && u2 > 0) ? subNm.rfind('_', u2 - 1) : std::string_view::npos;
                    if (u1 != std::string_view::npos && u2 > u1 + 1 && u2 + 1 < subNm.size())
                    {
                        const std::string_view unitStr  = subNm.substr(u1 + 1, u2 - u1 - 1);
                        const std::string_view styleStr = subNm.substr(u2 + 1);
                        auto allDig = [](std::string_view sv) {
                            if (sv.empty() || sv.size() > 2) return false;
                            for (unsigned char c : sv) if (!std::isdigit(c)) return false;
                            return true;
                        };
                        if (allDig(unitStr) && allDig(styleStr))
                        {
                            const int uVal = std::atoi(std::string(unitStr).c_str());
                            const int sVal = std::atoi(std::string(styleStr).c_str());
                            if (uVal >= 1 && uVal <= 64 && sVal >= 0 && sVal <= 2) uCnt = std::max(uCnt, uVal);
                        }
                    }
                    sp = ne + 1;
                }
                symRec.pin_count  = pCnt;
                symRec.unit_count = uCnt;
                const auto symLrc = AuditLibraryItemLrc(symEntry, {}, {}, pCat, {}, "lcsc");
                symRec.verify_status = (symLrc.error_count > 0) ? "error" : "unverified";
                symRec.verified_note = symLrc.summary;
                (void)db.UpsertGlobalSymbol(symRec, nullptr);
            }
        }
    }

    // 4. Upsert PartRecord into SQLite PartsDatabase
    if (fetched.part_exists_in_db && !opts.overwrite_existing_part)
    {
        res.error = "器件库中已存在同料号或同型号器件 (" + fetched.existing_part_id + ")，未启用覆盖更新";
        return res;
    }
    PartRecord pr;
    pr.part_id              = fetched.part_exists_in_db && opts.overwrite_existing_part && !fetched.existing_part_id.empty()
                                  ? fetched.existing_part_id
                                  : ("LCSC_" + (!fetched.lcsc_part.empty() ? fetched.lcsc_part : symName));
    pr.category             = fetched.category;
    pr.title                = !fetched.title.empty() ? fetched.title : (fetched.mpn + " (" + fetched.standardized_fp.base_fp_name + ")");
    pr.symbol_lib_id        = useReusedBuiltinSym ? fetched.reused_symbol_lib_id : (std::string(kLxSymUser) + ":" + symName);
    pr.value                = fetched.value;
    if (fetched.model_height_mm > 0.02) pr.height_mm = fetched.model_height_mm;
    pr.footprint_id         = finalFpId;
    pr.package_code         = NormalizeBomBasePackage(finalFpId, true);
    pr.mpn                  = fetched.mpn;
    pr.manufacturer         = fetched.manufacturer;
    pr.lcsc_part            = fetched.lcsc_part;
    pr.jlcpcb_class         = fetched.jlcpcb_class;
    pr.specs                = fetched.specs;
    pr.datasheet_url        = fetched.datasheet_url;
    pr.keywords             = Lower(pr.mpn + " " + pr.lcsc_part + " " + pr.manufacturer + " " + pr.package_code + " " + fetched.raw_footprint_name + " lcsc 立创");
    pr.is_user_custom       = true;
    pr.sync_source          = "lcsc";
    pr.params_json          = fetched.params_json;
    pr.lcsc_stock           = fetched.lcsc_stock;
    pr.lcsc_price_cny       = fetched.lcsc_price_cny;
    pr.price_tiers_json     = fetched.price_tiers_json;
    pr.image_url            = fetched.image_url;
    pr.image_local_path     = localPhotoStr;
    pr.purchase_url         = !opts.extra_purchase_url.empty() ? opts.extra_purchase_url : fetched.purchase_url;
    if (!opts.extra_purchase_url.empty() && !fetched.purchase_url.empty())
    {
        pr.purchase_links_json = nlohmann::json::array({
            {{"vendor", "立创商城"}, {"url", fetched.purchase_url}},
            {{"vendor", "拓展采购"}, {"url", opts.extra_purchase_url}},
        }).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    // Mandatory deterministic LRC gate on EVERY newly imported LCSC component (never blindly "verified"!)
    {
        const auto partLrc = AuditLibraryItemLrc(
            fetched.kicad_sym_entry,
            fetched.kicad_mod_text,
            finalFpId,
            pr.category,
            res.saved_3d_path,
            "lcsc");
        const bool missingFp = pr.footprint_id.empty();
        pr.verify_status = (partLrc.error_count > 0 || missingFp) ? "error" : "unverified";
        pr.verified_note = missingFp ? "缺少 PCB 封装，请先绑定封装并完成 LRC 核查" : partLrc.summary;
    }

    if (!db.UpsertCustomPart(pr, &res.error))
    {
        return res;
    }

    res.ok             = true;
    res.part_id        = pr.part_id;
    res.symbol_lib_id  = pr.symbol_lib_id;
    res.footprint_fpid = finalFpid;
    return res;
}

}  // namespace lixteen::library
