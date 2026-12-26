#include "lixteen/workspace/git_server_manager.h"

#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/util/win_utf8.h"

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

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <crt_externs.h>
#include <mach-o/dyld.h>
#else
extern char** environ;
#endif
#endif

namespace lixteen::workspace
{
namespace
{

using json = nlohmann::json;
using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;
#ifdef _WIN32
using lixteen::util::Utf8ToWide;
using lixteen::util::WideToUtf8;
#endif

#ifdef _WIN32
constexpr wchar_t kDefaultServerCredPrefix[] = L"LixteenEDA/V2/ServerCred/";
#endif

struct RuntimePolicyState
{
    std::mutex             mu;
    std::filesystem::path  config_path_override;
    TrustedSourcesConfig   snapshot;
    bool                   snapshot_initialized = false;
    std::wstring           cred_prefix_override;
};

RuntimePolicyState& PolicyState()
{
    static RuntimePolicyState state;
    return state;
}

std::string SafeJsonStr(const json& obj, const char* key, std::string def = {})
{
    if (!obj.is_object() || !key)
    {
        return def;
    }
    const auto it = obj.find(key);
    if (it != obj.end() && it->is_string())
    {
        return it->get<std::string>();
    }
    return def;
}

bool SafeJsonBool(const json& obj, const char* key, bool def)
{
    if (!obj.is_object() || !key)
    {
        return def;
    }
    const auto it = obj.find(key);
    if (it != obj.end() && it->is_boolean())
    {
        return it->get<bool>();
    }
    return def;
}

std::string CurrentUtcIsoString()
{
    const auto       now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm          tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &tt);
#else
    gmtime_r(&tt, &tmUtc);
#endif
    char buf[32] = {};
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmUtc) == 0)
    {
        return {};
    }
    return std::string(buf);
}

std::string SanitizeSlug(std::string_view input, std::size_t max_len = 48)
{
    std::string out;
    out.reserve((std::min)(input.size(), max_len));
    bool prevDash = false;
    for (unsigned char ch : input)
    {
        if (std::isalnum(ch))
        {
            out.push_back(static_cast<char>(std::tolower(ch)));
            prevDash = false;
        }
        else if ((ch == '-' || ch == '_' || ch == '.' || ch == '/' || ch == '\\' || ch == ':') &&
                 !out.empty() && !prevDash)
        {
            out.push_back('_');
            prevDash = true;
        }
        if (out.size() >= max_len)
        {
            break;
        }
    }
    while (!out.empty() && out.back() == '_')
    {
        out.pop_back();
    }
    if (out.empty())
    {
        out = "item";
    }
    return out;
}

std::uint64_t Fnv1a64(std::string_view s)
{
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s)
    {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

struct ParsedHttpUrl
{
    bool        valid = false;
    std::string scheme;
    std::string host;
    int         port = 0;
    std::string path;
    bool        has_userinfo = false;
};

ParsedHttpUrl ParseHttpUrlNormalized(std::string_view raw_url)
{
    ParsedHttpUrl res;
    const std::string trimmed = TrimAscii(raw_url);
    const std::string low     = ToLowerAscii(trimmed);
    if (low.starts_with("http://"))
    {
        res.scheme = "http";
        res.port   = 80;
    }
    else if (low.starts_with("https://"))
    {
        res.scheme = "https";
        res.port   = 443;
    }
    else
    {
        return res;
    }

    const std::size_t hostStart = res.scheme.size() + 3;
    const std::size_t pathStart = trimmed.find_first_of("/?#", hostStart);
    const std::string authority = trimmed.substr(
        hostStart, (pathStart == std::string::npos) ? std::string::npos : (pathStart - hostStart));
    if (authority.empty())
    {
        return res;
    }
    if (authority.find('@') != std::string::npos)
    {
        res.has_userinfo = true;
        return res;
    }

    std::string hostPart;
    std::string portPart;
    if (authority.front() == '[')
    {
        const std::size_t close = authority.find(']');
        if (close == std::string::npos)
        {
            return res;
        }
        hostPart = authority.substr(1, close - 1);
        if (close + 1 < authority.size())
        {
            if (authority[close + 1] != ':')
            {
                return res;
            }
            portPart = authority.substr(close + 2);
        }
    }
    else
    {
        const std::size_t colon = authority.find(':');
        if (colon != std::string::npos)
        {
            hostPart = authority.substr(0, colon);
            portPart = authority.substr(colon + 1);
        }
        else
        {
            hostPart = authority;
        }
    }

    hostPart = ToLowerAscii(TrimAscii(hostPart));
    while (!hostPart.empty() && hostPart.back() == '.')
    {
        hostPart.pop_back();
    }
    if (hostPart.empty())
    {
        return res;
    }
    for (unsigned char c : hostPart)
    {
        if (std::iscntrl(c) || std::isspace(c))
        {
            return res;
        }
    }

    if (!portPart.empty())
    {
        long p = 0;
        for (unsigned char c : portPart)
        {
            if (!std::isdigit(c))
            {
                return res;
            }
            p = p * 10 + (c - '0');
            if (p > 65535)
            {
                return res;
            }
        }
        if (p <= 0)
        {
            return res;
        }
        res.port = static_cast<int>(p);
    }

    if (pathStart != std::string::npos && trimmed[pathStart] == '/')
    {
        const std::size_t qPos = trimmed.find_first_of("?#", pathStart);
        res.path = trimmed.substr(
            pathStart, (qPos == std::string::npos) ? std::string::npos : (qPos - pathStart));
        while (res.path.size() > 1 && res.path.back() == '/')
        {
            res.path.pop_back();
        }
    }
    else
    {
        res.path = "/";
    }

    res.host  = std::move(hostPart);
    res.valid = true;
    return res;
}

struct ParsedSshSpec
{
    bool        valid = false;
    std::string host;
    int         port = 22;
    std::string path;
};

ParsedSshSpec ParseSshRemoteSpec(std::string_view raw)
{
    ParsedSshSpec res;
    const std::string s   = TrimAscii(raw);
    const std::string low = ToLowerAscii(s);
    if (low.starts_with("ssh://"))
    {
        std::string rest = s.substr(6);
        const std::size_t slash = rest.find('/');
        std::string       auth  = (slash == std::string::npos) ? rest : rest.substr(0, slash);
        res.path                = (slash == std::string::npos) ? "/" : rest.substr(slash);
        const std::size_t at    = auth.rfind('@');
        if (at != std::string::npos)
        {
            auth = auth.substr(at + 1);
        }
        if (auth.empty())
        {
            return res;
        }
        if (auth.front() == '[')
        {
            const std::size_t close = auth.find(']');
            if (close == std::string::npos)
            {
                return res;
            }
            res.host = ToLowerAscii(auth.substr(1, close - 1));
            if (close + 1 < auth.size() && auth[close + 1] == ':')
            {
                res.port = std::atoi(auth.substr(close + 2).c_str());
            }
        }
        else
        {
            const std::size_t colon = auth.find(':');
            if (colon != std::string::npos)
            {
                res.host = ToLowerAscii(auth.substr(0, colon));
                res.port = std::atoi(auth.substr(colon + 1).c_str());
            }
            else
            {
                res.host = ToLowerAscii(auth);
            }
        }
        res.valid = !res.host.empty() && res.port > 0 && res.port <= 65535;
        return res;
    }

    // SCP-like: user@host:org/repo.git
    const std::size_t at    = s.find('@');
    const std::size_t colon = s.find(':');
    if (at != std::string::npos && colon != std::string::npos && colon > at + 1 &&
        s.find("://") == std::string::npos)
    {
        res.host  = ToLowerAscii(s.substr(at + 1, colon - at - 1));
        res.path  = "/" + s.substr(colon + 1);
        res.port  = 22;
        res.valid = !res.host.empty();
    }
    return res;
}

bool HasInvalidUncShareRoot(std::wstring_view uncKey)
{
    if (uncKey.size() < 5 || uncKey[0] != L'\\' || uncKey[1] != L'\\')
    {
        return true;
    }
    const std::size_t srvEnd = uncKey.find(L'\\', 2);
    if (srvEnd == std::wstring_view::npos || srvEnd == 2)
    {
        return true;  // Bare \\server without a share name is never valid/safe
    }
    if (srvEnd + 1 >= uncKey.size())
    {
        return true;
    }
    return false;
}

std::wstring NormalizePathKeyLexical(const std::filesystem::path& p, bool* out_is_network = nullptr)
{
    std::wstring s = p.wstring();
    for (auto& c : s)
    {
        if (c == L'/')
        {
            c = L'\\';
        }
        else
        {
            c = static_cast<wchar_t>(std::towlower(c));
        }
    }
    if (s.starts_with(L"\\\\?\\unc\\"))
    {
        s = L"\\\\" + s.substr(8);
    }
    else if (s.size() >= 7 && s.starts_with(L"\\\\?\\") && std::iswalpha(s[4]) && s[5] == L':')
    {
        s.erase(0, 4);
    }
    while (s.size() > 3 && s.back() == L'\\')
    {
        s.pop_back();
    }
    if (out_is_network)
    {
        *out_is_network = s.starts_with(L"\\\\") || s.starts_with(L"\\??\\");
    }
    return s;
}

std::wstring CanonicalPathKeyForPolicy(std::string_view raw_utf8, bool* out_is_network = nullptr)
{
    const std::string trimmed = TrimAscii(raw_utf8);
    if (trimmed.empty())
    {
        if (out_is_network) *out_is_network = false;
        return {};
    }
    const bool isNet = IsNetworkOrUncPathSpec(trimmed);
    if (out_is_network) *out_is_network = isNet;

    const std::filesystem::path rawPath = PathFromUtf8(trimmed);
    if (isNet)
    {
        return NormalizePathKeyLexical(rawPath.lexically_normal(), out_is_network);
    }

    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(rawPath, ec);
    if (ec)
    {
        abs = rawPath;
    }
    const bool absNet = IsNetworkOrUncPathSpec(PathToUtf8(abs));
    if (absNet)
    {
        if (out_is_network) *out_is_network = true;
        return NormalizePathKeyLexical(abs.lexically_normal());
    }
    std::filesystem::path can = std::filesystem::weakly_canonical(abs, ec);
    return NormalizePathKeyLexical(ec ? abs.lexically_normal() : can);
}

bool PathKeyIsWithin(std::wstring_view child, std::wstring_view root)
{
    if (root.empty() || child.empty())
    {
        return false;
    }
    if (child == root)
    {
        return true;
    }
    if (child.size() <= root.size() || !child.starts_with(root))
    {
        return false;
    }
    return root.back() == L'\\' || child[root.size()] == L'\\';
}

std::string NormalizeGitPathSuffix(std::string s)
{
    s = ToLowerAscii(TrimAscii(s));
    if (s.ends_with(".git"))
    {
        s.resize(s.size() - 4);
    }
    while (s.size() > 1 && s.back() == '/')
    {
        s.pop_back();
    }
    return s;
}

bool MatchHttpServerEntry(
    const TrustedServerEntry& srv,
    std::string_view          candidate_url,
    bool                      require_ai_read,
    bool                      allow_subpaths_only = true)
{
    if (!srv.enabled)
    {
        return false;
    }
    if (require_ai_read && !srv.allow_ai_read)
    {
        return false;
    }
    if (srv.kind != ServerKind::GitHttp && srv.kind != ServerKind::HttpService)
    {
        return false;
    }
    const ParsedHttpUrl base = ParseHttpUrlNormalized(srv.url_or_path);
    const ParsedHttpUrl cand = ParseHttpUrlNormalized(candidate_url);
    if (!base.valid || !cand.valid)
    {
        return false;
    }
    if (base.scheme != cand.scheme || base.host != cand.host || base.port != cand.port)
    {
        return false;
    }
    if (!allow_subpaths_only || base.path == "/")
    {
        return true;
    }
    const std::string baseNorm = NormalizeGitPathSuffix(base.path);
    const std::string candNorm = NormalizeGitPathSuffix(cand.path);
    return candNorm == baseNorm || candNorm.starts_with(baseNorm + "/");
}

bool MatchSmbServerEntry(
    const TrustedServerEntry& srv,
    std::string_view          candidate_path_utf8,
    bool                      require_ai_read)
{
    if (!srv.enabled || srv.kind != ServerKind::SmbShare)
    {
        return false;
    }
    if (require_ai_read && !srv.allow_ai_read)
    {
        return false;
    }
    bool rootNet = false;
    const std::wstring rootKey = CanonicalPathKeyForPolicy(srv.url_or_path, &rootNet);
    if (rootKey.empty())
    {
        return false;
    }
    if (rootNet && HasInvalidUncShareRoot(rootKey))
    {
        return false;
    }
    const std::wstring childKey = CanonicalPathKeyForPolicy(candidate_path_utf8);
    return PathKeyIsWithin(childKey, rootKey);
}

#ifdef _WIN32
std::wstring ResolveServerCredPrefix()
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    if (!st.cred_prefix_override.empty())
    {
        return st.cred_prefix_override;
    }
    return std::wstring(kDefaultServerCredPrefix);
}

