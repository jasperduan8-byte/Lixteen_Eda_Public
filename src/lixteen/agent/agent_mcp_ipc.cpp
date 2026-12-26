#include "agent/agent_internal.h"
#include "lixteen/agent/mcp_prompt_catalog.h"
#include "../ai/ai_internal.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/util/win_utf8.h"
#include "lixteen/version.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <accctrl.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace lixteen::agent
{
using namespace lixteen::agent::agent_detail;
namespace
{
using lixteen::ai::detail::SafeJsonStr;

bool SafeJsonBool(const json& obj, const char* key, bool def = false)
{
    if (!obj.is_object())
    {
        return def;
    }
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
}

bool ConstantTimeEquals(std::string_view a, std::string_view b) noexcept
{
    unsigned char diff = static_cast<unsigned char>(a.size() ^ b.size());
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i)
    {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0 && a.size() == b.size();
}

std::string MakeJsonRpcResult(const json& id, const json& result_val)
{
    json resp = {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result_val},
    };
    return resp.dump();
}

std::string MakeJsonRpcError(const json& id, int code, std::string_view message)
{
    json resp = {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {
            {"code", code},
            {"message", std::string(message)},
        }},
    };
    return resp.dump();
}

inline std::string PathToUtf8String(const std::filesystem::path& p)
{
    return lixteen::util::PathToUtf8(p);
}

#ifdef _WIN32
using lixteen::util::Utf8ToWide;
std::filesystem::path ReadEnvPathWin32(const wchar_t* name)
{
    const DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0)
    {
        return {};
    }
    std::wstring val(needed, L'\0');
    const DWORD got = ::GetEnvironmentVariableW(name, val.data(), needed);
    if (got == 0)
    {
        return {};
    }
    val.resize(got);
    return std::filesystem::path(val);
}

bool WaitOverlappedOrStop(HANDLE pipe, HANDLE stop_event, OVERLAPPED& ov, DWORD& out_bytes, DWORD timeout_ms = INFINITE)
{
    HANDLE handles[2] = {stop_event, ov.hEvent};
    const DWORD wait_rc = ::WaitForMultipleObjects(2, handles, FALSE, timeout_ms);
    if (wait_rc != WAIT_OBJECT_0 + 1)
    {
        ::CancelIoEx(pipe, &ov);
        DWORD ignored = 0;
        ::GetOverlappedResult(pipe, &ov, &ignored, TRUE);
        return false;
    }
    return ::GetOverlappedResult(pipe, &ov, &out_bytes, FALSE) == TRUE;
}

bool ReadPipeLineOverlapped(HANDLE pipe, HANDLE stop_event, std::string& out_line)
{
    out_line.clear();
    constexpr std::size_t kMaxLineBytes = 4U * 1024U * 1024U;
    HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev)
    {
        return false;
    }

    char chunk[4096];
    while (out_line.size() < kMaxLineBytes)
    {
        ::ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD bytes_read = 0;
        const BOOL ok = ::ReadFile(pipe, chunk, sizeof(chunk), &bytes_read, &ov);
        if (!ok)
        {
            const DWORD err = ::GetLastError();
            if (err == ERROR_IO_PENDING)
            {
                // Bounded read timeout prevents an idle/stalled local client from wedging the server.
                if (!WaitOverlappedOrStop(pipe, stop_event, ov, bytes_read, 15000U))
                {
                    ::CloseHandle(ev);
                    return false;
                }
            }
            else if (err == ERROR_MORE_DATA)
            {
                bytes_read = static_cast<DWORD>(sizeof(chunk));
            }
            else
            {
                ::CloseHandle(ev);
                return !out_line.empty();
            }
        }
        if (bytes_read == 0)
        {
            break;
        }
        out_line.append(chunk, bytes_read);
        const std::size_t nl = out_line.find('\n');
        if (nl != std::string::npos)
        {
            out_line.resize(nl);
            if (!out_line.empty() && out_line.back() == '\r')
            {
                out_line.pop_back();
            }
            ::CloseHandle(ev);
            return true;
        }
    }

    ::CloseHandle(ev);
    return !out_line.empty();
}

bool WritePipeAllOverlapped(HANDLE pipe, HANDLE stop_event, std::string_view payload)
{
    HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev)
    {
        return false;
    }

    std::size_t offset = 0;
    while (offset < payload.size())
    {
        ::ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        const DWORD chunk_len =
            static_cast<DWORD>(std::min<std::size_t>(payload.size() - offset, 65536U));
        DWORD written = 0;
        const BOOL ok = ::WriteFile(pipe, payload.data() + offset, chunk_len, &written, &ov);
        if (!ok)
        {
            const DWORD err = ::GetLastError();
            if (err == ERROR_IO_PENDING)
            {
                if (!WaitOverlappedOrStop(pipe, stop_event, ov, written, 30000U))
                {
                    ::CloseHandle(ev);
                    return false;
                }
            }
            else
            {
                ::CloseHandle(ev);
                return false;
            }
        }
        if (written == 0)
        {
            ::CloseHandle(ev);
            return false;
        }
        offset += written;
    }

    ::CloseHandle(ev);
    return true;
}
#endif

}  // namespace

std::string HandleMcpJsonRpcLine(std::string_view request_line, const AgentToolRegistry& registry)
{
    const auto not_ws = request_line.find_first_not_of(" \t\r\n");
    if (not_ws == std::string_view::npos)
    {
        return {};
    }

    const json req = json::parse(request_line.begin(), request_line.end(), nullptr, false);
    if (req.is_discarded() || !req.is_object())
    {
        return MakeJsonRpcError(nullptr, -32700, "Parse error");
    }

    const bool has_id = req.contains("id");
    const json id     = has_id ? req["id"] : json(nullptr);
    if (!req.contains("jsonrpc") || !req["jsonrpc"].is_string() ||
        req["jsonrpc"].get<std::string>() != "2.0" ||
        !req.contains("method") || !req["method"].is_string())
    {
        return has_id ? MakeJsonRpcError(id, -32600, "Invalid Request") : std::string();
    }

    const std::string method = req["method"].get<std::string>();
    if (!has_id)
    {
        // Notifications (including notifications/initialized) must produce no reply.
        return {};
    }

    if (method == "initialize")
    {
        std::string proto = "2024-11-05";
        if (req.contains("params") && req["params"].is_object() &&
            req["params"].contains("protocolVersion") &&
            req["params"]["protocolVersion"].is_string())
        {
            proto = req["params"]["protocolVersion"].get<std::string>();
        }
        return MakeJsonRpcResult(id, {
            {"protocolVersion", proto},
            {"capabilities", {
                {"tools", {{"listChanged", false}}},
            }},
            {"serverInfo", {
                {"name", "lixteen-eda-mcp"},
                {"version", std::string(lixteen::kVersion)},
            }},
        });
    }

    if (method == "ping")
    {
        return MakeJsonRpcResult(id, json::object());
    }

    if (method == "tools/list")
    {
        const json tools = json::parse(registry.BuildMcpToolsListJsonString(), nullptr, false);
        return MakeJsonRpcResult(id, {
            {"tools", tools.is_array() ? tools : json::array()},
        });
    }

    if (method == "tools/call")
    {
        if (!req.contains("params") || !req["params"].is_object() ||
            !req["params"].contains("name") || !req["params"]["name"].is_string())
        {
            return MakeJsonRpcError(id, -32602, "Invalid params: missing tool name");
        }
        const json& params    = req["params"];
        const std::string tname = params["name"].get<std::string>();
        if (!registry.FindTool(tname))
        {
            return MakeJsonRpcError(id, -32602, "Unknown tool: " + tname);
        }

        std::string targs = "{}";
        if (params.contains("arguments") && !params["arguments"].is_null())
        {
            if (params["arguments"].is_object())
            {
                targs = params["arguments"].dump();
            }
            else if (params["arguments"].is_string())
            {
                targs = params["arguments"].get<std::string>();
            }
            else
            {
                return MakeJsonRpcError(id, -32602, "Invalid params: arguments must be object");
            }
        }

        const AgentToolResult res = registry.InvokeTool(tname, targs);
        const std::string text_payload =
            res.content_json.empty() ? json({{"ok", res.ok}, {"summary", res.summary_text}}).dump()
                                     : res.content_json;
        return MakeJsonRpcResult(id, {
            {"content", json::array({{
                {"type", "text"},
                {"text", text_payload},
            }})},
            {"isError", !res.ok},
        });
    }

    return MakeJsonRpcError(id, -32601, "Method not found: " + method);
}

