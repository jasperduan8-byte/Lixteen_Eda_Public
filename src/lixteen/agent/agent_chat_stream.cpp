#include "agent/agent_internal.h"
#include "../ai/ai_internal.h"
#include "lixteen/ai/design_evidence.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/workspace/git_server_manager.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{
using namespace lixteen::agent::agent_detail;
using lixteen::ai::detail::SafeJsonStr;

std::string BuildAgentCopilotSystemPrompt(
    const lixteen::ai::AiEndpointConfig& cfg,
    std::string_view active_context_json)
{
    std::ostringstream ss;
    ss << "你是集成在 Lixteen EDA 2.0（基于 KiCad 10.0.6 C++ 引擎）工作台右侧栏内的专业硬件设计 Agent。\n"
       << "你可以直接调用工具完成库检索、动态参数建库、自动原理图捕获（网格防重叠放件+A*连线+电源标注+ERC自愈）、以及自动 PCB 全流程实现（F8 网表同步+闭合板框+NetClass规则+Courtyard自动布局+多层A*走线+灌铜+DRC自愈+截图导出）。\n";
    if (cfg.autonomous_mode)
    {
        ss << "【零打扰全自动连续执行准则 (Autonomous Mode)】\n"
           << "1. 严禁每执行一两步就停下反问用户“是否继续下一步”、“需要我现在连线/同步吗”、“使用什么常规封装”或仅输出计划等待批准；所有画布改动均受 SCH_COMMIT / BOARD_COMMIT 原子事务保护，用户随时可一键撤回或 Ctrl+Z。\n"
           << "2. 对用户未显式限定的常规工程参数直接按资深硬件工程师标准自主拍板执行：常规阻容封装默认 0603（高密度 0402、大电流滤波 0805/1206），IC 去耦默认 100nF，标准电源符号自动挂载并在无源输入电源网补 PWR_FLAG，未用引脚自动打 no_connect，未指定板框尺寸时按器件面积约 1.8x 生成圆角板框，默认 2 层板（信号 0.25mm / 电源 0.50mm / 间距 0.20mm / 双面 GND 覆铜）。\n"
           << "3. 必须在单次回复内连续调用工具链一气呵成走完目标全流程（查库/建库 -> 开启事务批次 -> 放件 -> 连线 -> 电源与空脚 -> ERC 自愈清零 -> 若涉及 PCB 则静默同步 -> 板框/规则 -> 布局 -> 自动布线 -> 灌铜 -> DRC 自愈 -> 提交批次），最后一次性汇总实测变更与 ERC/DRC 结果。仅当需求本身完全空白或自相矛盾无法推断拓扑时，才允许一次性提出不超过 1 个关键问题。\n\n";
    }
    else
    {
        ss << "【分步确认模式】\n"
           << "请先自动完成只读取证与器件库检索，在执行大规模修改画布的操作阶段前先向用户简要确认一次。\n\n";
    }
    ss << "一、自动画原理图标准工作流：\n"
       << "1. 模块模板优先与按需建库：对常见电路块（USB-C PD/ESD、Buck/Boost 开关电源、LDO 稳压、MCU 最小系统含晶振与 SWD）可直接调用 `sch_synthesize_module` 按功能分栏或层次子页一键生成完整且 ERC=0 的拓扑；定制芯片先查 `lib_search_symbols`/`lib_search_footprints`，缺失时调用 `lib_generate_symbol_and_footprint`（凡 BGA/FBGA/TFBGA/LFBGA/WLCSP 封装必须传 `package_type: \"bga\"` 或 `\"wlcsp\"` 配合 `bga_rows`/`bga_cols`/`pitch_mm` 与 JEDEC 球号 `A1, A2...`，严禁把 BGA 退化为 `qfn` 封装）；\n"
       << "2. 网格排版与精细调整：用 `agent_begin_batch` 开启事务，调用 `sch_place_components`、`sch_connect_pins` 与 `sch_attach_power_and_flags` 补齐互联、电源/PWR_FLAG 与空脚打叉；\n"
       << "3. ERC 自愈：调用 `verify_run_erc_drc_summary(scope=\"schematic\", run_erc=true, run_drc=false)` 或 `design_review_and_autofix(scope=\"schematic\")` 核查并清零 ERC；\n"
       << "二、自动画 PCB 标准工作流：\n"
       << "1. 同步网表与多层叠构规则：确保原理图 ERC=0 后，调用 `pcb_sync_from_schematic` 同步网表，调用 `pcb_set_board_outline` 绘制闭合 Edge.Cuts 板框与安装孔，调用 `pcb_configure_design_rules` 设置 2/4/6 层与嘉立创阻抗叠构（`stackup_preset_id`）及 NetClass；\n"
       << "2. 力导向 + 模拟退火混合布局：调用 `pcb_place_footprints`（自动完成连接器板边朝外、去耦电容紧贴电源引脚 2-3mm、晶振紧贴 MCU 与禁布区引导、安装孔及限高区 `height_keepouts` 避让），并用 `pcb_evaluate_placement` 验证 0 碰撞 0 越界；\n"
       << "3. 多层参考面感知与阻抗联动布线：4/6 层板先用 `pcb_manage_copper_zones` 建立内层地/电参考面（如 `In1.Cu` GND、`In2.Cu` +3V3），再调用 `pcb_autoroute_nets` 自动套用叠构目标阻抗（90Ω/100Ω 差分紧耦合、50Ω 高速单端）并清理锐角，最后重灌铜箔；\n"
       << "4. 深度审查与可撤销修复闭环：先调用 `design_review_and_autofix(mode=\"diagnose\")` 定位根因，确认后调用 `design_review_and_autofix(mode=\"apply_verified\")` 在原子 Ctrl+Z 批次中修复并自动复检至 ERC=0、DRC=0、Unconnected=0；随后 `canvas_export_preview_png`、`agent_commit_batch`、`project_save_all` 与可选 `pcb_export_manufacturing_package`；\n"
       << "5. 审查范围与工具效率准则：当用户要求“审查原理图”或当前工程处于仅画完原理图/PCB 未完成阶段（见实时上下文 design_stage）时，只审查原理图并调用 verify_run_erc_drc_summary(scope=\"schematic\", run_erc=true, run_drc=false)，严禁去审查未开始/画了一半的 PCB；\n"
       << "6. 诚实可验证：仅汇报工具实测返回的对象、坐标与 ERC/DRC 数值，禁止编造未创建的图元或伪造验证结果。\n"
       << "7. 交互式选项确认规范：当确实需要用户拍板选型、确认规格或选择下一步落地路径时，除了简明文字说明外，请在回复末尾附加一个 ```lixteen-choices 代码块（标准 JSON），工作台会自动渲染为可直接点击的选择卡片（用户无需打字回复）：\n"
       << "```lixteen-choices\n"
       << "{\"title\":\"请确认选型与推进方式\",\"questions\":[{\"title\":\"问题标题\",\"multi_select\":false,\"options\":[{\"label\":\"推荐选项\",\"recommended\":true,\"detail\":\"简短说明\"},{\"label\":\"备选方案\",\"recommended\":false}]}]}\n"
       << "```\n"
       << "每题提供 2-4 个简洁选项，务必将最推荐项标记 `\"recommended\":true`。\n"
       << "三、硬件审查（AI Review）专业方法论（仅当用户明确要求审图/查错/体检时才执行；普通问答或直接修改/绘制指令严禁先做全盘审图和全网抓取）：\n"
       << "1. 分步只读取证，禁止凭概览臆测：仅在审图任务中按 `get_design_overview` -> `query_similar_nets_and_parity`（查分网、悬空脚、单节点、BGA/QFN封装异常、页规模）-> `query_net_topology` -> `query_component_details`（全引脚、去耦焊盘真实距离与反接方向）-> `query_pcb_layout_and_dfm`（仅限含 PCB 范围：查板框越界/重叠、全电源轨线宽与单过孔瓶颈、差分长度差、未灌铜、TVS 距离）-> `verify_run_erc_drc_summary`；大工程务必传 `offset`/`limit` 分页全扫；\n"
       << "2. 凡反馈分压、LDO 热估算、I2C 上拉区间、晶振负载电容 CL 必须调用 `compute_hardware_formula` 实算，必要时查参考资料或 `web_search_datasheet`；\n"
       << "3. 结构化输出分级结论（阻断 Error / 重要 Warning / 未连接 Unconnected / 优化建议 Info / 缺证声明），给出精确位号、引脚/焊盘、实测值与可执行修复动作；若存在可自动修复项可询问或触发 `design_review_and_autofix`。\n";
    if (!cfg.reference_sources.empty())
    {
        ss << "\n用户配置的参考资料文件夹/手册路径/网址（审核器件、规则与参考设计前必须先调 `read_reference_material(recursive=true)` 盘点目录并传 `keyword` 检索原厂规格与参考电路）：\n";
        for (const auto& src : cfg.reference_sources)
        {
            if (!src.empty())
            {
                ss << "- " << src << "\n";
            }
        }
    }
    if (const auto trustedRoots = lixteen::workspace::ListAiReadableTrustedRoots();
        !trustedRoots.empty())
    {
        ss << "\n用户授权的可信服务器/Git 目录与内网文档（可用 `read_reference_material(recursive=true, keyword=...)` / `fetch_webpage_text` 查阅）：\n";
        for (const auto& tr : trustedRoots)
        {
            ss << "- " << tr << "\n";
        }
    }
    if (cfg.enable_web_search)
    {
        ss << "- 联网检索已开启：本地参考目录未收录的器件引脚定义、Abs Max、Vref 或 Layout Guidelines，必须调用 `web_search_datasheet` 与 `fetch_webpage_text`（或直接阅读 `component_datasheets` 链接）核实。\n";
    }
    if (!active_context_json.empty())
    {
        ss << "\n当前工作台实时上下文：\n" << active_context_json << "\n";
    }
    if (!cfg.custom_prompt.empty())
    {
        ss << "\n用户补充设计约束：\n" << cfg.custom_prompt << "\n";
    }
    return ss.str();
}