std::wstring BuildServerCredTarget(std::string_view server_id)
{
    const std::string clean = SanitizeSlug(server_id, 80);
    return ResolveServerCredPrefix() + Utf8ToWide(clean);
}
#else
std::string WidePrefixToUtf8(const std::wstring& ws)
{
    std::string out;
    out.reserve(ws.size());
    for (wchar_t wc : ws)
    {
        const auto cp = static_cast<std::uint32_t>(wc);
        if (cp < 0x80)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::string ResolveServerCredPrefixUtf8(bool* out_is_override = nullptr)
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    if (!st.cred_prefix_override.empty())
    {
        if (out_is_override) *out_is_override = true;
        return WidePrefixToUtf8(st.cred_prefix_override);
    }
    if (out_is_override) *out_is_override = false;
    return "LixteenEDA/V2/ServerCred/";
}

std::string BuildServerCredTargetUtf8(std::string_view server_id, bool* out_is_override = nullptr)
{
    const std::string clean = SanitizeSlug(server_id, 80);
    return ResolveServerCredPrefixUtf8(out_is_override) + clean;
}

std::mutex& PosixServerVaultMutex()
{
    static std::mutex m;
    return m;
}

std::filesystem::path PosixServerVaultPathLocked(bool is_override, const std::string& prefix_utf8)
{
    if (is_override)
    {
        std::string safe = prefix_utf8;
        for (char& c : safe)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
        }
        return std::filesystem::path("/tmp") / ("lixteen_server_cred_test_" + safe + ".json");
    }
    if (const char* envPath = std::getenv("LIXTEEN_SERVER_CRED_FILE"); envPath && *envPath)
    {
        return std::filesystem::path(envPath);
    }
    const char* home = std::getenv("HOME");
    const std::filesystem::path base =
        (home && *home) ? std::filesystem::path(home) : std::filesystem::path("/tmp");
#if defined(__APPLE__)
    return base / "Library" / "Application Support" / "LixteenEDA" / "server_credentials_v2.json";
#else
    return base / ".config" / "lixteen-eda" / "server_credentials_v2.json";
#endif
}

json LoadPosixServerVaultLocked(const std::filesystem::path& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return json::object();
    json j = json::parse(ifs, nullptr, false);
    return j.is_object() ? j : json::object();
}

bool SavePosixServerVaultLocked(const std::filesystem::path& path, const json& j)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
        ::chmod(path.parent_path().c_str(), 0700);
    }
    const std::string payload = j.dump(2) + "\n";
    const std::string tmpPath =
        path.string() + ".tmp." + std::to_string(static_cast<long long>(::getpid()));
    const int fd = ::open(tmpPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    (void)::fchmod(fd, 0600);
    std::size_t written = 0;
    while (written < payload.size())
    {
        const ssize_t n = ::write(fd, payload.data() + written, payload.size() - written);
        if (n <= 0)
        {
            ::close(fd);
            ::unlink(tmpPath.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    (void)::fsync(fd);
    ::close(fd);
    if (::rename(tmpPath.c_str(), path.c_str()) != 0)
    {
        ::unlink(tmpPath.c_str());
        return false;
    }
    (void)::chmod(path.c_str(), 0600);
    return true;
}

#if defined(__APPLE__)
constexpr const char* kMacServerKeychainService = "com.lixteen.eda.v2.server";

bool ShouldUseMacServerFileVaultOnly(bool is_override)
{
    if (is_override) return true;
    const char* envPath = std::getenv("LIXTEEN_SERVER_CRED_FILE");
    return envPath && *envPath;
}

bool MacKeychainWriteServerCred(const std::string& account, const std::string& json_payload)
{
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacServerKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);
    CFDataRef cfData = CFDataCreate(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(json_payload.data()),
        static_cast<CFIndex>(json_payload.size()));
    if (!cfService || !cfAccount || !cfData)
    {
        if (cfData) CFRelease(cfData);
        if (cfAccount) CFRelease(cfAccount);
        if (cfService) CFRelease(cfService);
        return false;
    }
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cfService);
    CFDictionarySetValue(query, kSecAttrAccount, cfAccount);
    SecItemDelete(query);
    CFDictionarySetValue(query, kSecValueData, cfData);
    CFDictionarySetValue(query, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlock);
    const OSStatus st = SecItemAdd(query, nullptr);
    CFRelease(query);
    CFRelease(cfData);
    CFRelease(cfAccount);
    CFRelease(cfService);
    return st == errSecSuccess;
}

bool MacKeychainReadServerCred(const std::string& account, std::string& out_payload)
{
    out_payload.clear();
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacServerKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);
    if (!cfService || !cfAccount)
    {
        if (cfAccount) CFRelease(cfAccount);
        if (cfService) CFRelease(cfService);
        return false;
    }
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cfService);
    CFDictionarySetValue(query, kSecAttrAccount, cfAccount);
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);

    CFTypeRef result = nullptr;
    const OSStatus st = SecItemCopyMatching(query, &result);
    bool ok = false;
    if (st == errSecSuccess && result && CFGetTypeID(result) == CFDataGetTypeID())
    {
        CFDataRef data = static_cast<CFDataRef>(result);
        const auto* ptr = reinterpret_cast<const char*>(CFDataGetBytePtr(data));
        const std::size_t len = static_cast<std::size_t>(CFDataGetLength(data));
        if (ptr && len > 0)
        {
            out_payload.assign(ptr, len);
            ok = true;
        }
    }
    if (result) CFRelease(result);
    CFRelease(query);
    CFRelease(cfAccount);
    CFRelease(cfService);
    return ok;
}

void MacKeychainDeleteServerCred(const std::string& account)
{
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacServerKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);
    if (!cfService || !cfAccount)
    {
        if (cfAccount) CFRelease(cfAccount);
        if (cfService) CFRelease(cfService);
        return;
    }
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cfService);
    CFDictionarySetValue(query, kSecAttrAccount, cfAccount);
    SecItemDelete(query);
    CFRelease(query);
    CFRelease(cfAccount);
    CFRelease(cfService);
}
#endif
#endif

std::filesystem::path ResolveDefaultTrustedSourcesPathEnv()
{
#ifdef _WIN32
    wchar_t buf[32768] = {};
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf))
    {
        return std::filesystem::path(std::wstring(buf, n)) / L"kicad" / L"10.0" /
               L"lixteen_trusted_sources.json";
    }
#else
    if (const char* kicadCfg = std::getenv("KICAD_CONFIG_HOME"); kicadCfg && *kicadCfg)
    {
        return std::filesystem::path(kicadCfg) / "10.0" / "lixteen_trusted_sources.json";
    }
    const char* home = std::getenv("HOME");
    if (home && *home)
    {
#if defined(__APPLE__)
        return std::filesystem::path(home) / "Library" / "Preferences" / "LixteenEDA" / "10.0" /
               "lixteen_trusted_sources.json";
#else
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        const std::filesystem::path base =
            (xdg && *xdg) ? std::filesystem::path(xdg) : (std::filesystem::path(home) / ".config");
        return base / "kicad" / "10.0" / "lixteen_trusted_sources.json";
#endif
    }
#endif
    return {};
}

void EnsureSnapshotLoadedLocked(RuntimePolicyState& st)
{
    if (st.snapshot_initialized)
    {
        return;
    }
    st.snapshot_initialized = true;
    std::filesystem::path cfgPath = st.config_path_override;
    if (cfgPath.empty())
    {
        cfgPath = ResolveDefaultTrustedSourcesPathEnv();
    }
    std::error_code ec;
    if (cfgPath.empty() || !std::filesystem::exists(cfgPath, ec) || ec)
    {
        return;
    }
    std::ifstream ifs(cfgPath, std::ios::binary);
    if (!ifs)
    {
        return;
    }
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const json parsed = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (!parsed.is_object())
    {
        return;
    }
    TrustedSourcesConfig loaded;
    if (const auto it = parsed.find("servers"); it != parsed.end() && it->is_array())
    {
        for (const auto& item : *it)
        {
            if (!item.is_object()) continue;
            TrustedServerEntry s;
            s.id                  = SafeJsonStr(item, "id");
            s.name                = SafeJsonStr(item, "name");
            s.kind                = ParseServerKind(SafeJsonStr(item, "kind"));
            s.url_or_path         = SafeJsonStr(item, "url_or_path");
            s.username            = SafeJsonStr(item, "username");
            s.ssh_key_path        = SafeJsonStr(item, "ssh_key_path");
            s.ssh_strict_host_key = SafeJsonBool(item, "ssh_strict_host_key", true);
            s.allow_projects      = SafeJsonBool(item, "allow_projects", true);
            s.allow_libraries     = SafeJsonBool(item, "allow_libraries", true);
            s.allow_ai_read       = SafeJsonBool(item, "allow_ai_read", true);
            s.enabled             = SafeJsonBool(item, "enabled", true);
            s.updated_at_utc      = SafeJsonStr(item, "updated_at_utc");
            s.last_error          = SafeJsonStr(item, "last_error");
            if (!s.url_or_path.empty())
            {
                if (s.id.empty()) s.id = MakeStableEntryId("srv", s.url_or_path);
                loaded.servers.push_back(std::move(s));
            }
        }
    }
    if (const auto it = parsed.find("repos"); it != parsed.end() && it->is_array())
    {
        for (const auto& item : *it)
        {
            if (!item.is_object()) continue;
            ManagedGitRepoEntry r;
            r.id                  = SafeJsonStr(item, "id");
            r.server_id           = SafeJsonStr(item, "server_id");
            r.name                = SafeJsonStr(item, "name");
            r.purpose             = ParseRepoPurpose(SafeJsonStr(item, "purpose"));
            r.remote_url          = SafeJsonStr(item, "remote_url");
            r.branch              = SafeJsonStr(item, "branch");
            r.local_dir           = SafeJsonStr(item, "local_dir");
            r.allow_ai_read       = SafeJsonBool(item, "allow_ai_read", true);
            r.lib_mount_enabled   = SafeJsonBool(item, "lib_mount_enabled", true);
            r.lib_namespace       = SafeJsonStr(item, "lib_namespace");
            r.last_sync_utc       = SafeJsonStr(item, "last_sync_utc");
            r.last_commit         = SafeJsonStr(item, "last_commit");
            r.last_branch         = SafeJsonStr(item, "last_branch");
            r.last_status_summary = SafeJsonStr(item, "last_status_summary");
            if (!r.remote_url.empty() || !r.local_dir.empty())
            {
                if (r.id.empty()) r.id = MakeStableEntryId("repo", r.remote_url);
                loaded.repos.push_back(std::move(r));
            }
        }
    }
    const std::string cacheOv = SafeJsonStr(parsed, "cache_root_override");
    if (!cacheOv.empty())
    {
        loaded.cache_root_override = PathFromUtf8(cacheOv);
    }
    st.snapshot = std::move(loaded);
}