std::filesystem::path ResolveDefaultMcpSessionFilePath()
{
#ifdef _WIN32
    if (const auto override_path = ReadEnvPathWin32(L"LIXTEEN_MCP_SESSION_FILE"); !override_path.empty())
    {
        return override_path;
    }
    if (const auto local_app = ReadEnvPathWin32(L"LOCALAPPDATA"); !local_app.empty())
    {
        return local_app / "LixteenEDA" / "mcp_active_session.json";
    }
#else
    if (const char* override_env = std::getenv("LIXTEEN_MCP_SESSION_FILE");
        override_env && *override_env)
    {
        return lixteen::util::PathFromUtf8(override_env);
    }
#ifdef __APPLE__
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        return lixteen::util::PathFromUtf8(home) / "Library" / "Caches" / "LixteenEDA" /
               "mcp_active_session.json";
    }
#else
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
    {
        return lixteen::util::PathFromUtf8(xdg) / "LixteenEDA" / "mcp_active_session.json";
    }
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        return lixteen::util::PathFromUtf8(home) / ".cache" / "LixteenEDA" /
               "mcp_active_session.json";
    }
#endif
#endif
    std::error_code ec;
    return std::filesystem::temp_directory_path(ec) / "LixteenEDA" / "mcp_active_session.json";
}

std::string GenerateSessionTokenHex(std::size_t num_bytes)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::vector<unsigned char> buf(num_bytes, 0);
    bool filled = false;
#ifdef _WIN32
    if (!buf.empty())
    {
        filled = (::BCryptGenRandom(nullptr,
                                    buf.data(),
                                    static_cast<ULONG>(buf.size()),
                                    BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0);
    }
#endif
    if (!filled && !buf.empty())
    {
        std::random_device rd;
        for (std::size_t i = 0; i < buf.size(); ++i)
        {
            buf[i] = static_cast<unsigned char>(rd() & 0xFFU);
        }
    }
    std::string out;
    out.reserve(num_bytes * 2);
    for (unsigned char byte : buf)
    {
        out.push_back(kHex[(byte >> 4) & 0x0FU]);
        out.push_back(kHex[byte & 0x0FU]);
    }
    return out;
}

#ifdef _WIN32
namespace
{

bool QueryCurrentProcessUserSidStringWin32(std::wstring& out_sid_str,
                                           std::vector<unsigned char>* out_sid_bytes = nullptr)
{
    out_sid_str.clear();
    if (out_sid_bytes)
    {
        out_sid_bytes->clear();
    }

    HANDLE hToken = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &hToken) || !hToken)
    {
        return false;
    }

    DWORD needed = 0;
    ::GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
    if (needed == 0)
    {
        ::CloseHandle(hToken);
        return false;
    }

    std::vector<unsigned char> buf(needed, 0);
    if (!::GetTokenInformation(hToken, TokenUser, buf.data(), needed, &needed))
    {
        ::CloseHandle(hToken);
        return false;
    }
    ::CloseHandle(hToken);

    const auto* tokenUser = reinterpret_cast<const TOKEN_USER*>(buf.data());
    if (!tokenUser->User.Sid || !::IsValidSid(tokenUser->User.Sid))
    {
        return false;
    }

    if (out_sid_bytes)
    {
        const DWORD sidLen = ::GetLengthSid(tokenUser->User.Sid);
        out_sid_bytes->assign(static_cast<const unsigned char*>(tokenUser->User.Sid),
                              static_cast<const unsigned char*>(tokenUser->User.Sid) + sidLen);
    }

    LPWSTR sidWide = nullptr;
    if (!::ConvertSidToStringSidW(tokenUser->User.Sid, &sidWide) || !sidWide)
    {
        return false;
    }
    out_sid_str.assign(sidWide);
    ::LocalFree(sidWide);
    return !out_sid_str.empty();
}

}  // namespace
#endif

bool TightenMcpSessionFilePermissions(const std::filesystem::path& path)
{
    if (path.empty())
    {
        return false;
    }
#ifdef _WIN32
    std::wstring userSid;
    if (!QueryCurrentProcessUserSidStringWin32(userSid))
    {
        return false;
    }

    // Protected DACL (D:P) disabling parent inheritance; full access ONLY to:
    // SY (LocalSystem), BA (Built-in Administrators), and the current process user SID.
    const std::wstring sddl =
        L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;" + userSid + L")";

    PSECURITY_DESCRIPTOR pSD = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &pSD, nullptr) ||
        !pSD)
    {
        return false;
    }

    BOOL daclPresent   = FALSE;
    BOOL daclDefaulted = FALSE;
    PACL pDacl         = nullptr;
    if (!::GetSecurityDescriptorDacl(pSD, &daclPresent, &pDacl, &daclDefaulted) ||
        !daclPresent || !pDacl)
    {
        ::LocalFree(pSD);
        return false;
    }

    std::wstring mutablePath = path.wstring();
    const DWORD  rc          = ::SetNamedSecurityInfoW(
        mutablePath.data(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        pDacl,
        nullptr);
    ::LocalFree(pSD);
    return rc == ERROR_SUCCESS;
#else
    std::error_code ec;
    std::filesystem::permissions(
        path,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace,
        ec);
    return !ec;
#endif
}

