#include "lixteen/workbench/crash_diagnostics.h"

#include "lixteen/util/fs.h"
#include "lixteen/util/win_utf8.h"
#include "lixteen/version.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <system_error>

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
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#ifdef _MSC_VER
#pragma comment(lib, "dbghelp.lib")
#endif
#else
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#endif

namespace lixteen::workbench
{

namespace
{

using json = nlohmann::json;

std::mutex               g_diagMutex;
CrashDiagnosticsConfig   g_diagCfg;
std::vector<std::string> g_breadcrumbs;
#ifdef _WIN32
std::atomic<bool>            g_crashHandlerInstalled{false};
std::atomic<bool>            g_inCrashHandler{false};
LPTOP_LEVEL_EXCEPTION_FILTER g_prevUnhandledFilter = nullptr;
#else
constexpr std::size_t kPosixMaxCrumbs     = 64;
constexpr std::size_t kPosixCrumbLineMax  = 320;
constexpr std::size_t kPosixPathMax       = 1024;
std::atomic<bool>     g_posixCrashInstalled{false};
std::atomic<int>      g_posixInCrashHandler{0};
std::atomic<std::size_t> g_posixCrumbCount{0};
char                  g_posixCrumbsPath[kPosixPathMax]{};
char                  g_posixAppVer[128]{};
char                  g_posixOsVer[160]{};
char                  g_posixCrumbsBuf[kPosixMaxCrumbs][kPosixCrumbLineMax]{};
struct sigaction      g_prevSigSegv{};
struct sigaction      g_prevSigAbrt{};
struct sigaction      g_prevSigBus{};
struct sigaction      g_prevSigIll{};
struct sigaction      g_prevSigFpe{};
#endif

bool IsSecretTokenChar(unsigned char ch) noexcept
{
    return std::isalnum(ch) != 0 || ch == '_' || ch == '-' || ch == '.' ||
           ch == '~' || ch == '+' || ch == '/' || ch == '=';
}

bool EqualsAsciiIgnoreCase(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
        {
            return false;
        }
    }
    return true;
}

std::string ScrubPrefixPattern(std::string_view aInput,
                               std::string_view aPrefix,
                               std::size_t      aMinSecretBodyLen,
                               bool             aCaseInsensitive)
{
    std::string out;
    out.reserve(aInput.size());

    std::size_t i = 0;
    while (i < aInput.size())
    {
        bool matchedPrefix = false;
        if (i + aPrefix.size() <= aInput.size())
        {
            const std::string_view slice = aInput.substr(i, aPrefix.size());
            matchedPrefix                = aCaseInsensitive ? EqualsAsciiIgnoreCase(slice, aPrefix)
                                                            : (slice == aPrefix);
        }
        if (matchedPrefix &&
            (i == 0 || std::isalnum(static_cast<unsigned char>(aInput[i - 1])) == 0))
        {
            std::size_t end = i + aPrefix.size();
            while (end < aInput.size() &&
                   (std::isalnum(static_cast<unsigned char>(aInput[end])) != 0 ||
                    aInput[end] == '_' || aInput[end] == '-'))
            {
                ++end;
            }
            if (end - (i + aPrefix.size()) >= aMinSecretBodyLen)
            {
                out.append(aInput.substr(i, aPrefix.size()));
                out.append("[REDACTED]");
                i = end;
                continue;
            }
        }
        out.push_back(aInput[i]);
        ++i;
    }
    return out;
}

std::string ScrubBearerTokens(std::string_view aInput)
{
    static constexpr std::string_view kBearer = "bearer";
    std::string                       out;
    out.reserve(aInput.size());

    std::size_t i = 0;
    while (i < aInput.size())
    {
        if (i + kBearer.size() < aInput.size() &&
            EqualsAsciiIgnoreCase(aInput.substr(i, kBearer.size()), kBearer) &&
            (i == 0 || std::isalnum(static_cast<unsigned char>(aInput[i - 1])) == 0))
        {
            std::size_t wsEnd = i + kBearer.size();
            while (wsEnd < aInput.size() && (aInput[wsEnd] == ' ' || aInput[wsEnd] == '\t'))
            {
                ++wsEnd;
            }
            if (wsEnd > i + kBearer.size() && wsEnd < aInput.size() &&
                IsSecretTokenChar(static_cast<unsigned char>(aInput[wsEnd])))
            {
                std::size_t tokEnd = wsEnd;
                while (tokEnd < aInput.size() &&
                       IsSecretTokenChar(static_cast<unsigned char>(aInput[tokEnd])))
                {
                    ++tokEnd;
                }
                if (aInput.substr(wsEnd, tokEnd - wsEnd) != "[REDACTED]")
                {
                    out.append(aInput.substr(i, kBearer.size()));
                    out.append(" [REDACTED]");
                    i = tokEnd;
                    continue;
                }
            }
        }
        out.push_back(aInput[i]);
        ++i;
    }
    return out;
}

std::string ScrubSensitiveKeyValueAssignments(std::string_view aInput)
{
    static constexpr std::string_view kSensitiveKeys[] = {
        "x-api-key",
        "client_secret",
        "session_token",
        "refresh_token",
        "access_token",
        "auth_token",
        "id_token",
        "api_key",
        "apikey",
        "password",
        "secret",
        "token",
    };

    std::string out;
    out.reserve(aInput.size());

    std::size_t i = 0;
    while (i < aInput.size())
    {
        std::string_view matchedKey;
        for (const std::string_view key : kSensitiveKeys)
        {
            if (i + key.size() <= aInput.size() &&
                EqualsAsciiIgnoreCase(aInput.substr(i, key.size()), key))
            {
                const bool prevWord =
                    (i > 0) && (std::isalnum(static_cast<unsigned char>(aInput[i - 1])) != 0 ||
                                aInput[i - 1] == '_');
                const std::size_t after = i + key.size();
                const bool        nextWord =
                    (after < aInput.size()) &&
                    (std::isalnum(static_cast<unsigned char>(aInput[after])) != 0 ||
                     aInput[after] == '_' || aInput[after] == '-');
                if (!prevWord && !nextWord)
                {
                    matchedKey = key;
                    break;
                }
            }
        }

        if (!matchedKey.empty())
        {
            std::size_t p = i + matchedKey.size();
            if (p < aInput.size() && (aInput[p] == '"' || aInput[p] == '\''))
            {
                ++p;
            }
            while (p < aInput.size() && (aInput[p] == ' ' || aInput[p] == '\t'))
            {
                ++p;
            }
            if (p < aInput.size() && (aInput[p] == '=' || aInput[p] == ':'))
            {
                ++p;
                while (p < aInput.size() && (aInput[p] == ' ' || aInput[p] == '\t'))
                {
                    ++p;
                }
                char quoteCh = '\0';
                if (p < aInput.size() && (aInput[p] == '"' || aInput[p] == '\''))
                {
                    quoteCh = aInput[p];
                    ++p;
                }
                const std::size_t valStart = p;
                if (quoteCh != '\0')
                {
                    while (p < aInput.size() && aInput[p] != quoteCh &&
                           aInput[p] != '\r' && aInput[p] != '\n')
                    {
                        ++p;
                    }
                }
                else
                {
                    while (p < aInput.size() &&
                           aInput[p] != ' ' && aInput[p] != '\t' &&
                           aInput[p] != '\r' && aInput[p] != '\n' &&
                           aInput[p] != '&' && aInput[p] != ',' &&
                           aInput[p] != ';' && aInput[p] != '}' &&
                           aInput[p] != '"' && aInput[p] != '\'')
                    {
                        ++p;
                    }
                }
                if (p > valStart)
                {
                    out.append(aInput.substr(i, valStart - i));
                    out.append("[REDACTED]");
                    if (quoteCh != '\0' && p < aInput.size() && aInput[p] == quoteCh)
                    {
                        out.push_back(quoteCh);
                        ++p;
                    }
                    i = p;
                    continue;
                }
            }
        }

        out.push_back(aInput[i]);
        ++i;
    }
    return out;
}

std::filesystem::path ResolveDefaultDiagnosticsDir()
{
#ifdef _WIN32
    const DWORD needed = ::GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1)
    {
        std::wstring localApp(needed, L'\0');
        const DWORD  got = ::GetEnvironmentVariableW(L"LOCALAPPDATA", localApp.data(), needed);
        if (got > 0)
        {
            localApp.resize(got);
            return std::filesystem::path(localApp) / L"LixteenEDA" / L"diagnostics";
        }
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0')
    {
        return lixteen::util::PathFromUtf8(home) / "Library" / "Logs" / "LixteenEDA" / "diagnostics";
    }
#endif
    std::error_code ec;
    return std::filesystem::temp_directory_path(ec) / "LixteenEDA" / "diagnostics";
}

std::string FormatTimestampNow(bool aCompactForFileName)
{
    const auto        now  = std::chrono::system_clock::now();
    const std::time_t nowT = std::chrono::system_clock::to_time_t(now);
    std::tm           tmVal{};
#ifdef _WIN32
    localtime_s(&tmVal, &nowT);
#else
    localtime_r(&nowT, &tmVal);
#endif
    char buf[48]{};
    if (aCompactForFileName)
    {
        std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                      tmVal.tm_year + 1900, tmVal.tm_mon + 1, tmVal.tm_mday,
                      tmVal.tm_hour, tmVal.tm_min, tmVal.tm_sec);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                      tmVal.tm_year + 1900, tmVal.tm_mon + 1, tmVal.tm_mday,
                      tmVal.tm_hour, tmVal.tm_min, tmVal.tm_sec);
    }
    return std::string(buf);
}