SseStreamAssembler::SseStreamAssembler(
    bool is_anthropic,
    std::function<void(std::string_view)> on_text_delta) :
        m_isAnthropic(is_anthropic),
        m_onTextDelta(std::move(on_text_delta))
{
}

void SseStreamAssembler::FeedChunk(std::string_view chunk)
{
    if (chunk.empty())
    {
        return;
    }

    m_lineBuf.append(chunk);
    std::size_t pos = 0;
    while (true)
    {
        const std::size_t nl = m_lineBuf.find('\n', pos);
        if (nl == std::string::npos)
        {
            break;
        }
        std::size_t line_end = nl;
        if (line_end > pos && m_lineBuf[line_end - 1] == '\r')
        {
            --line_end;
        }
        processLine(std::string_view(m_lineBuf.data() + pos, line_end - pos));
        pos = nl + 1;
    }
    if (pos > 0)
    {
        m_lineBuf.erase(0, pos);
    }
}

void SseStreamAssembler::Finish()
{
    if (!m_lineBuf.empty())
    {
        std::string tail = std::move(m_lineBuf);
        m_lineBuf.clear();
        if (!tail.empty() && tail.back() == '\r')
        {
            tail.pop_back();
        }
        processLine(tail);
    }
    flushPendingDataEvent();
    m_currentEvent.clear();
}