bool IsMcpSessionFileAclRestrictedToCurrentUser(const std::filesystem::path& path)
{
    if (path.empty())
    {
        return false;
    }
#ifdef _WIN32
    std::wstring               userSidStr;
    std::vector<unsigned char> userSidBytes;
    if (!QueryCurrentProcessUserSidStringWin32(userSidStr, &userSidBytes) || userSidBytes.empty())
    {
        return false;
    }
    PSID currentUserSid = reinterpret_cast<PSID>(userSidBytes.data());

    BYTE  sysSidBuf[SECURITY_MAX_SID_SIZE]{};
    DWORD sysSidLen = sizeof(sysSidBuf);
    const BOOL hasSysSid =
        ::CreateWellKnownSid(WinLocalSystemSid, nullptr, sysSidBuf, &sysSidLen);

    BYTE  adminSidBuf[SECURITY_MAX_SID_SIZE]{};
    DWORD adminSidLen = sizeof(adminSidBuf);
    const BOOL hasAdminSid =
        ::CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, adminSidBuf, &adminSidLen);

    PACL                 pDacl = nullptr;
    PSECURITY_DESCRIPTOR pSD   = nullptr;
    const DWORD          rc    = ::GetNamedSecurityInfoW(
        path.c_str(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        &pDacl,
        nullptr,
        &pSD);
    if (rc != ERROR_SUCCESS || !pSD || !pDacl)
    {
        if (pSD)
        {
            ::LocalFree(pSD);
        }
        return false;
    }

    SECURITY_DESCRIPTOR_CONTROL ctrl = 0;
    DWORD                       rev  = 0;
    const bool                  isProtected =
        (::GetSecurityDescriptorControl(pSD, &ctrl, &rev) != FALSE) &&
        ((ctrl & SE_DACL_PROTECTED) != 0);

    ACL_SIZE_INFORMATION aclInfo{};
    if (!isProtected ||
        !::GetAclInformation(pDacl, &aclInfo, sizeof(aclInfo), AclSizeInformation) ||
        aclInfo.AceCount == 0)
    {
        ::LocalFree(pSD);
        return false;
    }

    bool sawCurrentUser = false;
    bool allAllowedSafe = true;
    for (DWORD i = 0; i < aclInfo.AceCount; ++i)
    {
        void* pAceRaw = nullptr;
        if (!::GetAce(pDacl, i, &pAceRaw) || !pAceRaw)
        {
            allAllowedSafe = false;
            break;
        }
        const auto* hdr = static_cast<const ACE_HEADER*>(pAceRaw);
        if (hdr->AceType == ACCESS_ALLOWED_ACE_TYPE)
        {
            const auto* allowAce = static_cast<const ACCESS_ALLOWED_ACE*>(pAceRaw);
            PSID        aceSid   = const_cast<DWORD*>(&allowAce->SidStart);
            if (::EqualSid(aceSid, currentUserSid))
            {
                sawCurrentUser = true;
            }
            else if ((hasSysSid && ::EqualSid(aceSid, sysSidBuf)) ||
                     (hasAdminSid && ::EqualSid(aceSid, adminSidBuf)))
            {
                continue;
            }
            else
            {
                allAllowedSafe = false;
                break;
            }
        }
    }

    ::LocalFree(pSD);
    return sawCurrentUser && allAllowedSafe;
#else
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0)
    {
        return false;
    }
    if (!S_ISREG(st.st_mode))
    {
        return false;
    }
    if (st.st_uid != ::geteuid())
    {
        return false;
    }
    return (st.st_mode & 0777) == 0600;
#endif
}

bool WriteMcpSessionFile(const std::filesystem::path& path, const McpSessionInfo& info)
{
    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::string payload = json({
        {"pid", info.pid},
        {"pipe_name", info.pipe_name},
        {"session_token", info.session_token},
        {"version", info.version},
    }).dump(2);

#ifdef _WIN32
    PSECURITY_DESCRIPTOR pCreateSd = nullptr;
    SECURITY_ATTRIBUTES  sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = FALSE;
    std::wstring userSid;
    if (QueryCurrentProcessUserSidStringWin32(userSid))
    {
        const std::wstring sddl =
            L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;" + userSid + L")";
        if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(
                sddl.c_str(), SDDL_REVISION_1, &pCreateSd, nullptr))
        {
            sa.lpSecurityDescriptor = pCreateSd;
        }
    }

    HANDLE hFile = ::CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        pCreateSd ? &sa : nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (pCreateSd)
    {
        ::LocalFree(pCreateSd);
    }
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    DWORD totalWritten = 0;
    const auto totalBytes = static_cast<DWORD>(payload.size());
    bool writeOk = true;
    while (totalWritten < totalBytes)
    {
        DWORD chunkWritten = 0;
        if (!::WriteFile(hFile,
                         payload.data() + totalWritten,
                         totalBytes - totalWritten,
                         &chunkWritten,
                         nullptr) ||
            chunkWritten == 0)
        {
            writeOk = false;
            break;
        }
        totalWritten += chunkWritten;
    }
    ::CloseHandle(hFile);
    if (!writeOk)
    {
        return false;
    }
    (void)TightenMcpSessionFilePermissions(path);
    return true;
#else
    int flags = O_WRONLY | O_CREAT | O_TRUNC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = ::open(path.c_str(), flags, static_cast<mode_t>(0600));
    if (fd < 0)
    {
        return false;
    }
    (void)::fchmod(fd, static_cast<mode_t>(0600));

    std::size_t totalWritten = 0;
    bool        writeOk      = true;
    while (totalWritten < payload.size())
    {
        const ssize_t w = ::write(fd, payload.data() + totalWritten, payload.size() - totalWritten);
        if (w < 0 && errno == EINTR)
        {
            continue;
        }
        if (w <= 0)
        {
            writeOk = false;
            break;
        }
        totalWritten += static_cast<std::size_t>(w);
    }
    ::close(fd);
    if (!writeOk)
    {
        return false;
    }
    (void)TightenMcpSessionFilePermissions(path);
    return true;
#endif
}

bool ReadMcpSessionFile(const std::filesystem::path& path, McpSessionInfo& out_info)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
    {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string raw = ss.str();
    const json j          = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }
    out_info               = McpSessionInfo{};
    out_info.pid           = j.value("pid", 0UL);
    out_info.pipe_name     = j.value("pipe_name", "");
    out_info.session_token = j.value("session_token", "");
    out_info.version       = j.value("version", "");
    return !out_info.pipe_name.empty() && !out_info.session_token.empty();
}

void RemoveMcpSessionFileIfOwned(
    const std::filesystem::path& path, unsigned long pid, std::string_view token)
{
    McpSessionInfo cur;
    if (!ReadMcpSessionFile(path, cur))
    {
        return;
    }
    if (cur.pid == pid && ConstantTimeEquals(cur.session_token, token))
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
}

std::string BuildMcpClientConfigJson(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path)
{
    json srv = {
        {"command", PathToUtf8String(mcp_server_exe_path)},
        {"args", json::array()},
    };
    if (!session_file_path.empty())
    {
        srv["env"] = {
            {"LIXTEEN_MCP_SESSION_FILE", PathToUtf8String(session_file_path)},
        };
    }
    return json({
        {"mcpServers", {
            {"lixteen-eda", std::move(srv)},
        }},
    }).dump(2);
}

std::string BuildAntigravityMcpConfigJson(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path)
{
    return BuildMcpClientConfigJson(mcp_server_exe_path, session_file_path);
}

namespace
{

bool WriteFileAtomically(
    const std::filesystem::path& target,
    std::string_view content,
    std::string& out_error,
    const char* errPrefix)
{
    std::error_code ec;
    if (!target.parent_path().empty())
    {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec)
        {
            out_error = std::string(errPrefix) + PathToUtf8String(target.parent_path());
            return false;
        }
    }

    std::filesystem::path tmpPath = target;
    tmpPath += ".lixteen.tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            out_error = std::string(errPrefix) + PathToUtf8String(target);
            return false;
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good())
        {
            ofs.close();
            std::filesystem::remove(tmpPath, ec);
            out_error = std::string(errPrefix) + PathToUtf8String(target);
            return false;
        }
    }

#ifdef _WIN32
    if (!::MoveFileExW(tmpPath.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::filesystem::remove(tmpPath, ec);
        out_error = std::string(errPrefix) + PathToUtf8String(target);
        return false;
    }
#else
    std::filesystem::rename(tmpPath, target, ec);
    if (ec)
    {
        std::filesystem::remove(tmpPath, ec);
        out_error = std::string(errPrefix) + PathToUtf8String(target);
        return false;
    }
#endif
    return true;
}

std::string NormalizeNewlinesLf(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
        {
            continue;
        }
        out.push_back(text[i]);
    }
    return out;
}

}  // namespace