std::string QuerySystemOsDescription()
{
#ifdef _WIN32
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll"))
    {
        if (auto pRtlGetVersion = reinterpret_cast<RtlGetVersionFn>(
                ::GetProcAddress(hNtdll, "RtlGetVersion")))
        {
            if (pRtlGetVersion(&osvi) == 0)
            {
                char buf[96]{};
                std::snprintf(buf, sizeof(buf), "Windows %lu.%lu Build %lu (x64)",
                              static_cast<unsigned long>(osvi.dwMajorVersion),
                              static_cast<unsigned long>(osvi.dwMinorVersion),
                              static_cast<unsigned long>(osvi.dwBuildNumber));
                return std::string(buf);
            }
        }
    }
    return "Windows x64";
#elif defined(__APPLE__)
    char prodVer[64]{};
    char buildVer[64]{};
    size_t prodLen  = sizeof(prodVer) - 1;
    size_t buildLen = sizeof(buildVer) - 1;
    const bool hasProd  = (::sysctlbyname("kern.osproductversion", prodVer, &prodLen, nullptr, 0) == 0 && prodVer[0] != '\0');
    const bool hasBuild = (::sysctlbyname("kern.osversion", buildVer, &buildLen, nullptr, 0) == 0 && buildVer[0] != '\0');
#if defined(__arm64__) || defined(__aarch64__)
    const char* archStr = "arm64";
#else
    const char* archStr = "x86_64";
#endif
    if (hasProd && hasBuild)
    {
        return std::string("macOS ") + prodVer + " (Build " + buildVer + ", " + archStr + ")";
    }
    if (hasProd)
    {
        return std::string("macOS ") + prodVer + " (" + archStr + ")";
    }
    return std::string("macOS (") + archStr + ")";
#else
    return "Linux/POSIX";
#endif
}