#ifdef _WIN32
std::wstring QuoteWin32CmdArg(std::wstring_view arg)
{
    if (arg.empty())
    {
        return L"\"\"";
    }
    const bool needQuotes =
        arg.find_first_of(L" \t\n\v\"") != std::wstring_view::npos;
    if (!needQuotes)
    {
        return std::wstring(arg);
    }
    std::wstring out;
    out.push_back(L'"');
    for (std::size_t i = 0; i < arg.size(); ++i)
    {
        std::size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\')
        {
            ++backslashes;
            ++i;
        }
        if (i == arg.size())
        {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        }
        else
        {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

std::filesystem::path FindGitAskpassHelperExe()
{
    wchar_t buf[32768] = {};
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf))
    {
        return {};
    }
    const std::filesystem::path exeDir = std::filesystem::path(std::wstring(buf, n)).parent_path();
    const std::filesystem::path candidates[] = {
        exeDir / L"lixteen-mcp-server.exe",
        exeDir / L"bin" / L"lixteen-mcp-server.exe",
        exeDir.parent_path() / L"bin" / L"lixteen-mcp-server.exe",
        exeDir.parent_path() / L"lixteen" / L"lixteen-mcp-server.exe",
    };
    std::error_code ec;
    for (const auto& c : candidates)
    {
        if (std::filesystem::is_regular_file(c, ec) && !ec)
        {
            return c;
        }
    }
    return {};
}

std::vector<wchar_t> BuildChildEnvironmentBlock(
    const std::map<std::wstring, std::wstring>& overrides)
{
    struct CiLess
    {
        bool operator()(const std::wstring& a, const std::wstring& b) const
        {
            return _wcsicmp(a.c_str(), b.c_str()) < 0;
        }
    };
    std::map<std::wstring, std::wstring, CiLess> envMap;
    if (LPWCH rawEnv = GetEnvironmentStringsW())
    {
        const wchar_t* cur = rawEnv;
        while (*cur != L'\0')
        {
            const std::size_t len = std::wcslen(cur);
            const std::wstring_view entry(cur, len);
            const std::size_t eq = entry.find(L'=');
            if (eq != std::wstring_view::npos && eq > 0)
            {
                envMap[std::wstring(entry.substr(0, eq))] = std::wstring(entry.substr(eq + 1));
            }
            cur += len + 1;
        }
        FreeEnvironmentStringsW(rawEnv);
    }
    for (const auto& [k, v] : overrides)
    {
        if (v.empty())
        {
            envMap.erase(k);
        }
        else
        {
            envMap[k] = v;
        }
    }
    std::vector<wchar_t> block;
    for (const auto& [k, v] : envMap)
    {
        block.insert(block.end(), k.begin(), k.end());
        block.push_back(L'=');
        block.insert(block.end(), v.begin(), v.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

std::string QuoteSshPathForGit(std::string_view keyPath)
{
    std::string out = "\"";
    for (char c : keyPath)
    {
        if (c == '"')
        {
            out += "\\\"";
        }
        else
        {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}
#else
std::filesystem::path FindGitAskpassHelperExe()
{
    std::error_code ec;
    if (const char* envHelper = std::getenv("LIXTEEN_GIT_ASKPASS_HELPER"); envHelper && *envHelper)
    {
        const std::filesystem::path p(envHelper);
        if (std::filesystem::is_regular_file(p, ec) && !ec && ::access(p.c_str(), X_OK) == 0)
        {
            return p;
        }
    }

    std::filesystem::path selfExe;
#if defined(__APPLE__)
    uint32_t sz = 0;
    (void)::_NSGetExecutablePath(nullptr, &sz);
    if (sz > 0 && sz < 65536)
    {
        std::string buf(sz, '\0');
        if (::_NSGetExecutablePath(buf.data(), &sz) == 0)
        {
            selfExe = std::filesystem::path(buf.c_str());
        }
    }
#else
    std::error_code linkEc;
    const auto linkTarget = std::filesystem::read_symlink("/proc/self/exe", linkEc);
    if (!linkEc && !linkTarget.empty())
    {
        selfExe = linkTarget;
    }
#endif
    if (selfExe.empty())
    {
        return {};
    }
    const std::filesystem::path exeDir = selfExe.parent_path();
    const std::filesystem::path candidates[] = {
        exeDir / "lixteen-mcp-server",
        exeDir / "bin" / "lixteen-mcp-server",
        exeDir.parent_path() / "bin" / "lixteen-mcp-server",
        exeDir.parent_path() / "lixteen" / "lixteen-mcp-server",
        exeDir.parent_path() / "MacOS" / "lixteen-mcp-server",
    };
    for (const auto& c : candidates)
    {
        ec.clear();
        if (std::filesystem::is_regular_file(c, ec) && !ec && ::access(c.c_str(), X_OK) == 0)
        {
            return c;
        }
    }
    return {};
}

std::string QuotePosixSingleArg(std::string_view arg)
{
    std::string out = "'";
    for (char c : arg)
    {
        if (c == '\'')
        {
            out += "'\\''";
        }
        else
        {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}

GitCommandResult RunPosixExecWithCapture(
    const std::filesystem::path&                exe_path,
    const std::vector<std::string>&             argv_list,
    const std::filesystem::path&                working_dir,
    const std::map<std::string, std::string>&   env_overrides,
    int                                         timeout_ms)
{
    GitCommandResult res;

    // Build child environment vector before fork (async-signal-safe child)
    std::map<std::string, std::string> envMap;
#if defined(__APPLE__)
    char** rawEnviron = *_NSGetEnviron();
#else
    char** rawEnviron = environ;
#endif
    if (rawEnviron)
    {
        for (char** p = rawEnviron; *p; ++p)
        {
            const std::string_view entry(*p);
            const std::size_t      eq = entry.find('=');
            if (eq != std::string_view::npos && eq > 0)
            {
                envMap[std::string(entry.substr(0, eq))] = std::string(entry.substr(eq + 1));
            }
        }
    }
    for (const auto& [k, v] : env_overrides)
    {
        if (v.empty())
        {
            envMap.erase(k);
        }
        else
        {
            envMap[k] = v;
        }
    }

    std::vector<std::string> envStrings;
    envStrings.reserve(envMap.size());
    for (const auto& [k, v] : envMap)
    {
        envStrings.push_back(k + "=" + v);
    }
    std::vector<char*> envPtrs;
    envPtrs.reserve(envStrings.size() + 1);
    for (auto& s : envStrings) envPtrs.push_back(s.data());
    envPtrs.push_back(nullptr);

    std::vector<std::string> argStrings = argv_list;
    std::vector<char*>       argPtrs;
    argPtrs.reserve(argStrings.size() + 1);
    for (auto& s : argStrings) argPtrs.push_back(s.data());
    argPtrs.push_back(nullptr);

    const std::string exeUtf8 = exe_path.string();
    std::string       cwdUtf8;
    std::error_code   ec;
    if (!working_dir.empty() && std::filesystem::is_directory(working_dir, ec) && !ec)
    {
        cwdUtf8 = working_dir.string();
    }

    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    if (::pipe(outPipe) != 0 || ::pipe(errPipe) != 0)
    {
        if (outPipe[0] >= 0) ::close(outPipe[0]);
        if (outPipe[1] >= 0) ::close(outPipe[1]);
        if (errPipe[0] >= 0) ::close(errPipe[0]);
        if (errPipe[1] >= 0) ::close(errPipe[1]);
        res.error_message = "创建 Git 输出管道失败。";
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
        res.error_message = "启动 git 进程失败 (fork errno=" + std::to_string(errno) + ")";
        return res;
    }

    if (pid == 0)
    {
        (void)::setpgid(0, 0);
        const int devNull = ::open("/dev/null", O_RDONLY);
        if (devNull >= 0)
        {
            (void)::dup2(devNull, STDIN_FILENO);
            if (devNull > STDERR_FILENO) ::close(devNull);
        }
        (void)::dup2(outPipe[1], STDOUT_FILENO);
        (void)::dup2(errPipe[1], STDERR_FILENO);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        ::close(errPipe[0]);
        ::close(errPipe[1]);
        if (!cwdUtf8.empty())
        {
            if (::chdir(cwdUtf8.c_str()) != 0)
            {
                ::_exit(126);
            }
        }
        ::execve(exeUtf8.c_str(), argPtrs.data(), envPtrs.data());
        ::_exit(127);
    }

    ::close(outPipe[1]);
    ::close(errPipe[1]);
    (void)::fcntl(outPipe[0], F_SETFL, ::fcntl(outPipe[0], F_GETFL, 0) | O_NONBLOCK);
    (void)::fcntl(errPipe[0], F_SETFL, ::fcntl(errPipe[0], F_GETFL, 0) | O_NONBLOCK);

    const auto effectiveMs = (timeout_ms > 0) ? timeout_ms : 60000;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(effectiveMs);

    bool outOpen  = true;
    bool errOpen  = true;
    bool timedOut = false;
    char buf[4096];

    while (outOpen || errOpen)
    {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
        {
            timedOut = true;
            break;
        }
        const auto remMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const int waitMs = static_cast<int>((std::min<long long>)(remMs, 200));

        struct pollfd fds[2]{};
        nfds_t        nfds    = 0;
        int           outSlot = -1;
        int           errSlot = -1;
        if (outOpen)
        {
            outSlot        = static_cast<int>(nfds);
            fds[nfds].fd   = outPipe[0];
            fds[nfds].events = POLLIN;
            ++nfds;
        }
        if (errOpen)
        {
            errSlot        = static_cast<int>(nfds);
            fds[nfds].fd   = errPipe[0];
            fds[nfds].events = POLLIN;
            ++nfds;
        }

        const int prc = ::poll(fds, nfds, (std::max)(1, waitMs));
        if (prc < 0)
        {
            if (errno == EINTR) continue;
            break;
        }
        if (prc == 0) continue;

        auto drainFd = [&](int fd, std::string& dst, bool& openFlag)
        {
            for (;;)
            {
                const ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0)
                {
                    if (dst.size() < 2u * 1024u * 1024u)
                    {
                        dst.append(buf, buf + n);
                    }
                }
                else if (n == 0)
                {
                    openFlag = false;
                    break;
                }
                else
                {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    if (errno == EINTR) continue;
                    openFlag = false;
                    break;
                }
            }
        };

        if (outSlot >= 0 && (fds[outSlot].revents & (POLLIN | POLLHUP | POLLERR)))
        {
            drainFd(outPipe[0], res.stdout_text, outOpen);
        }
        if (errSlot >= 0 && (fds[errSlot].revents & (POLLIN | POLLHUP | POLLERR)))
        {
            drainFd(errPipe[0], res.stderr_text, errOpen);
        }
    }

    ::close(outPipe[0]);
    ::close(errPipe[0]);

    int status = 0;
    if (timedOut)
    {
        (void)::kill(-pid, SIGTERM);
        bool reaped = false;
        for (int i = 0; i < 15; ++i)
        {
            if (::waitpid(pid, &status, WNOHANG) == pid)
            {
                reaped = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!reaped)
        {
            (void)::kill(-pid, SIGKILL);
            (void)::waitpid(pid, &status, 0);
        }
        res.exit_code     = 124;
        res.ok            = false;
        res.error_message = "Git 操作超时，请检查网络连接、认证凭据或服务器可达性。";
        return res;
    }

    while (::waitpid(pid, &status, 0) < 0)
    {
        if (errno != EINTR) break;
    }
    if (WIFEXITED(status))
    {
        res.exit_code = WEXITSTATUS(status);
    }
    else if (WIFSIGNALED(status))
    {
        res.exit_code = 128 + WTERMSIG(status);
    }
    else
    {
        res.exit_code = 1;
    }

    res.ok = (res.exit_code == 0);
    if (!res.ok)
    {
        const std::string detail =
            TrimAscii(res.stderr_text.empty() ? res.stdout_text : res.stderr_text);
        res.error_message =
            detail.empty() ? ("git 退出码 " + std::to_string(res.exit_code)) : detail;
    }
    return res;
}
#endif

GitCommandResult RunGitProcess(
    const std::vector<std::string>& args,
    const std::filesystem::path&    working_dir,
    const TrustedServerEntry*       server_for_auth,
    int                             timeout_ms)
{
    GitCommandResult res;
    std::filesystem::path gitExe;
    if (!DetectGitExecutable(gitExe))
    {
#ifdef _WIN32
        res.error_message = "未检测到本机 Git 可执行文件 (git.exe)，请安装 Git for Windows 并加入 PATH。";
#elif defined(__APPLE__)
        res.error_message = "未检测到本机 Git 可执行文件 (git)，请安装 Xcode Command Line Tools 或 Homebrew Git。";
#else
        res.error_message = "未检测到本机 Git 可执行文件 (git)，请安装 git 并加入 PATH。";
#endif
        return res;
    }

#ifdef _WIN32
    std::vector<std::wstring> finalArgs;
    finalArgs.reserve(args.size() + 8);
    finalArgs.push_back(gitExe.wstring());
    // Hardening: block dangerous ext:: / fd:: transport helpers unconditionally.
    finalArgs.push_back(L"-c");
    finalArgs.push_back(L"protocol.ext.allow=never");
    finalArgs.push_back(L"-c");
    finalArgs.push_back(L"protocol.fd.allow=never");

    std::map<std::wstring, std::wstring> envOverrides;
    envOverrides[L"GIT_TERMINAL_PROMPT"] = L"0";
    envOverrides[L"GCM_INTERACTIVE"]     = L"never";
    envOverrides[L"GIT_ALLOW_PROTOCOL"]  = L"http:https:ssh:git:file";

    if (server_for_auth)
    {
        if (server_for_auth->kind == ServerKind::GitHttp &&
            HasServerCredential(server_for_auth->id))
        {
            const std::filesystem::path askpassExe = FindGitAskpassHelperExe();
            if (!askpassExe.empty())
            {
                finalArgs.push_back(L"-c");
                finalArgs.push_back(L"credential.helper=");
                envOverrides[L"GIT_ASKPASS"]            = askpassExe.wstring();
                envOverrides[L"LIXTEEN_GIT_ASKPASS_MODE"] = L"1";
                envOverrides[L"LIXTEEN_GIT_CRED_TARGET"]  = BuildServerCredTarget(server_for_auth->id);
            }
        }
        else if (server_for_auth->kind == ServerKind::GitSsh)
        {
            std::string sshCmd = "ssh -o BatchMode=yes";
            sshCmd += server_for_auth->ssh_strict_host_key
                          ? " -o StrictHostKeyChecking=accept-new"
                          : " -o StrictHostKeyChecking=no";
            if (!TrimAscii(server_for_auth->ssh_key_path).empty())
            {
                std::string keyErr;
                if (!ValidateSshKeyPath(server_for_auth->ssh_key_path, &keyErr))
                {
                    res.error_message = keyErr;
                    return res;
                }
                sshCmd += " -i " + QuoteSshPathForGit(TrimAscii(server_for_auth->ssh_key_path)) +
                          " -o IdentitiesOnly=yes";
            }
            envOverrides[L"GIT_SSH_COMMAND"] = Utf8ToWide(sshCmd);
        }
    }

    for (const auto& a : args)
    {
        if (a.find('\0') != std::string::npos)
        {
            res.error_message = "Git 参数包含非法空字符。";
            return res;
        }
        finalArgs.push_back(Utf8ToWide(a));
    }

    std::wstring cmdLine;
    for (std::size_t i = 0; i < finalArgs.size(); ++i)
    {
        if (i > 0) cmdLine.push_back(L' ');
        cmdLine += QuoteWin32CmdArg(finalArgs[i]);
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
        res.error_message = "创建 Git 输出管道失败。";
        return res;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outWrite;
    si.hStdError  = errWrite;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);

    std::vector<wchar_t> envBlock = BuildChildEnvironmentBlock(envOverrides);
    PROCESS_INFORMATION  pi{};
    std::wstring         cwdWide;
    LPCWSTR              cwdPtr = nullptr;
    std::error_code      ec;
    if (!working_dir.empty() && std::filesystem::is_directory(working_dir, ec))
    {
        cwdWide = working_dir.wstring();
        cwdPtr  = cwdWide.c_str();
    }

    const BOOL started = CreateProcessW(
        nullptr,
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        envBlock.data(),
        cwdPtr,
        &si,
        &pi);

    CloseHandle(outWrite);
    CloseHandle(errWrite);

    if (!started)
    {
        CloseHandle(outRead);
        CloseHandle(errRead);
        res.error_message = "启动 git.exe 失败 (Win32 err=" + std::to_string(GetLastError()) + ")";
        return res;
    }

    auto readPipe = [](HANDLE h, std::string& dst)
    {
        char  buf[4096];
        DWORD readBytes = 0;
        while (ReadFile(h, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0)
        {
            if (dst.size() < 2u * 1024u * 1024u)
            {
                dst.append(buf, buf + readBytes);
            }
        }
    };

    std::thread outReader(readPipe, outRead, std::ref(res.stdout_text));
    std::thread errReader(readPipe, errRead, std::ref(res.stderr_text));

    const DWORD waitMs = (timeout_ms > 0) ? static_cast<DWORD>(timeout_ms) : 60000;
    const DWORD waitRc = WaitForSingleObject(pi.hProcess, waitMs);
    bool        timedOut = false;
    if (waitRc == WAIT_TIMEOUT)
    {
        timedOut = true;
        TerminateProcess(pi.hProcess, 124);
        WaitForSingleObject(pi.hProcess, 3000);
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    outReader.join();
    errReader.join();
    CloseHandle(outRead);
    CloseHandle(errRead);

    res.exit_code = static_cast<int>(exitCode);
    if (timedOut)
    {
        res.ok            = false;
        res.error_message = "Git 操作超时，请检查网络连接、认证凭据或服务器可达性。";
        return res;
    }
    res.ok = (exitCode == 0);
    if (!res.ok)
    {
        const std::string detail = TrimAscii(res.stderr_text.empty() ? res.stdout_text : res.stderr_text);
        res.error_message = detail.empty()
                                ? ("git 退出码 " + std::to_string(res.exit_code))
                                : detail;
    }
    return res;
#else
    std::vector<std::string> finalArgs;
    finalArgs.reserve(args.size() + 8);
    finalArgs.push_back(gitExe.string());
    // Hardening: block dangerous ext:: / fd:: transport helpers unconditionally.
    finalArgs.push_back("-c");
    finalArgs.push_back("protocol.ext.allow=never");
    finalArgs.push_back("-c");
    finalArgs.push_back("protocol.fd.allow=never");

    std::map<std::string, std::string> envOverrides;
    envOverrides["GIT_TERMINAL_PROMPT"] = "0";
    envOverrides["GCM_INTERACTIVE"]     = "never";
    envOverrides["GIT_ALLOW_PROTOCOL"]  = "http:https:ssh:git:file";

    if ((!std::getenv("HTTPS_PROXY") || !*std::getenv("HTTPS_PROXY")) &&
        (!std::getenv("https_proxy") || !*std::getenv("https_proxy")))
    {
        const std::string sysProxy = lixteen::ai::DetectWindowsSystemHttpProxyUrl();
        if (!sysProxy.empty())
        {
            envOverrides["HTTPS_PROXY"] = sysProxy;
            envOverrides["HTTP_PROXY"]  = sysProxy;
        }
    }

    if (server_for_auth)
    {
        if (server_for_auth->kind == ServerKind::GitHttp &&
            HasServerCredential(server_for_auth->id))
        {
            const std::filesystem::path askpassExe = FindGitAskpassHelperExe();
            if (!askpassExe.empty())
            {
                finalArgs.push_back("-c");
                finalArgs.push_back("credential.helper=");
                envOverrides["GIT_ASKPASS"]              = askpassExe.string();
                envOverrides["LIXTEEN_GIT_ASKPASS_MODE"] = "1";
                envOverrides["LIXTEEN_GIT_CRED_TARGET"]  = BuildServerCredTargetUtf8(server_for_auth->id);
            }
        }
        else if (server_for_auth->kind == ServerKind::GitSsh)
        {
            std::string sshCmd = "ssh -o BatchMode=yes";
            sshCmd += server_for_auth->ssh_strict_host_key
                          ? " -o StrictHostKeyChecking=accept-new"
                          : " -o StrictHostKeyChecking=no";
            if (!TrimAscii(server_for_auth->ssh_key_path).empty())
            {
                std::string keyErr;
                if (!ValidateSshKeyPath(server_for_auth->ssh_key_path, &keyErr))
                {
                    res.error_message = keyErr;
                    return res;
                }
                sshCmd += " -i " + QuotePosixSingleArg(TrimAscii(server_for_auth->ssh_key_path)) +
                          " -o IdentitiesOnly=yes";
            }
            envOverrides["GIT_SSH_COMMAND"] = sshCmd;
        }
    }

    for (const auto& a : args)
    {
        if (a.find('\0') != std::string::npos)
        {
            res.error_message = "Git 参数包含非法空字符。";
            return res;
        }
        finalArgs.push_back(a);
    }

    return RunPosixExecWithCapture(gitExe, finalArgs, working_dir, envOverrides, timeout_ms);
#endif
}

bool IsGitDirectoryOrBareRepo(const std::filesystem::path& dir)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec)
    {
        return false;
    }
    if (std::filesystem::is_directory(dir / ".git", ec) ||
        std::filesystem::is_regular_file(dir / ".git", ec))
    {
        return true;
    }
    return std::filesystem::is_regular_file(dir / "HEAD", ec) &&
           std::filesystem::is_directory(dir / "objects", ec);
}

bool ShouldSkipSyncEntry(const std::filesystem::path& namePath)
{
    const std::string n = ToLowerAscii(PathToUtf8(namePath));
    if (n.empty())
    {
        return true;
    }
    if (n == ".git" || n == ".vs" || n == "__pycache__" || n == "node_modules")
    {
        return true;
    }
    if (n.ends_with(".lck") || n.starts_with("~") || n.ends_with("-backups"))
    {
        return true;
    }
    return false;
}

bool SyncNonGitDirectoryMirror(
    const std::filesystem::path& srcDir,
    const std::filesystem::path& dstDir,
    std::size_t&                 out_copied,
    std::string&                 out_err)
{
    out_copied = 0;
    std::error_code ec;
    if (!std::filesystem::is_directory(srcDir, ec) || ec)
    {
        out_err = "无法访问共享目录: " + PathToUtf8(srcDir);
        return false;
    }
    std::filesystem::create_directories(dstDir, ec);
    if (ec)
    {
        out_err = "无法创建本地缓存目录: " + PathToUtf8(dstDir);
        return false;
    }

    constexpr std::uintmax_t kMaxFileBytes = 128ULL * 1024ULL * 1024ULL;
    std::filesystem::recursive_directory_iterator it(
        srcDir, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end && !ec; it.increment(ec))
    {
        if (ShouldSkipSyncEntry(it->path().filename()))
        {
            if (it->is_directory(ec))
            {
                it.disable_recursion_pending();
            }
            continue;
        }
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
        {
            continue;
        }
        const std::filesystem::path rel = it->path().lexically_relative(srcDir);
        if (rel.empty() || rel == ".")
        {
            continue;
        }
        const std::filesystem::path target = dstDir / rel;
        if (std::filesystem::is_directory(status))
        {
            std::filesystem::create_directories(target, ec);
            continue;
        }
        if (!std::filesystem::is_regular_file(status))
        {
            continue;
        }
        const auto srcSize = it->file_size(ec);
        if (ec || srcSize > kMaxFileBytes)
        {
            continue;
        }
        bool needCopy = !std::filesystem::exists(target, ec);
        if (!needCopy)
        {
            const auto dstSize = std::filesystem::file_size(target, ec);
            if (ec || dstSize != srcSize)
            {
                needCopy = true;
            }
            else
            {
                const auto srcTime = std::filesystem::last_write_time(it->path(), ec);
                const auto dstTime = std::filesystem::last_write_time(target, ec);
                if (!ec && srcTime > dstTime)
                {
                    needCopy = true;
                }
            }
        }
        if (needCopy)
        {
            std::filesystem::create_directories(target.parent_path(), ec);
            std::filesystem::copy_file(
                it->path(), target, std::filesystem::copy_options::overwrite_existing, ec);
            if (!ec)
            {
                ++out_copied;
            }
        }
    }
    return true;
}

void EnsureKicadGitIgnore(const std::filesystem::path& repoDir)
{
    const std::filesystem::path gi = repoDir / ".gitignore";
    std::error_code ec;
    if (std::filesystem::exists(gi, ec))
    {
        return;
    }
    std::ofstream ofs(gi, std::ios::binary);
    if (!ofs)
    {
        return;
    }
    ofs << "# Lixteen EDA / KiCad transient files\n"
        << "*.lck\n"
        << "~*.lck\n"
        << "*-backups/\n"
        << "_autosave-*\n"
        << "fp-info-cache\n";
}

}  // namespace

std::string ServerKindToString(ServerKind kind)
{
    switch (kind)
    {
    case ServerKind::GitHttp:     return "git_http";
    case ServerKind::GitSsh:      return "git_ssh";
    case ServerKind::SmbShare:    return "smb_share";
    case ServerKind::HttpService: return "http_service";
    }
    return "git_http";
}

std::string ServerKindDisplayZh(ServerKind kind)
{
    switch (kind)
    {
    case ServerKind::GitHttp:     return "HTTP(S) Git";
    case ServerKind::GitSsh:      return "SSH Git";
    case ServerKind::SmbShare:    return "SMB 共享";
    case ServerKind::HttpService: return "内网 HTTP 服务";
    }
    return "HTTP(S) Git";
}

ServerKind ParseServerKind(std::string_view text)
{
    const std::string low = ToLowerAscii(TrimAscii(text));
    if (low == "git_ssh" || low == "ssh") return ServerKind::GitSsh;
    if (low == "smb_share" || low == "smb" || low == "unc") return ServerKind::SmbShare;
    if (low == "http_service" || low == "http" || low == "web") return ServerKind::HttpService;
    return ServerKind::GitHttp;
}

std::string RepoPurposeToString(RepoPurpose purpose)
{
    return (purpose == RepoPurpose::Library) ? "library" : "project";
}

RepoPurpose ParseRepoPurpose(std::string_view text)
{
    const std::string low = ToLowerAscii(TrimAscii(text));
    return (low == "library" || low == "lib") ? RepoPurpose::Library : RepoPurpose::Project;
}

std::filesystem::path DefaultTrustedSourcesConfigPath()
{
    {
        auto& st = PolicyState();
        std::lock_guard<std::mutex> lock(st.mu);
        if (!st.config_path_override.empty())
        {
            return st.config_path_override;
        }
    }
    return ResolveDefaultTrustedSourcesPathEnv();
}

void SetTrustedSourcesConfigPathOverride(const std::filesystem::path& path)
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    st.config_path_override  = path;
    st.snapshot_initialized = false;
    st.snapshot             = {};
}

std::filesystem::path DefaultServerCacheRoot(const TrustedSourcesConfig* cfg)
{
    if (cfg && !cfg->cache_root_override.empty())
    {
        return cfg->cache_root_override;
    }
#ifdef _WIN32
    wchar_t buf[32768] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf))
    {
        return std::filesystem::path(std::wstring(buf, n)) / L"LixteenEDA" / L"ServerCache";
    }
#else
    if (const char* kicadCache = std::getenv("KICAD_CACHE_HOME"); kicadCache && *kicadCache)
    {
        return std::filesystem::path(kicadCache) / "ServerCache";
    }
    const char* home = std::getenv("HOME");
    if (home && *home)
    {
#if defined(__APPLE__)
        return std::filesystem::path(home) / "Library" / "Caches" / "LixteenEDA" / "ServerCache";
#else
        const char* xdgCache = std::getenv("XDG_CACHE_HOME");
        const std::filesystem::path base =
            (xdgCache && *xdgCache) ? std::filesystem::path(xdgCache) : (std::filesystem::path(home) / ".cache");
        return base / "LixteenEDA" / "ServerCache";
#endif
    }
#endif
    return std::filesystem::temp_directory_path() / "LixteenEDA" / "ServerCache";
}

std::filesystem::path ResolveManagedRepoCacheDir(
    const TrustedSourcesConfig& cfg,
    RepoPurpose                 purpose,
    std::string_view            name_or_url,
    std::string_view            preferred_id)
{
    const std::filesystem::path base =
        DefaultServerCacheRoot(&cfg) / (purpose == RepoPurpose::Library ? "Libraries" : "Projects");
    const std::string slug = SanitizeSlug(name_or_url, 32);
    const std::string idPart = preferred_id.empty()
                                   ? MakeStableEntryId("r", name_or_url)
                                   : SanitizeSlug(preferred_id, 24);
    return base / PathFromUtf8(slug + "_" + idPart);
}

bool LoadTrustedSourcesConfig(TrustedSourcesConfig& out_cfg, std::string* err_out)
{
    out_cfg = {};
    const std::filesystem::path cfgPath = DefaultTrustedSourcesConfigPath();
    if (cfgPath.empty())
    {
        if (err_out) *err_out = "无法定位配置文件路径。";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(cfgPath, ec) || ec)
    {
        ApplyTrustedSourcesPolicySnapshot(out_cfg);
        return true;
    }
    std::ifstream ifs(cfgPath, std::ios::binary);
    if (!ifs)
    {
        if (err_out) *err_out = "无法读取可信服务器配置文件。";
        return false;
    }
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const json parsed = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (!parsed.is_object())
    {
        if (err_out) *err_out = "可信服务器配置 JSON 格式无效。";
        return false;
    }

    if (const auto it = parsed.find("servers"); it != parsed.end() && it->is_array())
    {
        for (const auto& item : *it)
        {
            if (!item.is_object()) continue;
            TrustedServerEntry s;
            s.id                  = SafeJsonStr(item, "id");
            s.name                = SafeJsonStr(item, "name");
            s.kind                = ParseServerKind(SafeJsonStr(item, "kind"));
            s.url_or_path         = SafeJsonStr(item, "url_or_path");
            s.username            = SafeJsonStr(item, "username");
            s.ssh_key_path        = SafeJsonStr(item, "ssh_key_path");
            s.ssh_strict_host_key = SafeJsonBool(item, "ssh_strict_host_key", true);
            s.allow_projects      = SafeJsonBool(item, "allow_projects", true);
            s.allow_libraries     = SafeJsonBool(item, "allow_libraries", true);
            s.allow_ai_read       = SafeJsonBool(item, "allow_ai_read", true);
            s.enabled             = SafeJsonBool(item, "enabled", true);
            s.updated_at_utc      = SafeJsonStr(item, "updated_at_utc");
            s.last_error          = SafeJsonStr(item, "last_error");
            if (!s.url_or_path.empty())
            {
                if (s.id.empty()) s.id = MakeStableEntryId("srv", s.url_or_path);
                out_cfg.servers.push_back(std::move(s));
            }
        }
    }
    if (const auto it = parsed.find("repos"); it != parsed.end() && it->is_array())
    {
        for (const auto& item : *it)
        {
            if (!item.is_object()) continue;
            ManagedGitRepoEntry r;
            r.id                  = SafeJsonStr(item, "id");
            r.server_id           = SafeJsonStr(item, "server_id");
            r.name                = SafeJsonStr(item, "name");
            r.purpose             = ParseRepoPurpose(SafeJsonStr(item, "purpose"));
            r.remote_url          = SafeJsonStr(item, "remote_url");
            r.branch              = SafeJsonStr(item, "branch");
            r.local_dir           = SafeJsonStr(item, "local_dir");
            r.allow_ai_read       = SafeJsonBool(item, "allow_ai_read", true);
            r.lib_mount_enabled   = SafeJsonBool(item, "lib_mount_enabled", true);
            r.lib_namespace       = SafeJsonStr(item, "lib_namespace");
            r.last_sync_utc       = SafeJsonStr(item, "last_sync_utc");
            r.last_commit         = SafeJsonStr(item, "last_commit");
            r.last_branch         = SafeJsonStr(item, "last_branch");
            r.last_status_summary = SafeJsonStr(item, "last_status_summary");
            if (!r.remote_url.empty() || !r.local_dir.empty())
            {
                if (r.id.empty()) r.id = MakeStableEntryId("repo", r.remote_url);
                out_cfg.repos.push_back(std::move(r));
            }
        }
    }
    const std::string cacheOv = SafeJsonStr(parsed, "cache_root_override");
    if (!cacheOv.empty())
    {
        out_cfg.cache_root_override = PathFromUtf8(cacheOv);
    }
    ApplyTrustedSourcesPolicySnapshot(out_cfg);
    return true;
}

bool SaveTrustedSourcesConfig(const TrustedSourcesConfig& cfg, std::string* err_out)
{
    const std::filesystem::path cfgPath = DefaultTrustedSourcesConfigPath();
    if (cfgPath.empty())
    {
        if (err_out) *err_out = "无法定位配置文件路径。";
        return false;
    }

    json serversJ = json::array();
    for (const auto& s : cfg.servers)
    {
        serversJ.push_back({
            {"id", s.id.empty() ? MakeStableEntryId("srv", s.url_or_path) : s.id},
            {"name", s.name},
            {"kind", ServerKindToString(s.kind)},
            {"url_or_path", s.url_or_path},
            {"username", s.username},
            {"ssh_key_path", s.ssh_key_path},
            {"ssh_strict_host_key", s.ssh_strict_host_key},
            {"allow_projects", s.allow_projects},
            {"allow_libraries", s.allow_libraries},
            {"allow_ai_read", s.allow_ai_read},
            {"enabled", s.enabled},
            {"updated_at_utc", s.updated_at_utc},
            {"last_error", s.last_error},
        });
    }
    json reposJ = json::array();
    for (const auto& r : cfg.repos)
    {
        reposJ.push_back({
            {"id", r.id.empty() ? MakeStableEntryId("repo", r.remote_url) : r.id},
            {"server_id", r.server_id},
            {"name", r.name},
            {"purpose", RepoPurposeToString(r.purpose)},
            {"remote_url", r.remote_url},
            {"branch", r.branch},
            {"local_dir", r.local_dir},
            {"allow_ai_read", r.allow_ai_read},
            {"lib_mount_enabled", r.lib_mount_enabled},
            {"lib_namespace", r.lib_namespace},
            {"last_sync_utc", r.last_sync_utc},
            {"last_commit", r.last_commit},
            {"last_branch", r.last_branch},
            {"last_status_summary", r.last_status_summary},
        });
    }

    json root = {
        {"schema_version", 1},
        {"servers", std::move(serversJ)},
        {"repos", std::move(reposJ)},
    };
    if (!cfg.cache_root_override.empty())
    {
        root["cache_root_override"] = PathToUtf8(cfg.cache_root_override);
    }

    std::error_code ec;
    std::filesystem::create_directories(cfgPath.parent_path(), ec);
    const std::filesystem::path tmpPath = cfgPath.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            if (err_out) *err_out = "无法写入可信服务器配置临时文件。";
            return false;
        }
        const std::string dumped = root.dump(2) + "\n";
        ofs.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
        if (!ofs)
        {
            if (err_out) *err_out = "写入可信服务器配置失败。";
            return false;
        }
    }
    std::filesystem::rename(tmpPath, cfgPath, ec);
    if (ec)
    {
        std::filesystem::remove(cfgPath, ec);
        ec.clear();
        std::filesystem::rename(tmpPath, cfgPath, ec);
        if (ec)
        {
            std::filesystem::remove(tmpPath, ec);
            if (err_out) *err_out = "保存可信服务器配置文件重命名失败。";
            return false;
        }
    }
    ApplyTrustedSourcesPolicySnapshot(cfg);
    return true;
}

void ApplyTrustedSourcesPolicySnapshot(const TrustedSourcesConfig& cfg)
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    st.snapshot             = cfg;
    st.snapshot_initialized = true;
}

TrustedSourcesConfig GetActiveTrustedSourcesSnapshot()
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    EnsureSnapshotLoadedLocked(st);
    return st.snapshot;
}