bool MergeLixteenIntoAntigravityMcpConfigFile(
    const std::filesystem::path& config_file_path,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path)
{
    out_error.clear();
    if (config_file_path.empty() || mcp_server_exe_path.empty())
    {
        out_error = "MCP 配置文件路径或 lixteen-mcp-server.exe 路径为空。";
        return false;
    }

    json root = json::object();
    std::string existing;
    bool hadExisting = false;
    std::error_code ec;
    if (std::filesystem::exists(config_file_path, ec))
    {
        std::ifstream ifs(config_file_path, std::ios::binary);
        if (!ifs)
        {
            out_error = "无法读取现有 MCP 配置文件。";
            return false;
        }
        existing.assign((std::istreambuf_iterator<char>(ifs)),
                        std::istreambuf_iterator<char>());
        hadExisting = true;
        if (existing.find_first_not_of(" \t\r\n") != std::string::npos)
        {
            json parsed = json::parse(existing.begin(), existing.end(), nullptr, false);
            if (parsed.is_discarded() || !parsed.is_object())
            {
                out_error = "现有 MCP 配置文件 JSON 解析失败，已中止写入以保护原有内容。";
                return false;
            }
            root = std::move(parsed);
        }
    }

    json srv = {
        {"command", PathToUtf8String(mcp_server_exe_path)},
        {"args", json::array()},
    };
    if (!session_file_path.empty())
    {
        srv["env"] = {
            {"LIXTEEN_MCP_SESSION_FILE", PathToUtf8String(session_file_path)},
        };
    }

    // Avoid rewriting mcp_config.json when the lixteen-eda entry is already identical;
    // unconditional truncation on every startup triggers external IDE/AI file watchers to reload.
    if (hadExisting &&
        root.contains("mcpServers") && root["mcpServers"].is_object() &&
        root["mcpServers"].contains("lixteen-eda") &&
        root["mcpServers"]["lixteen-eda"] == srv)
    {
        return true;
    }

    if (!root.contains("mcpServers") || !root["mcpServers"].is_object())
    {
        root["mcpServers"] = json::object();
    }
    root["mcpServers"]["lixteen-eda"] = std::move(srv);

    const std::string nextContent = root.dump(2) + "\n";
    if (hadExisting && NormalizeNewlinesLf(existing) == nextContent)
    {
        return true;
    }

    return WriteFileAtomically(
        config_file_path, nextContent, out_error, "无法写入 MCP 配置文件: ");
}

