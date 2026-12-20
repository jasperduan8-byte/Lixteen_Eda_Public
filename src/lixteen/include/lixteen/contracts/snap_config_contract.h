#pragma once

// Pure C++20 Object Snap & Text Picking Configuration Contract.
// Zero wxWidgets coupling so Standalone tests, kicommon runtime, Schematic, PCB,
// Measure tool, Bottom Strip Popover, and Settings Center share a single source of truth.

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace lixteen::contracts
{

enum class SnapPreset : int
{
    Custom   = 0,
    Smart    = 1,  // 常用
    Centers  = 2,  // 中心
    Route    = 3,  // 端点
    GridOnly = 4,  // 仅栅格
};

struct SnapEditorProfile
{
    bool hole_center = true;   // PCB: via / drill / mounting hole center
    bool pad_center  = true;   // PCB: pad center; SCH: pin connection endpoint
    bool comp_center = true;   // PCB: footprint origin/center; SCH: symbol origin/center
    bool text_char   = true;   // PCB: silkscreen/text anchor; SCH: field/text/label anchor
    bool seg_end     = true;   // PCB: track/arc/graphic endpoint; SCH: wire/bus/line endpoint
    bool seg_mid     = false;  // Segment midpoint
    bool arc_center  = false;  // Arc / circle center
    bool intersect   = true;   // Intersections / wire junctions
    bool grid_snap   = true;   // Background grid snapping

    bool operator==(const SnapEditorProfile& aRhs) const noexcept = default;
};

struct SnapConfigState
{
    static constexpr int kMinSnapRadiusPx     = 8;
    static constexpr int kMaxSnapRadiusPx     = 40;
    static constexpr int kDefaultSnapRadiusPx = 18;

    bool              master_enabled     = true;
    bool              sync_sch_pcb       = false;
    bool              full_text_box_pick = true;
    int               snap_radius_px     = kDefaultSnapRadiusPx;
    SnapEditorProfile pcb{};
    SnapEditorProfile sch{};

    bool operator==(const SnapConfigState& aRhs) const noexcept = default;
};

inline constexpr int TotalObjectSnapCount(bool aIsPcb) noexcept
{
    // PCB exposes 8 object-snap targets (2x4); Schematic exposes 6 object-snap targets (2x3).
    // Background grid_snap is controlled separately alongside the grid pill.
    return aIsPcb ? 8 : 6;
}

inline int CountEnabledObjectSnaps(const SnapEditorProfile& aProfile, bool aIsPcb) noexcept
{
    int count = 0;
    if (aIsPcb && aProfile.hole_center) ++count;
    if (aProfile.pad_center) ++count;
    if (aProfile.comp_center) ++count;
    if (aProfile.text_char) ++count;
    if (aProfile.seg_end) ++count;
    if (aProfile.seg_mid) ++count;
    if (aIsPcb && aProfile.arc_center) ++count;
    if (aProfile.intersect) ++count;
    return count;
}

inline bool HasAnyObjectSnapEnabled(const SnapEditorProfile& aProfile, bool aIsPcb) noexcept
{
    return CountEnabledObjectSnaps(aProfile, aIsPcb) > 0;
}

inline void ApplySnapPreset(SnapEditorProfile& aProfile, SnapPreset aPreset, bool aIsPcb) noexcept
{
    switch (aPreset)
    {
        case SnapPreset::Smart:
            aProfile.hole_center = true;
            aProfile.pad_center  = true;
            aProfile.comp_center = true;
            aProfile.text_char   = true;
            aProfile.seg_end     = true;
            aProfile.seg_mid     = false;
            aProfile.arc_center  = false;
            aProfile.intersect   = true;
            aProfile.grid_snap   = true;
            break;

        case SnapPreset::Centers:
            aProfile.hole_center = true;
            aProfile.pad_center  = true;
            aProfile.comp_center = true;
            aProfile.text_char   = false;
            aProfile.seg_end     = false;
            aProfile.seg_mid     = false;
            aProfile.arc_center  = aIsPcb;
            aProfile.intersect   = false;
            aProfile.grid_snap   = false;
            break;

        case SnapPreset::Route:
            aProfile.hole_center = true;
            aProfile.pad_center  = true;
            aProfile.comp_center = false;
            aProfile.text_char   = false;
            aProfile.seg_end     = true;
            aProfile.seg_mid     = true;
            aProfile.arc_center  = false;
            aProfile.intersect   = true;
            aProfile.grid_snap   = true;
            break;

        case SnapPreset::GridOnly:
            aProfile.hole_center = false;
            aProfile.pad_center  = false;
            aProfile.comp_center = false;
            aProfile.text_char   = false;
            aProfile.seg_end     = false;
            aProfile.seg_mid     = false;
            aProfile.arc_center  = false;
            aProfile.intersect   = false;
            aProfile.grid_snap   = true;
            break;

        case SnapPreset::Custom:
        default:
            break;
    }
}

inline SnapPreset DetectSnapPreset(const SnapEditorProfile& aProfile, bool aIsPcb) noexcept
{
    auto matches = [&](SnapPreset aPreset) -> bool
    {
        SnapEditorProfile ref = aProfile;
        ApplySnapPreset(ref, aPreset, aIsPcb);
        if (aIsPcb)
        {
            return aProfile.hole_center == ref.hole_center &&
                   aProfile.pad_center == ref.pad_center &&
                   aProfile.comp_center == ref.comp_center &&
                   aProfile.text_char == ref.text_char &&
                   aProfile.seg_end == ref.seg_end &&
                   aProfile.seg_mid == ref.seg_mid &&
                   aProfile.arc_center == ref.arc_center &&
                   aProfile.intersect == ref.intersect &&
                   aProfile.grid_snap == ref.grid_snap;
        }
        return aProfile.pad_center == ref.pad_center &&
               aProfile.comp_center == ref.comp_center &&
               aProfile.text_char == ref.text_char &&
               aProfile.seg_end == ref.seg_end &&
               aProfile.seg_mid == ref.seg_mid &&
               aProfile.intersect == ref.intersect &&
               aProfile.grid_snap == ref.grid_snap;
    };

    if (matches(SnapPreset::Smart)) return SnapPreset::Smart;
    if (matches(SnapPreset::Centers)) return SnapPreset::Centers;
    if (matches(SnapPreset::Route)) return SnapPreset::Route;
    if (matches(SnapPreset::GridOnly)) return SnapPreset::GridOnly;
    return SnapPreset::Custom;
}

inline void SyncSnapProfileCommonFields(const SnapEditorProfile& aSrc,
                                        SnapEditorProfile&       aDst) noexcept
{
    aDst.pad_center  = aSrc.pad_center;
    aDst.comp_center = aSrc.comp_center;
    aDst.text_char   = aSrc.text_char;
    aDst.seg_end     = aSrc.seg_end;
    aDst.seg_mid     = aSrc.seg_mid;
    aDst.intersect   = aSrc.intersect;
    aDst.grid_snap   = aSrc.grid_snap;
}

inline void SanitizeSnapConfig(SnapConfigState& aCfg) noexcept
{
    aCfg.snap_radius_px = std::clamp(aCfg.snap_radius_px,
                                     SnapConfigState::kMinSnapRadiusPx,
                                     SnapConfigState::kMaxSnapRadiusPx);
}

inline SnapConfigState MakeDefaultSnapConfig() noexcept
{
    SnapConfigState cfg;
    ApplySnapPreset(cfg.pcb, SnapPreset::Smart, true);
    ApplySnapPreset(cfg.sch, SnapPreset::Smart, false);
    SanitizeSnapConfig(cfg);
    return cfg;
}

// Lossless JSON encode/decode (implemented in src/lixteen/workbench/snap_config_contract.cpp)
std::string EncodeSnapConfigJson(const SnapConfigState& aCfg);
bool        DecodeSnapConfigJson(std::string_view aJsonText, SnapConfigState& aOutCfg);

}  // namespace lixteen::contracts
