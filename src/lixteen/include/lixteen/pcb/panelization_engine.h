#pragma once

#include "lixteen/pcb/copper_edit_ops.h"

#include <filesystem>
#include <string>
#include <vector>

namespace lixteen::pcb
{

enum class PanelBreakawayMode
{
    VCut = 0,
    MouseBites,
    Mixed
};

enum class PanelRailMode
{
    None = 0,
    TopBottom,
    LeftRight,
    AllFour
};

struct PanelizationSpec
{
    int                cols                    = 2;
    int                rows                    = 2;
    double             sub_board_w_mm          = 50.0;
    double             sub_board_h_mm          = 40.0;
    PanelBreakawayMode breakaway_mode          = PanelBreakawayMode::VCut;
    double             gap_mm                  = 2.0;  // Ignored (forced 0) when VCut
    bool               rotate_alternate_180    = false;
    PanelRailMode      rail_mode               = PanelRailMode::TopBottom;
    double             rail_width_mm           = 5.0;
    bool               add_tooling_holes       = true;
    double             tooling_hole_diam_mm    = 2.0;
    bool               add_fiducials           = true;
    double             fiducial_copper_mm      = 1.0;
    double             fiducial_mask_mm        = 2.0;
    double             mouse_bite_tab_width_mm = 4.0;
    double             mouse_bite_hole_diam_mm = 0.50;
    double             mouse_bite_hole_pitch_mm = 0.80;
    double             mouse_bite_recess_mm    = 0.15;
    double             vcut_copper_clearance_mm = 0.40;
};

struct PanelSubBoardInstance
{
    int    row          = 0;
    int    col          = 0;
    double origin_x_mm  = 0.0; // Top-left corner of sub-board inside panel frame
    double origin_y_mm  = 0.0;
    double rotation_deg = 0.0; // 0 or 180
};

struct PanelVCutLine
{
    Point2Mm a;
    Point2Mm b;
    bool     horizontal = true;
};

struct PanelMouseBiteTab
{
    double                center_x_mm = 0.0;
    double                center_y_mm = 0.0;
    double                width_mm    = 4.0;
    double                length_mm   = 2.0; // bridge span across gap
    bool                  horizontal_bridge = true; // true = connects left/right boards
    std::vector<Point2Mm> drill_holes;
};

struct PanelHoleMarker
{
    Point2Mm pos;
    double   diam_mm      = 2.0;
    double   mask_diam_mm = 0.0;
    bool     is_fiducial  = false;
};

struct PanelizationPlan
{
    double                             total_w_mm      = 0.0;
    double                             total_h_mm      = 0.0;
    double                             effective_gap_mm = 0.0;
    double                             rail_left_mm    = 0.0;
    double                             rail_right_mm   = 0.0;
    double                             rail_top_mm     = 0.0;
    double                             rail_bottom_mm  = 0.0;
    std::vector<PanelSubBoardInstance> instances;
    std::vector<PanelVCutLine>         vcut_lines;
    std::vector<PanelMouseBiteTab>     mouse_bite_tabs;
    std::vector<PanelHoleMarker>       tooling_holes;
    std::vector<PanelHoleMarker>       fiducials;
    std::vector<std::string>           warnings_zh;
};

LIXTEEN_PCB_OPS_API PanelizationPlan      BuildPanelizationPlan(const PanelizationSpec& aSpec);

LIXTEEN_PCB_OPS_API std::filesystem::path PanelConfigPathForBoard(const std::filesystem::path& aBoardPath);
LIXTEEN_PCB_OPS_API std::string           SerializePanelizationSpecJson(const PanelizationSpec& aSpec);
LIXTEEN_PCB_OPS_API bool                  ParsePanelizationSpecJson(const std::string& aJson, PanelizationSpec& aOutSpec);
LIXTEEN_PCB_OPS_API bool                  SavePanelizationSpec(const std::filesystem::path& aBoardPath, const PanelizationSpec& aSpec);
LIXTEEN_PCB_OPS_API bool                  LoadPanelizationSpec(const std::filesystem::path& aBoardPath, PanelizationSpec& aOutSpec);

}  // namespace lixteen::pcb