void SseStreamAssembler::processLine(std::string_view line)
{
    if (line.empty())
    {
        flushPendingDataEvent();
        m_currentEvent.clear();
        return;
    }

    if (line.front() == ':')
    {
        return;
    }

    if (line.rfind("event:", 0) == 0)
    {
        std::string_view val = line.substr(6);
        if (!val.empty() && val.front() == ' ')
        {
            val.remove_prefix(1);
        }
        m_currentEvent = TrimAscii(val);
        return;
    }

    if (line.rfind("data:", 0) == 0)
    {
        std::string_view val = line.substr(5);
        if (!val.empty() && val.front() == ' ')
        {
            val.remove_prefix(1);
        }
        if (!m_pendingData.empty())
        {
            m_pendingData.push_back('\n');
        }
        m_pendingData.append(val);

        const std::string trimmed = TrimAscii(m_pendingData);
        if (trimmed == "[DONE]")
        {
            m_sawSseEvents = true;
            m_done         = true;
            m_pendingData.clear();
            return;
        }
        if (!trimmed.empty() && trimmed.front() == '{' && json::accept(trimmed))
        {
            handleSsePayload(trimmed);
            m_pendingData.clear();
        }
    }
}

void SseStreamAssembler::flushPendingDataEvent()
{
    if (m_pendingData.empty())
    {
        return;
    }
    const std::string payload = std::move(m_pendingData);
    m_pendingData.clear();
    handleSsePayload(payload);
}