bool InstallOrUpdateAntigravityLixteenPlugin(
    const std::filesystem::path& config_root_dir,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path)
{
    out_error.clear();
    if (config_root_dir.empty())
    {
        out_error = "Antigravity config root directory is empty.";
        return false;
    }

    std::error_code ec;
    const std::filesystem::path pluginRoot = config_root_dir / "plugins" / "lixteen-eda";
    const std::filesystem::path rulesDir   = pluginRoot / "rules";
    const std::filesystem::path skillsDir  = pluginRoot / "skills" / "lixteen-eda";
    const std::filesystem::path skillRefsDir = skillsDir / "references";
    std::filesystem::create_directories(rulesDir, ec);
    if (ec)
    {
        out_error = "无法创建 Antigravity 插件目录: " + PathToUtf8String(rulesDir);
        return false;
    }
    std::filesystem::create_directories(skillRefsDir, ec);
    if (ec)
    {
        out_error = "无法创建 Antigravity 技能目录: " + PathToUtf8String(skillRefsDir);
        return false;
    }

    // Ensure no duplicate mcp_config.json inside the plugin directory when ~/.gemini/config/mcp_config.json owns lixteen-eda.
    const std::filesystem::path dupPluginMcp = pluginRoot / "mcp_config.json";
    if (std::filesystem::exists(dupPluginMcp, ec))
    {
        std::filesystem::remove(dupPluginMcp, ec);
    }

    auto writeTextIfChanged = [&](const std::filesystem::path& target, std::string_view content) -> bool {
        if (std::filesystem::exists(target, ec))
        {
            std::ifstream ifs(target, std::ios::binary);
            if (ifs)
            {
                const std::string existing((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                if (NormalizeNewlinesLf(existing) == NormalizeNewlinesLf(content))
                {
                    return true;
                }
            }
        }
        return WriteFileAtomically(target, content, out_error, "无法写入 Antigravity 插件文件: ");
    };

    const McpPromptBundle mcpPack = LoadMcpPromptBundle();

    const json manifest = {
        {"name", "lixteen-eda"},
        {"version", std::string(lixteen::kVersion)},
        {"prompt_pack_version", mcpPack.version},
        {"prompt_pack_source", mcpPack.source_label},
        {"description",
         "Controls live Lixteen EDA schematics, PCBs, DRC/ERC, copper zones, and fabrication exports via the lixteen-eda MCP server."},
        {"rules", json::array({"./rules/AGENTS.md"})},
        {"skills", json::array({"./skills/lixteen-eda/SKILL.md"})},
    };
    if (!writeTextIfChanged(pluginRoot / "plugin.json", manifest.dump(2) + "\n"))
    {
        return false;
    }

    if (!writeTextIfChanged(rulesDir / "AGENTS.md", mcpPack.agy_agents_md))
    {
        return false;
    }

    if (!writeTextIfChanged(skillsDir / "SKILL.md", mcpPack.skill_md))
    {
        return false;
    }

    for (const auto& refDoc : mcpPack.skill_references)
    {
        if (refDoc.filename.empty() || refDoc.content.empty())
        {
            continue;
        }
        if (!writeTextIfChanged(skillRefsDir / lixteen::util::PathFromUtf8(refDoc.filename), refDoc.content))
        {
            return false;
        }
    }

    const std::filesystem::path mcpCfgPath = config_root_dir / "mcp_config.json";
    return MergeLixteenIntoAntigravityMcpConfigFile(mcpCfgPath, mcp_server_exe_path, out_error, session_file_path);
}

namespace
{

std::string EscapeTomlBasicString(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input)
    {
        if (ch == '\\')
        {
            out += "\\\\";
        }
        else if (ch == '"')
        {
            out += "\\\"";
        }
        else if (ch == '\r' || ch == '\n')
        {
            out += ' ';
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

bool IsCodexLixteenSectionHeader(std::string_view trimmedLine)
{
    if (trimmedLine.size() < 2 || trimmedLine.front() != '[')
    {
        return false;
    }
    const std::string low = ToLowerAscii(trimmedLine);
    return low.rfind("[mcp_servers.lixteen-eda", 0) == 0 ||
           low.rfind("[mcp_servers.\"lixteen-eda\"", 0) == 0;
}

std::string StripCodexMarkerOrSectionBlocks(
    std::string_view existingText,
    std::string_view beginMarker,
    std::string_view endMarker,
    bool stripTomlSections)
{
    std::vector<std::string> lines;
    {
        std::size_t pos = 0;
        while (pos <= existingText.size())
        {
            const std::size_t nl = existingText.find('\n', pos);
            std::string ln = (nl == std::string_view::npos)
                                 ? std::string(existingText.substr(pos))
                                 : std::string(existingText.substr(pos, nl - pos));
            if (!ln.empty() && ln.back() == '\r')
            {
                ln.pop_back();
            }
            lines.push_back(std::move(ln));
            if (nl == std::string_view::npos)
            {
                break;
            }
            pos = nl + 1;
        }
    }
    while (!lines.empty() && lines.back().empty())
    {
        lines.pop_back();
    }

    std::vector<std::string> kept;
    kept.reserve(lines.size());
    bool inMarker = false;
    bool inLixteenTomlSec = false;

    for (const auto& ln : lines)
    {
        const std::string trimmed = TrimAscii(ln);
        if (trimmed == beginMarker)
        {
            inMarker         = true;
            inLixteenTomlSec = false;
            continue;
        }
        if (inMarker)
        {
            if (trimmed == endMarker)
            {
                inMarker = false;
            }
            continue;
        }

        if (stripTomlSections)
        {
            if (!trimmed.empty() && trimmed.front() == '[')
            {
                inLixteenTomlSec = IsCodexLixteenSectionHeader(trimmed);
                if (inLixteenTomlSec)
                {
                    continue;
                }
            }
            else if (inLixteenTomlSec)
            {
                continue;
            }
        }
        kept.push_back(ln);
    }

    while (!kept.empty() && TrimAscii(kept.back()).empty())
    {
        kept.pop_back();
    }

    std::string out;
    for (std::size_t i = 0; i < kept.size(); ++i)
    {
        out += kept[i];
        out.push_back('\n');
    }
    return out;
}

bool WriteTextFileIfChanged(
    const std::filesystem::path& target,
    std::string_view content,
    std::string& out_error,
    const char* errPrefix)
{
    std::error_code ec;
    if (std::filesystem::exists(target, ec))
    {
        std::ifstream ifs(target, std::ios::binary);
        if (ifs)
        {
            const std::string existing((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (NormalizeNewlinesLf(existing) == NormalizeNewlinesLf(content))
            {
                return true;
            }
        }
    }
    return WriteFileAtomically(target, content, out_error, errPrefix);
}

}  // namespace

std::string BuildCodexMcpTomlBlock(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path)
{
    std::ostringstream ss;
    ss << "# BEGIN LIXTEEN-EDA MCP\n"
       << "[mcp_servers.lixteen-eda]\n"
       << "command = \"" << EscapeTomlBasicString(PathToUtf8String(mcp_server_exe_path)) << "\"\n"
       << "args = []\n"
       << "enabled = true\n\n"
       << "[mcp_servers.lixteen-eda.env]\n";
    if (!session_file_path.empty())
    {
        ss << "LIXTEEN_MCP_SESSION_FILE = \"" << EscapeTomlBasicString(PathToUtf8String(session_file_path)) << "\"\n";
    }
#ifdef _WIN32
    if (const auto sysRoot = ReadEnvPathWin32(L"SYSTEMROOT"); !sysRoot.empty())
    {
        ss << "SYSTEMROOT = \"" << EscapeTomlBasicString(PathToUtf8String(sysRoot)) << "\"\n";
    }
    if (const auto localApp = ReadEnvPathWin32(L"LOCALAPPDATA"); !localApp.empty())
    {
        ss << "LOCALAPPDATA = \"" << EscapeTomlBasicString(PathToUtf8String(localApp)) << "\"\n";
    }
#endif
    ss << "# END LIXTEEN-EDA MCP\n";
    return ss.str();
}

bool MergeLixteenIntoCodexConfigTomlFile(
    const std::filesystem::path& config_toml_path,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path)
{
    out_error.clear();
    if (config_toml_path.empty() || mcp_server_exe_path.empty())
    {
        out_error = "Codex config.toml 路径或 lixteen-mcp-server.exe 路径为空。";
        return false;
    }

    std::error_code ec;
    std::string existing;
    if (std::filesystem::exists(config_toml_path, ec))
    {
        std::ifstream ifs(config_toml_path, std::ios::binary);
        if (!ifs)
        {
            out_error = "无法读取现有 Codex config.toml 配置文件。";
            return false;
        }
        existing.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    }

    std::string cleaned = StripCodexMarkerOrSectionBlocks(
        existing, "# BEGIN LIXTEEN-EDA MCP", "# END LIXTEEN-EDA MCP", true);
    const std::string block = BuildCodexMcpTomlBlock(mcp_server_exe_path, session_file_path);

    std::string finalToml = cleaned;
    if (!finalToml.empty())
    {
        finalToml.push_back('\n');
    }
    finalToml += block;

    return WriteTextFileIfChanged(
        config_toml_path, finalToml, out_error, "写入 Codex config.toml 失败: ");
}

bool InstallOrUpdateCodexLixteenConfig(
    const std::filesystem::path& codex_home_dir,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path)
{
    out_error.clear();
    if (codex_home_dir.empty())
    {
        out_error = "Codex 配置目录 (CODEX_HOME) 为空。";
        return false;
    }

    if (!MergeLixteenIntoCodexConfigTomlFile(
            codex_home_dir / "config.toml", mcp_server_exe_path, out_error, session_file_path))
    {
        return false;
    }

    const std::filesystem::path agentsMdPath = codex_home_dir / "AGENTS.md";
    std::error_code ec;
    std::string existingAgents;
    if (std::filesystem::exists(agentsMdPath, ec))
    {
        std::ifstream ifs(agentsMdPath, std::ios::binary);
        if (ifs)
        {
            existingAgents.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        }
    }
    const std::string cleanedAgents = StripCodexMarkerOrSectionBlocks(
        existingAgents, "# BEGIN LIXTEEN-EDA RULES", "# END LIXTEEN-EDA RULES", false);

    const McpPromptBundle mcpPack = LoadMcpPromptBundle();
    std::string           codexBody = mcpPack.codex_agents_block_body;
    if (!codexBody.empty() && codexBody.back() != '\n')
    {
        codexBody.push_back('\n');
    }

    const std::string rulesBlock =
        "# BEGIN LIXTEEN-EDA RULES\n" + codexBody + "# END LIXTEEN-EDA RULES\n";

    std::string nextAgents = cleanedAgents;
    if (!nextAgents.empty())
    {
        nextAgents.push_back('\n');
    }
    nextAgents += rulesBlock;

    if (!WriteTextFileIfChanged(
            agentsMdPath, nextAgents, out_error, "写入 Codex AGENTS.md 规则失败: "))
    {
        return false;
    }

    const std::filesystem::path codexPlaybookDir = codex_home_dir / "lixteen-eda";
    const std::filesystem::path codexRefsDir     = codexPlaybookDir / "references";
    std::filesystem::create_directories(codexRefsDir, ec);
    if (!ec)
    {
        if (!WriteTextFileIfChanged(
                codexPlaybookDir / "SKILL.md",
                mcpPack.skill_md,
                out_error,
                "写入 Codex lixteen-eda/SKILL.md 失败: "))
        {
            return false;
        }
        for (const auto& refDoc : mcpPack.skill_references)
        {
            if (refDoc.filename.empty() || refDoc.content.empty())
            {
                continue;
            }
            if (!WriteTextFileIfChanged(
                    codexRefsDir / lixteen::util::PathFromUtf8(refDoc.filename),
                    refDoc.content,
                    out_error,
                    "写入 Codex lixteen-eda 参考模块失败: "))
            {
                return false;
            }
        }
    }
    return true;
}

struct LocalNamedPipeServer::Impl
{
    std::atomic<bool>   running{false};
    std::thread         worker;
    AgentToolDispatcher dispatcher;
#ifdef _WIN32
    HANDLE              stop_event = nullptr;
#else
    int                 listen_fd = -1;
    std::string         socket_path;
#endif
};

#ifndef _WIN32
namespace
{
std::string NormalizePosixSocketPath(std::string_view pipe_name)
{
    std::string s(pipe_name);
    constexpr std::string_view kWinPrefix = "\\\\.\\pipe\\";
    if (s.rfind(kWinPrefix, 0) == 0)
    {
        s = "/tmp/" + s.substr(kWinPrefix.size()) + ".sock";
    }
    return s;
}

bool IsUnixPeerOwnedByCurrentUser(int client_fd)
{
#ifdef __APPLE__
    uid_t euid = 0;
    gid_t egid = 0;
    if (::getpeereid(client_fd, &euid, &egid) != 0)
    {
        return false;
    }
    return euid == ::geteuid();
#elif defined(SO_PEERCRED)
    ucred     cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0)
    {
        return false;
    }
    return cred.uid == ::geteuid();
#else
    (void)client_fd;
    return true;
#endif
}

void DisableSigPipeOnSocket(int fd)
{
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)fd;
#endif
}

bool WriteAllNoSigPipe(int fd, const char* data, std::size_t len)
{
    std::size_t written = 0;
    while (written < len)
    {
#ifdef MSG_NOSIGNAL
        const ssize_t w = ::send(fd, data + written, len - written, MSG_NOSIGNAL);
#else
        const ssize_t w = ::write(fd, data + written, len - written);
#endif
        if (w < 0 && errno == EINTR)
        {
            continue;
        }
        if (w <= 0)
        {
            return false;
        }
        written += static_cast<std::size_t>(w);
    }
    return true;
}
}  // namespace
#endif

LocalNamedPipeServer::LocalNamedPipeServer() : m_impl(std::make_unique<Impl>()) {}

LocalNamedPipeServer::~LocalNamedPipeServer()
{
    Stop();
}

#ifdef _WIN32
struct CurrentUserPipeSecurity
{
    std::vector<unsigned char> sdBuf;
    std::vector<unsigned char> aclBuf;
    PSID                       sysSid = nullptr;
    SECURITY_ATTRIBUTES        sa{};
    bool                       valid = false;

    CurrentUserPipeSecurity()
    {
        HANDLE hToken = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &hToken))
        {
            return;
        }
        DWORD needed = 0;
        ::GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
        std::vector<unsigned char> tokBuf(needed);
        if (needed == 0 || !::GetTokenInformation(hToken, TokenUser, tokBuf.data(), needed, &needed))
        {
            ::CloseHandle(hToken);
            return;
        }
        ::CloseHandle(hToken);
        PSID userSid = reinterpret_cast<TOKEN_USER*>(tokBuf.data())->User.Sid;
        if (!userSid || !::IsValidSid(userSid))
        {
            return;
        }
        SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
        if (!::AllocateAndInitializeSid(&ntAuth, 1, SECURITY_LOCAL_SYSTEM_RID,
                                        0, 0, 0, 0, 0, 0, 0, &sysSid))
        {
            sysSid = nullptr;
            return;
        }

        const DWORD aclSize = static_cast<DWORD>(
            sizeof(ACL) + (sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD)) * 2 +
            ::GetLengthSid(userSid) + ::GetLengthSid(sysSid) + 16);
        aclBuf.assign(aclSize, 0);
        auto* acl = reinterpret_cast<PACL>(aclBuf.data());
        if (!::InitializeAcl(acl, aclSize, ACL_REVISION) ||
            !::AddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, userSid) ||
            !::AddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, sysSid))
        {
            return;
        }

        sdBuf.assign(SECURITY_DESCRIPTOR_MIN_LENGTH, 0);
        auto* sd = reinterpret_cast<PSECURITY_DESCRIPTOR>(sdBuf.data());
        if (!::InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION) ||
            !::SetSecurityDescriptorDacl(sd, TRUE, acl, FALSE))
        {
            return;
        }

        sa.nLength              = sizeof(SECURITY_ATTRIBUTES);
        sa.lpSecurityDescriptor = sd;
        sa.bInheritHandle       = FALSE;
        valid                   = true;
    }

    ~CurrentUserPipeSecurity()
    {
        if (sysSid)
        {
            ::FreeSid(sysSid);
            sysSid = nullptr;
        }
    }

    CurrentUserPipeSecurity(const CurrentUserPipeSecurity&)            = delete;
    CurrentUserPipeSecurity& operator=(const CurrentUserPipeSecurity&) = delete;
};