void SetServerCredentialPrefixOverrideForTest(const std::wstring& prefix)
{
    auto& st = PolicyState();
    std::lock_guard<std::mutex> lock(st.mu);
    st.cred_prefix_override = prefix;
}

bool StoreServerCredential(
    std::string_view server_id,
    std::string_view username,
    std::string_view secret_token,
    std::string*     err_out)
{
    const std::string secret = TrimAscii(secret_token);
    if (server_id.empty() || secret.empty())
    {
        if (err_out) *err_out = "服务器 ID 或令牌不能为空。";
        return false;
    }
#ifdef _WIN32
    const std::wstring target   = BuildServerCredTarget(server_id);
    const std::wstring userWide = Utf8ToWide(TrimAscii(username));

    CREDENTIALW cred{};
    cred.Type               = CRED_TYPE_GENERIC;
    cred.TargetName         = const_cast<LPWSTR>(target.c_str());
    cred.UserName           = userWide.empty() ? nullptr : const_cast<LPWSTR>(userWide.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(secret.size());
    cred.CredentialBlob     = reinterpret_cast<LPBYTE>(const_cast<char*>(secret.data()));
    cred.Persist            = CRED_PERSIST_LOCAL_MACHINE;

    if (CredWriteW(&cred, 0) != TRUE)
    {
        if (err_out)
        {
            *err_out = "写入 Windows 凭据管理器失败 (err=" + std::to_string(GetLastError()) + ")";
        }
        return false;
    }
    return true;
#else
    bool              isOverride = false;
    const std::string prefix     = ResolveServerCredPrefixUtf8(&isOverride);
    const std::string target     = BuildServerCredTargetUtf8(server_id);
    const std::string cleanUser  = TrimAscii(username);
    const json        entry      = {{"username", cleanUser}, {"secret", secret}};

    std::lock_guard<std::mutex> lock(PosixServerVaultMutex());
    const std::filesystem::path vaultPath = PosixServerVaultPathLocked(isOverride, prefix);
#if defined(__APPLE__)
    if (!ShouldUseMacServerFileVaultOnly(isOverride))
    {
        if (MacKeychainWriteServerCred(target, entry.dump()))
        {
            json vault = LoadPosixServerVaultLocked(vaultPath);
            if (vault.contains(target))
            {
                vault.erase(target);
                (void)SavePosixServerVaultLocked(vaultPath, vault);
            }
            return true;
        }
    }
#endif
    json vault    = LoadPosixServerVaultLocked(vaultPath);
    vault[target] = entry;
    if (!SavePosixServerVaultLocked(vaultPath, vault))
    {
        if (err_out)
        {
#if defined(__APPLE__)
            *err_out = "写入 macOS 钥匙串及本地服务器凭据库失败。";
#else
            *err_out = "写入本地服务器凭据库失败。";
#endif
        }
        return false;
    }
    return true;
#endif
}

bool LoadServerCredential(
    std::string_view server_id,
    std::string*     out_username,
    std::string*     out_secret,
    std::string*     err_out)
{
    if (out_username) out_username->clear();
    if (out_secret) out_secret->clear();
    if (server_id.empty())
    {
        if (err_out) *err_out = "服务器 ID 不能为空。";
        return false;
    }
#ifdef _WIN32
    const std::wstring target = BuildServerCredTarget(server_id);
    PCREDENTIALW       raw    = nullptr;
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &raw) != TRUE || !raw)
    {
        if (err_out) *err_out = "系统凭据管理器中未找到该服务器凭据。";
        return false;
    }
    if (out_username && raw->UserName)
    {
        *out_username = WideToUtf8(raw->UserName);
    }
    if (out_secret && raw->CredentialBlob && raw->CredentialBlobSize > 0)
    {
        out_secret->assign(reinterpret_cast<const char*>(raw->CredentialBlob), raw->CredentialBlobSize);
    }
    CredFree(raw);
    return !out_secret || !out_secret->empty();
