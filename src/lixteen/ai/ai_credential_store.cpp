#include "ai/ai_internal.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>
#ifdef _WIN32
#include <wincred.h>
#else
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif
#endif

namespace lixteen::ai
{
namespace
{
using namespace lixteen::ai::detail;
#ifdef _WIN32
constexpr wchar_t kDefaultCredentialTarget[]         = L"LixteenEDA/V2/AiApiKey";
constexpr wchar_t kDefaultModelCredentialPrefix[]    = L"LixteenEDA/V2/AiModelKey/";
constexpr wchar_t kDefaultProviderCredentialPrefix[] = L"LixteenEDA/V2/AiProviderKey/";
constexpr wchar_t kCredentialUser[]                  = L"lixteen_ai_user";

std::mutex& CredentialMutex()
{
    static std::mutex m;
    return m;
}

std::wstring& ActiveCredentialTarget()
{
    static std::wstring target(kDefaultCredentialTarget);
    return target;
}

bool& IsTestingCredentialTargetActive()
{
    static bool active = false;
    return active;
}
#endif

std::string_view ProviderSlug(AiProviderKind provider) noexcept
{
    switch (provider)
    {
        case AiProviderKind::GoogleGemini:
            return "google_gemini";
        case AiProviderKind::AntigravityDesktop:
            return "antigravity_desktop";
        case AiProviderKind::CodexCli:
            return "codex_cli";
        case AiProviderKind::DeepSeek:
            return "deepseek";
        case AiProviderKind::OpenAiCompatible:
            return "openai";
        case AiProviderKind::AnthropicClaude:
            return "anthropic";
    }
    return "custom";
}

bool TryParseProviderSlug(std::string_view slug, AiProviderKind& out_provider) noexcept
{
    const std::string l = ToLowerAscii(TrimAscii(slug));
    if (l == "google_gemini" || l == "googlegemini" || l == "gemini")
    {
        out_provider = AiProviderKind::GoogleGemini;
        return true;
    }
    if (l == "antigravity_desktop" || l == "antigravitydesktop" ||
        l == "antigravity_local" || l == "antigravitylocal" || l == "antigravity")
    {
        out_provider = AiProviderKind::AntigravityDesktop;
        return true;
    }
    if (l == "codex_cli" || l == "codexcli" || l == "codex" || l == "openai_codex")
    {
        out_provider = AiProviderKind::CodexCli;
        return true;
    }
    if (l == "deepseek")
    {
        out_provider = AiProviderKind::DeepSeek;
        return true;
    }
    if (l == "openai" || l == "openaicompatible" || l == "openai_compatible")
    {
        out_provider = AiProviderKind::OpenAiCompatible;
        return true;
    }
    if (l == "anthropic" || l == "anthropicclaude" || l == "claude")
    {
        out_provider = AiProviderKind::AnthropicClaude;
        return true;
    }
    return false;
}

bool IsKeylessSubscriptionProvider(AiProviderKind provider) noexcept
{
    return provider == AiProviderKind::AntigravityDesktop ||
           provider == AiProviderKind::CodexCli;
}

#ifdef _WIN32
const wchar_t* LegacyProviderCredentialSuffix(AiProviderKind provider) noexcept
{
    switch (provider)
    {
        case AiProviderKind::GoogleGemini:
            return L"GoogleGemini";
        case AiProviderKind::AntigravityDesktop:
            return L"AntigravityDesktop";
        case AiProviderKind::CodexCli:
            return L"CodexCli";
        case AiProviderKind::DeepSeek:
            return L"DeepSeek";
        case AiProviderKind::OpenAiCompatible:
            return L"OpenAiCompatible";
        case AiProviderKind::AnthropicClaude:
            return L"AnthropicClaude";
    }
    return L"Custom";
}

std::wstring ActiveProviderCredPrefixLocked()
{
    if (IsTestingCredentialTargetActive())
    {
        return ActiveCredentialTarget() + L"/Provider/";
    }
    return std::wstring(kDefaultProviderCredentialPrefix);
}

std::wstring ActiveLegacyModelCredPrefixLocked()
{
    if (IsTestingCredentialTargetActive())
    {
        return ActiveCredentialTarget() + L"/Model/";
    }
    return std::wstring(kDefaultModelCredentialPrefix);
}

std::wstring ResolveTargetForProviderLocked(AiProviderKind provider)
{
    return ActiveProviderCredPrefixLocked() + Utf8ToWide(ProviderSlug(provider));
}

std::wstring ResolveLegacyV0TargetForProviderLocked(AiProviderKind provider)
{
    if (IsTestingCredentialTargetActive())
    {
        return ActiveCredentialTarget();
    }
    return std::wstring(kDefaultCredentialTarget) + L"/" + LegacyProviderCredentialSuffix(provider);
}

std::wstring FormatProviderCredComment(AiProviderKind provider, bool enabled)
{
    std::string meta = "v2|e=" + std::string(enabled ? "1" : "0") +
                       "|p=" + std::string(ProviderSlug(provider));
    std::wstring w = Utf8ToWide(meta);
    if (w.size() > 240)
    {
        w.resize(240);
    }
    return w;
}

bool ParseCredCommentEnabled(const wchar_t* comment)
{
    if (!comment || !*comment)
    {
        return true;
    }
    const std::string s = WideToUtf8(comment);
    if (s.find("|e=0|") != std::string::npos ||
        (s.size() >= 4 && s.rfind("|e=0") == s.size() - 4) ||
        s.rfind("e=0|", 0) == 0)
    {
        return false;
    }
    return true;
}

std::string FormatFileTimeLocalString(const FILETIME& ftUtc)
{
    if (ftUtc.dwLowDateTime == 0 && ftUtc.dwHighDateTime == 0)
    {
        return {};
    }
    FILETIME   ftLocal{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ftUtc, &ftLocal) || !FileTimeToSystemTime(&ftLocal, &st))
    {
        return {};
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return std::string(buf);
}

bool WriteCredTargetLocked(const std::wstring& target,
                           std::string_view trimmed_key,
                           const std::wstring& comment = {})
{
    if (trimmed_key.empty() || target.empty())
    {
        return false;
    }
    CREDENTIALW cred{};
    cred.Type               = CRED_TYPE_GENERIC;
    cred.TargetName         = const_cast<LPWSTR>(target.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(trimmed_key.size());
    cred.CredentialBlob     = reinterpret_cast<LPBYTE>(const_cast<char*>(trimmed_key.data()));
    cred.Persist            = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName           = const_cast<LPWSTR>(kCredentialUser);
    if (!comment.empty())
    {
        cred.Comment = const_cast<LPWSTR>(comment.c_str());
    }
    return CredWriteW(&cred, 0) == TRUE;
}

bool ReadCredTargetWithMetaLocked(const std::wstring& target,
                                  std::string* out_key,
                                  bool* out_enabled,
                                  std::string* out_updated_at)
{
    if (out_key)
    {
        out_key->clear();
    }
    if (out_enabled)
    {
        *out_enabled = true;
    }
    if (out_updated_at)
    {
        out_updated_at->clear();
    }
    if (target.empty())
    {
        return false;
    }
    PCREDENTIALW raw_cred = nullptr;
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &raw_cred) != TRUE ||
        raw_cred == nullptr)
    {
        return false;
    }
    const bool hasBlob = (raw_cred->CredentialBlob != nullptr && raw_cred->CredentialBlobSize > 0);
    if (hasBlob && out_key)
    {
        out_key->assign(
            reinterpret_cast<const char*>(raw_cred->CredentialBlob),
            static_cast<std::size_t>(raw_cred->CredentialBlobSize));
    }
    if (out_enabled)
    {
        *out_enabled = ParseCredCommentEnabled(raw_cred->Comment);
    }
    if (out_updated_at)
    {
        *out_updated_at = FormatFileTimeLocalString(raw_cred->LastWritten);
    }
    CredFree(raw_cred);
    return hasBlob;
}

bool ReadCredTargetLocked(const std::wstring& target, std::string& out_key)
{
    return ReadCredTargetWithMetaLocked(target, &out_key, nullptr, nullptr);
}

bool HasCredTargetLocked(const std::wstring& target)
{
    if (target.empty())
    {
        return false;
    }
    PCREDENTIALW raw_cred = nullptr;
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &raw_cred) != TRUE ||
        raw_cred == nullptr)
    {
        return false;
    }
    const bool present = raw_cred->CredentialBlobSize > 0;
    CredFree(raw_cred);
    return present;
}