bool IsPipeClientOwnedByCurrentUser(HANDLE pipe)
{
    ULONG clientPid = 0;
    if (!::GetNamedPipeClientProcessId(pipe, &clientPid) || clientPid == 0)
    {
        return false;
    }
    if (clientPid == ::GetCurrentProcessId())
    {
        return true;
    }
    HANDLE hSelfTok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &hSelfTok))
    {
        return false;
    }
    DWORD selfNeed = 0;
    ::GetTokenInformation(hSelfTok, TokenUser, nullptr, 0, &selfNeed);
    std::vector<unsigned char> selfBuf(selfNeed);
    const bool gotSelf = (selfNeed > 0 &&
                          ::GetTokenInformation(hSelfTok, TokenUser, selfBuf.data(), selfNeed, &selfNeed));
    ::CloseHandle(hSelfTok);
    if (!gotSelf)
    {
        return false;
    }

    HANDLE hClient = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
    if (!hClient)
    {
        return false;
    }
    HANDLE hClientTok = nullptr;
    const bool openedTok = ::OpenProcessToken(hClient, TOKEN_QUERY, &hClientTok);
    ::CloseHandle(hClient);
    if (!openedTok)
    {
        return false;
    }
    DWORD cliNeed = 0;
    ::GetTokenInformation(hClientTok, TokenUser, nullptr, 0, &cliNeed);
    std::vector<unsigned char> cliBuf(cliNeed);
    const bool gotCli = (cliNeed > 0 &&
                         ::GetTokenInformation(hClientTok, TokenUser, cliBuf.data(), cliNeed, &cliNeed));
    ::CloseHandle(hClientTok);
    if (!gotCli)
    {
        return false;
    }

    PSID selfSid = reinterpret_cast<TOKEN_USER*>(selfBuf.data())->User.Sid;
    PSID cliSid  = reinterpret_cast<TOKEN_USER*>(cliBuf.data())->User.Sid;
    return selfSid && cliSid && ::EqualSid(selfSid, cliSid);
}
#endif

