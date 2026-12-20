#include "lixteen/pcb/panelization_engine.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>

namespace lixteen::pcb
{

PanelizationPlan BuildPanelizationPlan(const PanelizationSpec& aSpec)
{
    PanelizationPlan plan;

    const int    nx  = std::clamp(aSpec.cols, 1, 20);
    const int    ny  = std::clamp(aSpec.rows, 1, 20);
    const double bw  = std::max(5.0, aSpec.sub_board_w_mm);
    const double bh  = std::max(5.0, aSpec.sub_board_h_mm);
    const double gap = (aSpec.breakaway_mode == PanelBreakawayMode::VCut)
                           ? 0.0
                           : std::clamp(aSpec.gap_mm, 1.2, 10.0);
    const double rw  = std::clamp(aSpec.rail_width_mm, 3.0, 20.0);

    plan.effective_gap_mm = gap;
    if (aSpec.rail_mode == PanelRailMode::TopBottom || aSpec.rail_mode == PanelRailMode::AllFour)
    {
        plan.rail_top_mm    = rw;
        plan.rail_bottom_mm = rw;
    }
    if (aSpec.rail_mode == PanelRailMode::LeftRight || aSpec.rail_mode == PanelRailMode::AllFour)
    {
        plan.rail_left_mm  = rw;
        plan.rail_right_mm = rw;
    }

    plan.total_w_mm = plan.rail_left_mm + nx * bw + (nx - 1) * gap + plan.rail_right_mm;
    plan.total_h_mm = plan.rail_top_mm + ny * bh + (ny - 1) * gap + plan.rail_bottom_mm;

    // 1. Sub-board array instances
    for (int r = 0; r < ny; ++r)
    {
        for (int c = 0; c < nx; ++c)
        {
            PanelSubBoardInstance inst;
            inst.row          = r;
            inst.col          = c;
            inst.origin_x_mm  = plan.rail_left_mm + c * (bw + gap);
            inst.origin_y_mm  = plan.rail_top_mm + r * (bh + gap);
            inst.rotation_deg = (aSpec.rotate_alternate_180 && ((r + c) % 2 == 1)) ? 180.0 : 0.0;
            plan.instances.push_back(inst);
        }
    }

    // 2. V-Cut score lines (span full panel width/height)
    const bool useVCutX = (aSpec.breakaway_mode == PanelBreakawayMode::VCut);
    const bool useVCutY = (aSpec.breakaway_mode == PanelBreakawayMode::VCut ||
                           aSpec.breakaway_mode == PanelBreakawayMode::Mixed);

    if (useVCutX)
    {
        for (int c = 1; c < nx; ++c)
        {
            const double x = plan.rail_left_mm + c * bw;
            plan.vcut_lines.push_back({{x, 0.0}, {x, plan.total_h_mm}, false});
        }
        if (plan.rail_left_mm > 0.0)
            plan.vcut_lines.push_back({{plan.rail_left_mm, 0.0}, {plan.rail_left_mm, plan.total_h_mm}, false});
        if (plan.rail_right_mm > 0.0)
            plan.vcut_lines.push_back({{plan.total_w_mm - plan.rail_right_mm, 0.0},
                                       {plan.total_w_mm - plan.rail_right_mm, plan.total_h_mm}, false});
    }
    if (useVCutY)
    {
        for (int r = 1; r < ny; ++r)
        {
            const double y = plan.rail_top_mm + r * (bh + (useVCutX ? 0.0 : gap));
            plan.vcut_lines.push_back({{0.0, y}, {plan.total_w_mm, y}, true});
        }
        if (plan.rail_top_mm > 0.0)
            plan.vcut_lines.push_back({{0.0, plan.rail_top_mm}, {plan.total_w_mm, plan.rail_top_mm}, true});
        if (plan.rail_bottom_mm > 0.0)
            plan.vcut_lines.push_back({{0.0, plan.total_h_mm - plan.rail_bottom_mm},
                                       {plan.total_w_mm, plan.total_h_mm - plan.rail_bottom_mm}, true});
    }

    // 3. Mouse Bite bridge tabs + recessed NPTH stamp-hole rows
    if (aSpec.breakaway_mode == PanelBreakawayMode::MouseBites ||
        aSpec.breakaway_mode == PanelBreakawayMode::Mixed)
    {
        const double tabW   = std::clamp(aSpec.mouse_bite_tab_width_mm, 2.0, std::min(bw, bh) * 0.5);
        const double pitch  = std::max(0.55, aSpec.mouse_bite_hole_pitch_mm);
        const double recess = std::clamp(aSpec.mouse_bite_recess_mm, 0.0, 0.5);
        const int    nHoles = std::max(3, static_cast<int>(std::floor(tabW / pitch)));

        auto makeTab = [&](double cx, double cy, bool horizBridge)
        {
            PanelMouseBiteTab tab;
            tab.center_x_mm       = cx;
            tab.center_y_mm       = cy;
            tab.width_mm          = tabW;
            tab.length_mm         = gap;
            tab.horizontal_bridge = horizBridge;

            const double span = (nHoles - 1) * pitch;
            for (int k = 0; k < nHoles; ++k)
            {
                const double off = -0.5 * span + k * pitch;
                if (horizBridge)
                {
                    tab.drill_holes.push_back({cx - 0.5 * gap - recess, cy + off});
                    tab.drill_holes.push_back({cx + 0.5 * gap + recess, cy + off});
                }
                else
                {
                    tab.drill_holes.push_back({cx + off, cy - 0.5 * gap - recess});
                    tab.drill_holes.push_back({cx + off, cy + 0.5 * gap + recess});
                }
            }
            plan.mouse_bite_tabs.push_back(std::move(tab));
        };

        // Horizontal bridges between adjacent columns
        for (int r = 0; r < ny; ++r)
        {
            const double y0 = plan.rail_top_mm + r * (bh + gap);
            const double cy = y0 + 0.5 * bh;
            for (int c = 0; c + 1 < nx; ++c)
            {
                const double cx = plan.rail_left_mm + (c + 1) * bw + c * gap + 0.5 * gap;
                makeTab(cx, cy, true);
            }
        }
        // Vertical bridges between adjacent rows (when pure MouseBites)
        if (aSpec.breakaway_mode == PanelBreakawayMode::MouseBites)
        {
            for (int c = 0; c < nx; ++c)
            {
                const double x0 = plan.rail_left_mm + c * (bw + gap);
                const double cx = x0 + 0.5 * bw;
                for (int r = 0; r + 1 < ny; ++r)
                {
                    const double cy = plan.rail_top_mm + (r + 1) * bh + r * gap + 0.5 * gap;
                    makeTab(cx, cy, false);
                }
            }
        }
    }

    // 4. Tooling holes (4x Ø2.0 mm NPTH) & 3x Asymmetric Global Fiducials on rails
    const bool hasTB = (plan.rail_top_mm >= 3.0 && plan.rail_bottom_mm >= 3.0);
    const bool hasLR = (plan.rail_left_mm >= 3.0 && plan.rail_right_mm >= 3.0);
    if (aSpec.add_tooling_holes && (hasTB || hasLR))
    {
        const double d    = std::clamp(aSpec.tooling_hole_diam_mm, 1.5, 4.0);
        const double mX   = hasLR ? (0.5 * plan.rail_left_mm) : std::min(5.0, plan.total_w_mm * 0.12);
        const double mY   = hasTB ? (0.5 * plan.rail_top_mm)  : std::min(5.0, plan.total_h_mm * 0.12);
        const Point2Mm pts[4] = {
            {mX, mY},
            {plan.total_w_mm - mX, mY},
            {mX, plan.total_h_mm - mY},
            {plan.total_w_mm - mX, plan.total_h_mm - mY},
        };
        for (const auto& p : pts)
            plan.tooling_holes.push_back({p, d, 0.0, false});
    }

    if (aSpec.add_fiducials && (hasTB || hasLR))
    {
        const double cuD = std::clamp(aSpec.fiducial_copper_mm, 0.8, 2.0);
        const double mkD = std::max(cuD + 0.8, aSpec.fiducial_mask_mm);
        if (hasTB)
        {
            const double yTop = 0.5 * plan.rail_top_mm;
            const double yBot = plan.total_h_mm - 0.5 * plan.rail_bottom_mm;
            const double xOff = std::min(12.0, plan.total_w_mm * 0.22);
            // 3 asymmetric fiducials prevent 180-deg SMT loading mistake
            plan.fiducials.push_back({{xOff, yTop}, cuD, mkD, true});
            plan.fiducials.push_back({{plan.total_w_mm - xOff, yTop}, cuD, mkD, true});
            plan.fiducials.push_back({{xOff + 4.5, yBot}, cuD, mkD, true});
        }
        else if (hasLR)
        {
            const double xL   = 0.5 * plan.rail_left_mm;
            const double xR   = plan.total_w_mm - 0.5 * plan.rail_right_mm;
            const double yOff = std::min(12.0, plan.total_h_mm * 0.22);
            plan.fiducials.push_back({{xL, yOff}, cuD, mkD, true});
            plan.fiducials.push_back({{xR, yOff}, cuD, mkD, true});
            plan.fiducials.push_back({{xL, plan.total_h_mm - yOff - 4.5}, cuD, mkD, true});
        }
    }

    if ((aSpec.add_tooling_holes || aSpec.add_fiducials) && !hasTB && !hasLR)
        plan.warnings_zh.push_back("未启用工艺边，定位孔与全局 Mark 点未自动生成。");
    if (plan.total_w_mm > 300.0 || plan.total_h_mm > 300.0)
        plan.warnings_zh.push_back("拼板总尺寸超过 300 mm，请核对 SMT 贴片机轨道夹持上限。");

    return plan;
}

std::filesystem::path PanelConfigPathForBoard(const std::filesystem::path& aBoardPath)
{
    if (aBoardPath.empty())
        return {};
    std::filesystem::path p = aBoardPath;
    p.replace_extension(".lixteen_panel.json");
    return p;
}

std::string SerializePanelizationSpecJson(const PanelizationSpec& aSpec)
{
    const nlohmann::json j = {
        {"version", 1},
        {"cols", aSpec.cols},
        {"rows", aSpec.rows},
        {"sub_board_w_mm", aSpec.sub_board_w_mm},
        {"sub_board_h_mm", aSpec.sub_board_h_mm},
        {"breakaway_mode", static_cast<int>(aSpec.breakaway_mode)},
        {"gap_mm", aSpec.gap_mm},
        {"rotate_alternate_180", aSpec.rotate_alternate_180},
        {"rail_mode", static_cast<int>(aSpec.rail_mode)},
        {"rail_width_mm", aSpec.rail_width_mm},
        {"add_tooling_holes", aSpec.add_tooling_holes},
        {"tooling_hole_diam_mm", aSpec.tooling_hole_diam_mm},
        {"add_fiducials", aSpec.add_fiducials},
        {"fiducial_copper_mm", aSpec.fiducial_copper_mm},
        {"fiducial_mask_mm", aSpec.fiducial_mask_mm},
        {"mouse_bite_tab_width_mm", aSpec.mouse_bite_tab_width_mm},
        {"mouse_bite_hole_diam_mm", aSpec.mouse_bite_hole_diam_mm},
        {"mouse_bite_hole_pitch_mm", aSpec.mouse_bite_hole_pitch_mm},
        {"mouse_bite_recess_mm", aSpec.mouse_bite_recess_mm},
        {"vcut_copper_clearance_mm", aSpec.vcut_copper_clearance_mm},
    };
    return j.dump(2) + "\n";
}

bool ParsePanelizationSpecJson(const std::string& aJson, PanelizationSpec& aOutSpec)
{
    const nlohmann::json j = nlohmann::json::parse(aJson, nullptr, false);
    if (j.is_discarded() || !j.is_object())
        return false;
    PanelizationSpec s;
    s.cols                     = j.value("cols", 2);
    s.rows                     = j.value("rows", 2);
    s.sub_board_w_mm           = j.value("sub_board_w_mm", 50.0);
    s.sub_board_h_mm           = j.value("sub_board_h_mm", 40.0);
    s.breakaway_mode           = static_cast<PanelBreakawayMode>(std::clamp(j.value("breakaway_mode", 0), 0, 2));
    s.gap_mm                   = j.value("gap_mm", 2.0);
    s.rotate_alternate_180     = j.value("rotate_alternate_180", false);
    s.rail_mode                = static_cast<PanelRailMode>(std::clamp(j.value("rail_mode", 1), 0, 3));
    s.rail_width_mm            = j.value("rail_width_mm", 5.0);
    s.add_tooling_holes        = j.value("add_tooling_holes", true);
    s.tooling_hole_diam_mm     = j.value("tooling_hole_diam_mm", 2.0);
    s.add_fiducials            = j.value("add_fiducials", true);
    s.fiducial_copper_mm       = j.value("fiducial_copper_mm", 1.0);
    s.fiducial_mask_mm         = j.value("fiducial_mask_mm", 2.0);
    s.mouse_bite_tab_width_mm  = j.value("mouse_bite_tab_width_mm", 4.0);
    s.mouse_bite_hole_diam_mm  = j.value("mouse_bite_hole_diam_mm", 0.50);
    s.mouse_bite_hole_pitch_mm = j.value("mouse_bite_hole_pitch_mm", 0.80);
    s.mouse_bite_recess_mm     = j.value("mouse_bite_recess_mm", 0.15);
    s.vcut_copper_clearance_mm = j.value("vcut_copper_clearance_mm", 0.40);
    aOutSpec                   = s;
    return true;
}

bool SavePanelizationSpec(const std::filesystem::path& aBoardPath, const PanelizationSpec& aSpec)
{
    const auto p = PanelConfigPathForBoard(aBoardPath);
    if (p.empty())
        return false;
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs << SerializePanelizationSpecJson(aSpec);
    return ofs.good();
}

bool LoadPanelizationSpec(const std::filesystem::path& aBoardPath, PanelizationSpec& aOutSpec)
{
    const auto p = PanelConfigPathForBoard(aBoardPath);
    std::error_code ec;
    if (p.empty() || !std::filesystem::exists(p, ec))
        return false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open())
        return false;
    std::string text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return ParsePanelizationSpecJson(text, aOutSpec);
}

}  // namespace lixteen::pcb
