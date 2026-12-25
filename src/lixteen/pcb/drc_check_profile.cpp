#include "lixteen/pcb/drc_check_profile.h"

#include <nlohmann/json.hpp>
#include "lixteen/pcb/drc_draft_files.h"

namespace lixteen::pcb
{

DrcDraftFiles*& CurrentDrcDraft()
{
    static thread_local DrcDraftFiles* draft = nullptr;
    return draft;
}

const std::vector<DrcCheckGroupSpec>& GetDrcCheckGroups()
{
    static const std::vector<DrcCheckGroupSpec> kGroups = {
        {"elec", "① 电气连通"},
        {"clr",  "② 间距安规"},
        {"geom", "③ 线宽钻孔"},
        {"hs",   "④ 高速阻抗"},
        {"fab",  "⑤ 工艺丝印"},
        {"asm",  "⑥ 装配与同步"},
    };
    return kGroups;
}

const std::vector<DrcCheckItemSpec>& GetDrcCheckItems()
{
    static const std::vector<DrcCheckItemSpec> kItems = {
        // ① 电气连通
        {
            "connectivity", "elec", "未连接与飞线",
            "检查未布通网络、遗漏飞线与孤立焊盘",
            {"connectivity"},
            true, true, false, false
        },
        {
            "zone_conn", "elec", "覆铜孤岛与热焊盘",
            "检查动态覆铜孤岛与焊盘热风连接辐条数量",
            {"zone connections"},
            true, true, false, false
        },
        {
            "disallow", "elec", "禁布区 (Keepout)",
            "检查禁布区/局部规则区域内是否误入走线、过孔或铜皮",
            {"disallow"},
            true, true, false, false
        },

        // ② 间距安规
        {
            "clearance", "clr", "铜箔与焊盘间距",
            "检查走线、焊盘、过孔、覆铜间的最小电气间距与短路",
            {"clearance"},
            true, true, false, false
        },
        {
            "hole_clr", "clr", "钻孔孔间距",
            "检查过孔/通孔焊盘钻孔与 NPTH/PTH 孔边最小间距",
            {"hole_to_hole_clearance"},
            true, true, false, false
        },
        {
            "edge_clr", "clr", "板边安全距离",
            "检查铜箔、焊盘与板框 Edge.Cuts 及内部挖槽的安全间距",
            {"edge_clearance"},
            true, true, false, false
        },
        {
            "creepage", "clr", "高压爬电距离",
            "按高压安规规则校核沿板面爬电距离",
            {"creepage"},
            true, false, false, false
        },

        // ③ 线宽钻孔
        {
            "width", "geom", "最小线宽与铜宽",
            "检查信号/电源走线最小线宽与最窄铜箔颈宽",
            {"width", "copper width"},
            true, true, false, false
        },
        {
            "hole_size", "geom", "过孔与钻孔尺寸",
            "检查过孔外径、微孔与钻孔最小/最大孔径",
            {"diameter", "hole_size"},
            true, true, false, false
        },
        {
            "annular", "geom", "焊环宽度",
            "检查过孔与通孔焊盘最小铜焊环宽度",
            {"annular_width"},
            true, true, false, false
        },

        // ④ 高速阻抗
        {
            "diff_pair", "hs", "差分耦合与间距",
            "检查差分对线距和未耦合长度",
            {"diff_pair_coupling"},
            true, true, false, false
        },
        {
            "length", "hs", "等长、偏斜与过孔数",
            "检查等长、偏斜、过孔数、分段长度与拐角约束",
            {"length", "segment_length", "angle"},
            true, true, false, false
        },
        {
            "impedance", "hs", "目标阻抗校验",
            "按当前板卡层叠参数校核关键网络线宽阻抗偏差",
            {},
            true, true, true, false
        },

        // ⑤ 工艺丝印
        {
            "solder_mask", "fab", "阻焊桥与开窗",
            "检查相邻焊盘阻焊桥最小宽度与阻焊开窗冲突",
            {"solder_mask_issues"},
            true, true, false, false
        },
        {
            "silk", "fab", "丝印压焊盘/重叠",
            "检查丝印压焊盘裁切与丝印图形文字互相重叠",
            {"silk_clearance"},
            true, false, false, false
        },
        {
            "text_sliver", "fab", "字符尺寸与铜毛刺",
            "检查丝印字高线宽、镜像文本及锐角铜皮毛刺",
            {"text_dimensions", "text_mirroring", "sliver checker"},
            true, false, false, false
        },

        // ⑥ 装配与同步
        {
            "courtyard", "asm", "庭院与物理间隙",
            "检查封装庭院重叠、器件物理间隙与通用封装检查",
            {"courtyard_clearance", "physical_clearance", "footprint checks"},
            true, false, false, false
        },
        {
            "sch_parity", "asm", "原理图一致性",
            "比对原理图网表：检查多出/缺少器件与网络差异",
            {"schematic_parity"},
            true, false, false, true
        },
        {
            "lib_parity", "asm", "封装库副本一致性",
            "比对本地封装库副本差异（默认关闭，免误报刷屏）",
            {"library_parity"},
            false, false, false, false
        },
    };
    return kItems;
}

DrcRunProfile MakeQuickRoutingDrcProfile()
{
    DrcRunProfile p;
    p.refill_zones            = false;
    p.report_all_track_errors = false;
    for (const auto& item : GetDrcCheckItems())
    {
        if (!item.quick_enabled)
            p.disabled_item_ids.insert(item.id);
    }
    return p;
}

DrcRunProfile MakeStandardDrcProfile()
{
    DrcRunProfile p;
    p.refill_zones            = true;
    p.report_all_track_errors = false;
    for (const auto& item : GetDrcCheckItems())
    {
        if (!item.standard_enabled)
            p.disabled_item_ids.insert(item.id);
    }
    return p;
}

DrcRunProfile MakeTapeoutFullDrcProfile()
{
    DrcRunProfile p;
    p.refill_zones            = true;
    p.report_all_track_errors = false;
    return p;
}

std::unordered_set<std::string> BuildDisabledDrcProviders(const DrcRunProfile& aProfile)
{
    std::unordered_set<std::string> out;
    for (const auto& item : GetDrcCheckItems())
    {
        if (!aProfile.IsItemEnabled(item.id))
        {
            for (const auto& prov : item.kicad_providers)
                out.insert(prov);
        }
    }
    return out;
}

size_t CountEnabledDrcItems(const DrcRunProfile& aProfile)
{
    size_t cnt = 0;
    for (const auto& item : GetDrcCheckItems())
    {
        if (aProfile.IsItemEnabled(item.id))
            ++cnt;
    }
    return cnt;
}

std::vector<std::string> GetUncheckedDrcItemTitles(const DrcRunProfile& aProfile)
{
    std::vector<std::string> titles;
    for (const auto& item : GetDrcCheckItems())
    {
        if (!aProfile.IsItemEnabled(item.id))
            titles.push_back(item.label_zh);
    }
    return titles;
}

std::string FormatDrcCoverageSummary(const DrcRunProfile& aProfile)
{
    const auto& items     = GetDrcCheckItems();
    const size_t total    = items.size();
    std::vector<std::string> unchecked;
    unchecked.reserve(total);

    // Prioritize critical schematic parity at the front of the disclosure list when unchecked
    // so presets like Quick Routing explicitly surface that netlist parity is skipped.
    for (const auto& item : items)
    {
        if (item.is_sch_parity && !aProfile.IsItemEnabled(item.id))
            unchecked.push_back(item.label_zh);
    }
    for (const auto& item : items)
    {
        if (!item.is_sch_parity && !aProfile.IsItemEnabled(item.id))
            unchecked.push_back(item.label_zh);
    }

    const size_t enabled = (total >= unchecked.size()) ? (total - unchecked.size()) : 0;
    if (unchecked.empty())
    {
        return "已选 " + std::to_string(enabled) + " / " + std::to_string(total) + " 项";
    }

    const size_t previewMax = std::min<size_t>(3, unchecked.size());
    std::string  listStr;
    for (size_t i = 0; i < previewMax; ++i)
    {
        if (i > 0)
            listStr += "、";
        listStr += unchecked[i];
    }
    if (unchecked.size() > previewMax)
    {
        listStr += " 等 " + std::to_string(unchecked.size()) + " 项";
    }
    return "已选 " + std::to_string(enabled) + " / " + std::to_string(total) + " 项 · 未选：" + listStr;
}

bool IsDrcSchematicParityEnabled(const DrcRunProfile& aProfile)
{
    return aProfile.IsItemEnabled("sch_parity");
}

bool IsDrcImpedanceCheckEnabled(const DrcRunProfile& aProfile)
{
    return aProfile.IsItemEnabled("impedance");
}

std::string SerializeDrcRunProfileJson(const DrcRunProfile& aProfile)
{
    nlohmann::json j;
    j["refill_zones"]            = aProfile.refill_zones;
    j["report_all_track_errors"] = aProfile.report_all_track_errors;
    nlohmann::json disabledArr   = nlohmann::json::array();
    for (const auto& item : GetDrcCheckItems())
    {
        if (!aProfile.IsItemEnabled(item.id))
            disabledArr.push_back(item.id);
    }
    j["disabled_items"] = std::move(disabledArr);
    return j.dump();
}

DrcRunProfile DeserializeDrcRunProfileJson(std::string_view aJsonText)
{
    DrcRunProfile p = MakeStandardDrcProfile();
    if (aJsonText.empty())
        return p;
    try
    {
        const nlohmann::json j = nlohmann::json::parse(aJsonText.begin(), aJsonText.end());
        if (!j.is_object())
            return p;
        if (j.contains("refill_zones") && j["refill_zones"].is_boolean())
            p.refill_zones = j["refill_zones"].get<bool>();
        if (j.contains("report_all_track_errors") && j["report_all_track_errors"].is_boolean())
            p.report_all_track_errors = j["report_all_track_errors"].get<bool>();
        if (j.contains("disabled_items") && j["disabled_items"].is_array())
        {
            p.disabled_item_ids.clear();
            for (const auto& el : j["disabled_items"])
            {
                if (el.is_string())
                    p.disabled_item_ids.insert(el.get<std::string>());
            }
        }
    }
    catch (...)
    {
        return MakeStandardDrcProfile();
    }
    return p;
}

}  // namespace lixteen::pcb