bool DeleteCredTargetLocked(const std::wstring& target)
{
    if (target.empty())
    {
        return false;
    }
    if (CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) == TRUE)
    {
        return true;
    }
    return GetLastError() == ERROR_NOT_FOUND;
}

bool ParseProviderCredTarget(std::wstring_view prefix,
                             std::wstring_view target,
                             AiProviderKind& out_provider)
{
    if (target.size() <= prefix.size() || target.compare(0, prefix.size(), prefix) != 0)
    {
        return false;
    }
    const std::wstring_view rest = target.substr(prefix.size());
    if (rest.empty() || rest.find(L'/') != std::wstring_view::npos)
    {
        return false;
    }
    return TryParseProviderSlug(WideToUtf8(rest), out_provider);
}

void DeleteLegacyCredsForProviderLocked(AiProviderKind provider)
{
    if (IsTestingCredentialTargetActive())
    {
        return;
    }
    // Remove all legacy per-model credentials under LixteenEDA/V2/AiModelKey/<slug>/*
    const std::wstring legacyFilter =
        std::wstring(kDefaultModelCredentialPrefix) + Utf8ToWide(ProviderSlug(provider)) + L"/*";
    DWORD         cnt   = 0;
    PCREDENTIALW* creds = nullptr;
    if (CredEnumerateW(legacyFilter.c_str(), 0, &cnt, &creds) == TRUE && creds != nullptr)
    {
        std::vector<std::wstring> targets;
        targets.reserve(cnt);
        for (DWORD i = 0; i < cnt; ++i)
        {
            if (creds[i] && creds[i]->TargetName)
            {
                targets.emplace_back(creds[i]->TargetName);
            }
        }
        CredFree(creds);
        for (const auto& t : targets)
        {
            (void)DeleteCredTargetLocked(t);
        }
    }

    // Remove legacy v0 per-provider slots
    (void)DeleteCredTargetLocked(ResolveLegacyV0TargetForProviderLocked(provider));
    if (provider == AiProviderKind::GoogleGemini)
    {
        (void)DeleteCredTargetLocked(std::wstring(kDefaultCredentialTarget) + L"/AntigravityLocal");
        (void)DeleteCredTargetLocked(kDefaultCredentialTarget);
    }
}