int QueryEffectiveDpiPercent(int aConfiguredDpiPercent)
{
    if (aConfiguredDpiPercent > 0 && aConfiguredDpiPercent != 100)
    {
        return aConfiguredDpiPercent;
    }
#ifdef _WIN32
    if (HMODULE hUser32 = ::GetModuleHandleW(L"user32.dll"))
    {
        using GetDpiForSystemFn = UINT(WINAPI*)();
        if (auto pGetDpiForSystem = reinterpret_cast<GetDpiForSystemFn>(
                ::GetProcAddress(hUser32, "GetDpiForSystem")))
        {
            const UINT dpi = pGetDpiForSystem();
            if (dpi >= 72 && dpi <= 576)
            {
                return static_cast<int>((dpi * 100U + 48U) / 96U);
            }
        }
    }
#endif
    return aConfiguredDpiPercent > 0 ? aConfiguredDpiPercent : 100;
}

#ifdef _WIN32
LONG WINAPI LixteenUnhandledExceptionFilter(EXCEPTION_POINTERS* aExceptionInfo)
{
    bool expected = false;
    if (!g_inCrashHandler.compare_exchange_strong(expected, true))
    {
        return EXCEPTION_EXECUTE_HANDLER;
    }

    std::filesystem::path    diagDir;
    std::string              appVer;
    int                      dpiPct = 100;
    std::vector<std::string> crumbs;
    {
        std::lock_guard<std::mutex> lk(g_diagMutex);
        diagDir = g_diagCfg.diagnostics_dir.empty() ? ResolveDefaultDiagnosticsDir()
                                                    : g_diagCfg.diagnostics_dir;
        appVer  = g_diagCfg.app_version.empty() ? std::string(lixteen::kVersion)
                                                : g_diagCfg.app_version;
        dpiPct  = g_diagCfg.dpi_percent;
        crumbs  = g_breadcrumbs;
    }

    std::error_code ec;
    std::filesystem::create_directories(diagDir, ec);

    const DWORD       pid      = ::GetCurrentProcessId();
    const std::string stampStr = FormatTimestampNow(true);
    const std::filesystem::path dmpPath =
        diagDir / ("lixteen_crash_" + stampStr + "_pid" + std::to_string(pid) + ".dmp");

    HANDLE hDump = ::CreateFileW(dmpPath.c_str(),
                                 GENERIC_WRITE,
                                 FILE_SHARE_READ,
                                 nullptr,
                                 CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL,
                                 nullptr);
    if (hDump != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION mdei{};
        mdei.ThreadId          = ::GetCurrentThreadId();
        mdei.ExceptionPointers = aExceptionInfo;
        mdei.ClientPointers    = FALSE;

        const auto dumpType = static_cast<MINIDUMP_TYPE>(
            MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory);
        (void)::MiniDumpWriteDump(::GetCurrentProcess(),
                                  pid,
                                  hDump,
                                  dumpType,
                                  aExceptionInfo ? &mdei : nullptr,
                                  nullptr,
                                  nullptr);
        ::FlushFileBuffers(hDump);
        ::CloseHandle(hDump);
    }

    char excCodeBuf[32] = "0x00000000";
    if (aExceptionInfo && aExceptionInfo->ExceptionRecord)
    {
        std::snprintf(excCodeBuf, sizeof(excCodeBuf), "0x%08lX",
                      static_cast<unsigned long>(aExceptionInfo->ExceptionRecord->ExceptionCode));
    }

    const std::filesystem::path crumbsPath = diagDir / "crash_last_breadcrumbs.json";
    {
        json payload = {
            {"generator", "Lixteen EDA"},
            {"app_version", RedactDiagnosticText(appVer)},
            {"os_version", QuerySystemOsDescription()},
            {"dpi_percent", QueryEffectiveDpiPercent(dpiPct)},
            {"pid", static_cast<std::uint64_t>(pid)},
            {"crash_timestamp", FormatTimestampNow(false)},
            {"exception_code", std::string(excCodeBuf)},
            {"minidump_file", lixteen::util::PathToUtf8(dmpPath.filename())},
            {"breadcrumbs", crumbs},
        };
        std::ofstream ofs(crumbsPath, std::ios::binary | std::ios::trunc);
        if (ofs.is_open())
        {
            const std::string text = payload.dump(2) + "\n";
            ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
            ofs.flush();
        }
    }

    g_inCrashHandler.store(false);
    if (g_prevUnhandledFilter && g_prevUnhandledFilter != &LixteenUnhandledExceptionFilter)
    {
        return g_prevUnhandledFilter(aExceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
void CopyCStringSafe(char* aDst, std::size_t aDstCap, std::string_view aSrc) noexcept
{
    if (!aDst || aDstCap == 0) return;
    const std::size_t n = (std::min)(aSrc.size(), aDstCap - 1);
    if (n > 0) std::memcpy(aDst, aSrc.data(), n);
    aDst[n] = '\0';
}

void SyncPosixCrashStateLocked()
{
    const std::filesystem::path diagDir =
        g_diagCfg.diagnostics_dir.empty() ? ResolveDefaultDiagnosticsDir() : g_diagCfg.diagnostics_dir;
    const std::string crumbsPathUtf8 = lixteen::util::PathToUtf8(diagDir / "crash_last_breadcrumbs.json");
    CopyCStringSafe(g_posixCrumbsPath, sizeof(g_posixCrumbsPath), crumbsPathUtf8);
    const std::string appVer =
        g_diagCfg.app_version.empty() ? std::string(lixteen::kVersion) : RedactDiagnosticText(g_diagCfg.app_version);
    CopyCStringSafe(g_posixAppVer, sizeof(g_posixAppVer), appVer);
    CopyCStringSafe(g_posixOsVer, sizeof(g_posixOsVer), QuerySystemOsDescription());

    const std::size_t count = (std::min)(g_breadcrumbs.size(), kPosixMaxCrumbs);
    const std::size_t start = g_breadcrumbs.size() - count;
    for (std::size_t i = 0; i < count; ++i)
    {
        CopyCStringSafe(g_posixCrumbsBuf[i], kPosixCrumbLineMax, g_breadcrumbs[start + i]);
    }
    g_posixCrumbCount.store(count, std::memory_order_release);
}

void AsyncSafeWriteStr(int aFd, const char* aStr) noexcept
{
    if (!aStr) return;
    std::size_t len = 0;
    while (aStr[len] != '\0') ++len;
    std::size_t off = 0;
    while (off < len)
    {
        const ssize_t n = ::write(aFd, aStr + off, len - off);
        if (n <= 0) break;
        off += static_cast<std::size_t>(n);
    }
}

void AsyncSafeWriteJsonEscaped(int aFd, const char* aStr) noexcept
{
    AsyncSafeWriteStr(aFd, "\"");
    if (aStr)
    {
        for (const char* p = aStr; *p != '\0'; ++p)
        {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (c == '"') AsyncSafeWriteStr(aFd, "\\\"");
            else if (c == '\\') AsyncSafeWriteStr(aFd, "\\\\");
            else if (c == '\n') AsyncSafeWriteStr(aFd, "\\n");
            else if (c == '\r') AsyncSafeWriteStr(aFd, "\\r");
            else if (c == '\t') AsyncSafeWriteStr(aFd, "\\t");
            else if (c >= 0x20)
            {
                const char ch[2] = {*p, '\0'};
                AsyncSafeWriteStr(aFd, ch);
            }
        }
    }
    AsyncSafeWriteStr(aFd, "\"");
}

void AsyncSafeWriteUint64(int aFd, std::uint64_t aVal) noexcept
{
    char buf[32];
    int  pos = 0;
    if (aVal == 0)
    {
        buf[pos++] = '0';
    }
    else
    {
        char rev[32];
        int  rpos = 0;
        while (aVal > 0 && rpos < 31)
        {
            rev[rpos++] = static_cast<char>('0' + (aVal % 10));
            aVal /= 10;
        }
        while (rpos > 0)
        {
            buf[pos++] = rev[--rpos];
        }
    }
    buf[pos] = '\0';
    AsyncSafeWriteStr(aFd, buf);
}

const char* PosixSignalName(int aSig) noexcept
{
    switch (aSig)
    {
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGBUS:  return "SIGBUS";
        case SIGILL:  return "SIGILL";
        case SIGFPE:  return "SIGFPE";
        default:      return "SIGNAL";
    }
}

struct sigaction* PreviousSigActionSlot(int aSig) noexcept
{
    switch (aSig)
    {
        case SIGSEGV: return &g_prevSigSegv;
        case SIGABRT: return &g_prevSigAbrt;
        case SIGBUS:  return &g_prevSigBus;
        case SIGILL:  return &g_prevSigIll;
        case SIGFPE:  return &g_prevSigFpe;
        default:      return nullptr;
    }
}

void LixteenPosixCrashSignalHandler(int aSig) noexcept
{
    int expected = 0;
    if (g_posixInCrashHandler.compare_exchange_strong(expected, 1))
    {
        if (g_posixCrumbsPath[0] != '\0')
        {
            const int fd = ::open(g_posixCrumbsPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0)
            {
                AsyncSafeWriteStr(fd, "{\n  \"generator\": \"Lixteen EDA\",\n  \"app_version\": ");
                AsyncSafeWriteJsonEscaped(fd, g_posixAppVer);
                AsyncSafeWriteStr(fd, ",\n  \"os_version\": ");
                AsyncSafeWriteJsonEscaped(fd, g_posixOsVer);
                AsyncSafeWriteStr(fd, ",\n  \"pid\": ");
                AsyncSafeWriteUint64(fd, static_cast<std::uint64_t>(::getpid()));
                AsyncSafeWriteStr(fd, ",\n  \"signal\": ");
                AsyncSafeWriteJsonEscaped(fd, PosixSignalName(aSig));
                AsyncSafeWriteStr(fd, ",\n  \"breadcrumbs\": [");
                const std::size_t n = (std::min)(g_posixCrumbCount.load(std::memory_order_acquire), kPosixMaxCrumbs);
                for (std::size_t i = 0; i < n; ++i)
                {
                    AsyncSafeWriteStr(fd, i == 0 ? "\n    " : ",\n    ");
                    AsyncSafeWriteJsonEscaped(fd, g_posixCrumbsBuf[i]);
                }
                AsyncSafeWriteStr(fd, n > 0 ? "\n  ]\n}\n" : "]\n}\n");
                (void)::fsync(fd);
                ::close(fd);
            }
        }
    }

    // Restore previous/default handler and re-raise so macOS CrashReporter still records .ips report
    if (struct sigaction* prev = PreviousSigActionSlot(aSig))
    {
        ::sigaction(aSig, prev, nullptr);
    }
    else
    {
        struct sigaction dfl{};
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        ::sigaction(aSig, &dfl, nullptr);
    }
    ::raise(aSig);
}
#endif

} // namespace

void InitializeCrashDiagnostics(const CrashDiagnosticsConfig& aConfig)
{
    std::filesystem::path resolvedDir;
    {
        std::lock_guard<std::mutex> lk(g_diagMutex);
        g_diagCfg = aConfig;
        if (g_diagCfg.diagnostics_dir.empty())
        {
            g_diagCfg.diagnostics_dir = ResolveDefaultDiagnosticsDir();
        }
        if (g_diagCfg.app_version.empty())
        {
            g_diagCfg.app_version = std::string(lixteen::kVersion);
        }
        if (g_diagCfg.dpi_percent <= 0)
        {
            g_diagCfg.dpi_percent = 100;
        }
        if (g_diagCfg.max_ring_entries == 0)
        {
            g_diagCfg.max_ring_entries = 64;
        }
        if (g_breadcrumbs.size() > g_diagCfg.max_ring_entries)
        {
            const auto excess = g_breadcrumbs.size() - g_diagCfg.max_ring_entries;
            g_breadcrumbs.erase(g_breadcrumbs.begin(),
                                g_breadcrumbs.begin() + static_cast<std::ptrdiff_t>(excess));
        }
        resolvedDir = g_diagCfg.diagnostics_dir;
#ifndef _WIN32
        SyncPosixCrashStateLocked();
#endif
    }

    std::error_code ec;
    if (!resolvedDir.empty())
    {
        std::filesystem::create_directories(resolvedDir, ec);
    }

#ifdef _WIN32
    bool expected = false;
    if (g_crashHandlerInstalled.compare_exchange_strong(expected, true))
    {
        g_prevUnhandledFilter = ::SetUnhandledExceptionFilter(&LixteenUnhandledExceptionFilter);
    }
#else
    bool expected = false;
    if (g_posixCrashInstalled.compare_exchange_strong(expected, true))
    {
        struct sigaction sa{};
        sa.sa_handler = &LixteenPosixCrashSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESETHAND;
        ::sigaction(SIGSEGV, &sa, &g_prevSigSegv);
        ::sigaction(SIGABRT, &sa, &g_prevSigAbrt);
        ::sigaction(SIGBUS,  &sa, &g_prevSigBus);
        ::sigaction(SIGILL,  &sa, &g_prevSigIll);
        ::sigaction(SIGFPE,  &sa, &g_prevSigFpe);
    }
#endif
}

std::string RedactDiagnosticText(std::string_view aRaw)
{
    if (aRaw.empty())
    {
        return {};
    }
    std::string s = ScrubPrefixPattern(aRaw, "sk-", 6, false);
    s             = ScrubPrefixPattern(s, "AIza", 8, false);
    s             = ScrubBearerTokens(s);
    s             = ScrubSensitiveKeyValueAssignments(s);
    return s;
}

void RecordDiagnosticBreadcrumb(std::string_view aCategory, std::string_view aDetail)
{
    const std::string cleanCat    = RedactDiagnosticText(aCategory);
    const std::string cleanDetail = RedactDiagnosticText(aDetail);
    const std::string entry       = "[" + FormatTimestampNow(false) + "] " + cleanCat + ": " + cleanDetail;

    std::lock_guard<std::mutex> lk(g_diagMutex);
    const std::size_t cap = g_diagCfg.max_ring_entries > 0 ? g_diagCfg.max_ring_entries : 64;
    while (g_breadcrumbs.size() >= cap && !g_breadcrumbs.empty())
    {
        g_breadcrumbs.erase(g_breadcrumbs.begin());
    }
    g_breadcrumbs.push_back(entry);
#ifndef _WIN32
    SyncPosixCrashStateLocked();
#endif
}

std::vector<std::string> GetRecentDiagnosticBreadcrumbs()
{
    std::lock_guard<std::mutex> lk(g_diagMutex);
    return g_breadcrumbs;
}

std::filesystem::path ExportDiagnosticReportSummary(const std::filesystem::path& aOutputDir)
{
    std::filesystem::path    diagDir;
    std::string              appVer;
    int                      dpiPct  = 100;
    std::size_t              ringCap = 64;
    std::vector<std::string> crumbs;
    {
        std::lock_guard<std::mutex> lk(g_diagMutex);
        diagDir = g_diagCfg.diagnostics_dir.empty() ? ResolveDefaultDiagnosticsDir()
                                                    : g_diagCfg.diagnostics_dir;
        appVer  = g_diagCfg.app_version.empty() ? std::string(lixteen::kVersion)
                                                : g_diagCfg.app_version;
        dpiPct  = g_diagCfg.dpi_percent;
        ringCap = g_diagCfg.max_ring_entries > 0 ? g_diagCfg.max_ring_entries : 64;
        crumbs  = g_breadcrumbs;
    }

    const std::filesystem::path targetDir = aOutputDir.empty() ? diagDir : aOutputDir;
    std::error_code             ec;
    std::filesystem::create_directories(targetDir, ec);

    struct DumpInfo
    {
        std::string                        filename;
        std::uint64_t                      size_bytes = 0;
        std::filesystem::file_time_type    mtime{};
    };
    std::vector<DumpInfo> dumps;
    auto collectDumpsInDir = [&](const std::filesystem::path& dirPath, bool filterLixteenMacReports)
    {
        if (dirPath.empty())
        {
            return;
        }
        std::error_code itEc;
        for (const auto& entry : std::filesystem::directory_iterator(dirPath, itEc))
        {
            std::error_code stEc;
            if (!entry.is_regular_file(stEc) || stEc)
            {
                continue;
            }
            std::string ext = lixteen::util::PathToUtf8(entry.path().extension());
            for (char& ch : ext)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            const bool isDumpExt = (ext == ".dmp" || ext == ".ips" || ext == ".crash");
            if (!isDumpExt)
            {
                continue;
            }
            const std::string fname = lixteen::util::PathToUtf8(entry.path().filename());
            if (filterLixteenMacReports)
            {
                std::string low = fname;
                for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (low.find("lixteen") == std::string::npos &&
                    low.find("kicad") == std::string::npos)
                {
                    continue;
                }
            }
            const bool alreadyListed = std::any_of(
                dumps.begin(), dumps.end(),
                [&](const DumpInfo& d) { return d.filename == fname; });
            if (alreadyListed)
            {
                continue;
            }
            DumpInfo di;
            di.filename   = RedactDiagnosticText(fname);
            di.size_bytes = static_cast<std::uint64_t>(entry.file_size(stEc));
            di.mtime      = entry.last_write_time(stEc);
            dumps.push_back(std::move(di));
        }
    };

    collectDumpsInDir(diagDir, false);
    if (targetDir != diagDir)
    {
        collectDumpsInDir(targetDir, false);
    }
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0')
    {
        collectDumpsInDir(lixteen::util::PathFromUtf8(home) / "Library" / "Logs" / "DiagnosticReports", true);
    }
#endif

    std::sort(dumps.begin(), dumps.end(),
              [](const DumpInfo& a, const DumpInfo& b) { return a.mtime > b.mtime; });
    if (dumps.size() > 20)
    {
        dumps.resize(20);
    }

    json dumpArr = json::array();
    for (const auto& d : dumps)
    {
        dumpArr.push_back({
            {"filename", d.filename},
            {"size_bytes", d.size_bytes},
        });
    }

    json redactedCrumbs = json::array();
    for (const auto& c : crumbs)
    {
        redactedCrumbs.push_back(RedactDiagnosticText(c));
    }

    const std::uint64_t pid =
#ifdef _WIN32
        static_cast<std::uint64_t>(::GetCurrentProcessId());
#else
        static_cast<std::uint64_t>(::getpid());
#endif

    json summary = {
        {"generator", "Lixteen EDA"},
        {"app_version", RedactDiagnosticText(appVer)},
        {"base_kicad_version", std::string(lixteen::kBaseKiCadVersion)},
        {"os_version", QuerySystemOsDescription()},
        {"dpi_percent", QueryEffectiveDpiPercent(dpiPct)},
        {"pid", pid},
        {"exported_at", FormatTimestampNow(false)},
        {"diagnostics_dir", RedactDiagnosticText(lixteen::util::PathToUtf8(diagDir))},
        {"breadcrumb_ring_capacity", ringCap},
        {"breadcrumb_count", redactedCrumbs.size()},
        {"breadcrumbs", std::move(redactedCrumbs)},
        {"recent_minidumps", std::move(dumpArr)},
    };

    const std::filesystem::path summaryPath = targetDir / "lixteen_diagnostics_summary.json";
    std::ofstream               ofs(summaryPath, std::ios::binary | std::ios::trunc);
    if (ofs.is_open())
    {
        const std::string text = summary.dump(2) + "\n";
        ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
        ofs.flush();
    }
    return summaryPath;
}

std::filesystem::path GetCrashDiagnosticsDirectory()
{
    std::lock_guard<std::mutex> lk(g_diagMutex);
    if (g_diagCfg.diagnostics_dir.empty())
    {
        return ResolveDefaultDiagnosticsDir();
    }
    return g_diagCfg.diagnostics_dir;
}

} // namespace lixteen::workbench