bool LocalNamedPipeServer::Start(
    std::string_view pipe_name,
    std::string_view session_token,
    AgentToolDispatcher dispatcher)
{
    Stop();
#ifdef _WIN32
    if (pipe_name.empty() || session_token.empty() || !dispatcher)
    {
        return false;
    }

    auto pipeSec = std::make_shared<CurrentUserPipeSecurity>();
    if (!pipeSec->valid)
    {
        return false;
    }

    m_pipeName         = std::string(pipe_name);
    m_sessionToken     = std::string(session_token);
    m_impl->dispatcher = std::move(dispatcher);
    m_impl->stop_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!m_impl->stop_event)
    {
        return false;
    }

    const std::wstring wide_pipe = Utf8ToWide(m_pipeName);
    auto createPipeInstance      = [pipeSec](const std::wstring& pipeWide, bool firstInstance) -> HANDLE
    {
        DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
        if (firstInstance)
        {
            openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;
        }
        DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT;
#ifdef PIPE_REJECT_REMOTE_CLIENTS
        pipeMode |= PIPE_REJECT_REMOTE_CLIENTS;
#endif
        return ::CreateNamedPipeW(
            pipeWide.c_str(),
            openMode,
            pipeMode,
            2,
            65536,
            65536,
            0,
            &pipeSec->sa);
    };

    HANDLE initialPipe = createPipeInstance(wide_pipe, true);
    if (initialPipe == INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(m_impl->stop_event);
        m_impl->stop_event = nullptr;
        return false;
    }

    m_impl->running.store(true);
    m_impl->worker = std::thread([this, wide_pipe, createPipeInstance, initialPipe]()
    {
        HANDLE stop_ev = m_impl->stop_event;
        HANDLE pipe    = initialPipe;
        while (m_impl->running.load())
        {
            if (pipe == INVALID_HANDLE_VALUE)
            {
                pipe = createPipeInstance(wide_pipe, false);
                if (pipe == INVALID_HANDLE_VALUE)
                {
                    ::Sleep(25);
                    continue;
                }
            }

            HANDLE conn_ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!conn_ev)
            {
                ::CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
                break;
            }

            OVERLAPPED ov{};
            ov.hEvent = conn_ev;
            bool connected = (::ConnectNamedPipe(pipe, &ov) == TRUE);
            if (!connected)
            {
                const DWORD err = ::GetLastError();
                if (err == ERROR_PIPE_CONNECTED)
                {
                    connected = true;
                }
                else if (err == ERROR_IO_PENDING)
                {
                    DWORD dummy = 0;
                    connected   = WaitOverlappedOrStop(pipe, stop_ev, ov, dummy);
                }
            }
            ::CloseHandle(conn_ev);

            if (!connected || !m_impl->running.load())
            {
                ::CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
                break;
            }

            std::string req_line;
            if (!IsPipeClientOwnedByCurrentUser(pipe))
            {
                const std::string deny =
                    json({{"ok", false}, {"content_json", R"({"ok":false,"error":"client user mismatch"})"},
                          {"summary_text", "IPC 客户端用户校验拒绝"}}).dump() + "\n";
                WritePipeAllOverlapped(pipe, stop_ev, deny);
                ::FlushFileBuffers(pipe);
            }
            else if (ReadPipeLineOverlapped(pipe, stop_ev, req_line))
            {
                const json req = json::parse(req_line.begin(), req_line.end(), nullptr, false);
                AgentToolResult res;
                if (req.is_discarded() || !req.is_object())
                {
                    res = {
                        false,
                        json({{"ok", false}, {"error", "无效的 IPC 请求 JSON"}}).dump(),
                        "IPC 请求错误",
                    };
                }
                else
                {
                    const std::string token = SafeJsonStr(req, "token");
                    if (!ConstantTimeEquals(token, m_sessionToken))
                    {
                        res = {
                            false,
                            json({{"ok", false}, {"error", "unauthorized mcp session token"}}).dump(),
                            "MCP 鉴权拒绝",
                        };
                    }
                    else
                    {
                        const std::string tool_name = SafeJsonStr(req, "tool_name");
                        std::string args_json = "{}";
                        if (const auto argIt = req.find("arguments"); argIt != req.end() && !argIt->is_null())
                        {
                            args_json = argIt->is_string() ? argIt->get<std::string>() : argIt->dump();
                        }
                        try
                        {
                            res = m_impl->dispatcher(tool_name, args_json);
                        }
                        catch (const std::exception& ex)
                        {
                            res = {
                                false,
                                json({{"ok", false}, {"error", ex.what()}}).dump(),
                                "工具执行异常",
                            };
                        }
                    }
                }

                const std::string reply_line =
                    json({
                        {"ok", res.ok},
                        {"content_json", res.content_json},
                        {"summary_text", res.summary_text},
                    }).dump() +
                    "\n";
                WritePipeAllOverlapped(pipe, stop_ev, reply_line);
                ::FlushFileBuffers(pipe);
            }

            // Pre-create next pipe instance BEFORE closing the current instance so clients never see ERROR_FILE_NOT_FOUND between calls.
            HANDLE nextPipe = m_impl->running.load() ? createPipeInstance(wide_pipe, false) : INVALID_HANDLE_VALUE;
            ::DisconnectNamedPipe(pipe);
            ::CloseHandle(pipe);
            pipe = nextPipe;
        }
        if (pipe != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(pipe);
        }
        m_impl->running.store(false);
    });

    return true;
#else
    if (pipe_name.empty() || session_token.empty() || !dispatcher)
    {
        return false;
    }

    const std::string sock_path = NormalizePosixSocketPath(pipe_name);
    if (sock_path.size() >= sizeof(sockaddr_un::sun_path))
    {
        return false;
    }

    ::unlink(sock_path.c_str());

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
    {
        return false;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        ::close(fd);
        return false;
    }
    ::chmod(sock_path.c_str(), 0600);

    if (::listen(fd, 8) != 0)
    {
        ::close(fd);
        ::unlink(sock_path.c_str());
        return false;
    }

    m_pipeName          = std::string(pipe_name);
    m_sessionToken      = std::string(session_token);
    m_impl->dispatcher  = std::move(dispatcher);
    m_impl->listen_fd   = fd;
    m_impl->socket_path = sock_path;
    m_impl->running.store(true);

    m_impl->worker = std::thread([this]()
    {
        while (m_impl->running.load())
        {
            pollfd pfd{};
            pfd.fd     = m_impl->listen_fd;
            pfd.events = POLLIN;
            const int prc = ::poll(&pfd, 1, 100);
            if (prc <= 0)
            {
                continue;
            }
            const int client_fd = ::accept(m_impl->listen_fd, nullptr, nullptr);
            if (client_fd < 0)
            {
                if (!m_impl->running.load())
                {
                    break;
                }
                continue;
            }

            if (!IsUnixPeerOwnedByCurrentUser(client_fd))
            {
                ::close(client_fd);
                continue;
            }
            DisableSigPipeOnSocket(client_fd);
            timeval sndTv{};
            sndTv.tv_sec  = 30;
            sndTv.tv_usec = 0;
            ::setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &sndTv, sizeof(sndTv));

            std::string req_line;
            char buf[4096];
            const auto readDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            for (;;)
            {
                if (!m_impl->running.load() || std::chrono::steady_clock::now() >= readDeadline)
                {
                    break;
                }
                pollfd cpfd{};
                cpfd.fd     = client_fd;
                cpfd.events = POLLIN;
                const int cprc = ::poll(&cpfd, 1, 100);
                if (cprc == 0)
                {
                    continue;
                }
                if (cprc < 0)
                {
                    if (errno == EINTR) continue;
                    break;
                }
                const ssize_t n = ::read(client_fd, buf, sizeof(buf));
                if (n < 0 && errno == EINTR)
                {
                    continue;
                }
                if (n <= 0)
                {
                    break;
                }
                req_line.append(buf, static_cast<std::size_t>(n));
                const std::size_t nl = req_line.find('\n');
                if (nl != std::string::npos)
                {
                    req_line.resize(nl);
                    break;
                }
                if (req_line.size() > 4 * 1024 * 1024)
                {
                    break;
                }
            }

            if (!m_impl->running.load() && req_line.empty())
            {
                ::close(client_fd);
                break;
            }

            const json req = json::parse(req_line.begin(), req_line.end(), nullptr, false);
            AgentToolResult res;
            if (req.is_discarded() || !req.is_object())
            {
                res = {
                    false,
                    json({{"ok", false}, {"error", "无效的 IPC 请求 JSON"}}).dump(),
                    "IPC 请求错误",
                };
            }
            else
            {
                const std::string token = SafeJsonStr(req, "token");
                if (!ConstantTimeEquals(token, m_sessionToken))
                {
                    res = {
                        false,
                        json({{"ok", false}, {"error", "unauthorized mcp session token"}}).dump(),
                        "MCP 鉴权拒绝",
                    };
                }
                else
                {
                    const std::string tool_name = SafeJsonStr(req, "tool_name");
                    std::string args_json = "{}";
                    if (const auto argIt = req.find("arguments"); argIt != req.end() && !argIt->is_null())
                    {
                        args_json = argIt->is_string() ? argIt->get<std::string>() : argIt->dump();
                    }
                    try
                    {
                        res = m_impl->dispatcher(tool_name, args_json);
                    }
                    catch (const std::exception& ex)
                    {
                        res = {
                            false,
                            json({{"ok", false}, {"error", ex.what()}}).dump(),
                            "工具执行异常",
                        };
                    }
                }
            }

            const std::string reply_line =
                json({
                    {"ok", res.ok},
                    {"content_json", res.content_json},
                    {"summary_text", res.summary_text},
                }).dump() +
                "\n";

            (void)WriteAllNoSigPipe(client_fd, reply_line.data(), reply_line.size());
            ::close(client_fd);
        }
        m_impl->running.store(false);
    });

    return true;
#endif
}