void EnsureLegacyKeysMigratedToProviderLocked()
{
    static bool s_migrated = false;
    if (IsTestingCredentialTargetActive() || s_migrated)
    {
        return;
    }
    s_migrated = true;

    // If any v2 provider-level keys already exist, only migrate providers that do NOT yet have a v2 key
    // (unless ALL legacy keys were already cleaned up).
    static constexpr AiProviderKind kDirectProviders[] = {
        AiProviderKind::GoogleGemini,
        AiProviderKind::DeepSeek,
        AiProviderKind::OpenAiCompatible,
        AiProviderKind::AnthropicClaude,
    };

    bool anyProviderPresentOrMigrated = false;

    for (const AiProviderKind prov : kDirectProviders)
    {
        const std::wstring destTarget = ResolveTargetForProviderLocked(prov);
        if (HasCredTargetLocked(destTarget))
        {
            anyProviderPresentOrMigrated = true;
            continue;
        }

        // 1. Prefer best entry from legacy per-model slots: enabled > disabled, newer LastWritten wins.
        std::string bestSecret;
        bool        bestEnabled = true;
        FILETIME    bestTime{};
        bool        foundModelSlot = false;

        const std::wstring modelFilter =
            std::wstring(kDefaultModelCredentialPrefix) + Utf8ToWide(ProviderSlug(prov)) + L"/*";
        DWORD         cnt   = 0;
        PCREDENTIALW* creds = nullptr;
        if (CredEnumerateW(modelFilter.c_str(), 0, &cnt, &creds) == TRUE && creds != nullptr)
        {
            for (DWORD i = 0; i < cnt; ++i)
            {
                const CREDENTIALW* c = creds[i];
                if (!c || c->Type != CRED_TYPE_GENERIC || !c->CredentialBlob || c->CredentialBlobSize == 0)
                {
                    continue;
                }
                const bool enabled = ParseCredCommentEnabled(c->Comment);
                const bool better =
                    !foundModelSlot ||
                    (enabled && !bestEnabled) ||
                    (enabled == bestEnabled && CompareFileTime(&c->LastWritten, &bestTime) > 0);
                if (better)
                {
                    std::fill(bestSecret.begin(), bestSecret.end(), '\0');
                    bestSecret.assign(
                        reinterpret_cast<const char*>(c->CredentialBlob),
                        static_cast<std::size_t>(c->CredentialBlobSize));
                    bestEnabled    = enabled;
                    bestTime       = c->LastWritten;
                    foundModelSlot = true;
                }
            }
            CredFree(creds);
        }

        if (foundModelSlot && !bestSecret.empty())
        {
            const std::wstring comment = FormatProviderCredComment(prov, bestEnabled);
            (void)WriteCredTargetLocked(destTarget, bestSecret, comment);
            std::fill(bestSecret.begin(), bestSecret.end(), '\0');
            anyProviderPresentOrMigrated = true;
            continue;
        }

        // 2. Fallback to older v0 per-provider targets (LixteenEDA/V2/AiApiKey/<ProviderSuffix>)
        std::string v0Secret;
        if (ReadCredTargetLocked(ResolveLegacyV0TargetForProviderLocked(prov), v0Secret) && !v0Secret.empty())
        {
            const std::wstring comment = FormatProviderCredComment(prov, true);
            (void)WriteCredTargetLocked(destTarget, v0Secret, comment);
            std::fill(v0Secret.begin(), v0Secret.end(), '\0');
            anyProviderPresentOrMigrated = true;
            continue;
        }
        if (prov == AiProviderKind::GoogleGemini)
        {
            std::string agyLegacy;
            if (ReadCredTargetLocked(std::wstring(kDefaultCredentialTarget) + L"/AntigravityLocal", agyLegacy) &&
                !agyLegacy.empty())
            {
                const std::wstring comment = FormatProviderCredComment(prov, true);
                (void)WriteCredTargetLocked(destTarget, agyLegacy, comment);
                std::fill(agyLegacy.begin(), agyLegacy.end(), '\0');
                anyProviderPresentOrMigrated = true;
                continue;
            }
        }
    }

    // 3. Very old single-key fallback (bare LixteenEDA/V2/AiApiKey -> GoogleGemini)
    if (!anyProviderPresentOrMigrated)
    {
        std::string fallbackSecret;
        if (ReadCredTargetLocked(kDefaultCredentialTarget, fallbackSecret) && !fallbackSecret.empty())
        {
            const std::wstring destTarget = ResolveTargetForProviderLocked(AiProviderKind::GoogleGemini);
            if (!HasCredTargetLocked(destTarget))
            {
                const std::wstring comment = FormatProviderCredComment(AiProviderKind::GoogleGemini, true);
                (void)WriteCredTargetLocked(destTarget, fallbackSecret, comment);
            }
            std::fill(fallbackSecret.begin(), fallbackSecret.end(), '\0');
        }
    }
}

