#include "agent/agent_internal.h"
#include "../ai/ai_internal.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::agent
{
using namespace lixteen::agent::agent_detail;
namespace
{
using lixteen::ai::detail::SafeJsonStr;

bool MatchesJsonSchemaType(const json& val, std::string_view expectedType)
{
    if (expectedType == "string") return val.is_string();
    if (expectedType == "boolean") return val.is_boolean();
    if (expectedType == "integer") return val.is_number_integer();
    if (expectedType == "number") return val.is_number();
    if (expectedType == "array") return val.is_array();
    if (expectedType == "object") return val.is_object();
    if (expectedType == "null") return val.is_null();
    return true;
}

bool ValidateToolArgsAgainstSchema(const json& args, std::string_view schemaJson, std::string& outErr)
{
    if (schemaJson.empty())
    {
        return true;
    }
    const json schema = json::parse(schemaJson.begin(), schemaJson.end(), nullptr, false);
    if (!schema.is_object())
    {
        return true;
    }
    if (const auto reqIt = schema.find("required"); reqIt != schema.end() && reqIt->is_array())
    {
        for (const auto& reqKey : *reqIt)
        {
            if (!reqKey.is_string()) continue;
            const std::string& k = reqKey.get_ref<const std::string&>();
            const auto valIt = args.find(k);
            if (valIt == args.end() || valIt->is_null())
            {
                outErr = "缺少必填参数: " + k;
                return false;
            }
        }
    }
    if (const auto propsIt = schema.find("properties"); propsIt != schema.end() && propsIt->is_object())
    {
        for (const auto& [propName, propSpec] : propsIt->items())
        {
            const auto valIt = args.find(propName);
            if (valIt == args.end() || valIt->is_null() || !propSpec.is_object())
            {
                continue;
            }
            if (const auto typeIt = propSpec.find("type"); typeIt != propSpec.end() && typeIt->is_string())
            {
                const std::string& t = typeIt->get_ref<const std::string&>();
                if (!MatchesJsonSchemaType(*valIt, t))
                {
                    outErr = "参数 " + propName + " 类型应为 " + t;
                    return false;
                }
            }
            if (const auto enumIt = propSpec.find("enum"); enumIt != propSpec.end() && enumIt->is_array())
            {
                bool matched = false;
                for (const auto& allowed : *enumIt)
                {
                    if (*valIt == allowed)
                    {
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                {
                    outErr = "参数 " + propName + " 不在允许的枚举值内";
                    return false;
                }
            }
        }
    }
    return true;
}

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

}  // namespace

void AgentToolRegistry::RegisterTool(AgentToolSpec spec, AgentToolHandler handler)
{
    for (auto& existing : m_entries)
    {
        if (existing.spec.name == spec.name)
        {
            existing.spec    = std::move(spec);
            existing.handler = std::move(handler);
            return;
        }
    }
    m_entries.push_back({std::move(spec), std::move(handler)});
}

std::vector<AgentToolSpec> AgentToolRegistry::ListTools() const
{
    std::vector<AgentToolSpec> out;
    out.reserve(m_entries.size());
    for (const auto& entry : m_entries)
    {
        out.push_back(entry.spec);
    }
    return out;
}

const AgentToolSpec* AgentToolRegistry::FindTool(std::string_view name) const
{
    for (const auto& entry : m_entries)
    {
        if (entry.spec.name == name)
        {
            return &entry.spec;
        }
    }
    return nullptr;
}

AgentToolResult AgentToolRegistry::InvokeTool(std::string_view name, std::string_view args_json) const
{
    for (const auto& entry : m_entries)
    {
        if (entry.spec.name != name)
        {
            continue;
        }
        const std::string normalized_args = args_json.empty() ? std::string("{}") : std::string(args_json);
        json parsed = json::parse(normalized_args.begin(), normalized_args.end(), nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
        {
            return {
                false,
                json({{"ok", false}, {"error", "工具参数必须是 JSON 对象"}}).dump(),
                "参数校验失败",
            };
        }
        std::string schemaErr;
        if (!ValidateToolArgsAgainstSchema(parsed, entry.spec.input_schema_json, schemaErr))
        {
            return {
                false,
                json({{"ok", false}, {"error", schemaErr}}).dump(),
                "参数校验失败",
            };
        }
        if (!entry.handler)
        {
            return {
                false,
                json({{"ok", false}, {"error", "工具未绑定执行器"}}).dump(),
                "工具不可用",
            };
        }
        try
        {
            return entry.handler(parsed.dump());
        }
        catch (const std::exception& ex)
        {
            return {
                false,
                json({{"ok", false}, {"error", ex.what()}}).dump(),
                "工具执行异常",
            };
        }
    }

    return {
        false,
        json({{"ok", false}, {"error", "未知工具: " + std::string(name)}}).dump(),
        "未知工具",
    };
}

std::string AgentToolRegistry::BuildOpenAiToolsJsonString() const
{
    json arr = json::array();
    for (const auto& entry : m_entries)
    {
        json schema = ParseJsonObjectOrEmpty(entry.spec.input_schema_json);
        if (!schema.contains("type"))
        {
            schema["type"] = "object";
        }
        arr.push_back({
            {"type", "function"},
            {"function", {
                {"name", entry.spec.name},
                {"description", entry.spec.description},
                {"parameters", schema},
            }},
        });
    }
    return arr.dump();
}

std::string AgentToolRegistry::BuildAnthropicToolsJsonString() const
{
    json arr = json::array();
    for (const auto& entry : m_entries)
    {
        json schema = ParseJsonObjectOrEmpty(entry.spec.input_schema_json);
        if (!schema.contains("type"))
        {
            schema["type"] = "object";
        }
        arr.push_back({
            {"name", entry.spec.name},
            {"description", entry.spec.description},
            {"input_schema", schema},
        });
    }
    return arr.dump();
}

std::string AgentToolRegistry::BuildMcpToolsListJsonString() const
{
    json arr = json::array();
    for (const auto& entry : m_entries)
    {
        json schema = ParseJsonObjectOrEmpty(entry.spec.input_schema_json);
        if (!schema.contains("type"))
        {
            schema["type"] = "object";
        }
        arr.push_back({
            {"name", entry.spec.name},
            {"description", entry.spec.description},
            {"inputSchema", schema},
        });
    }
    return arr.dump();
}

#ifdef _MSC_VER
#pragma optimize("", off)
#endif
void RegisterCanonicalM51Tools(AgentToolRegistry& reg, AgentToolDispatcher dispatcher)
{
    auto bind_dispatch = [dispatcher](const std::string& tool_name) -> AgentToolHandler
    {
        return [dispatcher, tool_name](std::string_view args_json) -> AgentToolResult
        {
            if (!dispatcher)
            {
                return {
                    false,
                    json({{"ok", false}, {"error", "工具分发器未就绪"}}).dump(),
                    "未就绪",
                };
            }
            return dispatcher(tool_name, args_json);
        };
    };

    // 1..6: Reuse M3/M4 read-only evidence & formula declarations directly.
    const std::string ro_raw = lixteen::ai::BuildToolDeclarationsJson(false);
    const json ro_arr = json::parse(ro_raw.begin(), ro_raw.end(), nullptr, false);
    if (ro_arr.is_array())
    {
        for (const auto& item : ro_arr)
        {
            if (!item.is_object() || !item.contains("function") || !item["function"].is_object())
            {
                continue;
            }
            const json& fn = item["function"];
            const std::string name = fn.value("name", "");
            if (name.empty())
            {
                continue;
            }
            AgentToolSpec spec;
            spec.name              = name;
            spec.description       = fn.value("description", "");
            spec.input_schema_json = fn.contains("parameters") ? fn["parameters"].dump() : "{}";
            spec.mutates_design    = false;
            reg.RegisterTool(std::move(spec), bind_dispatch(name));
        }
    }

    auto add_m51_tool = [&](const char* name, const char* description, bool mutates, json schema)
    {
        AgentToolSpec spec;
        spec.name              = name;
        spec.description       = description;
        spec.input_schema_json = schema.dump();
        spec.mutates_design    = mutates;
        reg.RegisterTool(std::move(spec), bind_dispatch(name));
    };

    add_m51_tool(
        "project_get_state",
        "读取当前 Lixteen EDA 打开的工程路径、活动标签页(welcome/sch/pcb)、未保存状态与诊断条数摘要。",
        false,
        {{"type", "object"}, {"properties", json::object()}});
    add_m51_tool(
        "project_create_or_open",
        "在单窗口工作台中创建空白原生工程或打开已有 .kicad_pro 工程。",
        true,
        {
            {"type", "object"},
            {"required", json::array({"action", "project_path"})},
            {"properties", {
                {"action", {{"type", "string"}, {"enum", json::array({"create", "open"})}}},
                {"project_path", {{"type", "string"}, {"description", "目标 .kicad_pro 文件绝对路径"}}},
            }},
        });
    add_m51_tool(
        "project_save_all",
        "保存当前打开工程的原理图与 PCB 设计文档。",
        true,
        {{"type", "object"}, {"properties", json::object()}});
    add_m51_tool(
        "agent_begin_batch",
        "开启一笔带名称的 Agent 复合修改事务标签，用于记录可批量撤回的修改分组。",
        false,
        {
            {"type", "object"},
            {"properties", {
                {"label", {{"type", "string"}, {"description", "事务标签，例如 '生成电源滤波电路'"}}},
            }},
        });
    add_m51_tool(
        "agent_commit_batch",
        "提交当前活动的 Agent 复合事务并同步记录撤回历史。",
        false,
        {{"type", "object"}, {"properties", json::object()}});
    add_m51_tool(
        "agent_undo_last_commit",
        "回滚最近一笔 Agent 提交（或分别撤销原理图/PCB 最近一步 Undo 记录）。",
        true,
        {
            {"type", "object"},
            {"properties", {
                {"target", {{"type", "string"}, {"enum", json::array({"last_batch", "sch", "pcb", "both"})}}},
            }},
        });
    add_m51_tool(
        "sch_add_wires_and_labels",
        "通过原生 SCH_COMMIT 事务在当前原理图添加导线与本地/全局网络标号（支持一次 Ctrl+Z 撤回）。",
        true,
        {
            {"type", "object"},
            {"properties", {
                {"wires", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"x1_mm", "y1_mm", "x2_mm", "y2_mm"})},
                        {"properties", {
                            {"x1_mm", {{"type", "number"}}},
                            {"y1_mm", {{"type", "number"}}},
                            {"x2_mm", {{"type", "number"}}},
                            {"y2_mm", {{"type", "number"}}},
                        }},
                    }},
                }},
                {"labels", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"text", "x_mm", "y_mm"})},
                        {"properties", {
                            {"text", {{"type", "string"}}},
                            {"x_mm", {{"type", "number"}}},
                            {"y_mm", {{"type", "number"}}},
                            {"kind", {{"type", "string"}, {"enum", json::array({"local", "global", "directive", "diff_bracket"})}}},
                            {"angle_deg", {{"type", "integer"}}},
                            {"justify", {{"type", "string"}, {"enum", json::array({"right", "left", "up", "bottom"})}}},
                        }},
                    }},
                }},
                {"junctions", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"x_mm", "y_mm"})},
                        {"properties", {
                            {"x_mm", {{"type", "number"}}},
                            {"y_mm", {{"type", "number"}}},
                        }},
                    }},
                }},
                {"commit_label", {{"type", "string"}}},
            }},
        });
    add_m51_tool(
        "pcb_add_tracks_and_graphics",
        "通过原生 BOARD_COMMIT 事务在当前 PCB 添加铜箔走线、过孔(vias)及可选 Edge.Cuts 矩形板框（支持一次 Ctrl+Z 撤回）。",
        true,
        {
            {"type", "object"},
            {"properties", {
                {"tracks", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"x1_mm", "y1_mm", "x2_mm", "y2_mm"})},
                        {"properties", {
                            {"x1_mm", {{"type", "number"}}},
                            {"y1_mm", {{"type", "number"}}},
                            {"x2_mm", {{"type", "number"}}},
                            {"y2_mm", {{"type", "number"}}},
                            {"width_mm", {{"type", "number"}}},
                            {"layer", {{"type", "string"}, {"enum", json::array({"F.Cu", "B.Cu"})}}},
                            {"net_name", {{"type", "string"}}},
                        }},
                    }},
                }},
                {"vias", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"x_mm", "y_mm"})},
                        {"properties", {
                            {"x_mm", {{"type", "number"}}},
                            {"y_mm", {{"type", "number"}}},
                            {"diameter_mm", {{"type", "number"}}},
                            {"drill_mm", {{"type", "number"}}},
                            {"top_layer", {{"type", "string"}}},
                            {"bot_layer", {{"type", "string"}}},
                            {"net_name", {{"type", "string"}}},
                        }},
                    }},
                }},
                {"outline_rect", {
                    {"type", "object"},
                    {"required", json::array({"x_mm", "y_mm", "width_mm", "height_mm"})},
                    {"properties", {
                        {"x_mm", {{"type", "number"}}},
                        {"y_mm", {{"type", "number"}}},
                        {"width_mm", {{"type", "number"}}},
                        {"height_mm", {{"type", "number"}}},
                        {"stroke_mm", {{"type", "number"}}},
                    }},
                }},
                {"commit_label", {{"type", "string"}}},
            }},
        });
    add_m51_tool(
        "verify_run_erc_drc_summary",
        "执行实时原理图 ERC 与 PCB DRC 检查，更新底部统一消息面板并返回分页后的问题统计与列表。",
        false,
        {
            {"type", "object"},
            {"properties", {
                {"scope", {{"type", "string"}, {"description", "可选排查范围：all | schematic | pcb"}}},
                {"run_erc", {{"type", "boolean"}}},
                {"run_drc", {{"type", "boolean"}}},
                {"offset", {{"type", "integer"}}},
                {"limit", {{"type", "integer"}}},
            }},
        });
    // M5.2: Library Search, Part Synthesis & Schematic Auto-Capture (8 tools)
    add_m51_tool(
        "lib_search_symbols",
        "分页检索全局符号库、工程本地符号库以及系统可按需生成的内置标准原理图符号模板。",
        false,
        {
            {"type", "object"},
            {"properties", {
                {"query", {{"type", "string"}, {"description", "关键字过滤（如 AMS1117, R, C, LED, Conn, GND, +3V3）"}}},
                {"category", {{"type", "string"}, {"description", "可选分类过滤：all | project | builtin | global"}}},
                {"offset", {{"type", "integer"}}},
                {"limit", {{"type", "integer"}}},
            }},
        });
    add_m51_tool(
        "lib_search_footprints",
        "分页检索全局封装库、工程本地 .pretty 封装库以及系统可按需生成的 IPC 封装模板。",
        false,
        {
            {"type", "object"},
            {"properties", {
                {"query", {{"type", "string"}, {"description", "封装关键字（如 SOT-223, 0603, SOIC-8, PinHeader）"}}},
                {"pad_count", {{"type", "integer"}, {"description", "可选焊盘数量筛选"}}},
                {"offset", {{"type", "integer"}}},
                {"limit", {{"type", "integer"}}},
            }},
        });
    add_m51_tool(
        "lib_inspect_part_detail",
        "读取指定原理图符号每个引脚的编号、名称、电气类型、精确偏移坐标与朝向，以及封装焊盘尺寸/位置，消除大模型盲猜坐标。",
        false,
        {
            {"type", "object"},
            {"properties", {
                {"symbol_id", {{"type", "string"}, {"description", "库:符号名，如 proj_agent:AMS1117-3.3 或 R"}}},
                {"footprint_id", {{"type", "string"}, {"description", "可选库:封装名，如 proj_agent:SOT-223-3"}}},
            }},
        });
    add_m51_tool(
        "lib_generate_symbol_and_footprint",
        "按参数创建/更新标准原理图符号与 IPC 封装（完整支持 QFN/LQFP/BGA/FBGA/TFBGA/LFBGA/WLCSP/SOIC/TSSOP/DFN/阻容/连接器等，BGA 芯片须传 package_type=\"bga\" 或 \"wlcsp\" 及 JEDEC 球号 A1/A2...，严禁退化为 QFN），并自动注册至 sym-lib-table/fp-lib-table。",
        true,
        {
            {"type", "object"},
            {"required", json::array({"name"})},
            {"properties", {
                {"name", {{"type", "string"}, {"description", "器件符号名（如 AMS1117-3.3, STM32G030F6P6, RK3568_BGA636）"}}},
                {"archetype", {{"type", "string"}, {"enum", json::array({"ic", "resistor", "capacitor", "inductor", "diode", "led", "connector", "usb_c_power"})}}},
                {"reference_prefix", {{"type", "string"}, {"description", "位号前缀，如 U, R, C, J, D"}}},
                {"default_value", {{"type", "string"}}},
                {"description", {{"type", "string"}}},
                {"pins", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"number", "name"})},
                        {"properties", {
                            {"number", {{"type", "string"}, {"description", "引脚号或 BGA JEDEC 球坐标（如 1, 2 或 A1, B12, AA4）"}}},
                            {"name", {{"type", "string"}}},
                            {"electrical_type", {{"type", "string"}}},
                            {"side", {{"type", "string"}, {"enum", json::array({"left", "right", "top", "bottom"})}}},
                        }},
                    }},
                }},
                {"package_spec", {
                    {"type", "object"},
                    {"properties", {
                        {"footprint_name", {{"type", "string"}}},
                        {"package_type", {{"type", "string"}, {"description", "chip_0201|chip_0402|chip_0603|chip_0805|chip_1206|sod123|sot23_3|sot23_5|sot23_6|sot223_3|soic|tssop|msop|dfn|qfn|lqfp|bga|wlcsp|pin_header_1xN|usb_c_power（BGA/FBGA/TFBGA/LFBGA/WLCSP 必须填 bga 或 wlcsp，严禁填 qfn）"}}},
                        {"pin_count", {{"type", "integer"}}},
                        {"pitch_mm", {{"type", "number"}}},
                        {"body_width_mm", {{"type", "number"}}},
                        {"body_height_mm", {{"type", "number"}}},
                        {"bga_rows", {{"type", "integer"}, {"description", "BGA/WLCSP 球阵行数（2..32，如 12 表示 A~M 12行）"}}},
                        {"bga_cols", {{"type", "integer"}, {"description", "BGA/WLCSP 球阵列数（2..32，如 12 表示 1~12列）"}}},
                        {"ball_diameter_mm", {{"type", "number"}, {"description", "BGA 焊球标称直径(mm)，不填按 0.55*pitch 自动按 IPC-7351 NSMD 缩减"}}},
                        {"bga_perimeter_rows", {{"type", "integer"}, {"description", "可选：中空环形 BGA 外圈排数（0 为满阵；若 pins 传入精确球坐标如 A1/B2 则按精确球图排布）"}}},
                        {"exposed_pad_mm", {{"type", "number"}, {"description", "仅 QFN/DFN 底部散热焊盘边长(mm)，BGA 勿填"}}},
                        {"exposed_pad_w_mm", {{"type", "number"}}},
                        {"exposed_pad_h_mm", {{"type", "number"}}},
                        {"exposed_pad_number", {{"type", "string"}, {"description", "仅 QFN/DFN 散热焊盘编号，如 25 或 EP"}}},
                        {"thermal_via_rows", {{"type", "integer"}}},
                        {"thermal_via_cols", {{"type", "integer"}}},
                    }},
                }},
            }},
        });
    add_m51_tool(
        "sch_place_components",
        "通过原生 SCH_COMMIT 批量实例化原理图器件，支持指定坐标或 C++ 自动 50/100mil 防重叠网格分区排版，并返回每个器件的引脚精确世界坐标。",
        true,
        {
            {"type", "object"},
            {"required", json::array({"components"})},
            {"properties", {
                {"auto_layout", {{"type", "boolean"}}},
                {"commit_label", {{"type", "string"}}},
                {"components", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"lib_id", "ref"})},
                        {"properties", {
                            {"lib_id", {{"type", "string"}}},
                            {"ref", {{"type", "string"}}},
                            {"value", {{"type", "string"}}},
                            {"footprint", {{"type", "string"}}},
                            {"x_mm", {{"type", "number"}}},
                            {"y_mm", {{"type", "number"}}},
                            {"angle_deg", {{"type", "integer"}}},
                            {"mirror_x", {{"type", "boolean"}}},
                            {"mirror_y", {{"type", "boolean"}}},
                            {"zone_hint", {{"type", "string"}, {"enum", json::array({"input", "decoupling", "power", "core", "indicator", "output"})}}},
                            {"unit", {{"type", "integer"}}},
                        }},
                    }},
                }},
            }},
        });
    add_m51_tool(
        "sch_connect_pins",
        "语义连线工具：C++ 基于实时引脚世界坐标与器件边框，自动引出正交 stub 并执行曼哈顿 A* 绕障连线，自动补全 T 形节点(SCH_JUNCTION)或长距离配对网络标号。",
        true,
        {
            {"type", "object"},
            {"required", json::array({"connections"})},
            {"properties", {
                {"commit_label", {{"type", "string"}}},
                {"connections", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"properties", {
                            {"from", {{"type", "string"}, {"description", "如 U1.3 或 J1.1"}}},
                            {"to", {{"type", "string"}, {"description", "如 C1.1"}}},
                            {"pins", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                            {"net_name", {{"type", "string"}}},
                            {"style", {{"type", "string"}, {"enum", json::array({"auto", "wire", "label", "global_label"})}}},
                        }},
                    }},
                }},
            }},
        });
    add_m51_tool(
        "sch_attach_power_and_flags",
        "为指定引脚就近挂接标准电源符号(+5V/+3V3/GND等)与可选 PWR_FLAG，并为未使用引脚打上 SCH_NO_CONNECT (×) 标记以消除 ERC 警告。",
        true,
        {
            {"type", "object"},
            {"properties", {
                {"power_attachments", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"required", json::array({"pin", "power_net"})},
                        {"properties", {
                            {"pin", {{"type", "string"}}},
                            {"power_net", {{"type", "string"}, {"description", "如 GND, +5V, +3V3, +12V, VCC"}}},
                            {"add_pwr_flag", {{"type", "boolean"}}},
                        }},
                    }},
                }},
                {"no_connect_pins", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                {"commit_label", {{"type", "string"}}},
            }},
        });
    add_m51_tool(
        "sch_modify_or_delete_items",
        "通过原生 SCH_COMMIT 更新器件位号/参数值/封装/坐标或安全删除指定器件与图元。",
        true,
        {
            {"type", "object"},
            {"properties", {
                {"updates", {
                    {"type", "array"},
                    {"items", {
                        {"type", "object"},
                        {"properties", {
                            {"ref", {{"type", "string"}}},
                            {"uuid", {{"type", "string"}}},
                            {"new_ref", {{"type", "string"}}},
                            {"value", {{"type", "string"}}},
                            {"footprint", {{"type", "string"}}},
                            {"x_mm", {{"type", "number"}}},
                            {"y_mm", {{"type", "number"}}},
                            {"angle_deg", {{"type", "integer"}}},
                        }},
                    }},
                }},
                {"delete_refs", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                {"delete_uuids", {{"type", "array"}, {"items", {{"type", "string"}}}}},
                {"commit_label", {{"type", "string"}}},
            }},
        });

    auto register_m53_tool = [&](const char* name, const char* desc, bool mutates, const char* schema_lit)
    {
        AgentToolSpec spec;
        spec.name              = name;
        spec.description       = desc;
        spec.input_schema_json = schema_lit;
        spec.mutates_design    = mutates;
        reg.RegisterTool(std::move(spec), bind_dispatch(name));
    };

    register_m53_tool(
        "query_pcb_sync_status",
        "只读查询本次工作台会话的原理图同步记录，核对原工程、执行阶段、提交步数和报告。未知结果禁止重试。",
        false,
        R"json({"type":"object","required":["operation_id"],"properties":{"operation_id":{"type":"string","minLength":1,"maxLength":96}}})json");

    register_m53_tool(
        "pcb_sync_from_schematic",
        "无弹窗同步当前原理图网表、封装关联、网络分类与符号属性到 PCB 编辑器（支持一键 Ctrl+Z 撤回）。",
        true,
        R"json({"type":"object","properties":{"operation_id":{"type":"string","minLength":1,"maxLength":96,"pattern":"^[A-Za-z0-9_.-]+$","description":"客户端为本次操作生成的唯一编号。连接中断请查询原编号，禁止自动重试。"},"delete_unused_footprints":{"type":"boolean","description":"是否删除原理图已移除的多余 PCB 封装，默认 false"},"update_footprint_links":{"type":"boolean","description":"是否按时间戳关联并更新既有封装与网络，默认 true"},"replace_footprints":{"type":"boolean","description":"若封装名变化是否替换已有封装，默认 false"},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_set_board_outline",
        "绘制或重构闭合 Edge.Cuts 板框（支持矩形 rect / 圆角矩形 rounded_rect / 任意闭合多边形 polygon）及板角机械定位孔。",
        true,
        R"json({"type":"object","properties":{"shape":{"type":"string","enum":["rect","rounded_rect","polygon"]},"x_mm":{"type":"number"},"y_mm":{"type":"number"},"width_mm":{"type":"number"},"height_mm":{"type":"number"},"corner_radius_mm":{"type":"number"},"stroke_mm":{"type":"number"},"points":{"type":"array","items":{"type":"object","required":["x_mm","y_mm"],"properties":{"x_mm":{"type":"number"},"y_mm":{"type":"number"}}}},"replace_existing":{"type":"boolean"},"mounting_holes":{"type":"array","items":{"type":"object","required":["x_mm","y_mm"],"properties":{"x_mm":{"type":"number"},"y_mm":{"type":"number"},"drill_mm":{"type":"number"},"pad_diameter_mm":{"type":"number"},"plated":{"type":"boolean"},"ref":{"type":"string"}}}},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_configure_design_rules",
        "配置 PCB 2–32 铜箔层数（直达内核最大 32 层上限）、嘉立创/高多层 HDI 叠构预设(stackup_preset_id)、盲埋孔/激光微孔工艺(hdi_mode/allow_blind_buried_vias/allow_microvias)、板厚、默认线宽/安全间距/过孔尺寸、板边间距与 NetClass 分级规则（含差分对线宽与间距）。",
        true,
        R"json({"type":"object","properties":{"copper_layers":{"type":"integer","minimum":2,"maximum":32,"description":"铜箔层数（2–32 偶数层，支持到 KiCad 10 内核上限 32 层）"},"stackup_preset_id":{"type":"string","description":"可选叠构预设 ID，如 JLC04161H-7628 / JLC06161H-HDI1 / JLC08161H-HDI2 / JLC10161H-HDI2 / JLC12161H-HDI2 / JLC16201H-HDI2 / JLC24261H-ANY / LIXTEEN-32L-ANY"},"hdi_mode":{"type":"string","enum":["none","standard","1_n_1","2_n_2","any_layer","custom"],"description":"HDI 盲埋孔/微孔工艺阶数"},"allow_blind_buried_vias":{"type":"boolean"},"allow_microvias":{"type":"boolean"},"min_microvia_diameter_mm":{"type":"number"},"min_microvia_drill_mm":{"type":"number"},"board_thickness_mm":{"type":"number"},"track_width_mm":{"type":"number"},"clearance_mm":{"type":"number"},"via_diameter_mm":{"type":"number"},"via_drill_mm":{"type":"number"},"min_track_width_mm":{"type":"number"},"min_via_diameter_mm":{"type":"number"},"min_via_drill_mm":{"type":"number"},"copper_edge_clearance_mm":{"type":"number"},"hole_clearance_mm":{"type":"number"},"hole_to_hole_mm":{"type":"number"},"net_classes":{"type":"array","items":{"type":"object","required":["name"],"properties":{"name":{"type":"string"},"track_width_mm":{"type":"number"},"clearance_mm":{"type":"number"},"via_diameter_mm":{"type":"number"},"via_drill_mm":{"type":"number"},"diff_pair_width_mm":{"type":"number"},"diff_pair_gap_mm":{"type":"number"},"nets":{"type":"array","items":{"type":"string"}}}}},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_place_footprints",
        "执行力导向 + 模拟退火混合 PCB 自动布局器（自动去耦紧贴、晶振紧贴+禁布引导、连接器板边朝外、安装孔与结构限高区避让），同步整理位号丝印位置。",
        true,
        R"json({"type":"object","properties":{"auto_layout":{"type":"boolean"},"enable_hybrid_sa":{"type":"boolean"},"sa_iterations":{"type":"integer"},"grid_step_mm":{"type":"number"},"edge_margin_mm":{"type":"number"},"courtyard_gap_mm":{"type":"number"},"adjust_silkscreen":{"type":"boolean"},"placements":{"type":"array","items":{"type":"object","required":["ref"],"properties":{"ref":{"type":"string"},"x_mm":{"type":"number"},"y_mm":{"type":"number"},"angle_deg":{"type":"number"},"layer":{"type":"string","enum":["F.Cu","B.Cu"]}}}},"constraints":{"type":"array","items":{"type":"object","required":["type"],"properties":{"type":{"type":"string","enum":["edge_lock","near_pin","near_ref","keepout"]},"ref":{"type":"string"},"edge":{"type":"string","enum":["left","right","top","bottom"]},"target":{"type":"string"},"max_dist_mm":{"type":"number"},"min_x_mm":{"type":"number"},"min_y_mm":{"type":"number"},"max_x_mm":{"type":"number"},"max_y_mm":{"type":"number"},"angle_deg":{"type":"number"}}}},"height_keepouts":{"type":"array","items":{"type":"object","required":["min_x_mm","min_y_mm","max_x_mm","max_y_mm","max_height_mm"],"properties":{"min_x_mm":{"type":"number"},"min_y_mm":{"type":"number"},"max_x_mm":{"type":"number"},"max_y_mm":{"type":"number"},"max_height_mm":{"type":"number"},"layer":{"type":"string"}}}},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_evaluate_placement",
        "检查当前 PCB 所有封装 Courtyard 冲突、定位孔禁区侵入、出板界封装、限高区冲突、显式贴近/贴边约束违约、去耦电容焊盘间距与反接、板边连接器朝向、飞线交叉估算与曼哈顿 MST 飞线长度。",
        false,
        R"json({"type":"object","properties":{"edge_margin_mm":{"type":"number"},"constraints":{"type":"array","items":{"type":"object","required":["type"],"properties":{"type":{"type":"string","enum":["edge_lock","near_pin","near_ref","keepout"]},"ref":{"type":"string"},"edge":{"type":"string","enum":["left","right","top","bottom"]},"target":{"type":"string"},"max_dist_mm":{"type":"number"},"min_x_mm":{"type":"number"},"min_y_mm":{"type":"number"},"max_x_mm":{"type":"number"},"max_y_mm":{"type":"number"}}}},"height_keepouts":{"type":"array","items":{"type":"object","properties":{"min_x_mm":{"type":"number"},"min_y_mm":{"type":"number"},"max_x_mm":{"type":"number"},"max_y_mm":{"type":"number"},"max_height_mm":{"type":"number"}}}}}})json");

    register_m53_tool(
        "pcb_autoroute_nets",
        "基于当前 2–32 层叠构与参考平面感知、盲埋孔/激光微孔 HDI 层对换层、实时阻抗线宽/线距联动、耦合差分对同步走线、晶振禁布区与锐角清理执行自动布线与打孔，支持拆线重布与单步撤销。",
        true,
        R"json({"type":"object","properties":{"nets":{"type":"array","items":{"type":"string"}},"skip_nets":{"type":"array","items":{"type":"string"}},"plane_layers":{"type":"array","items":{"type":"string"},"description":"指定专用电源/地内电层（如 In1.Cu..In30.Cu）提供连续参考面"},"hdi_mode":{"type":"string","enum":["none","standard","1_n_1","2_n_2","any_layer","custom"],"description":"盲埋孔/激光微孔 HDI 过孔层对模式"},"via_spans":{"type":"array","items":{"type":"object","required":["via_type","top_layer","bot_layer"],"properties":{"via_type":{"type":"string","enum":["through","blind","buried","microvia"]},"top_layer":{"type":"string"},"bot_layer":{"type":"string"},"diameter_mm":{"type":"number"},"drill_mm":{"type":"number"},"cost_weight":{"type":"number"}}}},"auto_impedance":{"type":"boolean","description":"按当前层叠实时计算 90Ω/100Ω 差分与 50Ω 高速单端目标线宽与线距，默认 true"},"auto_detect_diff_pairs":{"type":"boolean","description":"自动识别 _DP/_DM、_P/_N 差分对并优先紧耦合走线，默认 true"},"diff_pairs":{"type":"array","items":{"type":"object","required":["pos","neg"],"properties":{"pos":{"type":"string"},"neg":{"type":"string"},"width_mm":{"type":"number"},"gap_mm":{"type":"number"},"target_ohms":{"type":"number"}}}},"neckdown_width_mm":{"type":"number"},"track_width_mm":{"type":"number"},"clearance_mm":{"type":"number"},"via_diameter_mm":{"type":"number"},"via_drill_mm":{"type":"number"},"grid_step_mm":{"type":"number"},"allow_vias":{"type":"boolean"},"ripup_existing":{"type":"boolean"},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_ripup_tracks",
        "批量拆除指定网络或全板的走线、过孔与可选铺铜区域（用于重布线自愈循环，可一次 Ctrl+Z 撤回）。",
        true,
        R"json({"type":"object","properties":{"nets":{"type":"array","items":{"type":"string"}},"all":{"type":"boolean"},"include_vias":{"type":"boolean"},"include_zones":{"type":"boolean"},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "pcb_manage_copper_zones",
        "创建、自动内缩轮廓、同步重灌（ZONE_FILLER）、清空或删除顶底层 GND 等网络铜箔敷铜区域。",
        true,
        R"json({"type":"object","properties":{"action":{"type":"string","enum":["add_and_fill","refill_all","clear_fill","delete_zones"]},"net_name":{"type":"string"},"layers":{"type":"array","items":{"type":"string"}},"use_board_outline":{"type":"boolean"},"edge_inset_mm":{"type":"number"},"polygon_points":{"type":"array","items":{"type":"object","required":["x_mm","y_mm"],"properties":{"x_mm":{"type":"number"},"y_mm":{"type":"number"}}}},"clearance_mm":{"type":"number"},"min_thickness_mm":{"type":"number"},"pad_connection":{"type":"string","enum":["thermal","solid","tht_thermal"]},"thermal_gap_mm":{"type":"number"},"thermal_bridge_mm":{"type":"number"},"remove_islands":{"type":"string","enum":["always","never","below_area"]},"priority":{"type":"integer"},"commit_label":{"type":"string"}}})json");

    register_m53_tool(
        "canvas_export_preview_png",
        "导出当前原理图或 PCB 编辑画布的高清 PNG 截图用于视觉审查或交付留档。",
        false,
        R"json({"type":"object","properties":{"editor":{"type":"string","enum":["pcb","schematic"]},"output_path":{"type":"string"},"width_px":{"type":"integer"},"height_px":{"type":"integer"}}})json");

    register_m53_tool(
        "pcb_export_manufacturing_package",
        "一键导出 PCB 制板与贴片生产包（Gerber + Excellon 钻孔 ZIP 压缩包、UTF-8 BOM 清单 CSV 与贴片坐标 CPL CSV），支持嘉立创 JLCPCB 与通用板厂规范。",
        false,
        R"json({"type":"object","properties":{"profile":{"type":"string","enum":["jlcpcb","generic"]},"output_dir":{"type":"string"},"refill_zones":{"type":"boolean"},"smd_only_cpl":{"type":"boolean"},"exclude_dnp":{"type":"boolean"}}})json");

    register_m53_tool(
        "read_reference_material",
        "递归读取用户参考资料文件夹（含设计规范、.kicad_sch参考工程、BOM CSV与原厂PDF手册）、本地资料或公开HTTP(S)数据手册网页正文；传入 keyword 可按芯片名/Pinout/VREF/Layout直接搜出相关文件与对应章节片段。",
        false,
        R"json({"type":"object","required":["source"],"properties":{"source":{"type":"string","description":"本地参考文件夹、文件路径或公开 HTTP(S) URL"},"keyword":{"type":"string","description":"可选检索关键词（目录按文件名和文本过滤，PDF/文本定位对应章节与 page_offset）"},"recursive":{"type":"boolean","description":"目录是否递归子文件夹，默认 true"},"max_chars":{"type":"integer"},"page_offset":{"type":"integer"}}})json");

    register_m53_tool(
        "web_search_datasheet",
        "联网检索芯片或元器件官方 Datasheet、应用笔记与参考设计网页（返回标题、URL 与摘要，用于核对芯片引脚、极限参数与典型外围电路）。",
        false,
        R"json({"type":"object","required":["query"],"properties":{"query":{"type":"string","description":"器件型号与查询关键词，例如 AMS1117-3.3 datasheet"},"max_results":{"type":"integer"}}})json");

    register_m53_tool(
        "fetch_webpage_text",
        "抓取并提取公开 HTTP(S) 技术网页或在线 PDF 数据手册正文文本。",
        false,
        R"json({"type":"object","required":["url"],"properties":{"url":{"type":"string","description":"公开 HTTP(S) URL"},"max_chars":{"type":"integer"}}})json");

    // M9.3: Parametric Multi-Module / Multi-Page Schematic Synthesis & Root-Cause Review/AutoFix Closed Loop (2 tools -> 38 canonical)
    register_m53_tool(
        "sch_synthesize_module",
        "按典型硬件电路拓扑模板（usb_c_pd_esd / buck_converter / boost_converter / ldo_regulator / mcu_minimal_system）在当前页或新建层次子页分栏生成完整原理图子电路（含自动 E96 分压计算、去耦、晶振、SWD、电源/PWR_FLAG 与空脚打叉），支持原子 Ctrl+Z 撤销。",
        true,
        R"json({"type":"object","required":["modules"],"properties":{"sheet_name":{"type":"string","description":"可选目标子页名（留空或 '/' 表示当前根页；填新名称自动创建并切入层次子页）"},"sheet_filename":{"type":"string","description":"可选子页文件名，如 power_stage.kicad_sch"},"commit_label":{"type":"string"},"modules":{"type":"array","items":{"type":"object","required":["module_kind"],"properties":{"module_kind":{"type":"string","enum":["usb_c_pd_esd","buck_converter","boost_converter","ldo_regulator","mcu_minimal_system"]},"bay_index":{"type":"integer"},"origin_x_mm":{"type":"number"},"origin_y_mm":{"type":"number"},"vin_net":{"type":"string"},"vout_net":{"type":"string"},"gnd_net":{"type":"string"},"vout_target_v":{"type":"number"},"vfb_ref_v":{"type":"number"},"crystal_mhz":{"type":"number"},"ic_part_name":{"type":"string"}}}}}})json");

    register_m53_tool(
        "design_review_and_autofix",
        "M9.3 深度审查与可撤销闭环修复工具：检查实时 ERC/DRC、未连接飞线、阻抗偏差与丝印重叠并定位根因；mode='diagnose' 仅返回根因与修复方案，mode='apply_verified' 在原子 Ctrl+Z 批次中执行修复并复检，仅当违规严格下降且零新增错误时保留提交（否则自动回滚）。",
        true,
        R"json({"type":"object","properties":{"scope":{"type":"string","enum":["auto","schematic","pcb","all"],"description":"审查范围：auto 自动按当前设计阶段决定"},"mode":{"type":"string","enum":["diagnose","apply_verified"],"description":"diagnose=仅诊断与生成修复建议(默认); apply_verified=原子执行并复检验证，不改善自动回滚"},"commit_label":{"type":"string"}}})json");

    // M9.4: Real Multi-Physics Simulation Suite (SI / PI / 3D Thermal / RF FDTD) (4 tools -> 42 canonical)
    register_m53_tool(
        "sim_run_si_analysis",
        "基于真实 ngspice.dll 瞬态/交流求解器与当前 2–32 层物理叠构执行高速信号完整性（SI）分析：输出 TDR 阻抗剖面、PRBS 眼图（眼高/眼宽/抖动）、S21/S11 频响、NEXT/FEXT 串扰、通孔/盲埋孔/激光微孔/背钻过孔残桩谐振、跨参考平面分割定位，支持 IBIS (.ibs) 与 Touchstone (.s1p/.s2p/.s4p) 模型，并可选将风险线段叠加到 PCB 画布。",
        false,
        R"json({"type":"object","properties":{"target_net":{"type":"string","description":"目标高速信号网络名（留空自动选择最典型高速/差分网络）"},"partner_net":{"type":"string","description":"可选差分对伙伴网络名"},"bit_rate_gbps":{"type":"number","description":"数据速率 (Gbps)，默认 1.0"},"rise_time_ps":{"type":"number","description":"发射端上升时间 (ps)，默认 150"},"termination_z_ohm":{"type":"number","description":"端接电阻 (Ω)，默认 50"},"ibis_file_path":{"type":"string","description":"可选本地 IBIS (.ibs) 模型文件路径"},"touchstone_file_path":{"type":"string","description":"可选本地 Touchstone (.s1p/.s2p/.s4p) S 参数文件路径"},"apply_pcb_overlay":{"type":"boolean","description":"是否将阻抗/跨分割/过孔残桩风险高亮叠加到 PCB GAL 画布，默认 false"}}})json");

    register_m53_tool(
        "sim_run_pi_analysis",
        "执行 2–32 层 2.5D 有限体积法 CSR 稀疏矩阵（SSOR-PCG）电源直流压降（DCIR）仿真（含温度漂移电阻率与通孔/盲埋孔/微孔铜柱电阻及过孔过流告警）以及基于真实 ngspice.dll 的交流 PDN 阻抗频响 |Z_PDN(f)| 对比目标阻抗分析，可选在 PCB 画布叠加伪彩色压降热图。",
        false,
        R"json({"type":"object","properties":{"power_net":{"type":"string","description":"目标电源网络名（留空自动识别 +3V3/+5V/VDD 等主电源轨）"},"return_net":{"type":"string","description":"回流地网络名，默认 GND"},"nominal_voltage_v":{"type":"number","description":"额定电压 (V)，默认 3.3"},"total_load_a":{"type":"number","description":"总负载电流 (A)，默认 2.0"},"board_temp_c":{"type":"number","description":"工作温度 (°C)，用于铜电阻率温漂，默认 25"},"max_ripple_pct":{"type":"number","description":"允许纹波百分比 (%)，默认 5.0"},"apply_pcb_overlay":{"type":"boolean","description":"是否将 DCIR 压降热图与过孔过流热点叠加到 PCB GAL 画布，默认 false"}}})json");

    register_m53_tool(
        "sim_run_thermal_analysis",
        "执行 2–32 层三维各向异性有限体积法（3D FVM）PCB 热仿真：结合各铜层局部铺铜率、通孔/盲埋孔/微孔热过孔铜柱导热、自然/强制对流与热辐射，输出稳态与可选瞬态升温温度场、能量守恒校验、各器件结温 Tj 与热安全裕量告警，支持导出 CalculiX .inp 与 PCB 热力图叠加。",
        false,
        R"json({"type":"object","properties":{"ambient_temp_c":{"type":"number","description":"环境温度 (°C)，默认 25"},"h_conv_top_w_m2k":{"type":"number","description":"顶面自然/强制对流系数 W/(m²·K)，默认 10"},"h_conv_bot_w_m2k":{"type":"number","description":"底面对流系数 W/(m²·K)，默认 6"},"run_transient":{"type":"boolean","description":"是否运行瞬态热升温仿真，默认 true"},"transient_duration_s":{"type":"number","description":"瞬态仿真时长 (s)，默认 60"},"allow_assumed_power":{"type":"boolean","description":"明确接受以假设功耗进行估算，默认 false，结果不可用于签核"},"export_calculix_inp":{"type":"boolean","description":"是否生成 CalculiX .inp 求解 deck，默认 false"},"calculix_inp_path":{"type":"string","description":"可选 .inp 输出文件路径"},"apply_pcb_overlay":{"type":"boolean","description":"是否将板面温度热图与过温器件热点叠加到 PCB GAL 画布，默认 false"}}})json");

    register_m53_tool(
        "sim_run_rf_antenna_analysis",
        "基于真实三维 Yee 网格 Maxwell 方程 FDTD 全波电磁场求解器（满足 Courant CFL 稳定条件与 Mur 吸收边界，含多层 FR4 基板、50 Ω 集总端口激励与铺铜/缝合孔净空建模）分析板载天线 S11/VSWR、输入阻抗与史密斯圆图、E/H 面远场方向图（方向性/增益/效率）及近场 |E| 分布，支持导出 openEMS CSXCAD XML 与 PCB 场强叠加。",
        false,
        R"json({"type":"object","properties":{"antenna_net":{"type":"string","description":"射频/天线网络名（留空自动检索 RF/ANT 网络或按指定拓扑建模）"},"ground_net":{"type":"string","description":"参考地网络名，默认 GND"},"topology":{"type":"string","enum":["auto","ifa","meander","patch","dipole"],"description":"天线几何拓扑，默认 auto"},"f_min_ghz":{"type":"number","description":"扫频起始频率 (GHz)，默认 1.5"},"f_max_ghz":{"type":"number","description":"扫频终止频率 (GHz)，默认 3.5"},"antenna_length_mm":{"type":"number","description":"天线辐射体长度 (mm)，0 表示按频段或实板走线自动提取"},"export_openems_xml":{"type":"boolean","description":"是否生成 openEMS CSXCAD XML 模型，默认 false"},"openems_xml_path":{"type":"string","description":"可选 openEMS XML 输出文件路径"},"apply_pcb_overlay":{"type":"boolean","description":"是否将近场 |E| 伪彩分布叠加到 PCB GAL 画布，默认 false"}}})json");
}
#ifdef _MSC_VER
#pragma optimize("", on)
#endif


}  // namespace lixteen::agent
