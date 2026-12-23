#pragma once

#include "lixteen/ai/ai_check_engine.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{

/// Metadata for a single registered tool exposed both to external MCP clients and
/// the built-in LIXTEEN_AGENT_PANE copilot loop.
struct AgentToolSpec
{
    std::string name;
    std::string description;
    std::string input_schema_json;
    bool        mutates_design = false;
};

/// Result returned by any M5 tool invocation.
struct AgentToolResult
{
    bool        ok = false;
    std::string content_json;
    std::string summary_text;
};

using AgentToolHandler    = std::function<AgentToolResult(std::string_view args_json)>;
using AgentToolDispatcher = std::function<AgentToolResult(std::string_view tool_name, std::string_view args_json)>;

/// Thread-safe-constructible registry of design & verification tools shared across
/// built-in AI copilot sessions and the external MCP stdio/IPC bridge.
class AgentToolRegistry
{
public:
    void RegisterTool(AgentToolSpec spec, AgentToolHandler handler);

    std::vector<AgentToolSpec> ListTools() const;
    const AgentToolSpec* FindTool(std::string_view name) const;
    AgentToolResult InvokeTool(std::string_view name, std::string_view args_json) const;

    std::string BuildOpenAiToolsJsonString() const;
    std::string BuildAnthropicToolsJsonString() const;
    std::string BuildMcpToolsListJsonString() const;

private:
    struct Entry
    {
        AgentToolSpec    spec;
        AgentToolHandler handler;
    };

    std::vector<Entry> m_entries;
};

/// Canonical count of dual-channel MCP + built-in Agent tools (15 M5.1 + 8 M5.2 + 9 M5.3 + 4 M6.3/M8 + 2 M9.3 + 4 M9.4 = 42).
inline constexpr int kCanonicalM5ToolCount = 42;

/// Registers all canonical M5 tools (6 M3/M4 read-only query/calculation tools +
/// 9 M5.1 project/batch/undo/schematic/PCB/verify tools + 8 M5.2 part library & schematic
/// auto-capture tools) routed through dispatcher.
void RegisterCanonicalM51Tools(AgentToolRegistry& reg, AgentToolDispatcher dispatcher);

/// KiCad KIWAY ExpressMail payload structures shared with eeschema and pcbnew.
struct SchWireSpec
{
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    double      x2_mm = 0.0;
    double      y2_mm = 0.0;
    std::string net_name;
};

struct SchLabelSpec
{
    std::string text;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    std::string kind      = "local";  ///< local | global
    int         angle_deg = 0;        ///< 0 | 90 | 180 | 270
    std::string justify;              ///< "" | right | left | up | bottom
};

struct SchJunctionSpec
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct SchNoConnectSpec
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct SchPlaceSymbolSpec
{
    std::string lib_id;
    std::string ref;
    std::string value;
    std::string footprint;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    int         angle_deg = 0;
    bool        mirror_x  = false;
    bool        mirror_y  = false;
    int         unit      = 1;
    bool        is_power  = false;
};

struct SchUpdateSymbolSpec
{
    std::string target_ref;
    std::string target_uuid;
    std::string new_ref;
    std::string new_value;
    std::string new_footprint;
    bool        move_pos  = false;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    bool        set_angle = false;
    int         angle_deg = 0;
};

struct SchLivePinInfo
{
    std::string number;
    std::string name;
    std::string elec_type;
    double      x_mm   = 0.0;
    double      y_mm   = 0.0;
    int         out_dx = 0;
    int         out_dy = 0;
    std::string net_name;
};

struct SchLiveSymbolInfo
{
    std::string                 uuid;
    std::string                 ref;
    std::string                 value;
    std::string                 lib_id;
    std::string                 footprint;
    double                      x_mm          = 0.0;
    double                      y_mm          = 0.0;
    double                      body_min_x_mm = 0.0;
    double                      body_min_y_mm = 0.0;
    double                      body_max_x_mm = 0.0;
    double                      body_max_y_mm = 0.0;
    double                      full_min_x_mm = 0.0;
    double                      full_min_y_mm = 0.0;
    double                      full_max_x_mm = 0.0;
    double                      full_max_y_mm = 0.0;
    bool                        is_power      = false;
    std::vector<SchLivePinInfo> pins;
};