std::vector<ModelApiKeyInfo> ListProviderCredsLocked()
{
    EnsureLegacyKeysMigratedToProviderLocked();
    std::vector<ModelApiKeyInfo> items;

    const std::wstring prefix = ActiveProviderCredPrefixLocked();
    const std::wstring filter = prefix + L"*";
    DWORD              count  = 0;
    PCREDENTIALW*      creds  = nullptr;
    if (CredEnumerateW(filter.c_str(), 0, &count, &creds) != TRUE || creds == nullptr)
    {
        return items;
    }

    for (DWORD i = 0; i < count; ++i)
    {
        const CREDENTIALW* c = creds[i];
        if (!c || c->Type != CRED_TYPE_GENERIC || !c->TargetName)
        {
            continue;
        }
        AiProviderKind prov = AiProviderKind::GoogleGemini;
        if (!ParseProviderCredTarget(prefix, c->TargetName, prov) ||
            IsKeylessSubscriptionProvider(prov))
        {
            continue;
        }
        ModelApiKeyInfo info;
        info.provider         = prov;
        info.model            = "*";
        info.enabled          = ParseCredCommentEnabled(c->Comment);
        info.updated_at_local = FormatFileTimeLocalString(c->LastWritten);
        items.push_back(std::move(info));
    }
    CredFree(creds);

    std::sort(items.begin(), items.end(), [](const ModelApiKeyInfo& a, const ModelApiKeyInfo& b)
    {
        return static_cast<int>(a.provider) < static_cast<int>(b.provider);
    });
    return items;
}
#endif

#ifndef _WIN32
std::mutex& PosixCredMutex()
{
    static std::mutex m;
    return m;
}

std::string& PosixTestTarget()
{
    static std::string t;
    return t;
}

