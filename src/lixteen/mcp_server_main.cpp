#include "lixteen/agent/agent_core.h"
#include "lixteen/version.h"
#include "lixteen/workspace/git_server_manager.h"

#include <cctype>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace
{

bool RunMcpBridgeSelfTest()
{
    using namespace lixteen::agent;

#ifdef _WIN32
    const std::string pipe_name =
        "\\\\.\\pipe\\lixteen-eda-mcp-selftest-" + GenerateSessionTokenHex(6);
#else
    const std::string pipe_name =
        "/tmp/lixteen-eda-mcp-selftest-" + GenerateSessionTokenHex(6) + ".sock";
#endif
    const std::string good_token = GenerateSessionTokenHex(16);

    LocalNamedPipeServer server;
    const bool started = server.Start(
        pipe_name,
        good_token,
        [](std::string_view tool_name, std::string_view args_json) -> AgentToolResult
        {
            return {
                true,
                std::string("{\"ok\":true,\"tool\":\"") + std::string(tool_name) +
                    "\",\"args_len\":" + std::to_string(args_json.size()) + "}",
                "selftest ok",
            };
        });
    if (!started || !server.IsRunning())
    {
        std::cerr << "[FAIL] LocalNamedPipeServer failed to start\n";
        return false;
    }

    McpSessionInfo session;
    session.pid           = 12345;
    session.pipe_name     = pipe_name;
    session.session_token = good_token;
    session.version       = std::string(lixteen::kVersion);

    AgentToolRegistry reg;
    RegisterCanonicalM51Tools(reg, [&session](std::string_view name, std::string_view args) -> AgentToolResult
    {
        return CallNamedPipeAgentTool(session, name, args, 5000);
    });

    const std::string init_reply = HandleMcpJsonRpcLine(
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}})",
        reg);
    const std::string notif_reply = HandleMcpJsonRpcLine(
        R"({"jsonrpc":"2.0","method":"notifications/initialized"})", reg);
    const std::string list_reply = HandleMcpJsonRpcLine(
        R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})", reg);
    const std::string call_reply = HandleMcpJsonRpcLine(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"project_get_state","arguments":{}}})",
        reg);
    const std::string unknown_reply = HandleMcpJsonRpcLine(
        R"({"jsonrpc":"2.0","id":4,"method":"nonexistent/method"})", reg);

    McpSessionInfo bad_session = session;
    bad_session.session_token  = "wrong-token";
    const AgentToolResult bad_res =
        CallNamedPipeAgentTool(bad_session, "project_get_state", "{}", 3000);

    server.Stop();

    if (init_reply.find("lixteen-eda-mcp") == std::string::npos ||
        !notif_reply.empty() ||
        reg.ListTools().size() != static_cast<std::size_t>(kCanonicalM5ToolCount) ||
        list_reply.find("sch_add_wires_and_labels") == std::string::npos ||
        list_reply.find("sch_place_components") == std::string::npos ||
        list_reply.find("sch_connect_pins") == std::string::npos ||
        list_reply.find("sch_synthesize_module") == std::string::npos ||
        list_reply.find("design_review_and_autofix") == std::string::npos ||
        list_reply.find("sim_run_si_analysis") == std::string::npos ||
        list_reply.find("sim_run_pi_analysis") == std::string::npos ||
        list_reply.find("sim_run_thermal_analysis") == std::string::npos ||
        list_reply.find("sim_run_rf_antenna_analysis") == std::string::npos ||
        list_reply.find("pcb_add_tracks_and_graphics") == std::string::npos ||
        list_reply.find("pcb_sync_from_schematic") == std::string::npos ||
        list_reply.find("query_pcb_sync_status") == std::string::npos ||
        list_reply.find("pcb_place_footprints") == std::string::npos ||
        list_reply.find("pcb_autoroute_nets") == std::string::npos ||
        list_reply.find("pcb_manage_copper_zones") == std::string::npos ||
        list_reply.find("canvas_export_preview_png") == std::string::npos ||
        list_reply.find("pcb_export_manufacturing_package") == std::string::npos ||
        call_reply.find("\"isError\":false") == std::string::npos ||
        call_reply.find("project_get_state") == std::string::npos ||
        unknown_reply.find("-32601") == std::string::npos ||
        bad_res.ok ||
        bad_res.content_json.find("unauthorized") == std::string::npos)
    {
        std::cerr << "[FAIL] MCP JSON-RPC / NamedPipe IPC self-test assertion failed"
                  << " (tools=" << reg.ListTools().size()
                  << ", expected=" << kCanonicalM5ToolCount
                  << ", init=" << init_reply.size()
                  << ", call_ok=" << (call_reply.find("\"isError\":false") != std::string::npos)
                  << ", bad_ok=" << bad_res.ok
                  << ", bad_json=" << bad_res.content_json << ")\n";
        return false;
    }

    std::cout << "[PASS] lixteen-mcp-server self-test passed (" << reg.ListTools().size()
              << " canonical tools, auth + IPC verified).\n";
    return true;
}

}  // namespace