struct SchMutationCommand
{
    std::string                      action;  ///< add_items | place_symbols | query_sheet_geometry | modify_or_delete | undo | save
    std::vector<SchWireSpec>         wires;
    std::vector<SchLabelSpec>        labels;
    std::vector<SchJunctionSpec>     junctions;
    std::vector<SchNoConnectSpec>    no_connects;
    std::vector<SchPlaceSymbolSpec>  symbols;
    std::vector<SchUpdateSymbolSpec> updates;
    std::vector<std::string>         delete_refs;
    std::vector<std::string>         delete_uuids;
    int                              undo_steps = 1;
    std::string                      commit_label;
    std::string                      output_path;
    int                              image_width_px  = 1600;
    int                              image_height_px = 1000;
    // M9.3 multi-page hierarchical sheet creation / selection fields
    std::string                      target_sheet_name;
    std::string                      target_sheet_file;
    double                           sheet_x_mm = 215.90;
    double                           sheet_y_mm = 45.72;
    double                           sheet_w_mm = 35.56;
    double                           sheet_h_mm = 22.86;
};

struct PcbTrackSpec
{
    double      x1_mm    = 0.0;
    double      y1_mm    = 0.0;
    double      x2_mm    = 0.0;
    double      y2_mm    = 0.0;
    double      width_mm = 0.25;
    std::string layer    = "F.Cu";
    std::string net_name;
};

struct PcbRectSpec
{
    double x_mm      = 0.0;
    double y_mm      = 0.0;
    double width_mm  = 0.0;
    double height_mm = 0.0;
    double stroke_mm = 0.1;
};

struct PcbPoint2DSpec
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct PcbMountingHoleCmdSpec
{
    double      x_mm            = 0.0;
    double      y_mm            = 0.0;
    double      drill_mm        = 2.7;
    double      pad_diameter_mm = 0.0;
    bool        plated          = false;
    std::string ref;
};

struct PcbNetClassCmdSpec
{
    std::string              name;
    double                   track_width_mm     = 0.25;
    double                   clearance_mm       = 0.20;
    double                   via_diameter_mm    = 0.60;
    double                   via_drill_mm       = 0.30;
    double                   diff_pair_width_mm = 0.0;
    double                   diff_pair_gap_mm   = 0.0;
    std::vector<std::string> nets;
};

struct PcbDesignRulesCmdSpec
{
    bool                            apply_rules              = false;
    int                             copper_layers            = 2;
    double                          board_thickness_mm       = 1.6;
    double                          track_width_mm           = 0.25;
    double                          clearance_mm             = 0.20;
    double                          via_diameter_mm          = 0.60;
    double                          via_drill_mm             = 0.30;
    double                          min_track_width_mm       = 0.15;
    double                          min_via_diameter_mm      = 0.45;
    double                          min_via_drill_mm         = 0.25;
    double                          copper_edge_clearance_mm = 0.50;
    double                          hole_clearance_mm        = 0.30;
    double                          hole_to_hole_mm          = 0.30;
    std::string                     stackup_preset_id;
    std::vector<std::string>        copper_layer_names;
    std::vector<PcbNetClassCmdSpec> net_classes;
    std::string                     hdi_mode                 = "none";  ///< none | standard | 1_n_1 | 2_n_2 | any_layer | custom
    bool                            allow_blind_buried_vias  = false;
    bool                            allow_microvias          = false;
    double                          min_microvia_diameter_mm = 0.20;
    double                          min_microvia_drill_mm    = 0.10;
};

struct PcbFootprintPlaceCmdSpec
{
    std::string ref;
    bool        has_pos   = true;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    bool        has_angle = false;
    double      angle_deg = 0.0;
    std::string layer;  ///< F.Cu | B.Cu
};

struct PcbViaSpec
{
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      diameter_mm = 0.60;
    double      drill_mm    = 0.30;
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    std::string net_name;
    std::string via_type            = "through";  ///< through | blind | buried | microvia
    std::string backdrill_mode      = "none";     ///< none | top | bottom | both
    std::string top_backdrill_layer;
    std::string bot_backdrill_layer;
};

struct PcbZoneCmdSpec
{
    std::string                 op               = "add_and_fill";  ///< add_and_fill | refill_all | clear_fill | delete_zones
    std::string                 net_name         = "GND";
    std::vector<std::string>    layers           = {"F.Cu", "B.Cu"};
    bool                        use_board_outline = true;
    double                      edge_inset_mm    = 0.55;
    std::vector<PcbPoint2DSpec> points;
    double                      clearance_mm     = 0.25;
    double                      min_thickness_mm = 0.20;
    std::string                 pad_connection   = "thermal";  ///< thermal | solid
    double                      thermal_gap_mm   = 0.25;
    double                      thermal_bridge_mm = 0.35;
    std::string                 remove_islands   = "always";   ///< always | never | below_area
    int                         priority         = 0;
};

