#include "lixteen/cloud/cloud_account.h"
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
#include <wincred.h>
#else
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>

namespace lixteen::cloud
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

constexpr const char* kDefaultCredPrefix        = "LixteenEDA/V2/Cloud/";
constexpr const char* kAccountSessionCredSuffix = "AccountSessionToken";
constexpr const char* kSyncPassphraseCredSuffix = "SyncPassphrase";
constexpr const char* kAccountMetaFilename      = "lixteen_cloud_account.json";

std::mutex& CredMutex()
{
    static std::mutex m;
    return m;
}

std::string& ActiveCredPrefix()
{
    static std::string prefix(kDefaultCredPrefix);
    return prefix;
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

bool WriteGenericCredentialUtf8(std::string_view target_utf8,
                                std::string_view user_utf8,
                                std::string_view secret_utf8,
                                std::string*     err_out)
{
    const std::wstring wTarget = Utf8ToWide(target_utf8);
    const std::wstring wUser   = Utf8ToWide(user_utf8.empty() ? "lixteen_cloud_user" : user_utf8);
    if (wTarget.empty() || secret_utf8.empty())
    {
        if (err_out) *err_out = "凭据目标名或内容为空。";
        return false;
    }
    if (secret_utf8.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
    {
        if (err_out) *err_out = "凭据内容超出 Windows 凭据管理器上限。";
        return false;
    }

    CREDENTIALW cred{};
    cred.Type               = CRED_TYPE_GENERIC;
    cred.TargetName         = const_cast<LPWSTR>(wTarget.c_str());
    cred.UserName           = const_cast<LPWSTR>(wUser.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(secret_utf8.size());
    cred.CredentialBlob     = reinterpret_cast<LPBYTE>(const_cast<char*>(secret_utf8.data()));
    cred.Persist            = CRED_PERSIST_LOCAL_MACHINE;

    if (!::CredWriteW(&cred, 0))
    {
        if (err_out)
        {
            *err_out = "写入 Windows 凭据管理器失败（错误码 " + std::to_string(::GetLastError()) + "）。";
        }
        return false;
    }
    return true;
}

bool ReadGenericCredentialUtf8(std::string_view target_utf8, std::string& out_secret)
{
    out_secret.clear();
    const std::wstring wTarget = Utf8ToWide(target_utf8);
    if (wTarget.empty()) return false;

    PCREDENTIALW pCred = nullptr;
    if (!::CredReadW(wTarget.c_str(), CRED_TYPE_GENERIC, 0, &pCred) || !pCred)
    {
        return false;
    }
    if (pCred->CredentialBlob && pCred->CredentialBlobSize > 0)
    {
        out_secret.assign(reinterpret_cast<const char*>(pCred->CredentialBlob),
                          static_cast<size_t>(pCred->CredentialBlobSize));
    }
    ::CredFree(pCred);
    return !out_secret.empty();
}

void DeleteGenericCredentialUtf8(std::string_view target_utf8)
{
    const std::wstring wTarget = Utf8ToWide(target_utf8);
    if (!wTarget.empty())
    {
        ::CredDeleteW(wTarget.c_str(), CRED_TYPE_GENERIC, 0);
    }
}
#else
bool IsCustomCloudCredPrefixLocked()
{
    return ActiveCredPrefix() != kDefaultCredPrefix;
}

std::filesystem::path PosixCloudVaultPathLocked()
{
    if (IsCustomCloudCredPrefixLocked())
    {
        std::string safe = ActiveCredPrefix();
        for (char& c : safe)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
        }
        return std::filesystem::path("/tmp") / ("lixteen_cloud_cred_test_" + safe + ".json");
    }
    if (const char* envPath = std::getenv("LIXTEEN_CLOUD_CRED_FILE"); envPath && *envPath)
    {
        return std::filesystem::path(envPath);
    }
    const char* home = std::getenv("HOME");
    const std::filesystem::path base =
        (home && *home) ? std::filesystem::path(home) : std::filesystem::path("/tmp");
#if defined(__APPLE__)
    return base / "Library" / "Application Support" / "LixteenEDA" / "cloud_credentials_v2.json";
#else
    return base / ".config" / "lixteen-eda" / "cloud_credentials_v2.json";
#endif
}

nlohmann::json LoadPosixCloudVaultLocked()
{
    const auto p = PosixCloudVaultPathLocked();
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return nlohmann::json::object();
    nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
    return j.is_object() ? j : nlohmann::json::object();
}

bool SavePosixCloudVaultLocked(const nlohmann::json& j)
{
    const auto p = PosixCloudVaultPathLocked();
    std::error_code ec;
    if (p.has_parent_path())
    {
        std::filesystem::create_directories(p.parent_path(), ec);
        ::chmod(p.parent_path().c_str(), 0700);
    }
    const std::string payload = j.dump(2) + "\n";
    const std::string tmpPath = p.string() + ".tmp." + std::to_string(static_cast<long long>(::getpid()));
    const int fd = ::open(tmpPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    (void)::fchmod(fd, 0600);
    size_t written = 0;
    while (written < payload.size())
    {
        const ssize_t n = ::write(fd, payload.data() + written, payload.size() - written);
        if (n <= 0)
        {
            ::close(fd);
            ::unlink(tmpPath.c_str());
            return false;
        }
        written += static_cast<size_t>(n);
    }
    (void)::fsync(fd);
    ::close(fd);
    if (::rename(tmpPath.c_str(), p.c_str()) != 0)
    {
        ::unlink(tmpPath.c_str());
        return false;
    }
    (void)::chmod(p.c_str(), 0600);
    return true;
}

#if defined(__APPLE__)
constexpr const char* kMacCloudKeychainService = "com.lixteen.eda.v2.cloud";

bool ShouldUseMacCloudFileVaultOnlyLocked()
{
    if (IsCustomCloudCredPrefixLocked()) return true;
    const char* envPath = std::getenv("LIXTEEN_CLOUD_CRED_FILE");
    return envPath && *envPath;
}

bool MacKeychainWriteCloudSecret(std::string_view target_utf8,
                                 std::string_view secret_utf8,
                                 OSStatus*        out_status)
{
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacCloudKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(target_utf8.data()),
        static_cast<CFIndex>(target_utf8.size()),
        kCFStringEncodingUTF8,
        false);
    CFDataRef cfData = CFDataCreate(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(secret_utf8.data()),
        static_cast<CFIndex>(secret_utf8.size()));
    if (!cfService || !cfAccount || !cfData)
    {
        if (cfData) CFRelease(cfData);
        if (cfAccount) CFRelease(cfAccount);
        if (cfService) CFRelease(cfService);
        if (out_status) *out_status = errSecAllocate;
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
    if (out_status) *out_status = st;
    return st == errSecSuccess;
}

bool MacKeychainReadCloudSecret(std::string_view target_utf8, std::string& out_secret)
{
    out_secret.clear();
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacCloudKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(target_utf8.data()),
        static_cast<CFIndex>(target_utf8.size()),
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
        const size_t len = static_cast<size_t>(CFDataGetLength(data));
        if (ptr && len > 0)
        {
            out_secret.assign(ptr, len);
            ok = true;
        }
    }
    if (result) CFRelease(result);
    CFRelease(query);
    CFRelease(cfAccount);
    CFRelease(cfService);
    return ok;
}

void MacKeychainDeleteCloudSecret(std::string_view target_utf8)
{
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacCloudKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(target_utf8.data()),
        static_cast<CFIndex>(target_utf8.size()),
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

bool WriteGenericCredentialUtf8(std::string_view target_utf8,
                                std::string_view user_utf8,
                                std::string_view secret_utf8,
                                std::string*     err_out)
{
    if (target_utf8.empty() || secret_utf8.empty())
    {
        if (err_out) *err_out = "凭据目标名或内容为空。";
        return false;
    }
    const std::string target(target_utf8);
#if defined(__APPLE__)
    if (!ShouldUseMacCloudFileVaultOnlyLocked())
    {
        OSStatus st = errSecSuccess;
        if (MacKeychainWriteCloudSecret(target_utf8, secret_utf8, &st))
        {
            // Clean up any stale fallback entry for this target
            nlohmann::json vault = LoadPosixCloudVaultLocked();
            if (vault.contains(target))
            {
                vault.erase(target);
                (void)SavePosixCloudVaultLocked(vault);
            }
            return true;
        }
    }
#endif
    nlohmann::json vault = LoadPosixCloudVaultLocked();
    vault[target] = {
        {"user", std::string(user_utf8.empty() ? "lixteen_cloud_user" : user_utf8)},
        {"secret", std::string(secret_utf8)},
    };
    if (!SavePosixCloudVaultLocked(vault))
    {
        if (err_out)
        {
#if defined(__APPLE__)
            *err_out = "写入 macOS 钥匙串及本地加密凭据库失败。";
#else
            *err_out = "写入本地凭据库失败。";
#endif
        }
        return false;
    }
    return true;
}

bool ReadGenericCredentialUtf8(std::string_view target_utf8, std::string& out_secret)
{
    out_secret.clear();
    if (target_utf8.empty()) return false;
#if defined(__APPLE__)
    if (!ShouldUseMacCloudFileVaultOnlyLocked())
    {
        if (MacKeychainReadCloudSecret(target_utf8, out_secret) && !out_secret.empty())
        {
            return true;
        }
    }
#endif
    const nlohmann::json vault = LoadPosixCloudVaultLocked();
    const std::string    key(target_utf8);
    if (!vault.contains(key) || !vault[key].is_object()) return false;
    out_secret = vault[key].value("secret", std::string());
    return !out_secret.empty();
}

void DeleteGenericCredentialUtf8(std::string_view target_utf8)
{
    if (target_utf8.empty()) return;
#if defined(__APPLE__)
    if (!ShouldUseMacCloudFileVaultOnlyLocked())
    {
        MacKeychainDeleteCloudSecret(target_utf8);
    }
#endif
    nlohmann::json    vault = LoadPosixCloudVaultLocked();
    const std::string key(target_utf8);
    if (vault.contains(key))
    {
        vault.erase(key);
        (void)SavePosixCloudVaultLocked(vault);
    }
}
#endif

std::string ReadSmallTextFile(const std::filesystem::path& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool WriteSmallTextFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

bool ParseUrlParts(std::string_view raw,
                   std::string&     out_scheme,
                   std::string&     out_host,
                   std::string&     out_port,
                   std::string&     out_rest,
                   std::string*     err_out)
{
    const std::string s = TrimAscii(raw);
    if (s.empty())
    {
        if (err_out) *err_out = "服务器地址不能为空。";
        return false;
    }
    for (unsigned char ch : s)
    {
        if (ch <= 0x20 || ch == 0x7F)
        {
            if (err_out) *err_out = "服务器地址不能包含空白或控制字符。";
            return false;
        }
    }

    const size_t schemePos = s.find("://");
    if (schemePos == std::string::npos || schemePos == 0)
    {
        if (err_out) *err_out = "云账号服务器地址格式无效。";
        return false;
    }
    out_scheme = ToLowerAscii(s.substr(0, schemePos));
    if (out_scheme != "https" && out_scheme != "http")
    {
        if (err_out) *err_out = "云账号服务器地址必须使用 HTTPS（本地调试支持 localhost）。";
        return false;
    }

    const size_t authStart = schemePos + 3;
    const size_t restPos   = s.find_first_of("/?#", authStart);
    const std::string authority =
        (restPos == std::string::npos) ? s.substr(authStart) : s.substr(authStart, restPos - authStart);
    out_rest = (restPos == std::string::npos) ? std::string() : s.substr(restPos);

    if (authority.empty())
    {
        if (err_out) *err_out = "云账号服务器地址缺少主机名。";
        return false;
    }
    if (authority.find('@') != std::string::npos)
    {
        if (err_out) *err_out = "服务器地址不允许包含内嵌凭据。";
        return false;
    }

    // Parse host[:port] including IPv6 bracket notation [::1]:3000
    if (authority.front() == '[')
    {
        const size_t rb = authority.find(']');
        if (rb == std::string::npos)
        {
            if (err_out) *err_out = "服务器 IPv6 主机格式无效。";
            return false;
        }
        out_host = ToLowerAscii(authority.substr(0, rb + 1));
        if (rb + 1 < authority.size())
        {
            if (authority[rb + 1] != ':')
            {
                if (err_out) *err_out = "服务器端口格式无效。";
                return false;
            }
            out_port = authority.substr(rb + 2);
        }
    }
    else
    {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos)
        {
            out_host = ToLowerAscii(authority.substr(0, colon));
            out_port = authority.substr(colon + 1);
        }
        else
        {
            out_host = ToLowerAscii(authority);
            out_port.clear();
        }
    }

    if (out_host.empty())
    {
        if (err_out) *err_out = "云账号服务器主机名无效。";
        return false;
    }

    if (!out_port.empty())
    {
        if (out_port.size() > 5 ||
            !std::all_of(out_port.begin(), out_port.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        {
            if (err_out) *err_out = "服务器端口号无效。";
            return false;
        }
        const int portVal = std::atoi(out_port.c_str());
        if (portVal < 1 || portVal > 65535)
        {
            if (err_out) *err_out = "服务器端口号超出 1-65535 范围。";
            return false;
        }
    }

    const bool isLocal =
        (out_host == "127.0.0.1" || out_host == "localhost" || out_host == "[::1]");
    if (out_scheme != "https" && !isLocal)
    {
        if (err_out) *err_out = "云账号服务器地址必须使用 HTTPS（本地调试支持 localhost）。";
        return false;
    }

    // Omit default ports for clean canonical origin
    if ((out_scheme == "https" && out_port == "443") || (out_scheme == "http" && out_port == "80"))
    {
        out_port.clear();
    }
    return true;
}

std::optional<CloudAccountUser> ParseCloudUserObject(const nlohmann::json& obj)
{
    if (!obj.is_object()) return std::nullopt;
    if (!obj.contains("id") || !obj["id"].is_string() ||
        !obj.contains("email") || !obj["email"].is_string())
    {
        return std::nullopt;
    }
    const std::string id    = TrimAscii(obj["id"].get<std::string>());
    const std::string email = TrimAscii(obj["email"].get<std::string>());
    if (id.empty() || email.empty()) return std::nullopt;

    CloudAccountUser u;
    u.id    = id;
    u.email = email;
    if (obj.contains("name") && obj["name"].is_string())
    {
        u.name = TruncateUtf8Codepoints(TrimAscii(obj["name"].get<std::string>()), kCloudProfileNameMaxLength);
    }
    if (u.name.empty())
    {
        const size_t at = email.find('@');
        u.name          = (at != std::string::npos && at > 0) ? email.substr(0, at) : "Lixteen 用户";
    }
    if (obj.contains("image") && obj["image"].is_string())
    {
        const std::string rawImg = TrimAscii(obj["image"].get<std::string>());
        if (!rawImg.empty() && IsValidCloudAvatarValue(rawImg))
        {
            u.image = rawImg;
        }
    }
    u.email_verified     = obj.value("emailVerified", false);
    u.two_factor_enabled = obj.value("twoFactorEnabled", false);
    return u;
}

}  // namespace

std::string FormatCurrentUtcIso8601()
{
    const auto now   = std::chrono::system_clock::now();
    const auto tt    = std::chrono::system_clock::to_time_t(now);
    std::tm    utcTm{};
#ifdef _WIN32
    ::gmtime_s(&utcTm, &tt);
#else
    ::gmtime_r(&tt, &utcTm);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  utcTm.tm_year + 1900, utcTm.tm_mon + 1, utcTm.tm_mday,
                  utcTm.tm_hour, utcTm.tm_min, utcTm.tm_sec);
    return std::string(buf);
}

bool ResolveCloudAccountOrigin(std::string_view raw,
                               std::string&     out_origin,
                               std::string*     err_out)
{
    out_origin.clear();
    const std::string trimmed = TrimAscii(raw);
    const std::string input   = trimmed.empty() ? std::string(kDefaultCloudAccountOrigin) : trimmed;

    std::string scheme, host, port, rest;
    if (!ParseUrlParts(input, scheme, host, port, rest, err_out))
    {
        return false;
    }
    out_origin = scheme + "://" + host + (port.empty() ? std::string() : (":" + port));
    return true;
}

bool IsAllowedCloudEndpointUrl(std::string_view raw,
                               std::string&     out_normalized_url,
                               std::string*     err_out)
{
    out_normalized_url.clear();
    std::string scheme, host, port, rest;
    if (!ParseUrlParts(raw, scheme, host, port, rest, err_out))
    {
        return false;
    }
    // Strip URL fragment if present
    const size_t hashPos = rest.find('#');
    if (hashPos != std::string::npos)
    {
        rest.resize(hashPos);
    }
    if (rest.empty()) rest = "/";
    out_normalized_url =
        scheme + "://" + host + (port.empty() ? std::string() : (":" + port)) + rest;
    return true;
}

std::string ResolveCloudAccountRpcUrl(std::string_view origin)
{
    std::string resolved;
    if (!ResolveCloudAccountOrigin(origin, resolved, nullptr))
    {
        resolved = kDefaultCloudAccountOrigin;
    }
    return resolved + kCloudAccountRpcPath;
}

std::string ResolveCloudEdaSyncUrl(std::string_view origin)
{
    std::string resolved;
    if (!ResolveCloudAccountOrigin(origin, resolved, nullptr))
    {
        resolved = kDefaultCloudAccountOrigin;
    }
    return resolved + kCloudEdaSyncPath;
}

bool IsValidCloudEmail(std::string_view email)
{
    const std::string s = TrimAscii(email);
    if (s.size() < 5 || s.size() > 254) return false;
    for (unsigned char c : s)
    {
        if (std::isspace(c) || c < 0x21) return false;
    }
    const size_t at = s.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= s.size()) return false;
    if (s.find('@', at + 1) != std::string::npos) return false;
    const std::string domain = s.substr(at + 1);
    const size_t      dot    = domain.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= domain.size()) return false;
    if (domain.back() == '.') return false;
    return true;
}

std::string NormalizeCloudOtp(std::string_view raw)
{
    std::string out;
    out.reserve(static_cast<size_t>(kCloudAccountOtpLength));
    for (unsigned char c : raw)
    {
        if (std::isdigit(c))
        {
            out.push_back(static_cast<char>(c));
            if (static_cast<int>(out.size()) >= kCloudAccountOtpLength) break;
        }
    }
    return out;
}

std::string ValidateCloudPassword(std::string_view password)
{
    if (password.size() < kCloudPasswordMinLength)
    {
        return "密码至少需要 " + std::to_string(kCloudPasswordMinLength) + " 位，且需包含英文字母大小写。";
    }
    if (password.size() > kCloudPasswordMaxLength)
    {
        return "密码不能超过 " + std::to_string(kCloudPasswordMaxLength) + " 位。";
    }
    bool hasLower = false;
    bool hasUpper = false;
    for (unsigned char c : password)
    {
        if (c >= 'a' && c <= 'z') hasLower = true;
        if (c >= 'A' && c <= 'Z') hasUpper = true;
    }
    if (!hasLower || !hasUpper)
    {
        return "密码需同时包含大写和小写英文字母。";
    }
    return {};
}

std::string ValidateCloudPasswordPair(std::string_view first, std::string_view second)
{
    const std::string baseErr = ValidateCloudPassword(first);
    if (!baseErr.empty()) return baseErr;
    if (first != second) return "两次输入的密码不一致。";
    return {};
}

std::string MaskCloudEmail(std::string_view email)
{
    const std::string s  = TrimAscii(email);
    const size_t      at = s.find('@');
    if (at == std::string::npos) return s;
    const std::string name    = s.substr(0, at);
    const std::string domain  = s.substr(at + 1);
    const size_t      visLen  = std::min<size_t>(2, name.size());
    const size_t      rem     = (name.size() > visLen) ? (name.size() - visLen) : 0;
    const size_t      starCnt = std::clamp<size_t>(rem, 2, 5);
    return name.substr(0, visLen) + std::string(starCnt, '*') + "@" + domain;
}

const std::vector<CloudAvatarPreset>& CloudAvatarPresets()
{
    static const std::vector<CloudAvatarPreset> kPresets = {
        {"preset:aurora",  "极光紫", 0x635BFFu, 0x8B5CF6u},
        {"preset:ocean",   "深海蓝", 0x2563EBu, 0x06B6D4u},
        {"preset:emerald", "森语绿", 0x059669u, 0x34D399u},
        {"preset:amber",   "暖阳金", 0xD97706u, 0xFBBF24u},
        {"preset:rose",    "晚霞粉", 0xE11D48u, 0xFB7185u},
        {"preset:indigo",  "星夜靛", 0x3730A3u, 0x6366F1u},
        {"preset:teal",    "青岚青", 0x0F766Eu, 0x2DD4BFu},
        {"preset:slate",   "静谧灰", 0x334155u, 0x64748Bu},
    };
    return kPresets;
}

const CloudAvatarPreset* ResolveCloudAvatarPreset(std::string_view value)
{
    if (value.empty()) return nullptr;
    for (const auto& p : CloudAvatarPresets())
    {
        if (value == p.id) return &p;
    }
    return nullptr;
}

bool IsSafeCloudAvatarDataUrl(std::string_view value)
{
    if (value.empty() || value.size() > kMaxCloudAvatarDataUrlLength) return false;
    static constexpr std::string_view kPrefixes[] = {
        "data:image/jpeg;base64,",
        "data:image/png;base64,",
        "data:image/webp;base64,",
    };
    size_t bodyStart = std::string_view::npos;
    for (std::string_view pfx : kPrefixes)
    {
        if (value.size() > pfx.size() && value.substr(0, pfx.size()) == pfx)
        {
            bodyStart = pfx.size();
            break;
        }
    }
    if (bodyStart == std::string_view::npos) return false;

    const std::string_view b64 = value.substr(bodyStart);
    if (b64.empty()) return false;
    bool seenPad = false;
    for (unsigned char c : b64)
    {
        if (c == '=')
        {
            seenPad = true;
            continue;
        }
        if (seenPad) return false;
        const bool okChar = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                            (c >= '0' && c <= '9') || c == '+' || c == '/';
        if (!okChar) return false;
    }
    return true;
}

bool IsValidCloudAvatarValue(std::string_view value)
{
    if (value.empty()) return true;
    if (ResolveCloudAvatarPreset(value) != nullptr) return true;
    return IsSafeCloudAvatarDataUrl(value);
}

std::string TruncateUtf8Codepoints(std::string_view utf8, size_t max_codepoints)
{
    if (utf8.empty() || max_codepoints == 0) return {};
    size_t i   = 0;
    size_t cps = 0;
    while (i < utf8.size() && cps < max_codepoints)
    {
        const unsigned char c   = static_cast<unsigned char>(utf8[i]);
        size_t              adv = 1;
        if ((c & 0xE0) == 0xC0) adv = 2;
        else if ((c & 0xF0) == 0xE0) adv = 3;
        else if ((c & 0xF8) == 0xF0) adv = 4;
        if (i + adv > utf8.size()) break;
        i += adv;
        ++cps;
    }
    return std::string(utf8.substr(0, i));
}

std::string ExtractAvatarInitialUtf8(std::string_view display_name, std::string_view email)
{
    const std::string trimmedName  = TrimAscii(display_name);
    const std::string trimmedEmail = TrimAscii(email);
    const std::string src          = !trimmedName.empty() ? trimmedName : trimmedEmail;
    if (src.empty()) return "L";
    std::string first = TruncateUtf8Codepoints(src, 1);
    if (first.size() == 1 && first[0] >= 'a' && first[0] <= 'z')
    {
        first[0] = static_cast<char>(first[0] - 'a' + 'A');
    }
    return first.empty() ? "L" : first;
}

std::string BuildCloudRegisterPayloadJson(std::string_view email,
                                          std::string_view password,
                                          std::string_view name)
{
    nlohmann::json j = {
        {"action", "register"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"password", std::string(password)},
    };
    const std::string trimmedName = TrimAscii(name);
    if (!trimmedName.empty())
    {
        j["name"] = trimmedName.substr(0, std::min<size_t>(32, trimmedName.size()));
    }
    return j.dump();
}

std::string BuildCloudSendOtpPayloadJson(std::string_view email, CloudAccountOtpType type)
{
    const char* typeStr = "sign-in";
    if (type == CloudAccountOtpType::EmailVerification) typeStr = "email-verification";
    else if (type == CloudAccountOtpType::ForgetPassword) typeStr = "forget-password";
    return nlohmann::json{
        {"action", "send-otp"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"type", typeStr},
    }
        .dump();
}

std::string BuildCloudVerifyEmailPayloadJson(std::string_view email, std::string_view otp)
{
    return nlohmann::json{
        {"action", "verify-email"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"otp", NormalizeCloudOtp(otp)},
    }
        .dump();
}

std::string BuildCloudLoginPasswordPayloadJson(std::string_view email, std::string_view password)
{
    return nlohmann::json{
        {"action", "login-password"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"password", std::string(password)},
    }
        .dump();
}

std::string BuildCloudLoginOtpPayloadJson(std::string_view email, std::string_view otp)
{
    return nlohmann::json{
        {"action", "login-otp"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"otp", NormalizeCloudOtp(otp)},
    }
        .dump();
}

std::string BuildCloudVerifyTwoFactorPayloadJson(std::string_view code,
                                                 std::string_view two_factor_cookie)
{
    return nlohmann::json{
        {"action", "verify-two-factor"},
        {"code", NormalizeCloudOtp(code)},
        {"twoFactorCookie", std::string(two_factor_cookie)},
    }
        .dump();
}

std::string BuildCloudResendTwoFactorPayloadJson(std::string_view two_factor_cookie)
{
    return nlohmann::json{
        {"action", "resend-two-factor"},
        {"twoFactorCookie", std::string(two_factor_cookie)},
    }
        .dump();
}

std::string BuildCloudResetPasswordPayloadJson(std::string_view email,
                                               std::string_view otp,
                                               std::string_view new_password)
{
    return nlohmann::json{
        {"action", "reset-password"},
        {"email", ToLowerAscii(TrimAscii(email))},
        {"otp", NormalizeCloudOtp(otp)},
        {"newPassword", std::string(new_password)},
    }
        .dump();
}

std::string BuildCloudChangePasswordOtpPayloadJson(std::string_view otp,
                                                   std::string_view new_password)
{
    return nlohmann::json{
        {"action", "change-password-otp"},
        {"otp", NormalizeCloudOtp(otp)},
        {"newPassword", std::string(new_password)},
    }
        .dump();
}

std::string BuildCloudChangePasswordPayloadJson(std::string_view current_password,
                                                std::string_view new_password)
{
    return nlohmann::json{
        {"action", "change-password"},
        {"currentPassword", std::string(current_password)},
        {"newPassword", std::string(new_password)},
    }
        .dump();
}

std::string BuildCloudUpdateProfilePayloadJson(std::optional<std::string_view> name,
                                               std::optional<std::string_view> image)
{
    nlohmann::json j = {{"action", "update-profile"}};
    if (name.has_value())
    {
        j["name"] = TruncateUtf8Codepoints(TrimAscii(*name), kCloudProfileNameMaxLength);
    }
    if (image.has_value())
    {
        const std::string trimmedImg = TrimAscii(*image);
        j["image"] = IsValidCloudAvatarValue(trimmedImg) ? trimmedImg : std::string();
    }
    return j.dump();
}

std::string BuildCloudSessionCheckPayloadJson()
{
    return nlohmann::json{{"action", "session"}}.dump();
}

std::string BuildCloudSendChangePasswordOtpPayloadJson()
{
    return nlohmann::json{{"action", "send-change-password-otp"}}.dump();
}

std::string BuildCloudSignOutPayloadJson()
{
    return nlohmann::json{{"action", "sign-out"}}.dump();
}

CloudAccountRpcResponse ParseCloudAccountRpcResponse(std::string_view raw_text,
                                                     int              fallback_http_status)
{
    CloudAccountRpcResponse out;
    const nlohmann::json    parsed = nlohmann::json::parse(raw_text.begin(), raw_text.end(), nullptr, false);
    if (!parsed.is_object())
    {
        out.ok      = false;
        out.status  = fallback_http_status > 0 ? fallback_http_status : 502;
        out.code    = "INVALID_RESPONSE";
        out.message = "无法解析云账号服务器响应，请检查网络连接。";
        return out;
    }

    out.ok     = parsed.value("ok", false);
    out.status = parsed.contains("status") && parsed["status"].is_number_integer()
                     ? parsed["status"].get<int>()
                     : (fallback_http_status > 0 ? fallback_http_status : (out.ok ? 200 : 400));
    if (parsed.contains("code") && parsed["code"].is_string())
    {
        out.code = parsed["code"].get<std::string>();
    }
    if (parsed.contains("message") && parsed["message"].is_string())
    {
        out.message = TrimAscii(parsed["message"].get<std::string>());
    }
    if (out.message.empty())
    {
        out.message = out.ok ? "操作已完成。" : "请求失败，请稍后重试。";
    }

    if (parsed.contains("data") && parsed["data"].is_object())
    {
        const auto& d = parsed["data"];
        if (d.contains("enabled") && d["enabled"].is_boolean())
        {
            out.has_enabled = true;
            out.enabled     = d["enabled"].get<bool>();
        }
        out.configured = d.value("configured", false);
        if (d.contains("user") && d["user"].is_object())
        {
            out.user = ParseCloudUserObject(d["user"]);
        }
        if (d.contains("sessionToken") && d["sessionToken"].is_string())
        {
            out.session_token = TrimAscii(d["sessionToken"].get<std::string>());
        }
        out.requires_verification = d.value("requiresVerification", false);
        out.two_factor_required   = d.value("twoFactorRequired", false);
        if (d.contains("twoFactorCookie") && d["twoFactorCookie"].is_string())
        {
            out.two_factor_cookie = d["twoFactorCookie"].get<std::string>();
        }
    }
    return out;
}

CloudAccountRpcResponse InvokeCloudAccountRpc(std::string_view origin,
                                              std::string_view bearer_token,
                                              std::string_view payload_json)
{
    std::string resolvedOrigin;
    std::string originErr;
    if (!ResolveCloudAccountOrigin(origin, resolvedOrigin, &originErr))
    {
        CloudAccountRpcResponse r;
        r.ok      = false;
        r.status  = 400;
        r.code    = "INVALID_ORIGIN";
        r.message = originErr.empty() ? "云账号服务器地址无效。" : originErr;
        return r;
    }

    CloudHttpRequest req;
    req.method       = "POST";
    req.url          = resolvedOrigin + kCloudAccountRpcPath;
    req.bearer_token = TrimAscii(bearer_token);
    req.body         = std::string(payload_json);
    req.content_type = "application/json";

    const CloudHttpResponse http = ExecuteCloudHttpRequest(req);
    if (!http.transport_ok)
    {
        CloudAccountRpcResponse r;
        r.ok      = false;
        r.status  = http.http_status > 0 ? http.http_status : 502;
        r.code    = "NETWORK_ERROR";
        r.message = http.error_message.empty()
                        ? "无法连接 Lixteen 云账号服务器，请检查网络连接。"
                        : http.error_message;
        return r;
    }
    if (http.body.empty())
    {
        CloudAccountRpcResponse r;
        r.ok      = false;
        r.status  = http.http_status;
        r.code    = "EMPTY_RESPONSE";
        r.message = "云账号服务器返回空响应（HTTP " + std::to_string(http.http_status) + "）。";
        return r;
    }
    return ParseCloudAccountRpcResponse(http.body, http.http_status);
}

ScopedCloudCredentialPrefixOverride::ScopedCloudCredentialPrefixOverride(std::string_view prefix)
{
    std::lock_guard<std::mutex> lock(CredMutex());
    m_prev             = ActiveCredPrefix();
    ActiveCredPrefix() = std::string(prefix.empty() ? kDefaultCredPrefix : prefix);
}

ScopedCloudCredentialPrefixOverride::~ScopedCloudCredentialPrefixOverride()
{
    std::lock_guard<std::mutex> lock(CredMutex());
    ActiveCredPrefix() = std::move(m_prev);
}

bool SaveCloudAccountSession(const std::filesystem::path& user_settings_dir,
                             const CloudAccountSession&   session,
                             std::string*                 err_out)
{
    std::string resolvedOrigin;
    if (!ResolveCloudAccountOrigin(session.origin, resolvedOrigin, err_out))
    {
        return false;
    }
    if (session.user.id.empty() || session.user.email.empty() || TrimAscii(session.session_token).empty())
    {
        if (err_out) *err_out = "会话信息不完整，无法保存。";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(CredMutex());
        const std::string target = ActiveCredPrefix() + kAccountSessionCredSuffix;
        if (!WriteGenericCredentialUtf8(target, session.user.email, TrimAscii(session.session_token), err_out))
        {
            return false;
        }
    }

    // Write ONLY non-secret profile metadata to disk JSON (session_token NEVER written to disk)
    const nlohmann::json meta = {
        {"version", 1},
        {"origin", resolvedOrigin},
        {"updatedAtIso",
         session.updated_at_iso.empty() ? FormatCurrentUtcIso8601() : session.updated_at_iso},
        {"user",
         {
             {"id", session.user.id},
             {"email", session.user.email},
             {"name", session.user.name},
             {"image", session.user.image},
             {"emailVerified", session.user.email_verified},
             {"twoFactorEnabled", session.user.two_factor_enabled},
         }},
    };
    const std::filesystem::path metaPath = user_settings_dir / kAccountMetaFilename;
    if (!WriteSmallTextFile(metaPath, meta.dump(2) + "\n"))
    {
        if (err_out) *err_out = "无法保存云账号资料文件。";
        return false;
    }
    return true;
}

bool LoadCloudAccountSession(const std::filesystem::path& user_settings_dir,
                             CloudAccountSession&         out_session)
{
    out_session = CloudAccountSession{};
    const std::filesystem::path metaPath = user_settings_dir / kAccountMetaFilename;
    const std::string           raw      = ReadSmallTextFile(metaPath);
    if (raw.empty()) return false;

    const nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_object()) return false;

    std::string resolvedOrigin;
    if (!ResolveCloudAccountOrigin(parsed.value("origin", std::string(kDefaultCloudAccountOrigin)),
                                   resolvedOrigin, nullptr))
    {
        return false;
    }
    if (!parsed.contains("user")) return false;
    const auto user = ParseCloudUserObject(parsed["user"]);
    if (!user.has_value()) return false;

    std::string token;
    {
        std::lock_guard<std::mutex> lock(CredMutex());
        const std::string target = ActiveCredPrefix() + kAccountSessionCredSuffix;
        if (!ReadGenericCredentialUtf8(target, token))
        {
            return false;
        }
    }

    token = TrimAscii(token);
    if (token.empty()) return false;

    out_session.origin         = resolvedOrigin;
    out_session.session_token  = std::move(token);
    out_session.user           = *user;
    out_session.updated_at_iso = parsed.value("updatedAtIso", std::string());
    return true;
}