namespace
{

[[maybe_unused]] std::string ReadEnvVarCopy(const char* name)
{
    if (!name || !*name)
    {
        return {};
    }
#ifdef _WIN32
    char* raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) != 0 || !raw)
    {
        return {};
    }
    std::string out(raw);
    std::free(raw);
    return out;
#else
    const char* raw = std::getenv(name);
    return raw ? std::string(raw) : std::string{};
#endif
}

int TryHandleGitAskpassMode(int argc, char** argv)
{
    if (ReadEnvVarCopy("LIXTEEN_GIT_ASKPASS_MODE") != "1")
    {
        return -1;
    }
    const std::string targetUtf8 = ReadEnvVarCopy("LIXTEEN_GIT_CRED_TARGET");
    // Strictly confine askpass reads to ServerCred entries — NEVER allow reading AI API keys!
    constexpr std::string_view kAllowedPrefix = "LixteenEDA/V2/ServerCred/";
    if (targetUtf8.size() <= kAllowedPrefix.size() ||
        targetUtf8.compare(0, kAllowedPrefix.size(), kAllowedPrefix) != 0)
    {
        return 1;
    }

    std::string username;
    std::string secret;
#ifdef _WIN32
    const int wLen = MultiByteToWideChar(CP_UTF8, 0, targetUtf8.data(), static_cast<int>(targetUtf8.size()), nullptr, 0);
    if (wLen <= 0)
    {
        return 1;
    }
    std::wstring targetW(static_cast<std::size_t>(wLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, targetUtf8.data(), static_cast<int>(targetUtf8.size()), targetW.data(), wLen);

    PCREDENTIALW rawCred = nullptr;
    if (CredReadW(targetW.c_str(), CRED_TYPE_GENERIC, 0, &rawCred) != TRUE || !rawCred)
    {
        return 1;
    }

    auto wideToUtf8 = [](const wchar_t* ws) -> std::string
    {
        if (!ws || !*ws) return {};
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
        if (bytes <= 1) return {};
        std::string out(static_cast<std::size_t>(bytes - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), bytes, nullptr, nullptr);
        return out;
    };

    username = wideToUtf8(rawCred->UserName);
    if (rawCred->CredentialBlob && rawCred->CredentialBlobSize > 0)
    {
        secret.assign(reinterpret_cast<const char*>(rawCred->CredentialBlob), rawCred->CredentialBlobSize);
    }
    CredFree(rawCred);
#else
    const std::string serverId = targetUtf8.substr(kAllowedPrefix.size());
    if (serverId.empty() || serverId.find('/') != std::string::npos ||
        serverId.find('\\') != std::string::npos)
    {
        return 1;
    }
    if (!lixteen::workspace::LoadServerCredential(serverId, &username, &secret, nullptr))
    {
        return 1;
    }
#endif

    std::string promptLow;
    if (argc > 1 && argv[1])
    {
        promptLow = argv[1];
        for (char& c : promptLow)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    const bool wantUsername =
        promptLow.find("username") != std::string::npos ||
        (promptLow.find("user") != std::string::npos && promptLow.find("password") == std::string::npos &&
            promptLow.find("pass") == std::string::npos && promptLow.find("token") == std::string::npos) ||
        promptLow.find("用户名") != std::string::npos;

    std::cout << (wantUsername ? username : secret) << "\n" << std::flush;
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    if (const int askRc = TryHandleGitAskpassMode(argc, argv); askRc >= 0)
    {
        return askRc;
    }
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view a(argv[i]);
        if (a == "--mock-agy-cli" || a == "--mock-codex-cli")
        {
            std::cerr << "mock CLI entrypoints are disabled in release builds\n";
            return 2;
        }
    }
    for (int i = 1; i < argc; ++i)
    {
        if (std::string_view(argv[i]) == "--self-test")
        {
#ifdef _WIN32
            const HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
            if (!hOut || hOut == INVALID_HANDLE_VALUE || ::GetFileType(hOut) == FILE_TYPE_UNKNOWN)
            {
                if (::AttachConsole(ATTACH_PARENT_PROCESS))
                {
                    FILE* fpOut = nullptr;
                    FILE* fpErr = nullptr;
                    (void)freopen_s(&fpOut, "CONOUT$", "w", stdout);
                    (void)freopen_s(&fpErr, "CONOUT$", "w", stderr);
                }
            }
#endif
            return RunMcpBridgeSelfTest() ? 0 : 1;
        }
    }

#ifdef _WIN32
    if (_fileno(stdin) >= 0)
    {
        _setmode(_fileno(stdin), _O_BINARY);
    }
    if (_fileno(stdout) >= 0)
    {
        _setmode(_fileno(stdout), _O_BINARY);
    }
#endif

    using namespace lixteen::agent;
    AgentToolRegistry registry;
    RegisterCanonicalM51Tools(registry, [](std::string_view tool_name, std::string_view args_json) -> AgentToolResult
    {
        auto resolveLocalAppDataFallbackPath = []() -> std::filesystem::path
        {
#ifdef _WIN32
            wchar_t buf[32768] = {};
            const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
            if (n > 0 && n < std::size(buf))
            {
                return std::filesystem::path(std::wstring(buf, n)) / "LixteenEDA" / "mcp_active_session.json";
            }
#elif defined(__APPLE__)
            if (const char* home = std::getenv("HOME"); home && *home)
            {
                return std::filesystem::path(home) / "Library" / "Caches" / "LixteenEDA" / "mcp_active_session.json";
            }
#else
            if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
            {
                return std::filesystem::path(xdg) / "LixteenEDA" / "mcp_active_session.json";
            }
            if (const char* home = std::getenv("HOME"); home && *home)
            {
                return std::filesystem::path(home) / ".cache" / "LixteenEDA" / "mcp_active_session.json";
            }
#endif
            std::error_code ec;
            return std::filesystem::temp_directory_path(ec) / "LixteenEDA" / "mcp_active_session.json";
        };

        const auto primary_path  = ResolveDefaultMcpSessionFilePath();
        const auto fallback_path = resolveLocalAppDataFallbackPath();

        McpSessionInfo session;
        if (ReadMcpSessionFile(primary_path, session))
        {
            AgentToolResult res = CallNamedPipeAgentTool(session, tool_name, args_json, 30000);
            // Only fall back to the default user session file when the primary IPC endpoint
            // is genuinely unreachable/stale — NEVER forward legitimate tool errors from a live isolated session!
            const bool primaryPipeUnreachable =
                (!res.ok && (res.summary_text == "连接桌面实例失败" || res.summary_text == "会话无效"));
            if (!primaryPipeUnreachable || fallback_path.empty() || fallback_path == primary_path)
            {
                return res;
            }
            McpSessionInfo fb_session;
            if (ReadMcpSessionFile(fallback_path, fb_session) &&
                fb_session.pipe_name != session.pipe_name)
            {
                return CallNamedPipeAgentTool(fb_session, tool_name, args_json, 30000);
            }
            return res;
        }

        if (!fallback_path.empty() && fallback_path != primary_path &&
            ReadMcpSessionFile(fallback_path, session))
        {
            return CallNamedPipeAgentTool(session, tool_name, args_json, 30000);
        }

        return {
            false,
#ifdef _WIN32
            std::string("{\"ok\":false,\"error\":\"未检测到运行中的 Lixteen EDA 桌面端或本地服务未开启。请先启动 Lixteen-EDA.exe 并确认服务开关处于开启状态。\",\"session_file\":\"") +
#elif defined(__APPLE__)
            std::string("{\"ok\":false,\"error\":\"未检测到运行中的 Lixteen EDA 桌面端或本地服务未开启。请先启动 Lixteen-EDA.app 并确认服务开关处于开启状态。\",\"session_file\":\"") +
#else
            std::string("{\"ok\":false,\"error\":\"未检测到运行中的 Lixteen EDA 桌面端或本地服务未开启。请先启动 Lixteen EDA 并确认服务开关处于开启状态。\",\"session_file\":\"") +
#endif
                primary_path.string() + "\"}",
            "未发现活跃桌面端",
        };
    });

    std::string line;
    while (std::getline(std::cin, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        const std::string reply = HandleMcpJsonRpcLine(line, registry);
        if (!reply.empty())
        {
            std::cout << reply << '\n' << std::flush;
        }
    }

    return 0;
}