#else
    bool              isOverride = false;
    const std::string prefix     = ResolveServerCredPrefixUtf8(&isOverride);
    const std::string target     = BuildServerCredTargetUtf8(server_id);

    std::lock_guard<std::mutex> lock(PosixServerVaultMutex());
#if defined(__APPLE__)
    if (!ShouldUseMacServerFileVaultOnly(isOverride))
    {
        std::string payload;
        if (MacKeychainReadServerCred(target, payload) && !payload.empty())
        {
            const json parsed = json::parse(payload, nullptr, false);
            if (parsed.is_object())
            {
                const std::string user   = SafeJsonStr(parsed, "username");
                const std::string secret = SafeJsonStr(parsed, "secret");
                if (!secret.empty())
                {
                    if (out_username) *out_username = user;
                    if (out_secret) *out_secret = secret;
                    return true;
                }
            }
            else
            {
                if (out_secret) *out_secret = payload;
                return true;
            }
        }
    }
#endif
    const std::filesystem::path vaultPath = PosixServerVaultPathLocked(isOverride, prefix);
    const json                  vault     = LoadPosixServerVaultLocked(vaultPath);
    if (!vault.contains(target) || !vault[target].is_object())
    {
        if (err_out) *err_out = "系统凭据管理器中未找到该服务器凭据。";
        return false;
    }
    const std::string user   = SafeJsonStr(vault[target], "username");
    const std::string secret = SafeJsonStr(vault[target], "secret");
    if (secret.empty())
    {
        if (err_out) *err_out = "系统凭据管理器中未找到该服务器凭据。";
        return false;
    }
    if (out_username) *out_username = user;
    if (out_secret) *out_secret = secret;
    return true;
