#include "lixteen/contracts/snap_config_contract.h"

#if defined(LIXTEEN_USE_KICAD_JSON_COMMON)
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif

namespace lixteen::contracts
{

namespace
{

nlohmann::json ProfileToJson(const SnapEditorProfile& aP)
{
    return nlohmann::json{
        {"hole_center", aP.hole_center},
        {"pad_center", aP.pad_center},
        {"comp_center", aP.comp_center},
        {"text_char", aP.text_char},
        {"seg_end", aP.seg_end},
        {"seg_mid", aP.seg_mid},
        {"arc_center", aP.arc_center},
        {"intersect", aP.intersect},
        {"grid_snap", aP.grid_snap},
    };
}

void ProfileFromJson(const nlohmann::json& aObj, SnapEditorProfile& aOut)
{
    if (!aObj.is_object())
        return;
    aOut.hole_center = aObj.value("hole_center", aOut.hole_center);
    aOut.pad_center  = aObj.value("pad_center", aOut.pad_center);
    aOut.comp_center = aObj.value("comp_center", aOut.comp_center);
    aOut.text_char   = aObj.value("text_char", aOut.text_char);
    aOut.seg_end     = aObj.value("seg_end", aOut.seg_end);
    aOut.seg_mid     = aObj.value("seg_mid", aOut.seg_mid);
    aOut.arc_center  = aObj.value("arc_center", aOut.arc_center);
    aOut.intersect   = aObj.value("intersect", aOut.intersect);
    aOut.grid_snap   = aObj.value("grid_snap", aOut.grid_snap);
}

}  // namespace

std::string EncodeSnapConfigJson(const SnapConfigState& aCfg)
{
    SnapConfigState clean = aCfg;
    SanitizeSnapConfig(clean);

    const nlohmann::json j = {
        {"version", 1},
        {"master_enabled", clean.master_enabled},
        {"sync_sch_pcb", clean.sync_sch_pcb},
        {"full_text_box_pick", clean.full_text_box_pick},
        {"snap_radius_px", clean.snap_radius_px},
        {"pcb", ProfileToJson(clean.pcb)},
        {"sch", ProfileToJson(clean.sch)},
    };
    return j.dump();
}

bool DecodeSnapConfigJson(std::string_view aJsonText, SnapConfigState& aOutCfg)
{
    if (aJsonText.empty())
        return false;

    const nlohmann::json parsed = nlohmann::json::parse(aJsonText.begin(), aJsonText.end(), nullptr, false);
    if (!parsed.is_object())
        return false;

    SnapConfigState next = MakeDefaultSnapConfig();
    next.master_enabled     = parsed.value("master_enabled", next.master_enabled);
    next.sync_sch_pcb       = parsed.value("sync_sch_pcb", next.sync_sch_pcb);
    next.full_text_box_pick = parsed.value("full_text_box_pick", next.full_text_box_pick);
    next.snap_radius_px     = parsed.value("snap_radius_px", next.snap_radius_px);

    if (parsed.contains("pcb"))
        ProfileFromJson(parsed["pcb"], next.pcb);
    if (parsed.contains("sch"))
        ProfileFromJson(parsed["sch"], next.sch);

    SanitizeSnapConfig(next);
    aOutCfg = next;
    return true;
}

}  // namespace lixteen::contracts