std::filesystem::path PosixCredVaultPathLocked()
{
    if (!PosixTestTarget().empty())
    {
        std::string safe = PosixTestTarget();
        for (char& c : safe)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
        }
        return std::filesystem::path("/tmp") / ("lixteen_cred_test_" + safe + ".json");
    }
    if (const char* envPath = std::getenv("LIXTEEN_CRED_FILE"); envPath && *envPath)
    {
        return std::filesystem::path(envPath);
    }
    const char* home = std::getenv("HOME");
    const std::filesystem::path base = home ? std::filesystem::path(home) : std::filesystem::path("/tmp");
    return base / ".config" / "lixteen-eda" / "credentials_v2.json";
}

nlohmann::json LoadPosixVaultLocked()
{
    const auto p = PosixCredVaultPathLocked();
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return nlohmann::json::object();
    nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
    return (j.is_object()) ? j : nlohmann::json::object();
}

bool SavePosixVaultLocked(const nlohmann::json& j)
{
    const auto p = PosixCredVaultPathLocked();
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    const auto tmp = p.string() + ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;
        ofs << j.dump(2);
    }
    ::chmod(tmp.c_str(), 0600);
    std::filesystem::rename(tmp, p, ec);
    if (ec) return false;
    ::chmod(p.c_str(), 0600);
    return true;
}

#if defined(__APPLE__)
constexpr const char* kMacKeychainService = "com.lixteen.eda.v2";

bool ShouldUseMacFileVaultFallbackLocked()
{
    if (!PosixTestTarget().empty()) return true;
    const char* envPath = std::getenv("LIXTEEN_CRED_FILE");
    return envPath && *envPath;
}

std::string MacKeychainAccountForProvider(AiProviderKind provider)
{
    if (!PosixTestTarget().empty())
    {
        return PosixTestTarget() + "/" + std::string(ProviderSlug(provider));
    }
    return "AiProviderKey/" + std::string(ProviderSlug(provider));
}

bool MacKeychainWrite(const std::string& account, const std::string& secret, bool enabled)
{
    if (ShouldUseMacFileVaultFallbackLocked())
    {
        nlohmann::json vault = LoadPosixVaultLocked();
        vault[account] = {{"key", secret}, {"enabled", enabled}};
        return SavePosixVaultLocked(vault);
    }
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);
    const std::string payload = (enabled ? "1:" : "0:") + secret;
    CFDataRef cfData = CFDataCreate(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(payload.data()),
        static_cast<CFIndex>(payload.size()));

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

bool MacKeychainRead(const std::string& account, std::string* out_secret, bool* out_enabled)
{
    if (ShouldUseMacFileVaultFallbackLocked())
    {
        const nlohmann::json vault = LoadPosixVaultLocked();
        if (!vault.contains(account) || !vault[account].is_object()) return false;
        const std::string key = vault[account].value("key", std::string());
        if (key.empty()) return false;
        if (out_enabled) *out_enabled = vault[account].value("enabled", true);
        if (out_secret) *out_secret = key;
        return true;
    }
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);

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
        if (ptr && len >= 2 && (ptr[0] == '0' || ptr[0] == '1') && ptr[1] == ':')
        {
            if (out_enabled) *out_enabled = (ptr[0] == '1');
            if (out_secret) out_secret->assign(ptr + 2, len - 2);
            ok = true;
        }
        else if (ptr && len > 0)
        {
            if (out_enabled) *out_enabled = true;
            if (out_secret) out_secret->assign(ptr, len);
            ok = true;
        }
    }
    if (result) CFRelease(result);
    CFRelease(query);
    CFRelease(cfAccount);
    CFRelease(cfService);
    return ok;
}

bool MacKeychainDelete(const std::string& account)
{
    if (ShouldUseMacFileVaultFallbackLocked())
    {
        nlohmann::json vault = LoadPosixVaultLocked();
        vault.erase(account);
        return SavePosixVaultLocked(vault);
    }
    CFStringRef cfService = CFStringCreateWithCString(
        kCFAllocatorDefault, kMacKeychainService, kCFStringEncodingUTF8);
    CFStringRef cfAccount = CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(account.data()),
        static_cast<CFIndex>(account.size()),
        kCFStringEncodingUTF8,
        false);

    CFMutableDictionaryRef query = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, cfService);
    CFDictionarySetValue(query, kSecAttrAccount, cfAccount);

    const OSStatus st = SecItemDelete(query);
    CFRelease(query);
    CFRelease(cfAccount);
    CFRelease(cfService);
    return st == errSecSuccess || st == errSecItemNotFound;
}
#endif
#endif

}  // namespace