#endif
}

bool HasServerCredential(std::string_view server_id)
{
    std::string secret;
    return LoadServerCredential(server_id, nullptr, &secret, nullptr);
}

bool DeleteServerCredential(std::string_view server_id, std::string* err_out)
{
    if (server_id.empty())
    {
        return true;
    }
#ifdef _WIN32
    const std::wstring target = BuildServerCredTarget(server_id);
    if (CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) != TRUE)
    {
        const DWORD err = GetLastError();
        if (err == ERROR_NOT_FOUND)
        {
            return true;
        }
        if (err_out) *err_out = "删除系统凭据失败 (err=" + std::to_string(err) + ")";
        return false;
    }
    return true;
#else
    bool              isOverride = false;
    const std::string prefix     = ResolveServerCredPrefixUtf8(&isOverride);
    const std::string target     = BuildServerCredTargetUtf8(server_id);

    std::lock_guard<std::mutex> lock(PosixServerVaultMutex());
#if defined(__APPLE__)
    if (!ShouldUseMacServerFileVaultOnly(isOverride))
    {
        MacKeychainDeleteServerCred(target);
    }
#endif
    const std::filesystem::path vaultPath = PosixServerVaultPathLocked(isOverride, prefix);
    json                        vault     = LoadPosixServerVaultLocked(vaultPath);
    if (vault.contains(target))
    {
        vault.erase(target);
        if (!SavePosixServerVaultLocked(vaultPath, vault))
        {
            if (err_out) *err_out = "删除本地服务器凭据失败。";
            return false;
        }
    }
    return true;
#endif
}

bool IsNetworkOrUncPathSpec(std::string_view path_utf8)
{
    const std::string s = TrimAscii(path_utf8);
    if (s.size() < 2)
    {
        return false;
    }
    const bool isSlash = (s[0] == '\\' || s[0] == '/') && (s[1] == '\\' || s[1] == '/');
    if (!isSlash)
    {
        return false;
    }
    if (s.size() >= 7 && s[2] == '?' && (s[3] == '\\' || s[3] == '/') &&
        std::isalpha(static_cast<unsigned char>(s[4])) && s[5] == ':' &&
        (s[6] == '\\' || s[6] == '/'))
    {
        return false;  // \\?\C:\... local long path
    }
    return true;
}

bool ValidateGitRemoteSpec(std::string_view spec, std::string* err_out)
{
    const std::string s = TrimAscii(spec);
    if (s.empty())
    {
        if (err_out) *err_out = "仓库地址或目录路径不能为空。";
        return false;
    }
    if (s.front() == '-')
    {
        if (err_out) *err_out = "非法仓库地址（禁止以 '-' 开头防止参数注入）。";
        return false;
    }
    for (unsigned char c : s)
    {
        if (std::iscntrl(c) || c == '\n' || c == '\r' || c == '\0')
        {
            if (err_out) *err_out = "仓库地址包含非法控制字符。";
            return false;
        }
    }
    const std::string low = ToLowerAscii(s);
    if (low.starts_with("ext::") || low.starts_with("fd::") || low.starts_with("git::"))
    {
        if (err_out) *err_out = "安全策略已禁止危险 Git 传输前缀 (ext:: / fd::)。";
        return false;
    }
    if (low.starts_with("http://") || low.starts_with("https://"))
    {
        const ParsedHttpUrl parsed = ParseHttpUrlNormalized(s);
        if (parsed.has_userinfo)
        {
            if (err_out) *err_out = "禁止在 URL 中直接明文嵌入用户名或密码，请在“凭据管理器”中安全保存 PAT/密码。";
            return false;
        }
        if (!parsed.valid)
        {
            if (err_out) *err_out = "HTTP(S) Git 地址格式无效。";
            return false;
        }
        return true;
    }
    if (low.starts_with("ssh://") ||
        (s.find('@') != std::string::npos && s.find(':') != std::string::npos &&
         s.find("://") == std::string::npos))
    {
        const ParsedSshSpec ssh = ParseSshRemoteSpec(s);
        if (!ssh.valid || s.find_first_of(" \t;|&`$") != std::string::npos)
        {
            if (err_out) *err_out = "SSH Git 地址格式无效或包含空白/特殊字符。";
            return false;
        }
        return true;
    }
    if (s.find("://") != std::string::npos && !low.starts_with("file://"))
    {
        if (err_out) *err_out = "不支持该 Git 协议；请使用 https://、http://、ssh://、git@host:path 或 SMB/本地目录。";
        return false;
    }
    if (low.starts_with("file://"))
    {
        if (err_out) *err_out = "请直接填写本地路径或受信任的 UNC (\\\\server\\share) 路径，无需 file:// 前缀。";
        return false;
    }
    if (IsNetworkOrUncPathSpec(s))
    {
        const std::wstring key = NormalizePathKeyLexical(PathFromUtf8(s));
        if (HasInvalidUncShareRoot(key))
        {
            if (err_out) *err_out = "UNC 共享路径必须完整指定共享名（如 \\\\server\\share）。";
            return false;
        }
    }
    return true;
}

bool ValidateSshKeyPath(std::string_view path_utf8, std::string* err_out)
{
    const std::string s = TrimAscii(path_utf8);
    if (s.empty())
    {
        return true;
    }
    if (s.find_first_of("\r\n\"';&|`$%") != std::string::npos)
    {
        if (err_out) *err_out = "SSH 私钥路径包含不安全字符，已拒绝使用。";
        return false;
    }
    if (IsNetworkOrUncPathSpec(s))
    {
        if (err_out) *err_out = "SSH 私钥不允许放在网络共享路径中，请存放在本机用户目录下。";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(PathFromUtf8(s), ec) || ec)
    {
        if (err_out) *err_out = "找不到指定的 SSH 私钥文件: " + s;
        return false;
    }
    return true;
}

std::string MakeStableEntryId(std::string_view prefix, std::string_view seed)
{
    const std::uint64_t h = Fnv1a64(seed);
    char                hex[17] = {};
    std::snprintf(hex, sizeof(hex), "%08llx", static_cast<unsigned long long>(h & 0xffffffffULL));
    return SanitizeSlug(prefix, 12) + "_" + SanitizeSlug(seed, 20) + "_" + hex;
}

const TrustedServerEntry* FindMatchingServerForRemote(
    const TrustedSourcesConfig& cfg,
    std::string_view            remote_url_or_path)
{
    const std::string s   = TrimAscii(remote_url_or_path);
    const std::string low = ToLowerAscii(s);
    if (s.empty())
    {
        return nullptr;
    }

    if (low.starts_with("http://") || low.starts_with("https://"))
    {
        for (const auto& srv : cfg.servers)
        {
            if (MatchHttpServerEntry(srv, s, false, true))
            {
                return &srv;
            }
        }
        return nullptr;
    }

    const ParsedSshSpec candSsh = ParseSshRemoteSpec(s);
    if (candSsh.valid)
    {
        for (const auto& srv : cfg.servers)
        {
            if (!srv.enabled || srv.kind != ServerKind::GitSsh) continue;
            const ParsedSshSpec srvSsh = ParseSshRemoteSpec(srv.url_or_path);
            if (srvSsh.valid && srvSsh.host == candSsh.host && srvSsh.port == candSsh.port)
            {
                const std::string basePath = NormalizeGitPathSuffix(srvSsh.path);
                const std::string candPath = NormalizeGitPathSuffix(candSsh.path);
                if (basePath.empty() || basePath == "/" || candPath == basePath ||
                    candPath.starts_with(basePath + "/"))
                {
                    return &srv;
                }
            }
        }
        return nullptr;
    }

    for (const auto& srv : cfg.servers)
    {
        if (MatchSmbServerEntry(srv, s, false))
        {
            return &srv;
        }
    }
    return nullptr;
}

bool IsGitRemoteTrustedByConfig(
    const TrustedSourcesConfig& cfg,
    std::string_view            remote_url_or_path,
    std::string*                matched_server_id)
{
    if (matched_server_id) matched_server_id->clear();
    if (!ValidateGitRemoteSpec(remote_url_or_path))
    {
        return false;
    }
    if (const auto* srv = FindMatchingServerForRemote(cfg, remote_url_or_path))
    {
        if (matched_server_id) *matched_server_id = srv->id;
        return true;
    }
    // Plain non-UNC local disk repositories (e.g. D:\Repos\BoardA) do not leak network auth;
    // UNC network shares MUST match a trusted SMB server entry above.
    const std::string s   = TrimAscii(remote_url_or_path);
    const std::string low = ToLowerAscii(s);
    if (!low.starts_with("http://") && !low.starts_with("https://") &&
        !ParseSshRemoteSpec(s).valid && !IsNetworkOrUncPathSpec(s))
    {
        return true;
    }
    return false;
}

bool IsHttpUrlAllowedByTrustedServers(
    const TrustedSourcesConfig& cfg,
    std::string_view            url,
    bool                        require_ai_read,
    std::string*                matched_server_id)
{
    if (matched_server_id) matched_server_id->clear();
    const ParsedHttpUrl cand = ParseHttpUrlNormalized(url);
    if (!cand.valid)
    {
        return false;
    }
    for (const auto& srv : cfg.servers)
    {
        if (MatchHttpServerEntry(srv, url, require_ai_read, true))
        {
            if (matched_server_id) *matched_server_id = srv.id;
            return true;
        }
    }
    return false;
}

bool IsLocalOrSmbPathAllowedByTrustedSources(
    const TrustedSourcesConfig& cfg,
    std::string_view            path_utf8,
    bool                        require_ai_read)
{
    bool isNet = false;
    const std::wstring childKey = CanonicalPathKeyForPolicy(path_utf8, &isNet);
    if (childKey.empty())
    {
        return false;
    }
    if (isNet && HasInvalidUncShareRoot(childKey))
    {
        return false;
    }

    for (const auto& srv : cfg.servers)
    {
        if (MatchSmbServerEntry(srv, path_utf8, require_ai_read))
        {
            return true;
        }
    }
    if (isNet)
    {
        // Unknown UNC share never matches managed local_dir entries.
        return false;
    }
    for (const auto& repo : cfg.repos)
    {
        if (require_ai_read && !repo.allow_ai_read)
        {
            continue;
        }
        if (TrimAscii(repo.local_dir).empty())
        {
            continue;
        }
        bool repoNet = false;
        const std::wstring rootKey = CanonicalPathKeyForPolicy(repo.local_dir, &repoNet);
        if (!repoNet && PathKeyIsWithin(childKey, rootKey))
        {
            return true;
        }
    }
    return false;
}