struct PcbLivePadInfo
{
    std::string              pad_number;
    double                   world_x_mm = 0.0;
    double                   world_y_mm = 0.0;
    double                   local_x_mm = 0.0;
    double                   local_y_mm = 0.0;
    double                   size_x_mm  = 0.8;
    double                   size_y_mm  = 0.8;
    double                   drill_mm   = 0.0;
    bool                     is_tht     = false;
    bool                     is_npth    = false;
    std::vector<std::string> copper_layers;
    std::string              net_name;
};

struct PcbLiveFootprintInfo
{
    std::string                 uuid;
    std::string                 ref;
    std::string                 fpid;
    std::string                 value;
    double                      x_mm      = 0.0;
    double                      y_mm      = 0.0;
    double                      angle_deg = 0.0;
    std::string                 layer     = "F.Cu";
    bool                        locked        = false;
    bool                        is_board_only = false;
    double                      local_crtyd_min_x_mm = 0.0;
    double                      local_crtyd_min_y_mm = 0.0;
    double                      local_crtyd_max_x_mm = 0.0;
    double                      local_crtyd_max_y_mm = 0.0;
    std::vector<PcbLivePadInfo> pads;
};

struct PcbLiveNetRuleInfo
{
    std::string net_name;
    double      track_width_mm  = 0.25;
    double      clearance_mm    = 0.20;
    double      via_diameter_mm = 0.60;
    double      via_drill_mm    = 0.30;
};

struct PcbLiveZoneInfo
{
    std::string              uuid;
    std::string              net_name;
    std::vector<std::string> layers;
    bool                     is_filled        = false;
    double                   outline_area_mm2 = 0.0;
    double                   min_x_mm         = 0.0;
    double                   min_y_mm         = 0.0;
    double                   max_x_mm         = 0.0;
    double                   max_y_mm         = 0.0;
};

struct PcbBoardOutlineInfo
{
    bool                               has_outline      = false;
    std::string                        shape            = "rect";
    double                             x_mm             = 0.0;
    double                             y_mm             = 0.0;
    double                             width_mm         = 0.0;
    double                             height_mm        = 0.0;
    double                             corner_radius_mm = 0.0;
    std::vector<PcbPoint2DSpec>        points;
    std::vector<PcbMountingHoleCmdSpec> mounting_holes;
};

struct PcbMutationCommand
{
    std::string                           action;  ///< add_items | undo | save | query_board_geometry | sync_from_schematic | set_board_outline | configure_design_rules | place_footprints | ripup_tracks | manage_copper_zones | export_preview_png
    std::vector<PcbTrackSpec>             tracks;
    std::vector<PcbViaSpec>               vias;
    bool                                  has_outline_rect = false;
    PcbRectSpec                           outline_rect;
    int                                   undo_steps = 1;
    std::string                           commit_label;
    // M5.3 fields
    bool                                  delete_unused_footprints = false;
    bool                                  update_footprint_links   = true;
    bool                                  replace_footprints       = false;
    bool                                  has_outline_shape        = false;
    std::string                           outline_shape            = "rect";
    double                                outline_corner_radius_mm = 0.0;
    std::vector<PcbPoint2DSpec>           outline_points;
    bool                                  replace_existing_outline = true;
    std::vector<PcbMountingHoleCmdSpec>   mounting_holes;
    PcbDesignRulesCmdSpec                 design_rules;
    std::vector<PcbFootprintPlaceCmdSpec> placements;
    bool                                  adjust_silkscreen = true;
    std::vector<std::string>              ripup_nets;
    bool                                  ripup_all     = false;
    bool                                  include_vias  = true;
    bool                                  include_zones = false;
    PcbZoneCmdSpec                        zone;
    std::string                           output_path;
    int                                   image_width_px  = 1600;
    int                                   image_height_px = 1000;
};

struct EditorMutationReply
{
    bool                               ok               = false;
    std::string                        error;
    std::vector<std::string>           created_uuids;
    int                                undone_steps     = 0;
    int                                committed_steps  = 0;
    int                                undo_stack_depth = 0;
    int                                modified_count   = 0;
    int                                deleted_count    = 0;
    std::string                        report_text;
    std::vector<SchLiveSymbolInfo>     sheet_symbols;
    std::vector<SchWireSpec>           sheet_wires;
    std::vector<SchJunctionSpec>       sheet_junctions;
    std::vector<SchNoConnectSpec>      sheet_no_connects;
    std::vector<SchLabelSpec>          sheet_labels;
    // M5.3 PCB geometry & PNG export fields
    bool                               has_pcb_geometry = false;
    PcbBoardOutlineInfo                pcb_outline;
    PcbDesignRulesCmdSpec              pcb_rules;
    std::vector<PcbLiveNetRuleInfo>    pcb_net_rules;
    std::vector<PcbLiveFootprintInfo>  pcb_footprints;
    std::vector<PcbTrackSpec>          pcb_tracks;
    std::vector<PcbViaSpec>            pcb_vias;
    std::vector<PcbLiveZoneInfo>       pcb_zones;
    std::string                        output_path;
    int                                image_width_px  = 0;
    int                                image_height_px = 0;
    std::size_t                        file_size_bytes = 0;
};