void SetCredentialTargetForTesting(std::string_view target_utf8)
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    const std::wstring wide = Utf8ToWide(target_utf8);
    if (!wide.empty())
    {
        ActiveCredentialTarget()          = wide;
        IsTestingCredentialTargetActive() = true;
    }
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    PosixTestTarget() = std::string(target_utf8);
#endif
}

void ResetCredentialTarget()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    ActiveCredentialTarget()          = kDefaultCredentialTarget;
    IsTestingCredentialTargetActive() = false;
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    PosixTestTarget().clear();
#endif
}

bool SaveApiKeyForProvider(AiProviderKind provider,
                           std::string_view api_key,
                           bool enabled)
{
    if (IsKeylessSubscriptionProvider(provider))
    {
        return false;
    }
    const std::string trimmed = TrimAscii(api_key);
    if (trimmed.empty())
    {
        return false;
    }
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    EnsureLegacyKeysMigratedToProviderLocked();
    const std::wstring target  = ResolveTargetForProviderLocked(provider);
    const std::wstring comment = FormatProviderCredComment(provider, enabled);
    return WriteCredTargetLocked(target, trimmed, comment);
#elif defined(__APPLE__)
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    return MacKeychainWrite(MacKeychainAccountForProvider(provider), trimmed, enabled);
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    nlohmann::json vault = LoadPosixVaultLocked();
    vault[std::string(ProviderSlug(provider))] = {
        {"key", trimmed},
        {"enabled", enabled},
    };
    return SavePosixVaultLocked(vault);
#endif
}

ModelApiKeyStatus GetProviderApiKeyStatus(AiProviderKind provider)
{
    if (IsKeylessSubscriptionProvider(provider))
    {
        return ModelApiKeyStatus::NotStored;
    }
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    EnsureLegacyKeysMigratedToProviderLocked();
    const std::wstring target  = ResolveTargetForProviderLocked(provider);
    bool               enabled = true;
    if (!ReadCredTargetWithMetaLocked(target, nullptr, &enabled, nullptr))
    {
        if (IsTestingCredentialTargetActive() && HasCredTargetLocked(ActiveCredentialTarget()))
        {
            return ModelApiKeyStatus::Enabled;
        }
        return ModelApiKeyStatus::NotStored;
    }
    return enabled ? ModelApiKeyStatus::Enabled : ModelApiKeyStatus::Disabled;
#elif defined(__APPLE__)
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    bool enabled = true;
    if (!MacKeychainRead(MacKeychainAccountForProvider(provider), nullptr, &enabled))
    {
        return ModelApiKeyStatus::NotStored;
    }
    return enabled ? ModelApiKeyStatus::Enabled : ModelApiKeyStatus::Disabled;
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    const nlohmann::json vault = LoadPosixVaultLocked();
    const std::string slug(ProviderSlug(provider));
    if (!vault.contains(slug) || !vault[slug].is_object()) return ModelApiKeyStatus::NotStored;
    if (vault[slug].value("key", std::string()).empty()) return ModelApiKeyStatus::NotStored;
    return vault[slug].value("enabled", true) ? ModelApiKeyStatus::Enabled : ModelApiKeyStatus::Disabled;
#endif
}

bool SetProviderApiKeyEnabled(AiProviderKind provider, bool enabled)
{
    if (IsKeylessSubscriptionProvider(provider))
    {
        return false;
    }
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    EnsureLegacyKeysMigratedToProviderLocked();
    const std::wstring target = ResolveTargetForProviderLocked(provider);
    std::string        secret;
    if (!ReadCredTargetWithMetaLocked(target, &secret, nullptr, nullptr))
    {
        return false;
    }
    const std::wstring comment = FormatProviderCredComment(provider, enabled);
    const bool         ok      = WriteCredTargetLocked(target, secret, comment);
    std::fill(secret.begin(), secret.end(), '\0');
    return ok;
#elif defined(__APPLE__)
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    std::string secret;
    if (!MacKeychainRead(MacKeychainAccountForProvider(provider), &secret, nullptr)) return false;
    const bool ok = MacKeychainWrite(MacKeychainAccountForProvider(provider), secret, enabled);
    std::fill(secret.begin(), secret.end(), '\0');
    return ok;
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    nlohmann::json vault = LoadPosixVaultLocked();
    const std::string slug(ProviderSlug(provider));
    if (!vault.contains(slug) || !vault[slug].is_object()) return false;
    vault[slug]["enabled"] = enabled;
    return SavePosixVaultLocked(vault);
#endif
}