bool IsHttpUrlInActiveTrustedPolicy(std::string_view url, bool require_ai_read)
{
    const TrustedSourcesConfig snap = GetActiveTrustedSourcesSnapshot();
    return IsHttpUrlAllowedByTrustedServers(snap, url, require_ai_read);
}

bool IsHttpConnectedIpAllowedForTrustedUrl(std::string_view url, std::string_view connected_ip)
{
    if (connected_ip.empty())
    {
        return true;
    }
    if (!lixteen::ai::IsNonPublicIpAddressLiteral(connected_ip))
    {
        return true;
    }

    const ParsedHttpUrl cand = ParseHttpUrlNormalized(url);
    if (!cand.valid)
    {
        return false;
    }

    const TrustedSourcesConfig snap = GetActiveTrustedSourcesSnapshot();
    std::string                srvId;
    if (!IsHttpUrlAllowedByTrustedServers(snap, url, false, &srvId))
    {
        return false;
    }

    const std::string ipLow = ToLowerAscii(TrimAscii(connected_ip));
    const bool        isLoopbackIp =
        ipLow == "::1" || ipLow == "0:0:0:0:0:0:0:1" || ipLow.starts_with("127.") ||
        ipLow.starts_with("::ffff:127.");
    const bool isLinkLocalIp =
        ipLow.starts_with("169.254.") || ipLow.starts_with("::ffff:169.254.") ||
        ipLow.starts_with("fe80:") || ipLow.starts_with("fe9") || ipLow.starts_with("fea") ||
        ipLow.starts_with("feb");

    for (const auto& srv : snap.servers)
    {
        if (srv.id != srvId) continue;
        const ParsedHttpUrl srvUrl = ParseHttpUrlNormalized(srv.url_or_path);
        if (!srvUrl.valid) continue;

        if (isLinkLocalIp)
        {
            // Refuse link-local / cloud-metadata DNS rebinding unless the user literally entered that exact IP.
            return srvUrl.host == ipLow;
        }
        if (isLoopbackIp)
        {
            return srvUrl.host == "localhost" || srvUrl.host == "127.0.0.1" ||
                   srvUrl.host == "::1" || srvUrl.host == ipLow;
        }
        return true;  // Explicit trusted private RFC1918 / ULA host allowed
    }
    return false;
}

bool IsPathInActiveTrustedPolicy(std::string_view path_utf8, bool require_ai_read)
{
    const TrustedSourcesConfig snap = GetActiveTrustedSourcesSnapshot();
    return IsLocalOrSmbPathAllowedByTrustedSources(snap, path_utf8, require_ai_read);
}

std::vector<std::string> ListAiReadableTrustedRoots()
{
    const TrustedSourcesConfig snap = GetActiveTrustedSourcesSnapshot();
    std::vector<std::string>   out;
    for (const auto& srv : snap.servers)
    {
        if (!srv.enabled || !srv.allow_ai_read || srv.url_or_path.empty()) continue;
        out.push_back(srv.name.empty() ? srv.url_or_path
                                       : (srv.name + ": " + srv.url_or_path));
    }
    for (const auto& repo : snap.repos)
    {
        if (!repo.allow_ai_read || repo.local_dir.empty()) continue;
        out.push_back((repo.name.empty() ? repo.remote_url : repo.name) + " -> " + repo.local_dir);
    }
    return out;
}

bool DetectGitExecutable(std::filesystem::path& out_git_exe, std::string* out_version)
{
    out_git_exe.clear();
    if (out_version) out_version->clear();
#ifdef _WIN32
    wchar_t foundBuf[32768] = {};
    if (SearchPathW(nullptr, L"git.exe", nullptr, static_cast<DWORD>(std::size(foundBuf)), foundBuf, nullptr) > 0)
    {
        out_git_exe = foundBuf;
    }
    else
    {
        const wchar_t* candidates[] = {
            L"C:\\Program Files\\Git\\cmd\\git.exe",
            L"C:\\Program Files (x86)\\Git\\cmd\\git.exe",
            L"C:\\Program Files\\Git\\bin\\git.exe",
        };
        std::error_code ec;
        for (const auto* c : candidates)
        {
            if (std::filesystem::is_regular_file(c, ec) && !ec)
            {
                out_git_exe = c;
                break;
            }
        }
        if (out_git_exe.empty())
        {
            wchar_t localApp[32768] = {};
            const DWORD n = GetEnvironmentVariableW(
                L"LOCALAPPDATA", localApp, static_cast<DWORD>(std::size(localApp)));
            if (n > 0 && n < std::size(localApp))
            {
                const std::filesystem::path p =
                    std::filesystem::path(std::wstring(localApp, n)) / L"Programs" / L"Git" / L"cmd" / L"git.exe";
                if (std::filesystem::is_regular_file(p, ec) && !ec)
                {
                    out_git_exe = p;
                }
            }
        }
    }
    if (out_git_exe.empty())
    {
        return false;
    }
    if (out_version)
    {
        // Query version safely with --version directly
        STARTUPINFOW si{};
        si.cb          = sizeof(si);
        si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        HANDLE rPipe = nullptr, wPipe = nullptr;
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        if (CreatePipe(&rPipe, &wPipe, &sa, 0))
        {
            SetHandleInformation(rPipe, HANDLE_FLAG_INHERIT, 0);
            si.hStdOutput = wPipe;
            si.hStdError  = wPipe;
            std::wstring cmd = QuoteWin32CmdArg(out_git_exe.wstring()) + L" --version";
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                               nullptr, nullptr, &si, &pi))
            {
                CloseHandle(wPipe);
                wPipe = nullptr;
                WaitForSingleObject(pi.hProcess, 5000);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                char buf[512] = {};
                DWORD got = 0;
                if (ReadFile(rPipe, buf, sizeof(buf) - 1, &got, nullptr) && got > 0)
                {
                    *out_version = TrimAscii(std::string(buf, buf + got));
                }
            }
            if (wPipe) CloseHandle(wPipe);
            CloseHandle(rPipe);
        }
    }
    return true;
#else
    std::vector<std::filesystem::path> candidates;
    if (const char* pathEnv = std::getenv("PATH"); pathEnv && *pathEnv)
    {
        std::string_view sv(pathEnv);
        while (!sv.empty())
        {
            const std::size_t sep = sv.find(':');
            const std::string_view dir =
                (sep == std::string_view::npos) ? sv : sv.substr(0, sep);
            if (!dir.empty())
            {
                candidates.push_back(std::filesystem::path(dir) / "git");
            }
            if (sep == std::string_view::npos) break;
            sv.remove_prefix(sep + 1);
        }
    }
    candidates.push_back("/opt/homebrew/bin/git");
    candidates.push_back("/usr/local/bin/git");
    candidates.push_back("/usr/bin/git");

    std::set<std::string> seen;
    std::error_code       ec;
    for (const auto& cand : candidates)
    {
        const std::string candStr = cand.string();
        if (!seen.insert(candStr).second) continue;
        ec.clear();
        if (!std::filesystem::is_regular_file(cand, ec) || ec) continue;
        if (::access(candStr.c_str(), X_OK) != 0) continue;

        // Probe --version so macOS /usr/bin/git Xcode CLT shim doesn't falsely report installed
        const GitCommandResult probe =
            RunPosixExecWithCapture(cand, {candStr, "--version"}, {}, {}, 5000);
        if (probe.ok)
        {
            out_git_exe = cand;
            if (out_version)
            {
                *out_version = TrimAscii(probe.stdout_text.empty() ? probe.stderr_text
                                                                   : probe.stdout_text);
            }
            return true;
        }
    }
    return false;
#endif
}

GitCommandResult TestServerConnection(const TrustedServerEntry& server, int timeout_ms)
{
    GitCommandResult res;
    if (server.url_or_path.empty())
    {
        res.error_message = "服务器地址或路径不能为空。";
        return res;
    }

    if (server.kind == ServerKind::SmbShare)
    {
        const std::string pathTrim = TrimAscii(server.url_or_path);
        const bool isNet = IsNetworkOrUncPathSpec(pathTrim);
        if (isNet)
        {
            const std::wstring key = NormalizePathKeyLexical(PathFromUtf8(pathTrim));
            if (HasInvalidUncShareRoot(key))
            {
                res.error_message = "SMB/UNC 路径必须包含共享名，例如 \\\\server\\share。";
                return res;
            }
        }
        std::error_code ec;
        const std::filesystem::path p = PathFromUtf8(pathTrim);
        if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec))
        {
            res.ok          = true;
            res.exit_code   = 0;
            res.stdout_text = "SMB 共享目录可达: " + pathTrim;
        }
        else
        {
            res.error_message = "无法访问共享目录（请确认网络连通性与 Windows 共享权限）: " + pathTrim;
        }
        return res;
    }

    if (server.kind == ServerKind::HttpService)
    {
        const ParsedHttpUrl parsed = ParseHttpUrlNormalized(server.url_or_path);
        if (!parsed.valid)
        {
            res.error_message = "HTTP(S) 服务 URL 格式无效（且不允许 URL 内嵌密码）。";
            return res;
        }
        lixteen::ai::AiHttpRequest req;
        req.method               = "GET";
        req.url                  = server.url_or_path;
        req.timeout_seconds      = (std::max)(5, timeout_ms / 1000);
        req.public_internet_only = false;
        const auto httpResp      = lixteen::ai::DefaultWinHttpTransport(req, nullptr);
        if (!httpResp.transport_ok)
        {
            res.error_message = httpResp.error_message.empty()
                                    ? "无法连接目标 HTTP 服务。"
                                    : httpResp.error_message;
            return res;
        }
        res.ok          = (httpResp.status_code >= 200 && httpResp.status_code < 500);
        res.exit_code   = httpResp.status_code;
        res.stdout_text = "HTTP 响应状态码: " + std::to_string(httpResp.status_code);
        if (!res.ok)
        {
            res.error_message = res.stdout_text;
        }
        return res;
    }

    std::string specErr;
    if (!ValidateGitRemoteSpec(server.url_or_path, &specErr))
    {
        res.error_message = specErr;
        return res;
    }
    return RunGitProcess({"ls-remote", "--heads", "--", server.url_or_path}, {}, &server, timeout_ms);
}

GitCommandResult InspectGitWorkingTree(const std::filesystem::path& repo_dir, int timeout_ms)
{
    GitCommandResult res;
    if (!IsGitDirectoryOrBareRepo(repo_dir))
    {
        res.ok                  = std::filesystem::is_directory(repo_dir);
        res.discovered_projects = DiscoverProjectsInDirectory(repo_dir);
        res.stdout_text         = res.ok ? "托管本地缓存目录（非 Git 仓库）" : "";
        if (!res.ok)
        {
            res.error_message = "本地工作区目录不存在: " + PathToUtf8(repo_dir);
        }
        return res;
    }

    const GitCommandResult stRes =
        RunGitProcess({"status", "--porcelain=v1", "-b"}, repo_dir, nullptr, timeout_ms);
    if (!stRes.ok)
    {
        return stRes;
    }
    res.ok        = true;
    res.exit_code = 0;

    std::istringstream iss(stRes.stdout_text);
    std::string        line;
    while (std::getline(iss, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("## "))
        {
            std::string br = line.substr(3);
            const std::size_t dots = br.find("...");
            if (dots != std::string::npos) br = br.substr(0, dots);
            const std::size_t brk = br.find(" [");
            if (brk != std::string::npos) br = br.substr(0, brk);
            res.current_branch = TrimAscii(br);
        }
        else if (line.size() >= 4)
        {
            res.changed_files.push_back(line);
        }
    }

    const GitCommandResult logRes =
        RunGitProcess({"log", "-1", "--format=%h%n%s"}, repo_dir, nullptr, timeout_ms);
    if (logRes.ok)
    {
        std::istringstream lss(logRes.stdout_text);
        std::getline(lss, res.head_commit);
        std::getline(lss, res.head_subject);
        res.head_commit  = TrimAscii(res.head_commit);
        res.head_subject = TrimAscii(res.head_subject);
    }

    const GitCommandResult origRes =
        RunGitProcess({"config", "--get", "remote.origin.url"}, repo_dir, nullptr, 5000);
    if (origRes.ok)
    {
        res.remote_origin_url = TrimAscii(origRes.stdout_text);
    }

    res.discovered_projects = DiscoverProjectsInDirectory(repo_dir);
    return res;
}