void LocalNamedPipeServer::Stop()
{
#ifdef _WIN32
    m_impl->running.store(false);
    if (m_impl->stop_event)
    {
        ::SetEvent(m_impl->stop_event);
    }
    if (m_impl->worker.joinable())
    {
        m_impl->worker.join();
    }
    if (m_impl->stop_event)
    {
        ::CloseHandle(m_impl->stop_event);
        m_impl->stop_event = nullptr;
    }
#else
    m_impl->running.store(false);
    if (m_impl->listen_fd >= 0)
    {
        ::shutdown(m_impl->listen_fd, SHUT_RDWR);
    }
    if (m_impl->worker.joinable())
    {
        m_impl->worker.join();
    }
    if (m_impl->listen_fd >= 0)
    {
        ::close(m_impl->listen_fd);
        m_impl->listen_fd = -1;
    }
    if (!m_impl->socket_path.empty())
    {
        ::unlink(m_impl->socket_path.c_str());
        m_impl->socket_path.clear();
    }
#endif
}

bool LocalNamedPipeServer::IsRunning() const noexcept
{
    return m_impl->running.load();
}

AgentToolResult CallNamedPipeAgentTool(
    const McpSessionInfo& session,
    std::string_view tool_name,
    std::string_view args_json,
    int timeout_ms)
{
#ifdef _WIN32
    if (session.pipe_name.empty() || session.session_token.empty())
    {
        return {
            false,
            json({{"ok", false}, {"error", "无效的 MCP 会话描述"}}).dump(),
            "会话无效",
        };
    }

    const std::wstring wide_pipe = Utf8ToWide(session.pipe_name);
    const auto startTs = std::chrono::steady_clock::now();
    const auto deadline = startTs + std::chrono::milliseconds(std::max(500, timeout_ms));
    HANDLE pipe = INVALID_HANDLE_VALUE;
    while (std::chrono::steady_clock::now() < deadline)
    {
        pipe = ::CreateFileW(
            wide_pipe.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
            nullptr);
        if (pipe != INVALID_HANDLE_VALUE)
        {
            break;
        }
        const DWORD err = ::GetLastError();
        if (err == ERROR_PIPE_BUSY)
        {
            ::WaitNamedPipeW(wide_pipe.c_str(), 100);
            continue;
        }
        if (err == ERROR_FILE_NOT_FOUND &&
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTs)
                    .count() < 400)
        {
            ::Sleep(15);
            continue;
        }
        break;
    }

    if (pipe == INVALID_HANDLE_VALUE)
    {
        const DWORD err = ::GetLastError();
        return {
            false,
            json({
                {"ok", false},
                {"error", "无法连接运行中的 Lixteen EDA 桌面实例（Win32 错误码 " + std::to_string(err) + "）"},
            }).dump(),
            "连接桌面实例失败",
        };
    }

    json args_obj = ParseJsonObjectOrEmpty(args_json);
    const std::string req_line =
        json({
            {"token", session.session_token},
            {"tool_name", std::string(tool_name)},
            {"arguments", args_obj},
        }).dump() +
        "\n";

    std::size_t written_total = 0;
    while (written_total < req_line.size())
    {
        DWORD written = 0;
        const DWORD to_write =
            static_cast<DWORD>(std::min<std::size_t>(req_line.size() - written_total, 65536U));
        if (!::WriteFile(pipe, req_line.data() + written_total, to_write, &written, nullptr) ||
            written == 0)
        {
            ::CloseHandle(pipe);
            return {
                false,
                json({{"ok", false}, {"error", "写入 Named Pipe 请求失败"}}).dump(),
                "IPC 写入失败",
            };
        }
        written_total += written;
    }

    std::string reply_line;
    char buf[4096];
    for (;;)
    {
        DWORD bytes_read = 0;
        if (!::ReadFile(pipe, buf, sizeof(buf), &bytes_read, nullptr) || bytes_read == 0)
        {
            break;
        }
        reply_line.append(buf, bytes_read);
        const std::size_t nl = reply_line.find('\n');
        if (nl != std::string::npos)
        {
            reply_line.resize(nl);
            break;
        }
    }
    ::CloseHandle(pipe);

    const json parsed = json::parse(reply_line.begin(), reply_line.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return {
            false,
            json({{"ok", false}, {"error", "Lixteen EDA IPC 返回格式无效"}}).dump(),
            "IPC 响应无效",
        };
    }

    return {
        SafeJsonBool(parsed, "ok", false),
        SafeJsonStr(parsed, "content_json", "{}"),
        SafeJsonStr(parsed, "summary_text"),
    };
#else
    if (session.pipe_name.empty() || session.session_token.empty())
    {
        return {
            false,
            json({{"ok", false}, {"error", "无效的 MCP 会话描述"}}).dump(),
            "会话无效",
        };
    }

    const std::string sock_path = NormalizePosixSocketPath(session.pipe_name);
    if (sock_path.size() >= sizeof(sockaddr_un::sun_path))
    {
        return {
            false,
            json({{"ok", false}, {"error", "Unix Domain Socket 路径过长"}}).dump(),
            "路径无效",
        };
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);

    const int clamped_ms = std::max(500, timeout_ms);
    const auto startTs   = std::chrono::steady_clock::now();
    const auto deadline  = startTs + std::chrono::milliseconds(clamped_ms);

    int fd      = -1;
    int lastErr = 0;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const int cand = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (cand < 0)
        {
            return {
                false,
                json({{"ok", false}, {"error", "无法创建 Unix Domain Socket"}}).dump(),
                "创建套接字失败",
            };
        }
        DisableSigPipeOnSocket(cand);
        timeval tv{};
        tv.tv_sec  = clamped_ms / 1000;
        tv.tv_usec = (clamped_ms % 1000) * 1000;
        ::setsockopt(cand, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(cand, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (::connect(cand, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0)
        {
            fd = cand;
            break;
        }
        lastErr = errno;
        ::close(cand);
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - startTs)
                                   .count();
        if ((lastErr == EAGAIN || lastErr == ENOENT || lastErr == ECONNREFUSED) && elapsedMs < 400)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }
        break;
    }

    if (fd < 0)
    {
        return {
            false,
            json({
                {"ok", false},
                {"error", "无法连接运行中的 Lixteen EDA 桌面实例（POSIX errno=" + std::to_string(lastErr) + "）"},
            }).dump(),
            "连接桌面实例失败",
        };
    }

    json args_obj = ParseJsonObjectOrEmpty(args_json);
    const std::string req_line =
        json({
            {"token", session.session_token},
            {"tool_name", std::string(tool_name)},
            {"arguments", args_obj},
        }).dump() +
        "\n";

    if (!WriteAllNoSigPipe(fd, req_line.data(), req_line.size()))
    {
        ::close(fd);
        return {
            false,
            json({{"ok", false}, {"error", "写入 Unix Domain Socket 请求失败"}}).dump(),
            "IPC 写入失败",
        };
    }

    std::string reply_line;
    char buf[4096];
    for (;;)
    {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            break;
        }
        reply_line.append(buf, static_cast<std::size_t>(n));
        const std::size_t nl = reply_line.find('\n');
        if (nl != std::string::npos)
        {
            reply_line.resize(nl);
            break;
        }
        if (reply_line.size() > 8 * 1024 * 1024)
        {
            break;
        }
    }
    ::close(fd);

    const json parsed = json::parse(reply_line.begin(), reply_line.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
    {
        return {
            false,
            json({{"ok", false}, {"error", "Lixteen EDA IPC 返回格式无效"}}).dump(),
            "IPC 响应无效",
        };
    }

    return {
        SafeJsonBool(parsed, "ok", false),
        SafeJsonStr(parsed, "content_json", "{}"),
        SafeJsonStr(parsed, "summary_text"),
    };
#endif
}


}  // namespace lixteen::agent