bool LoadApiKeyForProvider(AiProviderKind provider,
                           std::string& out_key,
                           bool require_enabled)
{
    out_key.clear();
    if (IsKeylessSubscriptionProvider(provider))
    {
        return false;
    }
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    EnsureLegacyKeysMigratedToProviderLocked();
    const std::wstring target  = ResolveTargetForProviderLocked(provider);
    bool               enabled = true;
    std::string        secret;
    if (ReadCredTargetWithMetaLocked(target, &secret, &enabled, nullptr))
    {
        if (require_enabled && !enabled)
        {
            std::fill(secret.begin(), secret.end(), '\0');
            return false;
        }
        out_key = std::move(secret);
        return !out_key.empty();
    }

    if (IsTestingCredentialTargetActive())
    {
        return ReadCredTargetLocked(ActiveCredentialTarget(), out_key);
    }
    return false;
#elif defined(__APPLE__)
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    bool enabled = true;
    std::string secret;
    if (!MacKeychainRead(MacKeychainAccountForProvider(provider), &secret, &enabled)) return false;
    if (require_enabled && !enabled)
    {
        std::fill(secret.begin(), secret.end(), '\0');
        return false;
    }
    out_key = std::move(secret);
    return !out_key.empty();
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    const nlohmann::json vault = LoadPosixVaultLocked();
    const std::string slug(ProviderSlug(provider));
    if (!vault.contains(slug) || !vault[slug].is_object()) return false;
    const bool enabled = vault[slug].value("enabled", true);
    if (require_enabled && !enabled) return false;
    out_key = vault[slug].value("key", std::string());
    return !out_key.empty();
#endif
}

bool HasStoredApiKeyForProvider(AiProviderKind provider)
{
    if (IsKeylessSubscriptionProvider(provider))
    {
        return false;
    }
    return GetProviderApiKeyStatus(provider) != ModelApiKeyStatus::NotStored;
}

bool DeleteApiKeyForProvider(AiProviderKind provider)
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    EnsureLegacyKeysMigratedToProviderLocked();
    const bool ok = DeleteCredTargetLocked(ResolveTargetForProviderLocked(provider));
    DeleteLegacyCredsForProviderLocked(provider);
    return ok;
#elif defined(__APPLE__)
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    return MacKeychainDelete(MacKeychainAccountForProvider(provider));
#else
    std::lock_guard<std::mutex> lock(PosixCredMutex());
    nlohmann::json vault = LoadPosixVaultLocked();
    const std::string slug(ProviderSlug(provider));
    vault.erase(slug);
    return SavePosixVaultLocked(vault);
#endif
}

std::vector<ModelApiKeyInfo> ListStoredProviderApiKeys()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    return ListProviderCredsLocked();
#else
    constexpr AiProviderKind kAllProviders[] = {
        AiProviderKind::GoogleGemini,
        AiProviderKind::DeepSeek,
        AiProviderKind::OpenAiCompatible,
        AiProviderKind::AnthropicClaude,
    };
    std::vector<ModelApiKeyInfo> out;
    for (AiProviderKind p : kAllProviders)
    {
        const auto st = GetProviderApiKeyStatus(p);
        if (st != ModelApiKeyStatus::NotStored)
        {
            ModelApiKeyInfo info;
            info.provider = p;
            info.enabled  = (st == ModelApiKeyStatus::Enabled);
            out.push_back(std::move(info));
        }
    }
    return out;
#endif
}

// --- Compatibility wrappers (delegate to provider-level shared key store) ---

bool SaveApiKeyForModel(AiProviderKind provider,
                        std::string_view /*model*/,
                        std::string_view api_key,
                        bool enabled)
{
    return SaveApiKeyForProvider(provider, api_key, enabled);
}

ModelApiKeyStatus GetModelApiKeyStatus(AiProviderKind provider, std::string_view /*model*/)
{
    return GetProviderApiKeyStatus(provider);
}

bool HasStoredApiKeyForModel(AiProviderKind provider, std::string_view /*model*/)
{
    return HasStoredApiKeyForProvider(provider);
}

