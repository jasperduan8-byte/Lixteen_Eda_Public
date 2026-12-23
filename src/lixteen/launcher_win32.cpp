#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <shobjidl_core.h>
#include <tlhelp32.h>
#ifdef _MSC_VER
#pragma comment(lib, "dbghelp.lib")
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

std::wstring QuoteWindowsArg(const std::wstring& arg)
{
    if (!arg.empty() &&
        arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return arg;
    }

    std::wstring out = L"\"";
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

bool HasNonEmptyEnvVar(const wchar_t* name)
{
    wchar_t buf[8]{};
    return ::GetEnvironmentVariableW(name, buf, 8) > 0;
}

std::wstring GetEnvStr(const wchar_t* name)
{
    const DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed <= 1)
    {
        return {};
    }
    std::wstring out(needed, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(name, out.data(), needed);
    if (written == 0)
    {
        return {};
    }
    out.resize(written);
    return out;
}

bool DirExists(const std::wstring& path)
{
    if (path.empty())
    {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::wstring& path)
{
    if (path.empty())
    {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool EnsureDirRecursive(const std::wstring& path)
{
    if (path.empty())
    {
        return false;
    }
    if (DirExists(path))
    {
        return true;
    }

    std::wstring norm = path;
    for (wchar_t& ch : norm)
    {
        if (ch == L'/')
        {
            ch = L'\\';
        }
    }
    while (norm.size() > 3 && norm.back() == L'\\')
    {
        norm.pop_back();
    }

    std::size_t startPos = 0;
    if (norm.size() >= 2 && norm[1] == L':')
    {
        startPos = 3;
    }
    else if (norm.rfind(L"\\\\", 0) == 0)
    {
        startPos = 2;
    }

    for (std::size_t pos = startPos; pos <= norm.size(); ++pos)
    {
        if (pos == norm.size() || norm[pos] == L'\\')
        {
            const std::wstring prefix = norm.substr(0, pos);
            if (!prefix.empty() && !DirExists(prefix))
            {
                if (!::CreateDirectoryW(prefix.c_str(), nullptr))
                {
                    const DWORD err = ::GetLastError();
                    if (err != ERROR_ALREADY_EXISTS)
                    {
                        return false;
                    }
                }
            }
        }
    }
    return DirExists(norm);
}

LONG WINAPI LauncherUnhandledExceptionFilter(EXCEPTION_POINTERS* aExceptionInfo)
{
    const std::wstring localApp = GetEnvStr(L"LOCALAPPDATA");
    if (localApp.empty())
    {
        return EXCEPTION_EXECUTE_HANDLER;
    }
    const std::wstring diagDir = localApp + L"\\LixteenEDA\\diagnostics";
    EnsureDirRecursive(diagDir);

    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    const DWORD pid = ::GetCurrentProcessId();
    wchar_t     dmpName[128]{};
    std::swprintf(dmpName, 128, L"launcher_crash_%04u%02u%02u_%02u%02u%02u_pid%lu.dmp",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                  static_cast<unsigned long>(pid));
    const std::wstring dmpPath = diagDir + L"\\" + dmpName;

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
        (void)::MiniDumpWriteDump(
            ::GetCurrentProcess(),
            pid,
            hDump,
            static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo),
            aExceptionInfo ? &mdei : nullptr,
            nullptr,
            nullptr);
        ::FlushFileBuffers(hDump);
        ::CloseHandle(hDump);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void InitializeCrashDiagnostics()
{
    const std::wstring localApp = GetEnvStr(L"LOCALAPPDATA");
    if (!localApp.empty())
    {
        EnsureDirRecursive(localApp + L"\\LixteenEDA\\diagnostics");
    }
    (void)::SetUnhandledExceptionFilter(&LauncherUnhandledExceptionFilter);
}

std::wstring ToLowerAsciiW(std::wstring_view s)
{
    std::wstring out(s);
    for (wchar_t& ch : out)
    {
        if (ch >= L'A' && ch <= L'Z')
        {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    return out;
}

std::wstring Utf8ToWideL(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }
    const int n = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0)
    {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string WideToUtf8L(std::wstring_view wide)
{
    if (wide.empty())
    {
        return {};
    }
    const int n = ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
    {
        return {};
    }
    std::string out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string TrimAsciiL(std::string_view s)
{
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
    {
        ++b;
    }
    std::size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
    {
        --e;
    }
    return std::string(s.substr(b, e - b));
}

std::string ToLowerAsciiL(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

std::string UnescapePlanValue(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            const char nxt = s[++i];
            if (nxt == '\\')
                out.push_back('\\');
            else if (nxt == 'n')
                out.push_back('\n');
            else if (nxt == 'r')
                out.push_back('\r');
            else
                out.push_back(nxt);
        }
        else
        {
            out.push_back(s[i]);
        }
    }
    return out;
}

struct NativeUpdatePlan
{
    std::filesystem::path installer_path;
    std::filesystem::path app_dir;
    std::filesystem::path relaunch_exe;
    std::filesystem::path log_path;
    std::filesystem::path reopen_project;
    std::string           expected_sha256;
    std::string           target_version;
    int                   target_hotfix_rev = 0;
    DWORD                 wait_pid          = 0;
    bool                  is_installed_mode = true;
};

bool ParseNativeUpdatePlanFile(const std::filesystem::path& planPath, NativeUpdatePlan& outPlan)
{
    std::ifstream ifs(planPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::string line;
    while (std::getline(ifs, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0)
        {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const std::string val = UnescapePlanValue(line.substr(eq + 1));
        if (key == "installer_path")
            outPlan.installer_path = std::filesystem::path(Utf8ToWideL(val));
        else if (key == "app_dir")
            outPlan.app_dir = std::filesystem::path(Utf8ToWideL(val));
        else if (key == "relaunch_exe")
            outPlan.relaunch_exe = std::filesystem::path(Utf8ToWideL(val));
        else if (key == "log_path")
            outPlan.log_path = std::filesystem::path(Utf8ToWideL(val));
        else if (key == "reopen_project")
            outPlan.reopen_project = std::filesystem::path(Utf8ToWideL(val));
        else if (key == "expected_sha256")
            outPlan.expected_sha256 = ToLowerAsciiL(TrimAsciiL(val));
        else if (key == "target_version")
            outPlan.target_version = TrimAsciiL(val);
        else if (key == "target_hotfix_rev")
            outPlan.target_hotfix_rev = std::max(0, std::atoi(val.c_str()));
        else if (key == "wait_pid")
            outPlan.wait_pid = static_cast<DWORD>(std::strtoul(val.c_str(), nullptr, 10));
        else if (key == "is_installed_mode")
            outPlan.is_installed_mode = (val != "0" && val != "false");
    }
    return !outPlan.installer_path.empty() && !outPlan.app_dir.empty();
}

void AppendUpdateBootLog(const std::filesystem::path& bootLogPath, std::string_view msg)
{
    if (bootLogPath.empty())
    {
        return;
    }
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char ts[32]{};
    std::snprintf(ts,
                  sizeof(ts),
                  "[%04u-%02u-%02u %02u:%02u:%02u] ",
                  st.wYear,
                  st.wMonth,
                  st.wDay,
                  st.wHour,
                  st.wMinute,
                  st.wSecond);
    std::ofstream ofs(bootLogPath, std::ios::binary | std::ios::app);
    if (ofs.is_open())
    {
        ofs << ts << msg << "\r\n";
    }
}

std::string ComputeFileSha256HexL(const std::filesystem::path& filePath)
{
    HANDLE hFile = ::CreateFileW(
        filePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    BCRYPT_ALG_HANDLE  hAlg  = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::string        hexOut;
    if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        ::BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0)
    {
        std::vector<BYTE> buf(131072);
        DWORD             bytesRead = 0;
        bool              ioOk      = true;
        while (::ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) != FALSE)
        {
            if (bytesRead == 0)
            {
                break;
            }
            if (::BCryptHashData(hHash, buf.data(), bytesRead, 0) != 0)
            {
                ioOk = false;
                break;
            }
        }
        if (ioOk)
        {
            BYTE digest[32]{};
            if (::BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0)
            {
                static constexpr char kHex[] = "0123456789abcdef";
                hexOut.reserve(64);
                for (BYTE b : digest)
                {
                    hexOut.push_back(kHex[(b >> 4) & 0x0F]);
                    hexOut.push_back(kHex[b & 0x0F]);
                }
            }
        }
    }
    if (hHash) ::BCryptDestroyHash(hHash);
    if (hAlg) ::BCryptCloseAlgorithmProvider(hAlg, 0);
    ::CloseHandle(hFile);
    return hexOut;
}

std::wstring NormalizeDirPrefixLowerW(std::wstring dir)
{
    for (wchar_t& ch : dir)
    {
        if (ch == L'/') ch = L'\\';
    }
    while (!dir.empty() && dir.back() == L'\\')
    {
        dir.pop_back();
    }
    dir.push_back(L'\\');
    return ToLowerAsciiW(dir);
}

void EnumerateAndOptionallyStopProcessesInDir(const std::wstring&          dirPrefixLower,
                                              DWORD                        selfPid,
                                              bool                         stopMatches,
                                              const std::filesystem::path& bootLogPath,
                                              bool&                        anyStillRunning)
{
    anyStillRunning = false;
    HANDLE hSnap    = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE)
    {
        return;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::vector<HANDLE> waitHandles;
    if (::Process32FirstW(hSnap, &pe))
    {
        do
        {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == selfPid)
            {
                continue;
            }
            HANDLE hProc = ::OpenProcess(
                stopMatches ? (PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE)
                            : PROCESS_QUERY_LIMITED_INFORMATION,
                FALSE,
                pe.th32ProcessID);
            if (!hProc)
            {
                continue;
            }
            wchar_t pathBuf[MAX_PATH * 4]{};
            DWORD   pathLen = static_cast<DWORD>(std::size(pathBuf));
            const bool got  =
                ::QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) != FALSE && pathLen > 0;
            if (got)
            {
                const std::wstring lowPath = ToLowerAsciiW(std::wstring_view(pathBuf, pathLen));
                if (lowPath.rfind(dirPrefixLower, 0) == 0)
                {
                    anyStillRunning = true;
                    if (stopMatches)
                    {
                        AppendUpdateBootLog(
                            bootLogPath,
                            "Stopping lingering process id=" + std::to_string(pe.th32ProcessID) +
                                " path=" + WideToUtf8L(std::wstring_view(pathBuf, pathLen)));
                        if (::TerminateProcess(hProc, 0) != FALSE)
                        {
                            waitHandles.push_back(hProc);
                            hProc = nullptr;
                        }
                    }
                }
            }
            if (hProc)
            {
                ::CloseHandle(hProc);
            }
        } while (::Process32NextW(hSnap, &pe));
    }
    ::CloseHandle(hSnap);

    for (HANDLE hw : waitHandles)
    {
        ::WaitForSingleObject(hw, 3000);
        ::CloseHandle(hw);
    }
}

std::string TryReadBuildManifestVersion(const std::filesystem::path& appDir)
{
    std::ifstream ifs(appDir / "BUILD_MANIFEST.json", std::ios::binary);
    if (!ifs.is_open())
    {
        return {};
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string body = ss.str();
    const std::size_t kpos = body.find("\"version\"");
    if (kpos == std::string::npos)
    {
        return {};
    }
    const std::size_t colon = body.find(':', kpos + 9);
    if (colon == std::string::npos)
    {
        return {};
    }
    const std::size_t q1 = body.find('"', colon + 1);
    if (q1 == std::string::npos)
    {
        return {};
    }
    const std::size_t q2 = body.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1)
    {
        return {};
    }
    return TrimAsciiL(body.substr(q1 + 1, q2 - (q1 + 1)));
}

int TryReadBuildManifestHotfixRev(const std::filesystem::path& appDir)
{
    std::ifstream ifs(appDir / "BUILD_MANIFEST.json", std::ios::binary);
    if (!ifs.is_open())
    {
        return 0;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string body = ss.str();
    const std::size_t kpos = body.find("\"hotfix_rev\"");
    if (kpos == std::string::npos)
    {
        return 0;
    }
    const std::size_t colon = body.find(':', kpos + 12);
    if (colon == std::string::npos)
    {
        return 0;
    }
    std::size_t p = colon + 1;
    while (p < body.size() && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n'))
    {
        ++p;
    }
    if (p >= body.size() || !std::isdigit(static_cast<unsigned char>(body[p])))
    {
        return 0;
    }
    int val = 0;
    while (p < body.size() && std::isdigit(static_cast<unsigned char>(body[p])))
    {
        val = val * 10 + (body[p] - '0');
        if (val > 1000000)
        {
            return 0;
        }
        ++p;
    }
    return val;
}

std::string TryReadExeFileVersionStr(const std::filesystem::path& exePath)
{
    DWORD       dummy = 0;
    const DWORD sz    = ::GetFileVersionInfoSizeW(exePath.c_str(), &dummy);
    if (sz == 0)
    {
        return {};
    }
    std::vector<BYTE> buf(sz);
    if (!::GetFileVersionInfoW(exePath.c_str(), 0, sz, buf.data()))
    {
        return {};
    }
    VS_FIXEDFILEINFO* ffi    = nullptr;
    UINT              ffiLen = 0;
    if (::VerQueryValueW(buf.data(), L"\\", reinterpret_cast<LPVOID*>(&ffi), &ffiLen) &&
        ffi && ffiLen >= sizeof(VS_FIXEDFILEINFO))
    {
        return std::to_string(HIWORD(ffi->dwFileVersionMS)) + "." +
               std::to_string(LOWORD(ffi->dwFileVersionMS)) + "." +
               std::to_string(HIWORD(ffi->dwFileVersionLS));
    }
    return {};
}

bool RunInstallerCommand(const std::filesystem::path& installerPath,
                         const std::wstring&          args,
                         bool                         elevateRunAs,
                         DWORD&                       outExitCode,
                         std::string&                 outErrDetail)
{
    outExitCode = static_cast<DWORD>(-1);
    std::wstring extLow = ToLowerAsciiW(installerPath.extension().wstring());
    if (extLow == L".cmd" || extLow == L".bat")
    {
        wchar_t sysDir[MAX_PATH]{};
        const UINT slen = ::GetSystemDirectoryW(sysDir, MAX_PATH);
        const std::wstring cmdExe =
            (slen > 0 && slen < MAX_PATH) ? (std::wstring(sysDir, slen) + L"\\cmd.exe") : L"cmd.exe";
        std::wstring cmdLine =
            L"\"" + cmdExe + L"\" /c \"\"" + installerPath.wstring() + L"\" " + args + L"\"";
        std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
        mutableCmd.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb          = sizeof(si);
        si.dwFlags     = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(cmdExe.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        {
            outErrDetail = "CreateProcess cmd failed err=" + std::to_string(::GetLastError());
            return false;
        }
        ::WaitForSingleObject(pi.hProcess, INFINITE);
        ::GetExitCodeProcess(pi.hProcess, &outExitCode);
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        return true;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb       = elevateRunAs ? L"runas" : L"open";
    sei.lpFile       = installerPath.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow        = SW_SHOWNORMAL;
    if (!::ShellExecuteExW(&sei))
    {
        const DWORD err = ::GetLastError();
        outErrDetail    = "ShellExecuteExW failed err=" + std::to_string(err);
        return false;
    }
    if (sei.hProcess)
    {
        ::WaitForSingleObject(sei.hProcess, INFINITE);
        ::GetExitCodeProcess(sei.hProcess, &outExitCode);
        ::CloseHandle(sei.hProcess);
    }
    else
    {
        outExitCode = 0;
    }
    return true;
}

int ApplySeamlessUpdateFromPlan(const std::filesystem::path& planPath)
{
    NativeUpdatePlan plan;
    if (!ParseNativeUpdatePlanFile(planPath, plan))
    {
        ::MessageBoxW(
            nullptr,
            L"无法读取自动更新安装计划文件，请前往官网或手动运行安装包升级。",
            L"Lixteen EDA 更新提示",
            MB_OK | MB_ICONWARNING);
        return 1;
    }

    const std::filesystem::path bootLogPath =
        plan.log_path.empty() ? (planPath.parent_path() / "lixteen_update_install.log.bootstrap.log")
                              : std::filesystem::path(plan.log_path.wstring() + L".bootstrap.log");
    const DWORD selfPid = ::GetCurrentProcessId();

    AppendUpdateBootLog(
        bootLogPath,
        "Native bootstrap started pid=" + std::to_string(selfPid) +
            " parentPid=" + std::to_string(plan.wait_pid) +
            " appDir=" + WideToUtf8L(plan.app_dir.wstring()) +
            " installer=" + WideToUtf8L(plan.installer_path.wstring()) +
            " targetVer=" + plan.target_version +
            " targetHotfixRev=" + std::to_string(plan.target_hotfix_rev));

    const std::wstring dirPrefixLower = NormalizeDirPrefixLowerW(plan.app_dir.wstring());
    if (plan.wait_pid > 0 || !dirPrefixLower.empty())
    {
        HANDLE hWait = (plan.wait_pid > 0) ? ::OpenProcess(SYNCHRONIZE, FALSE, plan.wait_pid) : nullptr;
        for (int i = 0; i < 80; ++i)
        {
            const bool parentAlive =
                (hWait != nullptr && ::WaitForSingleObject(hWait, 0) == WAIT_TIMEOUT);
            bool anyInDir = false;
            EnumerateAndOptionallyStopProcessesInDir(dirPrefixLower, selfPid, false, bootLogPath, anyInDir);
            if (!parentAlive && !anyInDir)
            {
                break;
            }
            ::Sleep(100);
        }
        if (hWait)
        {
            ::CloseHandle(hWait);
        }
    }

    bool stoppedCheck = false;
    EnumerateAndOptionallyStopProcessesInDir(dirPrefixLower, selfPid, true, bootLogPath, stoppedCheck);
    ::Sleep(250);

    std::error_code ec;
    if (!std::filesystem::exists(plan.installer_path, ec))
    {
        AppendUpdateBootLog(bootLogPath, "ERROR: Installer file missing");
        ::MessageBoxW(
            nullptr,
            (L"未找到已下载的安装包：\n" + plan.installer_path.wstring()).c_str(),
            L"Lixteen EDA 更新提示",
            MB_OK | MB_ICONWARNING);
        return 1;
    }

    if (!plan.expected_sha256.empty())
    {
        const std::string actualSha = ComputeFileSha256HexL(plan.installer_path);
        if (actualSha.empty() || actualSha != plan.expected_sha256)
        {
            AppendUpdateBootLog(
                bootLogPath,
                "ERROR: SHA-256 mismatch expected=" + plan.expected_sha256 + " actual=" + actualSha);
            ::MessageBoxW(
                nullptr,
                L"更新安装包 SHA-256 安全校验未通过，请重新检查更新并下载。",
                L"Lixteen EDA 更新提示",
                MB_OK | MB_ICONWARNING);
            return 1;
        }
    }

    bool canWriteAppDir = true;
    if (std::filesystem::exists(plan.app_dir, ec))
    {
        const std::filesystem::path probeFile =
            plan.app_dir / (L".lixteen_upd_probe_" + std::to_wstring(selfPid));
        HANDLE hProbe = ::CreateFileW(
            probeFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hProbe == INVALID_HANDLE_VALUE)
        {
            canWriteAppDir = false;
        }
        else
        {
            ::CloseHandle(hProbe);
            ::DeleteFileW(probeFile.c_str());
        }
    }

    HKEY hUninstallKey = nullptr;
    const bool isMachineInstall =
        (::RegOpenKeyExW(
             HKEY_LOCAL_MACHINE,
             L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{8E4C7A2D-53F1-4B9E-A6D3-200053116EDA}_is1",
             0,
             KEY_READ,
             &hUninstallKey) == ERROR_SUCCESS);
    if (hUninstallKey)
    {
        ::RegCloseKey(hUninstallKey);
    }

    AppendUpdateBootLog(
        bootLogPath,
        std::string("Writable=") + (canWriteAppDir ? "True" : "False") +
            " machineInstall=" + (isMachineInstall ? "True" : "False") +
            " portable=" + (!plan.is_installed_mode ? "True" : "False"));

    std::wstring baseArgs =
        L"/SILENT /SP- /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /FORCECLOSEAPPLICATIONS";
    if (!plan.log_path.empty())
    {
        baseArgs += L" /LOG=\"" + plan.log_path.wstring() + L"\"";
    }
    baseArgs += L" /DIR=\"" + plan.app_dir.wstring() + L"\"";

    DWORD       exitCode = static_cast<DWORD>(-1);
    std::string errDetail;
    bool        launched = false;
    if (!plan.is_installed_mode)
    {
        const std::wstring args = baseArgs + L" /CURRENTUSER /NOICONS";
        launched = RunInstallerCommand(plan.installer_path, args, !canWriteAppDir, exitCode, errDetail);
    }
    else if (!canWriteAppDir || isMachineInstall)
    {
        const std::wstring args = baseArgs + L" /ALLUSERS";
        launched = RunInstallerCommand(plan.installer_path, args, true, exitCode, errDetail);
    }
    else
    {
        const std::wstring args = baseArgs + L" /CURRENTUSER";
        launched = RunInstallerCommand(plan.installer_path, args, false, exitCode, errDetail);
        if (!launched || exitCode != 0)
        {
            AppendUpdateBootLog(
                bootLogPath,
                "CURRENTUSER install returned " + std::to_string(exitCode) +
                    "; retrying ALLUSERS with runas");
            errDetail.clear();
            const std::wstring elevArgs = baseArgs + L" /ALLUSERS";
            launched = RunInstallerCommand(plan.installer_path, elevArgs, true, exitCode, errDetail);
        }
    }

    AppendUpdateBootLog(
        bootLogPath,
        "Installer finished launched=" + std::string(launched ? "1" : "0") +
            " exitCode=" + std::to_string(exitCode) +
            (errDetail.empty() ? std::string() : (" detail=" + errDetail)));

    bool        verMismatch      = false;
    std::string installedVerDesc;
    std::string expectedVerDesc  = plan.target_version;
    if (plan.target_hotfix_rev > 0)
    {
        expectedVerDesc += " (热补丁 #" + std::to_string(plan.target_hotfix_rev) + ")";
    }
    if (launched && exitCode == 0 && !plan.target_version.empty())
    {
        const std::string manifestVer = TryReadBuildManifestVersion(plan.app_dir);
        const std::string exeVer      = TryReadExeFileVersionStr(plan.relaunch_exe);
        const int         actualRev   = TryReadBuildManifestHotfixRev(plan.app_dir);
        installedVerDesc = !manifestVer.empty() ? manifestVer : exeVer;
        if (plan.target_hotfix_rev > 0 && !installedVerDesc.empty())
        {
            installedVerDesc += " (热补丁 #" + std::to_string(actualRev) + ")";
        }
        if ((!manifestVer.empty() && manifestVer != plan.target_version) ||
            (!exeVer.empty() && exeVer != plan.target_version))
        {
            verMismatch = true;
            AppendUpdateBootLog(
                bootLogPath,
                "VERSION_MISMATCH expected=" + plan.target_version +
                    " manifest=" + manifestVer + " exe=" + exeVer);
        }
        else if (plan.target_hotfix_rev > 0 && actualRev < plan.target_hotfix_rev)
        {
            verMismatch = true;
            AppendUpdateBootLog(
                bootLogPath,
                "HOTFIX_REV_MISMATCH expected=" + std::to_string(plan.target_hotfix_rev) +
                    " actual=" + std::to_string(actualRev));
        }
    }

    if (!launched || exitCode != 0 || verMismatch)
    {
        std::wstring msgText;
        if (verMismatch)
        {
            msgText =
                L"更新程序未能将磁盘中的旧版本替换为 v" + Utf8ToWideL(expectedVerDesc) +
                L"（当前仍为 v" + Utf8ToWideL(installedVerDesc) +
                L"），可能有程序文件正被其他进程占用或需权限授权。\n\n";
        }
        else
        {
            msgText = L"Lixteen EDA 自动更新安装未能完成（退出码：" +
                      std::to_wstring(static_cast<int>(exitCode)) + L"）。\n\n";
            if (!errDetail.empty())
            {
                msgText += L"详细信息：" + Utf8ToWideL(errDetail) + L"\n\n";
            }
        }
        msgText += L"是否立即直接打开已下载的安装包手动完成升级（无需重新下载）？\n" +
                   plan.installer_path.wstring();

        if (::MessageBoxW(
                nullptr, msgText.c_str(), L"Lixteen EDA 更新提示", MB_YESNO | MB_ICONWARNING) == IDYES)
        {
            DWORD       manualCode = 0;
            std::string manualErr;
            ::ShellExecuteW(
                nullptr, L"open", plan.installer_path.c_str(), nullptr,
                plan.installer_path.parent_path().c_str(), SW_SHOWNORMAL);
            (void)manualCode;
            (void)manualErr;
        }
        return 1;
    }

    if (!plan.relaunch_exe.empty() && std::filesystem::exists(plan.relaunch_exe, ec))
    {
        const std::filesystem::path workDir =
            std::filesystem::exists(plan.app_dir, ec) ? plan.app_dir : plan.relaunch_exe.parent_path();
        std::wstring relCmd = QuoteWindowsArg(plan.relaunch_exe.wstring());
        if (!plan.reopen_project.empty() && std::filesystem::exists(plan.reopen_project, ec))
        {
            relCmd.push_back(L' ');
            relCmd += QuoteWindowsArg(plan.reopen_project.wstring());
        }
        std::vector<wchar_t> mutableRel(relCmd.begin(), relCmd.end());
        mutableRel.push_back(L'\0');

        STARTUPINFOW rsi{};
        rsi.cb          = sizeof(rsi);
        rsi.dwFlags     = STARTF_USESHOWWINDOW;
        rsi.wShowWindow = SW_SHOWNORMAL;
        PROCESS_INFORMATION rpi{};
        const std::wstring extLow = ToLowerAsciiW(plan.relaunch_exe.extension().wstring());
        if (extLow == L".cmd" || extLow == L".bat")
        {
            wchar_t sysDir[MAX_PATH]{};
            const UINT slen = ::GetSystemDirectoryW(sysDir, MAX_PATH);
            const std::wstring cmdExe =
                (slen > 0 && slen < MAX_PATH) ? (std::wstring(sysDir, slen) + L"\\cmd.exe") : L"cmd.exe";
            std::wstring cmdLine = L"\"" + cmdExe + L"\" /c \"" + relCmd + L"\"";
            std::vector<wchar_t> mCmd(cmdLine.begin(), cmdLine.end());
            mCmd.push_back(L'\0');
            if (::CreateProcessW(cmdExe.c_str(), mCmd.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr,
                                 workDir.c_str(), &rsi, &rpi))
            {
                ::CloseHandle(rpi.hThread);
                ::CloseHandle(rpi.hProcess);
            }
        }
        else if (::CreateProcessW(
                     plan.relaunch_exe.c_str(),
                     mutableRel.data(),
                     nullptr,
                     nullptr,
                     FALSE,
                     CREATE_NEW_PROCESS_GROUP,
                     nullptr,
                     workDir.c_str(),
                     &rsi,
                     &rpi))
        {
            ::CloseHandle(rpi.hThread);
            ::CloseHandle(rpi.hProcess);
        }
        AppendUpdateBootLog(bootLogPath, "RELAUNCH_OK exe=" + WideToUtf8L(plan.relaunch_exe.wstring()));
    }

    return 0;
}

void MigrateLixteenOnlyUserFilesIfFirstRun(const std::wstring& appDataDir,
                                           const std::wstring& targetVerDir)
{
    if (appDataDir.empty() || targetVerDir.empty())
    {
        return;
    }
    if (FileExists(targetVerDir + L"\\lixteen_ui_prefs.json"))
    {
        return;
    }
    const std::wstring oldVerDir = appDataDir + L"\\kicad\\10.0";
    if (!DirExists(oldVerDir))
    {
        return;
    }
    if (!EnsureDirRecursive(targetVerDir))
    {
        return;
    }

    WIN32_FIND_DATAW fd{};
    const std::wstring pattern = oldVerDir + L"\\lixteen_*";
    HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE)
    {
        return;
    }
    do
    {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            continue;
        }
        const std::wstring fname = fd.cFileName;
        const std::wstring low   = ToLowerAsciiW(fname);
        const bool isLixteenJson =
            low.size() >= 5 && low.rfind(L".json") == low.size() - 5;
        const bool isLixteenSqlite =
            low.rfind(L"lixteen_parts_db.sqlite", 0) == 0;
        if (!isLixteenJson && !isLixteenSqlite)
        {
            continue;
        }
        const std::wstring srcFile = oldVerDir + L"\\" + fname;
        const std::wstring dstFile = targetVerDir + L"\\" + fname;
        ::CopyFileW(srcFile.c_str(), dstFile.c_str(), TRUE);
    } while (::FindNextFileW(hFind, &fd) != FALSE);
    ::FindClose(hFind);
}

void EnablePerMonitorDpiAwareness()
{
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (!user32)
    {
        user32 = ::LoadLibraryW(L"user32.dll");
    }
    if (!user32)
    {
        return;
    }

    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto fn = reinterpret_cast<SetDpiCtxFn>(
        ::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (fn)
    {
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
}

bool RunSelfTest()
{
    const std::wstring q1 = QuoteWindowsArg(L"D:\\My Projects\\demo board.kicad_pro");
    const std::wstring q2 = QuoteWindowsArg(L"--flag=\"abc\"");
    const std::string  u1 = UnescapePlanValue("D:\\\\Projects\\\\a\\nb");
    return q1 == L"\"D:\\My Projects\\demo board.kicad_pro\"" &&
           q2 == L"\"--flag=\\\"abc\\\"\"" &&
           u1 == "D:\\Projects\\a\nb";
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int nShowCmd)
{
    // Remove CWD from default DLL search path to block pre-load DLL planting.
    if (HMODULE hKernel = ::GetModuleHandleW(L"kernel32.dll"))
    {
        using SetDefaultDllDirsFn = BOOL(WINAPI*)(DWORD);
        if (auto pFn = reinterpret_cast<SetDefaultDllDirsFn>(
                ::GetProcAddress(hKernel, "SetDefaultDllDirectories")))
        {
            (void)pFn(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        }
    }
    ::SetDllDirectoryW(L"");
    ::SetCurrentProcessExplicitAppUserModelID(L"Lixteen.EDA");
    EnablePerMonitorDpiAwareness();
    InitializeCrashDiagnostics();

    int     argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);

    bool waitForChild =
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M1_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M2_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M3_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M4_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M5_1_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M5_2_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M5_3_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M6_1_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M6_2_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_M6_3_REPORT") ||
        HasNonEmptyEnvVar(L"LIXTEEN_AUTOTEST_CLEAN_PC_REPORT");

    std::vector<std::wstring> forwardedArgs;
    if (argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring arg = argv[i];
            if (arg == L"--lixteen-launcher-self-test")
            {
                ::LocalFree(argv);
                return RunSelfTest() ? 0 : 2;
            }
            if (arg == L"--lixteen-apply-update" && i + 1 < argc)
            {
                const std::filesystem::path planPath(argv[i + 1]);
                ::LocalFree(argv);
                return ApplySeamlessUpdateFromPlan(planPath);
            }
            if (arg == L"--lixteen-wait")
            {
                waitForChild = true;
                continue;
            }
            if (arg == L"--autotest-clean-pc" || arg == L"--autotest-m6-3")
            {
                waitForChild = true;
            }
            forwardedArgs.push_back(arg);
        }
        ::LocalFree(argv);
    }

    std::wstring selfPath(1024, L'\0');
    DWORD len = ::GetModuleFileNameW(nullptr, selfPath.data(), static_cast<DWORD>(selfPath.size()));
    while (len >= selfPath.size() - 1)
    {
        selfPath.resize(selfPath.size() * 2, L'\0');
        len = ::GetModuleFileNameW(nullptr, selfPath.data(), static_cast<DWORD>(selfPath.size()));
    }
    selfPath.resize(len);

    const std::filesystem::path selfDir   = std::filesystem::path(selfPath).parent_path();
    const std::filesystem::path binDir    = selfDir / L"bin";
    std::error_code ec;
    std::filesystem::path targetExe = binDir / L"Lixteen-EDA.exe";
    if (!std::filesystem::exists(targetExe, ec))
    {
        targetExe = binDir / L"kicad.exe";
    }

    if (!std::filesystem::exists(targetExe, ec))
    {
        const std::wstring msg =
            L"未找到核心程序：\n" + targetExe.wstring() + L"\n\n请确认已解压完整发行包目录。";
        ::MessageBoxW(nullptr, msg.c_str(), L"Lixteen EDA", MB_OK | MB_ICONERROR);
        return 1;
    }

    // Isolate Lixteen user config, cache, and documents directories (respecting explicit env overrides)
    const std::wstring appData      = GetEnvStr(L"APPDATA");
    const std::wstring localAppData = GetEnvStr(L"LOCALAPPDATA");
    const std::wstring userProfile  = GetEnvStr(L"USERPROFILE");

    if (!HasNonEmptyEnvVar(L"KICAD_CONFIG_HOME") && !appData.empty())
    {
        const std::wstring lixteenCfgHome = appData + L"\\LixteenEDA";
        const std::wstring lixteenVerDir  = lixteenCfgHome + L"\\10.0";
        MigrateLixteenOnlyUserFilesIfFirstRun(appData, lixteenVerDir);
        ::SetEnvironmentVariableW(L"KICAD_CONFIG_HOME", lixteenCfgHome.c_str());
    }
    if (!HasNonEmptyEnvVar(L"KICAD_CACHE_HOME") && !localAppData.empty())
    {
        const std::wstring lixteenCacheHome = localAppData + L"\\LixteenEDA\\cache";
        ::SetEnvironmentVariableW(L"KICAD_CACHE_HOME", lixteenCacheHome.c_str());
    }
    if (!HasNonEmptyEnvVar(L"KICAD_DOCUMENTS_HOME"))
    {
        if (!userProfile.empty() && DirExists(userProfile + L"\\Documents"))
        {
            const std::wstring lixteenDocsHome = userProfile + L"\\Documents\\LixteenEDA";
            ::SetEnvironmentVariableW(L"KICAD_DOCUMENTS_HOME", lixteenDocsHome.c_str());
        }
        else if (!localAppData.empty())
        {
            const std::wstring lixteenDocsHome = localAppData + L"\\LixteenEDA\\documents";
            ::SetEnvironmentVariableW(L"KICAD_DOCUMENTS_HOME", lixteenDocsHome.c_str());
        }
    }

    // Ensure standalone packaged runtime does not behave like a build-directory launch
    // and is isolated from incompatible system Python/KiCad installations on end-user PCs.
    ::SetEnvironmentVariableW(L"KICAD_RUN_FROM_BUILD_DIR", nullptr);
    ::SetEnvironmentVariableW(L"KICAD_USE_EXTERNAL_PYTHONHOME", nullptr);
    ::SetEnvironmentVariableW(L"PYTHONHOME", nullptr);
    ::SetEnvironmentVariableW(L"PYTHONPATH", nullptr);
    ::SetEnvironmentVariableW(L"PYTHONDONTWRITEBYTECODE", L"1");

    if (GetEnvStr(L"LIXTEEN_ALLOW_EXTERNAL_KICAD_ENV") != L"1")
    {
        ::SetEnvironmentVariableW(L"KICAD", nullptr);
        ::SetEnvironmentVariableW(L"KISYSMOD", nullptr);
        ::SetEnvironmentVariableW(L"KISYS3DMOD", nullptr);
        ::SetEnvironmentVariableW(L"KICAD_SYMBOL_DIR", nullptr);
        ::SetEnvironmentVariableW(L"KICAD_PTEMPLATES", nullptr);

        const std::filesystem::path stockShare = selfDir / L"share" / L"kicad";
        ::SetEnvironmentVariableW(L"KICAD_STOCK_DATA_HOME", stockShare.c_str());
        ::SetEnvironmentVariableW(L"KICAD10_SYMBOL_DIR", (stockShare / L"symbols").c_str());
        ::SetEnvironmentVariableW(L"KICAD10_FOOTPRINT_DIR", (stockShare / L"footprints").c_str());
        ::SetEnvironmentVariableW(L"KICAD10_3DMODEL_DIR", (stockShare / L"3dmodels").c_str());
        ::SetEnvironmentVariableW(L"KICAD10_TEMPLATE_DIR", (stockShare / L"template").c_str());
        ::SetEnvironmentVariableW(L"KICAD10_DESIGN_BLOCK_DIR", (stockShare / L"blocks").c_str());
    }

    const std::filesystem::path fontsConfDir = selfDir / L"etc" / L"fonts";
    const std::filesystem::path fontsConf    = fontsConfDir / L"fonts.conf";
    if (!HasNonEmptyEnvVar(L"FONTCONFIG_FILE") && std::filesystem::exists(fontsConf, ec))
    {
        ::SetEnvironmentVariableW(L"FONTCONFIG_FILE", fontsConf.c_str());
        ::SetEnvironmentVariableW(L"FONTCONFIG_PATH", fontsConfDir.c_str());
    }

    // Prepend <self_dir>\bin to PATH so DLL resolution works even from clean shells.
    DWORD pathLen = ::GetEnvironmentVariableW(L"PATH", nullptr, 0);
    std::wstring currentPath;
    if (pathLen > 0)
    {
        currentPath.resize(pathLen, L'\0');
        ::GetEnvironmentVariableW(L"PATH", currentPath.data(), pathLen);
        while (!currentPath.empty() && currentPath.back() == L'\0')
        {
            currentPath.pop_back();
        }
    }
    const std::wstring newPath =
        binDir.wstring() + (currentPath.empty() ? L"" : (L";" + currentPath));
    ::SetEnvironmentVariableW(L"PATH", newPath.c_str());

    std::wstring cmdLine = QuoteWindowsArg(targetExe.wstring());
    for (const auto& arg : forwardedArgs)
    {
        cmdLine.push_back(L' ');
        cmdLine += QuoteWindowsArg(arg);
    }

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESHOWWINDOW;
    si.wShowWindow = static_cast<WORD>(nShowCmd);
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    const BOOL created = ::CreateProcessW(
        targetExe.c_str(),
        mutableCmd.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &si,
        &pi);

    if (!created)
    {
        const DWORD err = ::GetLastError();
        const std::wstring msg =
            L"启动 Lixteen EDA 失败，Win32 错误码：" + std::to_wstring(err);
        ::MessageBoxW(nullptr, msg.c_str(), L"Lixteen EDA", MB_OK | MB_ICONERROR);
        return 1;
    }

    DWORD exitCode = 0;
    if (waitForChild)
    {
        ::WaitForSingleObject(pi.hProcess, INFINITE);
        ::GetExitCodeProcess(pi.hProcess, &exitCode);
    }

    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
}