GitCommandResult CloneOrPullManagedRepo(
    const TrustedSourcesConfig& cfg,
    ManagedGitRepoEntry&        in_out_repo,
    int                         timeout_ms)
{
    GitCommandResult res;
    std::string      specErr;
    if (!ValidateGitRemoteSpec(in_out_repo.remote_url, &specErr))
    {
        res.error_message = specErr;
        return res;
    }

    std::string matchedSrvId;
    if (!IsGitRemoteTrustedByConfig(cfg, in_out_repo.remote_url, &matchedSrvId))
    {
        res.error_message = "安全策略已阻止访问未授权的远程仓库或 SMB 共享："
                            "请先在「可信服务器」中添加并启用对应服务器，或改用本机非共享路径。";
        return res;
    }
    if (in_out_repo.server_id.empty())
    {
        in_out_repo.server_id = matchedSrvId;
    }

    const TrustedServerEntry* srvPtr = nullptr;
    for (const auto& s : cfg.servers)
    {
        if (s.id == in_out_repo.server_id || s.id == matchedSrvId)
        {
            srvPtr = &s;
            break;
        }
    }

    if (in_out_repo.id.empty())
    {
        in_out_repo.id = MakeStableEntryId("repo", in_out_repo.remote_url);
    }
    if (TrimAscii(in_out_repo.local_dir).empty())
    {
        const std::string seedName =
            in_out_repo.name.empty() ? in_out_repo.remote_url : in_out_repo.name;
        in_out_repo.local_dir = PathToUtf8(ResolveManagedRepoCacheDir(
            cfg, in_out_repo.purpose, seedName, in_out_repo.id));
    }

    const std::filesystem::path localDir = PathFromUtf8(in_out_repo.local_dir);
    std::error_code             ec;

    // Non-Git SMB/local directory fallback: mirror cleanly into managed local cache.
    const bool remoteLooksHttpOrSsh =
        ToLowerAscii(TrimAscii(in_out_repo.remote_url)).starts_with("http://") ||
        ToLowerAscii(TrimAscii(in_out_repo.remote_url)).starts_with("https://") ||
        ParseSshRemoteSpec(in_out_repo.remote_url).valid;
    if (!remoteLooksHttpOrSsh)
    {
        const std::filesystem::path remoteDir = PathFromUtf8(TrimAscii(in_out_repo.remote_url));
        if (std::filesystem::is_directory(remoteDir, ec) && !IsGitDirectoryOrBareRepo(remoteDir))
        {
            std::size_t copied = 0;
            std::string syncErr;
            if (!SyncNonGitDirectoryMirror(remoteDir, localDir, copied, syncErr))
            {
                res.error_message = syncErr;
                return res;
            }
            in_out_repo.last_sync_utc       = CurrentUtcIsoString();
            in_out_repo.last_status_summary = "已同步共享目录 (" + std::to_string(copied) + " 项更新)";
            res.ok                          = true;
            res.exit_code                   = 0;
            res.stdout_text                 = in_out_repo.last_status_summary;
            res.discovered_projects         = DiscoverProjectsInDirectory(localDir);
            return res;
        }
    }

    if (IsGitDirectoryOrBareRepo(localDir))
    {
        std::vector<std::string> pullArgs = {"pull", "--ff-only"};
        if (!TrimAscii(in_out_repo.branch).empty())
        {
            const std::string br = TrimAscii(in_out_repo.branch);
            if (br.front() == '-')
            {
                res.error_message = "非法分支名。";
                return res;
            }
            pullArgs.push_back("origin");
            pullArgs.push_back(br);
        }
        res = RunGitProcess(pullArgs, localDir, srvPtr, timeout_ms);
    }
    else
    {
        std::filesystem::create_directories(localDir.parent_path(), ec);
        std::vector<std::string> cloneArgs = {"clone"};
        if (!TrimAscii(in_out_repo.branch).empty())
        {
            const std::string br = TrimAscii(in_out_repo.branch);
            if (br.front() == '-')
            {
                res.error_message = "非法分支名。";
                return res;
            }
            cloneArgs.push_back("--branch");
            cloneArgs.push_back(br);
        }
        cloneArgs.push_back("--");
        cloneArgs.push_back(TrimAscii(in_out_repo.remote_url));
        cloneArgs.push_back(PathToUtf8(localDir));
        res = RunGitProcess(cloneArgs, localDir.parent_path(), srvPtr, timeout_ms);
    }

    if (!res.ok)
    {
        return res;
    }

    const GitCommandResult statusRes = InspectGitWorkingTree(localDir, 15000);
    if (statusRes.ok)
    {
        res.current_branch      = statusRes.current_branch;
        res.head_commit         = statusRes.head_commit;
        res.head_subject        = statusRes.head_subject;
        res.changed_files       = statusRes.changed_files;
        res.discovered_projects = statusRes.discovered_projects;

        in_out_repo.last_branch = statusRes.current_branch;
        in_out_repo.last_commit = statusRes.head_commit;
    }
    else
    {
        res.discovered_projects = DiscoverProjectsInDirectory(localDir);
    }
    in_out_repo.last_sync_utc = CurrentUtcIsoString();
    in_out_repo.last_status_summary =
        "已同步 (" +
        (in_out_repo.last_commit.empty() ? std::string("HEAD") : in_out_repo.last_commit) + ")";
    return res;
}

GitCommandResult CommitAndPushManagedRepo(
    const TrustedSourcesConfig& cfg,
    ManagedGitRepoEntry&        in_out_repo,
    std::string_view            commit_message,
    bool                        create_kicad_gitignore_if_missing,
    int                         timeout_ms)
{
    GitCommandResult res;
    const std::string msg = TrimAscii(commit_message);
    if (msg.empty())
    {
        res.error_message = "提交说明 (Commit Message) 不能为空。";
        return res;
    }

    const std::filesystem::path localDir = PathFromUtf8(in_out_repo.local_dir);
    if (!IsGitDirectoryOrBareRepo(localDir))
    {
        res.error_message = "当前本地目录不是 Git 工作区（若是纯 SMB 共享目录，请先在服务器创建 Git 仓库）。";
        return res;
    }

    std::string matchedSrvId = in_out_repo.server_id;
    if (!in_out_repo.remote_url.empty() &&
        !IsGitRemoteTrustedByConfig(cfg, in_out_repo.remote_url, &matchedSrvId))
    {
        res.error_message = "安全策略阻止向未授权远程服务器推送。";
        return res;
    }
    const TrustedServerEntry* srvPtr = nullptr;
    for (const auto& s : cfg.servers)
    {
        if (s.id == in_out_repo.server_id || s.id == matchedSrvId)
        {
            srvPtr = &s;
            break;
        }
    }

    if (create_kicad_gitignore_if_missing)
    {
        EnsureKicadGitIgnore(localDir);
    }

    const GitCommandResult addRes = RunGitProcess({"add", "-A"}, localDir, srvPtr, timeout_ms);
    if (!addRes.ok)
    {
        return addRes;
    }

    const GitCommandResult preStatus = InspectGitWorkingTree(localDir, 15000);
    if (!preStatus.changed_files.empty())
    {
        // Check if user.name/email are set; supply safe fallback only when missing.
        const GitCommandResult nameCheck = RunGitProcess({"config", "user.name"}, localDir, nullptr, 5000);
        const GitCommandResult mailCheck = RunGitProcess({"config", "user.email"}, localDir, nullptr, 5000);
        std::vector<std::string> commitArgs;
        if (!nameCheck.ok || TrimAscii(nameCheck.stdout_text).empty())
        {
            commitArgs.push_back("-c");
            commitArgs.push_back("user.name=Lixteen EDA");
        }
        if (!mailCheck.ok || TrimAscii(mailCheck.stdout_text).empty())
        {
            commitArgs.push_back("-c");
            commitArgs.push_back("user.email=lixteen-eda@local");
        }
        commitArgs.push_back("commit");
        commitArgs.push_back("-m");
        commitArgs.push_back(msg);
        const GitCommandResult commitRes = RunGitProcess(commitArgs, localDir, srvPtr, timeout_ms);
        if (!commitRes.ok)
        {
            return commitRes;
        }
    }

    std::vector<std::string> pushArgs = {"push"};
    if (!TrimAscii(in_out_repo.branch).empty())
    {
        const std::string br = TrimAscii(in_out_repo.branch);
        if (br.front() == '-')
        {
            res.error_message = "非法分支名。";
            return res;
        }
        pushArgs.push_back("origin");
        pushArgs.push_back(br);
    }
    res = RunGitProcess(pushArgs, localDir, srvPtr, timeout_ms);
    if (!res.ok)
    {
        return res;
    }

    const GitCommandResult postSt = InspectGitWorkingTree(localDir, 15000);
    if (postSt.ok)
    {
        res.current_branch      = postSt.current_branch;
        res.head_commit         = postSt.head_commit;
        res.head_subject        = postSt.head_subject;
        in_out_repo.last_branch = postSt.current_branch;
        in_out_repo.last_commit = postSt.head_commit;
    }
    in_out_repo.last_sync_utc = CurrentUtcIsoString();
    in_out_repo.last_status_summary =
        "已推送 (" +
        (in_out_repo.last_commit.empty() ? std::string("HEAD") : in_out_repo.last_commit) + ")";
    return res;
}

std::vector<std::filesystem::path> DiscoverProjectsInDirectory(
    const std::filesystem::path& root_dir,
    std::size_t                  max_results)
{
    std::vector<std::filesystem::path> out;
    std::error_code                    ec;
    if (!std::filesystem::is_directory(root_dir, ec) || ec)
    {
        return out;
    }
    std::filesystem::recursive_directory_iterator it(
        root_dir, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end && !ec; it.increment(ec))
    {
        if (ShouldSkipSyncEntry(it->path().filename()))
        {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (it.depth() > 6)
        {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec))
        {
            const std::string ext = ToLowerAscii(it->path().extension().string());
            if (ext == ".kicad_pro" || ext == ".prjpcb" || ext == ".epro")
            {
                out.push_back(it->path());
                if (out.size() >= max_results)
                {
                    break;
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

LibraryInventoryScan ScanSyncedLibraryDirectory(const std::filesystem::path& root_dir)
{
    LibraryInventoryScan scan;
    std::error_code      ec;
    if (!std::filesystem::is_directory(root_dir, ec) || ec)
    {
        return scan;
    }

    std::filesystem::recursive_directory_iterator it(
        root_dir, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end && !ec; it.increment(ec))
    {
        const std::string name = PathToUtf8(it->path().filename());
        if (ShouldSkipSyncEntry(it->path().filename()))
        {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (it.depth() > 6)
        {
            it.disable_recursion_pending();
            continue;
        }
        const std::string low = ToLowerAscii(name);
        if (it->is_directory(ec))
        {
            if (low.ends_with(".pretty"))
            {
                scan.footprint_dirs.push_back(it->path());
                it.disable_recursion_pending();
            }
            else if (low.ends_with(".3dshapes"))
            {
                scan.model3d_dirs.push_back(it->path());
                it.disable_recursion_pending();
            }
        }
        else if (it->is_regular_file(ec))
        {
            if (low.ends_with(".kicad_sym"))
            {
                scan.symbol_libs.push_back(it->path());
            }
            else if (it.depth() <= 2 &&
                     (low.ends_with(".csv") || low.ends_with(".sqlite") || low.ends_with(".db")))
            {
                scan.catalog_files.push_back(it->path());
            }
        }
    }

    std::sort(scan.symbol_libs.begin(), scan.symbol_libs.end());
    std::sort(scan.footprint_dirs.begin(), scan.footprint_dirs.end());
    std::sort(scan.model3d_dirs.begin(), scan.model3d_dirs.end());
    std::sort(scan.catalog_files.begin(), scan.catalog_files.end());
    return scan;
}

std::string SuggestTeamLibraryNickname(
    const ManagedGitRepoEntry&   repo,
    const std::filesystem::path& lib_item_path,
    bool                         is_symbol)
{
    (void)is_symbol;
    const std::string stem = PathToUtf8(lib_item_path.stem());
    const std::string ns = TrimAscii(repo.lib_namespace);
    std::string raw;
    if (!ns.empty())
    {
        raw = ns + "_" + stem;
    }
    else
    {
        raw = "TEAM_" + stem;
    }
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if (c == ':' || c == '/' || c == '\\' || std::isspace(c) || std::iscntrl(c))
        {
            out.push_back('_');
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    return out.empty() ? std::string("TEAM_LIB") : out;
}

}  // namespace lixteen::workspace
