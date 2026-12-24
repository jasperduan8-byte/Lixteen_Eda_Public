#pragma once

#include "lixteen/agent/agent_core.h"
#include <mutex>
#include <optional>

namespace lixteen::agent
{
// One workbench instance. Never evict an accepted ID and silently allow its reuse.
class PcbSyncJournal
{
public:
    struct Ticket
    {
        std::string id;
        std::optional<AgentToolResult> immediate;
    };

    Ticket Begin(std::string_view args);
    void Start(const std::string& id, std::string project);
    AgentToolResult Finish(const std::string& id, AgentToolResult result);
    AgentToolResult Query(std::string_view args) const;
    AgentToolResult Pending(const std::string& id) const;

private:
    struct Entry
    {
        std::string phase = "queued";
        std::string project;
        std::optional<AgentToolResult> reply;
    };

    mutable std::mutex m_mutex;
    std::map<std::string, Entry> m_entries;
    std::string m_busy;
};
} // namespace lixteen::agent
