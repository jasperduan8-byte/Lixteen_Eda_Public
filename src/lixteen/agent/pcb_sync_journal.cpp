#include "lixteen/agent/pcb_sync_journal.h"
#include "agent/agent_internal.h"

namespace lixteen::agent
{
namespace
{
using Json = nlohmann::json;

AgentToolResult Refuse(std::string id, std::string error)
{
    return {false, Json{{"ok", false}, {"operation_id", id}, {"not_dispatched", true},
                        {"error", error}, {"retry_allowed", false}}.dump(), error};
}

std::string ReadId(std::string_view args, bool generate)
{
    const auto doc = Json::parse(args.begin(), args.end(), nullptr, false);
    if (!doc.is_object()) return {};
    if (!doc.contains("operation_id")) return generate ? GenerateSessionTokenHex(16) : "";
    if (!doc["operation_id"].is_string()) return {};
    const auto id = doc["operation_id"].get<std::string>();
    if (id.size() > 96 || id.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string::npos)
        return {};
    return id;
}
} // namespace

PcbSyncJournal::Ticket PcbSyncJournal::Begin(std::string_view args)
{
    const auto id = ReadId(args, true);
    std::lock_guard lock(m_mutex);
    if (id.empty())
        return {id, Refuse(id, "同步编号需为 1 至 96 个字母、数字或 -_. 字符")};
    if (m_entries.count(id))
        return {id, Refuse(id, "该编号已登记，请用 query_pcb_sync_status 查询原操作")};
    if (!m_busy.empty())
        return {m_busy, Refuse(m_busy, "前一次操作尚未核实，请先查询返回的同步编号")};
    if (m_entries.size() >= 1024)
        return {id, Refuse(id, "本次会话同步记录已满，请保存并重开工作台")};
    m_entries.try_emplace(id);
    m_busy = id;
    return {id, std::nullopt};
}

void PcbSyncJournal::Start(const std::string& id, std::string project)
{
    std::lock_guard lock(m_mutex);
    auto& entry = m_entries.at(id);
    if (entry.phase != "queued") return;
    entry.project = std::move(project);
    entry.phase = "executing";
}

AgentToolResult PcbSyncJournal::Finish(const std::string& id, AgentToolResult result)
{
    std::lock_guard lock(m_mutex);
    auto& entry = m_entries.at(id);
    if (entry.reply) return *entry.reply;
    auto doc = Json::parse(result.content_json, nullptr, false);
    if (!doc.is_object())
    {
        doc = Json{{"ok", false}, {"state_known", false}, {"error", "同步回执无法读取"}};
        result.ok = false;
    }
    const auto hasFlag = [&](const char* name, bool value) {
        return doc.contains(name) && doc.at(name) == value;
    };
    const bool unknown = hasFlag("state_known", false) || hasFlag("check_state", true);
    entry.phase = unknown ? "unknown" :
        entry.phase == "queued" ? "cancelled_before_start" :
        hasFlag("rolled_back", true) ? "rolled_back" :
        hasFlag("partial", true) ? "partial" :
        result.ok ? "completed" : "failed";
    doc["state_known"] = !unknown;
    doc["operation_id"] = id;
    doc["phase"] = entry.phase;
    doc["project_file"] = entry.project;
    doc["retry_allowed"] = false;
    doc["scope"] = "workbench_session";
    result.content_json = doc.dump();
    entry.reply = result;
    // Without an editor receipt a second write could duplicate a partial commit.
    if (!unknown) m_busy.clear();
    return result;
}

AgentToolResult PcbSyncJournal::Pending(const std::string& id) const
{
    std::lock_guard lock(m_mutex);
    const auto& entry = m_entries.at(id);
    if (entry.reply) return *entry.reply;
    return {false, Json{{"ok", false}, {"operation_id", id}, {"phase", entry.phase},
                        {"project_file", entry.project}, {"state_known", false}, {"retry_allowed", false},
                        {"error", "同步结果待确认，禁止重试，请查询 query_pcb_sync_status"}}.dump(),
            "同步结果待确认，编号 " + id};
}

AgentToolResult PcbSyncJournal::Query(std::string_view args) const
{
    const auto id = ReadId(args, false);
    std::lock_guard lock(m_mutex);
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) return Refuse(id, "本次会话无此编号，请核对工程及桌面实例，勿自动重试");
    const auto& entry = it->second;
    Json doc{{"ok", true}, {"operation_id", id}, {"phase", entry.phase}, {"project_file", entry.project},
             {"scope", "workbench_session"}, {"retry_allowed", false},
             {"state_known", entry.reply.has_value() && entry.phase != "unknown"}};
    if (entry.reply)
        doc["result"] = Json::parse(entry.reply->content_json);
    return {true, doc.dump(), "同步记录 " + id + " (" + entry.phase + ")"};
}
} // namespace lixteen::agent