std::string SerializeSchMutationCommandJson(const SchMutationCommand& cmd);
bool ParseSchMutationCommandJson(std::string_view json_str, SchMutationCommand& out_cmd);

std::string SerializePcbMutationCommandJson(const PcbMutationCommand& cmd);
bool ParsePcbMutationCommandJson(std::string_view json_str, PcbMutationCommand& out_cmd);

std::string SerializeEditorMutationReplyJson(const EditorMutationReply& reply);
bool ParseEditorMutationReplyJson(std::string_view json_str, EditorMutationReply& out_reply);

/// Handles one single-line MCP JSON-RPC 2.0 request.
/// Returns empty string for valid notifications or blank input lines.
std::string HandleMcpJsonRpcLine(std::string_view request_line, const AgentToolRegistry& registry);

/// Active desktop MCP session descriptor written to local user storage for lixteen-mcp-server.exe.
struct McpSessionInfo
{
    unsigned long pid = 0;
    std::string   pipe_name;
    std::string   session_token;
    std::string   version;
};

std::filesystem::path ResolveDefaultMcpSessionFilePath();
std::string GenerateSessionTokenHex(std::size_t num_bytes = 24);
bool WriteMcpSessionFile(const std::filesystem::path& path, const McpSessionInfo& info);
bool TightenMcpSessionFilePermissions(const std::filesystem::path& path);
bool IsMcpSessionFileAclRestrictedToCurrentUser(const std::filesystem::path& path);
bool ReadMcpSessionFile(const std::filesystem::path& path, McpSessionInfo& out_info);
void RemoveMcpSessionFileIfOwned(const std::filesystem::path& path,
                                 unsigned long pid,
                                 std::string_view token);
std::string BuildMcpClientConfigJson(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path = {});
std::string BuildAntigravityMcpConfigJson(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path = {});
bool MergeLixteenIntoAntigravityMcpConfigFile(
    const std::filesystem::path& config_file_path,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path = {});

/// Installs or refreshes the global Lixteen EDA Antigravity plugin inside `config_root_dir`
/// (`<config_root_dir>/plugins/lixteen-eda/{plugin.json, rules/AGENTS.md, skills/lixteen-eda/SKILL.md}`)
/// and updates `<config_root_dir>/mcp_config.json` without creating duplicate MCP configs inside the plugin.
bool InstallOrUpdateAntigravityLixteenPlugin(
    const std::filesystem::path& config_root_dir,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path = {});

/// Builds the TOML block for `[mcp_servers.lixteen-eda]` and `[mcp_servers.lixteen-eda.env]`.
std::string BuildCodexMcpTomlBlock(
    const std::filesystem::path& mcp_server_exe_path,
    const std::filesystem::path& session_file_path = {});

/// Non-destructively merges `[mcp_servers.lixteen-eda]` into `%USERPROFILE%\.codex\config.toml`,
/// preserving existing top-level TOML settings and other MCP servers.
bool MergeLixteenIntoCodexConfigTomlFile(
    const std::filesystem::path& config_toml_path,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path = {});

/// Updates `<codex_home_dir>/config.toml` and non-destructively upserts `# lixteen-eda`
/// MCP workflow instructions into `<codex_home_dir>/AGENTS.md`.
bool InstallOrUpdateCodexLixteenConfig(
    const std::filesystem::path& codex_home_dir,
    const std::filesystem::path& mcp_server_exe_path,
    std::string& out_error,
    const std::filesystem::path& session_file_path = {});

/// Local-only Win32 Named Pipe server hosting authenticated agent tool calls.
class LocalNamedPipeServer
{
public:
    LocalNamedPipeServer();
    ~LocalNamedPipeServer();

    LocalNamedPipeServer(const LocalNamedPipeServer&)            = delete;
    LocalNamedPipeServer& operator=(const LocalNamedPipeServer&) = delete;

    bool Start(std::string_view pipe_name,
               std::string_view session_token,
               AgentToolDispatcher dispatcher);
    void Stop();

