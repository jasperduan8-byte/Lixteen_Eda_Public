#pragma once

#include "lixteen/pcb/drc_check_profile.h"
#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <unordered_set>

namespace lixteen::pcb
{
inline constexpr char kDrcRecordPrefix[] = "LIXTEEN_DRC_RUN_V1\t";

inline int DrcPresetIndex(const DrcRunProfile& profile)
{
    int index = 0;
    for (const auto& p : {MakeQuickRoutingDrcProfile(), MakeStandardDrcProfile(), MakeTapeoutFullDrcProfile()})
    {
        if (p.refill_zones == profile.refill_zones &&
            p.report_all_track_errors == profile.report_all_track_errors &&
            p.disabled_item_ids == profile.disabled_item_ids)
            return index;
        ++index;
    }
    return -1;
}

struct DrcExecutionEvidence
{
    bool finished = false;
    bool refilled = false;
    bool impedance_evaluated = false;
    std::unordered_set<std::string> providers;
    std::map<std::string, std::pair<std::string, std::string>> exceptions;
    std::vector<int> ignored_codes;
    bool outline_enabled = true;
};

// A provider returning normally does not establish that its prerequisites were met.
// Preserve those facts separately from the violation count and the requested scope.
inline nlohmann::json BuildDrcRunRecord(const DrcRunProfile& profile, const DrcExecutionEvidence& facts)
{
    nlohmann::json items = nlohmann::json::array();
    size_t selected = 0, executed = 0;
    for (const auto& item : GetDrcCheckItems())
    {
        std::string state = "unselected", reason;
        if (profile.IsItemEnabled(item.id))
        {
            ++selected;
            state = "executed";
            const auto it = facts.exceptions.find(item.id);
            if (it != facts.exceptions.end())
            {
                state = it->second.first;
                reason = it->second.second;
            }
            else if (item.is_impedance && !facts.impedance_evaluated)
            {
                state = "failed";
                reason = "未取得阻抗计算记录";
            }
            else
            {
                for (const auto& provider : item.kicad_providers)
                {
                    if (!facts.providers.count(provider))
                    {
                        state = "failed";
                        reason = "未完成检查模块 " + provider;
                        break;
                    }
                }
            }
            if (state == "executed")
                ++executed;
        }
        items.push_back({{"id", item.id}, {"state", state}, {"reason", reason}});
    }
    const bool outline = facts.outline_enabled && facts.providers.count("miscellaneous");
    return {{"profile", nlohmann::json::parse(SerializeDrcRunProfileJson(profile))},
            {"preset", DrcPresetIndex(profile)}, {"items", items}, {"selected", selected},
            {"executed", executed}, {"engine_finished", facts.finished}, {"outline", outline},
            {"ignored_codes", facts.ignored_codes}, {"refilled", facts.refilled},
            {"complete", facts.finished && selected != 0 && executed == selected && outline &&
                         (!profile.refill_zones || facts.refilled)},
            {"full_scope", facts.finished && executed == items.size() && outline && facts.refilled &&
                           facts.ignored_codes.empty()}};
}

inline nlohmann::json ExtractDrcRunRecord(std::string& payload)
{
    const auto offset = payload.rfind(kDrcRecordPrefix);
    if (offset == std::string::npos || (offset && payload[offset - 1] != '\n'))
        return nullptr;
    auto record = nlohmann::json::parse(payload.substr(offset + sizeof(kDrcRecordPrefix) - 1), nullptr, false);
    payload.erase(offset);
    if (!record.is_object() || !record.contains("items") || !record.at("items").is_array() ||
        record.at("items").size() != GetDrcCheckItems().size())
        return nullptr;
    return record;
}
} // namespace lixteen::pcb