void ClearCloudAccountSession(const std::filesystem::path& user_settings_dir)
{
    {
        std::lock_guard<std::mutex> lock(CredMutex());
        DeleteGenericCredentialUtf8(ActiveCredPrefix() + kAccountSessionCredSuffix);
    }
    std::error_code ec;
    std::filesystem::remove(user_settings_dir / kAccountMetaFilename, ec);
}

bool SaveCloudSyncPassphraseToVault(std::string_view passphrase, std::string* err_out)
{
    if (passphrase.empty())
    {
        if (err_out) *err_out = "同步加密口令不能为空。";
        return false;
    }
    std::lock_guard<std::mutex> lock(CredMutex());
    return WriteGenericCredentialUtf8(ActiveCredPrefix() + kSyncPassphraseCredSuffix,
                                      "lixteen_eda_e2ee", passphrase, err_out);
}

bool LoadCloudSyncPassphraseFromVault(std::string& out_passphrase)
{
    std::lock_guard<std::mutex> lock(CredMutex());
    return ReadGenericCredentialUtf8(ActiveCredPrefix() + kSyncPassphraseCredSuffix, out_passphrase);
}

void ClearCloudSyncPassphraseFromVault()
{
    std::lock_guard<std::mutex> lock(CredMutex());
    DeleteGenericCredentialUtf8(ActiveCredPrefix() + kSyncPassphraseCredSuffix);
}

}  // namespace lixteen::cloud