    bool IsRunning() const noexcept;
    const std::string& PipeName() const noexcept { return m_pipeName; }
    const std::string& SessionToken() const noexcept { return m_sessionToken; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string           m_pipeName;
    std::string           m_sessionToken;
};

/// Invokes a tool on a running Lixteen EDA desktop instance over its Named Pipe IPC.
AgentToolResult CallNamedPipeAgentTool(const McpSessionInfo& session,
                                       std::string_view tool_name,
                                       std::string_view args_json,
                                       int timeout_ms = 30000);

/// Built-in LIXTEEN_AGENT_PANE multi-turn conversation message & execution trace types.
struct AgentChatMessage
{
    std::string role;     ///< user | assistant
    std::string content;
};

struct AgentToolStepRecord
{
    std::string tool_name;
    std::string args_json;
    std::string summary_text;
    bool        ok      = false;
    bool        mutated = false;
};

struct AgentChatTurnResult
{
    bool        ok              = false;
    bool        cancelled       = false;
    int         http_status     = 0;
    int         tool_call_count = 0;
    int         rounds_used     = 0;
    std::string session_id;
    std::string assistant_reply;
    std::string error_message;
    std::vector<AgentToolStepRecord> tool_steps;
};

using AgentStepCallback = std::function<void(std::string_view event_kind, std::string_view text)>;

/// Incrementally parses OpenAI/DeepSeek and Anthropic Claude `text/event-stream` SSE
/// responses across arbitrary TCP chunk boundaries while emitting real-time text deltas.
class SseStreamAssembler
{
public:
    explicit SseStreamAssembler(bool is_anthropic,
                                std::function<void(std::string_view)> on_text_delta = {});

    void FeedChunk(std::string_view chunk);
    void Finish();

    bool SawSseEvents() const noexcept { return m_sawSseEvents; }
    bool DoneMarkerReceived() const noexcept { return m_done; }
    const std::string& AccumulatedText() const noexcept { return m_textContent; }
    const std::string& AccumulatedReasoning() const noexcept { return m_reasoningContent; }
    std::string BuildSyntheticResponseJson() const;

private:
    struct OpenAiToolCallAccum
    {
        std::string id;
        std::string type;
        std::string name;
        std::string arguments;
        std::string extra_content_json;
    };

    struct AnthropicBlockAccum
    {
        std::string type;
        std::string id;
        std::string name;
        std::string text;
        std::string partial_json;
    };

    void processLine(std::string_view line);
    void flushPendingDataEvent();
    void handleSsePayload(std::string_view payload);

    bool                                  m_isAnthropic = false;
    std::function<void(std::string_view)> m_onTextDelta;
    std::string                           m_lineBuf;
    std::string                           m_currentEvent;
    std::string                           m_pendingData;
    bool                                  m_sawSseEvents = false;
    bool                                  m_done = false;
    std::string                           m_textContent;
    std::string                           m_reasoningContent;
    std::map<int, OpenAiToolCallAccum>    m_openAiTools;
    std::map<int, AnthropicBlockAccum>    m_anthropicBlocks;
};

std::string BuildAgentCopilotSystemPrompt(
    const lixteen::ai::AiEndpointConfig& cfg,
    std::string_view active_context_json);

AgentChatTurnResult RunAgentChatTurn(
    const lixteen::ai::AiEndpointConfig& cfg,
    const AgentToolRegistry& registry,
    const std::vector<AgentChatMessage>& history,
    std::string_view user_prompt,
    std::string_view active_context_json,
    std::string_view api_key_override = {},
    const lixteen::ai::AiHttpTransport& transport = {},
    const std::atomic<bool>* cancel_flag = nullptr,
    const AgentStepCallback& step_cb = {},
    const std::filesystem::path& mcp_server_exe_path = {},
    std::string_view resume_session_id = {},
    const std::filesystem::path& working_dir = {},
    const std::filesystem::path& mcp_session_file_path = {});

/// Deterministic mock Antigravity CLI (`--mock-agy-cli` / `LIXTEEN_MCP_MOCK_AGY_CLI=1`)
/// entrypoint shared by `lixteen-mcp-server.exe` tests without duplicating nlohmann::json in callers.
int RunMockAgyCliMain(const std::vector<std::string>& args);

/// Deterministic mock OpenAI Codex CLI (`--mock-codex-cli` / `LIXTEEN_MCP_MOCK_CODEX_CLI=1`)
/// entrypoint emitting authentic `codex exec --json` JSONL streams over live Named Pipe MCP.
int RunMockCodexCliMain(const std::vector<std::string>& args);

}  // namespace lixteen::agent