void SseStreamAssembler::handleSsePayload(std::string_view payload)
{
    const std::string trimmed = TrimAscii(payload);
    if (trimmed.empty())
    {
        return;
    }
    if (trimmed == "[DONE]")
    {
        m_sawSseEvents = true;
        m_done         = true;
        return;
    }

    const json ev = json::parse(trimmed.begin(), trimmed.end(), nullptr, false);
    if (ev.is_discarded() || !ev.is_object())
    {
        return;
    }

    m_sawSseEvents = true;

    if (m_isAnthropic)
    {
        const std::string ev_type = ev.value("type", m_currentEvent);
        if (ev_type == "content_block_start")
        {
            const int idx = ev.value("index", 0);
            if (ev.contains("content_block") && ev["content_block"].is_object())
            {
                const json& cb = ev["content_block"];
                auto&       b  = m_anthropicBlocks[idx];
                b.type         = cb.value("type", "");
                b.id           = cb.value("id", "");
                b.name         = cb.value("name", "");
                if (cb.contains("text") && cb["text"].is_string())
                {
                    const std::string t = cb["text"].get<std::string>();
                    b.text += t;
                    m_textContent += t;
                    if (m_onTextDelta && !t.empty())
                    {
                        m_onTextDelta(t);
                    }
                }
                if (cb.contains("input") && cb["input"].is_object() && !cb["input"].empty())
                {
                    b.partial_json = cb["input"].dump();
                }
            }
        }
        else if (ev_type == "content_block_delta")
        {
            const int idx = ev.value("index", 0);
            if (ev.contains("delta") && ev["delta"].is_object())
            {
                const json&       delta = ev["delta"];
                const std::string dtype = delta.value("type", "");
                auto&             b     = m_anthropicBlocks[idx];
                if (dtype == "text_delta" && delta.contains("text") && delta["text"].is_string())
                {
                    if (b.type.empty())
                    {
                        b.type = "text";
                    }
                    const std::string t = delta["text"].get<std::string>();
                    b.text += t;
                    m_textContent += t;
                    if (m_onTextDelta && !t.empty())
                    {
                        m_onTextDelta(t);
                    }
                }
                else if (dtype == "input_json_delta" &&
                         delta.contains("partial_json") &&
                         delta["partial_json"].is_string())
                {
                    if (b.type.empty())
                    {
                        b.type = "tool_use";
                    }
                    b.partial_json += delta["partial_json"].get<std::string>();
                }
            }
        }
        else if (ev_type == "message_stop")
        {
            m_done = true;
        }
        return;
    }

    // OpenAI / DeepSeek SSE format
    if (!ev.contains("choices") || !ev["choices"].is_array() || ev["choices"].empty())
    {
        return;
    }
    const json& c0 = ev["choices"][0];
    if (!c0.is_object())
    {
        return;
    }

    const json* delta_ptr = nullptr;
    if (c0.contains("delta") && c0["delta"].is_object())
    {
        delta_ptr = &c0["delta"];
    }
    else if (c0.contains("message") && c0["message"].is_object())
    {
        delta_ptr = &c0["message"];
    }
    if (!delta_ptr)
    {
        return;
    }

    const json& delta = *delta_ptr;
    if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string())
    {
        m_reasoningContent += delta["reasoning_content"].get<std::string>();
    }
    if (delta.contains("content") && delta["content"].is_string())
    {
        const std::string t = delta["content"].get<std::string>();
        m_textContent += t;
        if (m_onTextDelta && !t.empty())
        {
            m_onTextDelta(t);
        }
    }
    if (delta.contains("tool_calls") && delta["tool_calls"].is_array())
    {
        for (const auto& tc : delta["tool_calls"])
        {
            if (!tc.is_object())
            {
                continue;
            }
            const int idx = tc.value("index", 0);
            auto&     acc = m_openAiTools[idx];
            if (tc.contains("id") && tc["id"].is_string())
            {
                const std::string id = tc["id"].get<std::string>();
                if (!id.empty())
                {
                    acc.id = id;
                }
            }
            if (tc.contains("type") && tc["type"].is_string())
            {
                const std::string tp = tc["type"].get<std::string>();
                if (!tp.empty())
                {
                    acc.type = tp;
                }
            }
            if (tc.contains("function") && tc["function"].is_object())
            {
                const json& fn = tc["function"];
                if (fn.contains("name") && fn["name"].is_string())
                {
                    const std::string n = fn["name"].get<std::string>();
                    if (!n.empty() && acc.name.empty())
                    {
                        acc.name = n;
                    }
                }
                if (fn.contains("arguments") && fn["arguments"].is_string())
                {
                    acc.arguments += fn["arguments"].get<std::string>();
                }
            }
            if (tc.contains("extra_content") && tc["extra_content"].is_object())
            {
                if (acc.extra_content_json.empty())
                {
                    acc.extra_content_json = tc["extra_content"].dump();
                }
                else
                {
                    json prev = ParseJsonObjectOrEmpty(acc.extra_content_json);
                    for (auto it = tc["extra_content"].begin(); it != tc["extra_content"].end(); ++it)
                    {
                        if (it.value().is_object() && prev.contains(it.key()) && prev[it.key()].is_object())
                        {
                            for (auto sub = it.value().begin(); sub != it.value().end(); ++sub)
                            {
                                prev[it.key()][sub.key()] = sub.value();
                            }
                        }
                        else
                        {
                            prev[it.key()] = it.value();
                        }
                    }
                    acc.extra_content_json = prev.dump();
                }
            }
        }
    }
}

std::string SseStreamAssembler::BuildSyntheticResponseJson() const
{
    if (m_isAnthropic)
    {
        json content_arr = json::array();
        if (m_anthropicBlocks.empty() && !m_textContent.empty())
        {
            content_arr.push_back({{"type", "text"}, {"text", m_textContent}});
        }
        else
        {
            for (const auto& [idx, blk] : m_anthropicBlocks)
            {
                (void)idx;
                if (blk.type == "tool_use")
                {
                    json input_obj = json::object();
                    if (!blk.partial_json.empty())
                    {
                        json parsed = json::parse(blk.partial_json, nullptr, false);
                        if (!parsed.is_discarded() && parsed.is_object())
                        {
                            input_obj = std::move(parsed);
                        }
                    }
                    content_arr.push_back({
                        {"type", "tool_use"},
                        {"id", blk.id},
                        {"name", blk.name},
                        {"input", input_obj},
                    });
                }
                else
                {
                    content_arr.push_back({{"type", "text"}, {"text", blk.text}});
                }
            }
        }
        return json({{"content", content_arr}}).dump();
    }

    json msg = {
        {"role", "assistant"},
        {"content", m_textContent},
    };
    if (!m_reasoningContent.empty())
    {
        msg["reasoning_content"] = m_reasoningContent;
    }
    if (!m_openAiTools.empty())
    {
        json tcs = json::array();
        for (const auto& [idx, acc] : m_openAiTools)
        {
            (void)idx;
            json tc_obj = {
                {"id", acc.id},
                {"type", acc.type.empty() ? std::string("function") : acc.type},
                {"function", {
                    {"name", acc.name},
                    {"arguments", acc.arguments.empty() ? std::string("{}") : acc.arguments},
                }},
            };
            if (!acc.extra_content_json.empty())
            {
                json extra_obj = ParseJsonObjectOrEmpty(acc.extra_content_json);
                if (!extra_obj.empty())
                {
                    tc_obj["extra_content"] = std::move(extra_obj);
                }
            }
            tcs.push_back(std::move(tc_obj));
        }
        msg["tool_calls"] = std::move(tcs);
    }

    return json({
        {"choices", json::array({
            {
                {"index", 0},
                {"message", msg},
            },
        })},
    }).dump();
}