bool IsModelApiKeyEnabled(AiProviderKind provider, std::string_view /*model*/)
{
    return GetProviderApiKeyStatus(provider) == ModelApiKeyStatus::Enabled;
}

bool SetModelApiKeyEnabled(AiProviderKind provider, std::string_view /*model*/, bool enabled)
{
    return SetProviderApiKeyEnabled(provider, enabled);
}

bool LoadApiKeyForModel(AiProviderKind provider,
                        std::string_view /*model*/,
                        std::string& out_key,
                        bool require_enabled)
{
    return LoadApiKeyForProvider(provider, out_key, require_enabled);
}

bool DeleteApiKeyForModel(AiProviderKind provider, std::string_view /*model*/)
{
    return DeleteApiKeyForProvider(provider);
}

std::vector<ModelApiKeyInfo> ListStoredModelApiKeys()
{
    return ListStoredProviderApiKeys();
}

bool SaveApiKey(std::string_view api_key)
{
#ifdef _WIN32
    const std::string trimmed = TrimAscii(api_key);
    if (trimmed.empty())
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(CredentialMutex());
    if (IsTestingCredentialTargetActive())
    {
        return WriteCredTargetLocked(ActiveCredentialTarget(), trimmed);
    }
    return WriteCredTargetLocked(
        ResolveTargetForProviderLocked(AiProviderKind::GoogleGemini),
        trimmed,
        FormatProviderCredComment(AiProviderKind::GoogleGemini, true));
#else
    return SaveApiKeyForProvider(AiProviderKind::GoogleGemini, api_key, true);
#endif
}

bool LoadApiKey(std::string& out_key)
{
    out_key.clear();
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    if (IsTestingCredentialTargetActive())
    {
        if (ReadCredTargetLocked(ActiveCredentialTarget(), out_key))
        {
            return true;
        }
        const auto list = ListProviderCredsLocked();
        for (const auto& it : list)
        {
            if (it.enabled &&
                ReadCredTargetLocked(ResolveTargetForProviderLocked(it.provider), out_key))
            {
                return true;
            }
        }
        return false;
    }
    EnsureLegacyKeysMigratedToProviderLocked();
    const auto list = ListProviderCredsLocked();
    for (const auto& it : list)
    {
        if (it.enabled &&
            ReadCredTargetLocked(ResolveTargetForProviderLocked(it.provider), out_key))
        {
            return true;
        }
    }
    return false;
#else
    for (const auto& it : ListStoredProviderApiKeys())
    {
        if (it.enabled && LoadApiKeyForProvider(it.provider, out_key, true))
        {
            return true;
        }
    }
    return false;
#endif
}

bool HasStoredApiKey()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    if (IsTestingCredentialTargetActive())
    {
        if (HasCredTargetLocked(ActiveCredentialTarget()))
        {
            return true;
        }
        return !ListProviderCredsLocked().empty();
    }
    return !ListProviderCredsLocked().empty();
#else
    return !ListStoredProviderApiKeys().empty();
#endif
}

bool DeleteApiKey()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(CredentialMutex());
    if (IsTestingCredentialTargetActive())
    {
        bool ok = DeleteCredTargetLocked(ActiveCredentialTarget());
        for (const auto& it : ListProviderCredsLocked())
        {
            ok &= DeleteCredTargetLocked(ResolveTargetForProviderLocked(it.provider));
        }
        // Clean up any stray test model credentials too
        const std::wstring modelFilter = ActiveLegacyModelCredPrefixLocked() + L"*";
        DWORD              cnt         = 0;
        PCREDENTIALW*      creds       = nullptr;
        if (CredEnumerateW(modelFilter.c_str(), 0, &cnt, &creds) == TRUE && creds != nullptr)
        {
            std::vector<std::wstring> targets;
            for (DWORD i = 0; i < cnt; ++i)
            {
                if (creds[i] && creds[i]->TargetName)
                {
                    targets.emplace_back(creds[i]->TargetName);
                }
            }
            CredFree(creds);
            for (const auto& t : targets)
            {
                ok &= DeleteCredTargetLocked(t);
            }
        }
        return ok;
    }
    const bool ok = DeleteCredTargetLocked(ResolveTargetForProviderLocked(AiProviderKind::GoogleGemini));
    DeleteLegacyCredsForProviderLocked(AiProviderKind::GoogleGemini);
    return ok;
#else
    return DeleteApiKeyForProvider(AiProviderKind::GoogleGemini);
#endif
}

}  // namespace lixteen::ai