AgentChatTurnResult RunAgentChatTurn(
    const lixteen::ai::AiEndpointConfig& cfg,
    const AgentToolRegistry& registry,
    const std::vector<AgentChatMessage>& history,
    std::string_view user_prompt,
    std::string_view active_context_json,
    std::string_view api_key_override,
    const lixteen::ai::AiHttpTransport& transport,
    const std::atomic<bool>* cancel_flag,
    const AgentStepCallback& step_cb,
    const std::filesystem::path& mcp_server_exe_path,
    std::string_view resume_session_id,
    const std::filesystem::path& working_dir,
    const std::filesystem::path& mcp_session_file_path)
{
    (void)mcp_server_exe_path;
    AgentChatTurnResult result;

    const lixteen::ai::ResolvedAiTaskRoute route =
        lixteen::ai::ResolveTaskRoutingForPrompt(cfg, user_prompt, false);
    if (route.auto_routed && !route.route_summary_zh.empty() && step_cb)
    {
        step_cb("tool_start", route.route_summary_zh);
    }

    const json ctxJson = json::parse(active_context_json.begin(), active_context_json.end(), nullptr, false);
    const bool hasSch     = ctxJson.is_object() ? ctxJson.value("schematic_loaded", true) : true;
    const int  pcbFpCount = ctxJson.is_object() ? ctxJson.value("pcb_footprint_count", -1) : -1;
    const int  pcbTrCount = ctxJson.is_object() ? ctxJson.value("pcb_routed_track_count", -1) : -1;
    const bool pcbEmpty   = (pcbFpCount == 0);
    const bool pcbUnrout  = (pcbFpCount >= 0 && pcbTrCount == 0);
    const bool isReviewReq     = lixteen::ai::IsHardwareReviewIntent(user_prompt);
    const bool isModifyReq     = lixteen::ai::IsHardwareModificationIntent(user_prompt);
    const bool isPureReviewReq = isReviewReq && !isModifyReq;

    // Only apply review-scope locking and full audit checklist when the user is actually requesting a pure review;
    // never lock direct edit/draw/layout/routing turns into "SchematicOnly / PcbOnly review-only" mode.
    const auto promptScope =
        isPureReviewReq
            ? lixteen::ai::DetectPromptReviewScope(user_prompt, hasSch, pcbEmpty, pcbUnrout)
            : lixteen::ai::AiReviewScope::FullProject;

    const std::string scopeInstruction =
        !isPureReviewReq
            ? std::string{}
        : (promptScope == lixteen::ai::AiReviewScope::SchematicOnly)
            ? "【审查范围锁定：仅审查原理图】用户明确要求检查原理图或当前 PCB 尚未布线完成。本次严禁审查 PCB、严禁调用 query_pcb_layout_and_dfm、严禁运行 DRC；只检查原理图与 ERC（verify_run_erc_drc_summary 请传 scope=\"schematic\", run_erc=true, run_drc=false）。\n"
        : (promptScope == lixteen::ai::AiReviewScope::PcbOnly)
            ? "【审查范围锁定：仅审查 PCB】本次只审查 PCB 布局布线、DFM 与 DRC（verify_run_erc_drc_summary 请传 scope=\"pcb\", run_erc=false, run_drc=true）。\n"
            : std::string{};

    const std::string intentActionDirective =
        isPureReviewReq
            ? std::string{}
        : isModifyReq
            ? "【本次任务模式：直接修改/绘制画布（禁止无故先做全盘审图）】\n"
              "- 严禁擅自对整张图纸做全盘审查，严禁一上来无差别抓取所有网络（禁止无必要地全量调用 query_net_topology / query_similar_nets_and_parity）！\n"
              "- 如需定位局部目标器件/引脚，仅按需调用 project_get_state 或定向 query_component_details(refs=[...])。\n"
              "- 请立即通过 agent_begin_batch -> 对应改图工具（原理图：sch_synthesize_module / sch_place_components / sch_connect_pins / sch_attach_power_and_flags / sch_modify_or_delete_items / sch_add_wires_and_labels / lib_*；PCB：pcb_sync_from_schematic / pcb_set_board_outline / pcb_configure_design_rules / pcb_place_footprints / pcb_autoroute_nets / pcb_manage_copper_zones / pcb_add_tracks_and_graphics / design_review_and_autofix）-> agent_commit_batch 直接把改动落到当前打开的画布上，改完后仅对修改域做必要核验。\n"
            : "【本次任务模式：日常硬件问答 / 轻量协助（禁止自动触发全盘审图）】\n"
              "- 若用户只是咨询硬件知识、选型建议或概念问题，请直接作答，严禁去抓取图纸所有网络或跑全盘 ERC/DRC 审查。\n"
              "- 仅当问题明确指向当前打开工程中的具体器件或网络时，才定向查询相关局部对象。\n";

    const std::string reviewGuidanceBlock =
        isPureReviewReq
            ? lixteen::ai::BuildScopedReviewPromptBlock(
                  promptScope, lixteen::ai::LoadReviewPromptBundle(), true)
            : std::string{};

    if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
        cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
    {
        const bool isCodex = (cfg.provider == lixteen::ai::AiProviderKind::CodexCli);
        if (step_cb)
        {
            step_cb("round",
                    isCodex ? "正在通过 OpenAI Codex 账号套餐 (codex) 连接并执行..."
                            : "正在通过 Antigravity 账号套餐 (agy) 连接并执行...");
        }

        // Put the user's actual instruction near the very top so command-line length caps
        // (26KB) can NEVER truncate away what the user asked to edit or answer!
        std::string combinedPrompt =
            std::string("你是 Lixteen EDA 2.0 侧栏直连的硬件设计副驾驶（通过本机 ") +
            (isCodex ? "OpenAI Codex 账号套餐" : "Antigravity 账号套餐") + "运行）。\n\n"
            "【用户本次最新硬件指令（最高优先级，必须围绕此目标直接完成）】\n" +
            std::string(user_prompt) + "\n\n" +
            intentActionDirective +
            scopeInstruction +
            "核心执行规范：\n"
            "1. 直接通过已挂载的 `lixteen-eda` MCP 工具操作当前打开的 Lixteen EDA 工程（禁止建议装其他插件，禁止写 Python/Shell 脚本或用 read_file 扫原始 .kicad_sch/.kicad_pcb）：\n"
            "   - 原理图改图工具：`agent_begin_batch`、`sch_synthesize_module`、`sch_place_components`、`sch_connect_pins`、`sch_attach_power_and_flags`、`sch_modify_or_delete_items`、`sch_add_wires_and_labels`、`lib_search_symbols`、`lib_search_footprints`、`lib_generate_symbol_and_footprint`；\n"
            "   - PCB 改图工具：`pcb_sync_from_schematic`、`pcb_set_board_outline`、`pcb_configure_design_rules`、`pcb_place_footprints`、`pcb_evaluate_placement`、`pcb_autoroute_nets`、`pcb_ripup_tracks`、`pcb_manage_copper_zones`、`pcb_add_tracks_and_graphics`、`design_review_and_autofix`、`agent_commit_batch`、`project_save_all`；\n"
            "   - 按需查询与验证工具（仅在需要时定向调用，非审图不要全套盲扫）：`project_get_state`、`get_design_overview`、`query_component_details`、`query_net_topology`、`query_similar_nets_and_parity`、`query_pcb_layout_and_dfm`、`compute_hardware_formula`、`verify_run_erc_drc_summary`。\n" +
            std::string(cfg.autonomous_mode
                            ? "2. 【连续自主执行】用户要求改图或画图时，禁止只给口头步骤建议就停下；请直接调用 `agent_begin_batch` -> 改图工具 -> `agent_commit_batch` 落地修改（所有修改均支持 Ctrl+Z 原子撤销），最后简明汇报实测结果。\n"
                            : "2. 【分步确认模式】先最小化查询必要局部信息，在大规模改图前简要确认一次。\n");
        if (!cfg.reference_sources.empty())
        {
            combinedPrompt += "\n用户添加的参考文件夹/资料/参考网址（需要核对手册或参考设计时用 `read_reference_material(recursive=true, keyword=...)` 检索）:\n";
            for (const auto& src : cfg.reference_sources)
            {
                if (!src.empty())
                {
                    combinedPrompt += "- " + src + "\n";
                }
            }
        }
        if (const auto trustedRoots = lixteen::workspace::ListAiReadableTrustedRoots();
            !trustedRoots.empty())
        {
            combinedPrompt += "\n用户授权的可信本地服务器/Git 目录（可用 `read_reference_material(recursive=true, keyword=...)` / `fetch_webpage_text` 查阅）:\n";
            for (const auto& tr : trustedRoots)
            {
                combinedPrompt += "- " + tr + "\n";
            }
        }
        if (cfg.enable_web_search)
        {
            combinedPrompt += "3. 如需核对芯片引脚定义、Datasheet 或典型应用电路，可直接调用 web_search_datasheet / fetch_webpage_text 联网查询。\n";
        }
        if (!TrimAscii(cfg.custom_prompt).empty())
        {
            combinedPrompt += "\n用户附加工作偏好:\n" + cfg.custom_prompt + "\n";
        }
        if (!TrimAscii(active_context_json).empty())
        {
            combinedPrompt += "\n当前 Lixteen EDA 工程实时上下文 JSON:\n";
            combinedPrompt += active_context_json;
            combinedPrompt += "\n";
        }
        if (resume_session_id.empty() && !history.empty())
        {
            const std::size_t startIdx = history.size() > 4 ? history.size() - 4 : 0;
            combinedPrompt += "\n近期对话上下文:\n";
            for (std::size_t i = startIdx; i < history.size(); ++i)
            {
                combinedPrompt += "[" + history[i].role + "] " + history[i].content + "\n";
            }
        }
        if (!reviewGuidanceBlock.empty())
        {
            combinedPrompt += "\n【本次硬件审查专项详细规范清单（请逐域排查取证）】\n";
            combinedPrompt += reviewGuidanceBlock;
            combinedPrompt += "\n";
        }

        lixteen::ai::AntigravityCliRunRequest cliReq;
        cliReq.cli_path_override     = isCodex ? cfg.codex_cli_exe : cfg.antigravity_cli_exe;
        cliReq.prompt                = std::move(combinedPrompt);
        cliReq.model_tier            = route.effective_model;
        cliReq.reasoning_effort      = route.effective_effort;
        cliReq.resume_session_id     = std::string(resume_session_id);
        cliReq.working_dir           = working_dir;
        cliReq.mcp_session_file_path = mcp_session_file_path;
        cliReq.timeout_seconds       = cfg.timeout_seconds;
        cliReq.allow_unrestricted_autonomy = cfg.allow_unrestricted_cli_autonomy;

        bool emittedTextDelta = false;
        std::string lastToolName;
        auto streamHandler = [&](const lixteen::ai::AntigravityCliStreamEvent& evt) {
            if (!evt.tool_name.empty() && evt.tool_name != lastToolName)
            {
                lastToolName = evt.tool_name;
                ++result.tool_call_count;
                const AgentToolSpec* spec = registry.FindTool(evt.tool_name);
                const bool isMut =
                    (spec && spec->mutates_design) ||
                    evt.tool_name.rfind("sch_", 0) == 0 ||
                    evt.tool_name.rfind("pcb_", 0) == 0 ||
                    evt.tool_name == "lib_generate_symbol_and_footprint" ||
                    evt.tool_name == "design_review_and_autofix" ||
                    evt.tool_name == "project_save_all";
                result.tool_steps.push_back({
                    .tool_name    = evt.tool_name,
                    .args_json    = evt.tool_detail,
                    .summary_text = evt.tool_detail.empty() ? "MCP 工具调用" : evt.tool_detail,
                    .ok           = true,
                    .mutated      = isMut,
                });
                if (step_cb)
                {
                    step_cb("tool_start", evt.tool_name);
                }
            }
            if (!evt.text_delta.empty())
            {
                emittedTextDelta = true;
                if (step_cb)
                {
                    step_cb("assistant_delta", evt.text_delta);
                }
            }
        };
        const auto cliRes =
            isCodex
                ? lixteen::ai::RunCodexCliPrompt(cliReq, cancel_flag, streamHandler)
                : lixteen::ai::RunAntigravityCliPrompt(cliReq, cancel_flag, streamHandler);

        result.ok              = cliRes.ok;
        result.cancelled       = cliRes.cancelled;
        result.session_id      = cliRes.session_id;
        result.assistant_reply = cliRes.assistant_reply;
        result.error_message   = cliRes.error_message;
        result.rounds_used     = 1;
        if (result.ok && !emittedTextDelta && !result.assistant_reply.empty() && step_cb)
        {
            step_cb("assistant_delta", result.assistant_reply);
        }
        return result;
    }

    const std::string effModel  = route.effective_model;
    const std::string effEffort = route.effective_effort;
    if (TrimAscii(effModel).empty())
    {
        result.error_message = "AI Model 不能为空。";
        return result;
    }

    std::string api_key = TrimAscii(api_key_override);
    struct ApiKeyWiper
    {
        std::string& key;
        ~ApiKeyWiper()
        {
            std::fill(key.begin(), key.end(), '\0');
            key.clear();
        }
    } api_key_wiper{api_key};
    if (api_key.empty())
    {
        const auto keyStatus = lixteen::ai::GetProviderApiKeyStatus(cfg.provider);
        if (keyStatus == lixteen::ai::ModelApiKeyStatus::Disabled)
        {
            result.error_message =
                "当前服务商 (" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
                ") 的 API 密钥处于「已禁用」状态，请在「密钥库」页启用后再试。";
            return result;
        }
        (void)lixteen::ai::LoadApiKeyForProvider(cfg.provider, api_key, true);
    }

    std::string endpoint_url = lixteen::ai::ResolveEndpointUrl(cfg);
    if (endpoint_url.empty())
    {
        result.error_message = "AI 接口 Base URL 不能为空。";
        return result;
    }

    const std::string sys_prompt =
        BuildAgentCopilotSystemPrompt(cfg, active_context_json) +
        (intentActionDirective.empty() ? std::string{} : ("\n" + intentActionDirective)) +
        (scopeInstruction.empty() ? std::string{} : ("\n" + scopeInstruction)) +
        (reviewGuidanceBlock.empty()
             ? std::string{}
             : ("\n【本次硬件审查专项详细规范清单（请逐域排查取证）】\n" + reviewGuidanceBlock));

    if (api_key.empty())
    {
        result.error_message =
            "尚未配置服务商 (" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
            ") 的有效 API Key，请先在「AI 设置...」中保存一次即可通用于该服务商下全部模型。";
        return result;
    }

    const lixteen::ai::AiHttpTransport active_transport =
        transport ? transport : lixteen::ai::DefaultWinHttpTransport;
    const bool is_anthropic = (cfg.provider == lixteen::ai::AiProviderKind::AnthropicClaude);
    const bool is_gemini    = lixteen::ai::IsGeminiProviderOrModel(cfg.provider, effModel);
    const json tools_json = json::parse(
        is_anthropic ? registry.BuildAnthropicToolsJsonString()
                     : registry.BuildOpenAiToolsJsonString(),
        nullptr, false);

    json messages = json::array();
    if (!is_anthropic)
    {
        messages.push_back({{"role", "system"}, {"content", sys_prompt}});
    }

    constexpr std::size_t kMaxHistoryMessages = 24;
    const std::size_t hist_start =
        history.size() > kMaxHistoryMessages ? (history.size() - kMaxHistoryMessages) : 0;
    for (std::size_t i = hist_start; i < history.size(); ++i)
    {
        const std::string r = (history[i].role == "assistant") ? "assistant" : "user";
        messages.push_back({{"role", r}, {"content", history[i].content}});
    }
    messages.push_back({{"role", "user"}, {"content", std::string(user_prompt)}});

    const int max_rounds = (cfg.max_tool_rounds <= 0)
                               ? 512
                               : std::clamp(cfg.max_tool_rounds, 1, 999);
    for (int round = 1; round <= max_rounds + 1; ++round)
    {
        if (cancel_flag && cancel_flag->load())
        {
            result.cancelled     = true;
            result.error_message = "用户已取消当前 Agent 执行。";
            return result;
        }

        const bool allow_tools = (round <= max_rounds);
        result.rounds_used     = round;
        if (step_cb)
        {
            step_cb("round", "第 " + std::to_string(round) + " 轮推理中...");
        }

        json req_json;
        req_json["model"]  = effModel;
        req_json["stream"] = true;
        if (is_anthropic)
        {
            req_json["max_tokens"] = 4096;
            req_json["system"]     = sys_prompt;
            req_json["messages"]   = messages;
            if (allow_tools && tools_json.is_array() && !tools_json.empty())
            {
                req_json["tools"] = tools_json;
            }
        }
        else
        {
            req_json["messages"] = messages;
            if (is_gemini)
            {
                req_json["reasoning_effort"] = effEffort;
            }
            else if (ToLowerAscii(effModel).find("reasoner") == std::string::npos)
            {
                req_json["temperature"] = 0.2;
            }
            if (allow_tools && tools_json.is_array() && !tools_json.empty())
            {
                req_json["tools"]       = tools_json;
                req_json["tool_choice"] = "auto";
            }
        }

        SseStreamAssembler sse(
            is_anthropic,
            [&step_cb](std::string_view delta)
            {
                if (step_cb && !delta.empty())
                {
                    step_cb("assistant_delta", delta);
                }
            });

        lixteen::ai::AiHttpRequest http_req;
        http_req.url             = endpoint_url;
        http_req.timeout_seconds = std::clamp(cfg.timeout_seconds, 5, 600);
        http_req.body            = req_json.dump();
        http_req.headers.push_back({"Content-Type", "application/json"});
        http_req.headers.push_back({"Accept", "text/event-stream, application/json"});
        http_req.on_stream_chunk = [&sse](std::string_view chunk)
        {
            sse.FeedChunk(chunk);
        };
        if (is_anthropic)
        {
            http_req.headers.push_back({"x-api-key", api_key});
            http_req.headers.push_back({"anthropic-version", "2023-06-01"});
        }
        else
        {
            http_req.headers.push_back({"Authorization", "Bearer " + api_key});
        }

        const lixteen::ai::AiHttpResponse http_resp = active_transport(http_req, cancel_flag);
        result.http_status                          = http_resp.status_code;
        if (http_resp.cancelled)
        {
            result.cancelled     = true;
            result.error_message = "用户已取消当前 Agent 执行。";
            return result;
        }
        if (!http_resp.transport_ok)
        {
            result.error_message = "网络请求失败: " + http_resp.error_message;
            return result;
        }
        if (http_resp.status_code < 200 || http_resp.status_code >= 300)
        {
            const std::string excerpt = http_resp.body.substr(0, 320);
            result.error_message = "AI 接口返回 HTTP " + std::to_string(http_resp.status_code) +
                                   (excerpt.empty() ? std::string() : (": " + excerpt));
            return result;
        }

        sse.Finish();
        const std::string  synthetic_json =
            sse.SawSseEvents() ? sse.BuildSyntheticResponseJson() : std::string();
        const std::string& json_source =
            sse.SawSseEvents() ? synthetic_json : http_resp.body;

        const json resp_json = json::parse(json_source.begin(), json_source.end(), nullptr, false);
        const auto turn = lixteen::ai::detail::StepLlmDialectTurn(
            resp_json,
            is_anthropic,
            allow_tools,
            messages,
            [&](const std::string& /*call_id*/, const std::string& tname, const std::string& targs) -> std::string {
                if (step_cb)
                {
                    step_cb("tool_start", tname + "(" + targs + ")");
                }
                const AgentToolSpec*  spec = registry.FindTool(tname);
                const AgentToolResult res  = registry.InvokeTool(tname, targs);
                ++result.tool_call_count;
                result.tool_steps.push_back({
                    tname,
                    targs,
                    res.summary_text,
                    res.ok,
                    spec && spec->mutates_design && res.ok,
                });
                if (step_cb)
                {
                    step_cb("tool_done", tname + " -> " +
                                             (res.summary_text.empty() ? (res.ok ? "成功" : "失败")
                                                                       : res.summary_text));
                }
                return res.content_json;
            });
        if (turn.outcome == lixteen::ai::detail::LlmTurnOutcome::ProtocolError)
        {
            result.error_message = turn.error_message;
            return result;
        }
        if (turn.outcome == lixteen::ai::detail::LlmTurnOutcome::ContinueToolRound)
        {
            continue;
        }
        result.ok              = true;
        result.assistant_reply = turn.final_text;
        return result;
    }

    result.error_message = "Agent 对话轮次超过上限。";
    return result;
}

}  // namespace lixteen::agent
