#pragma once

#include <lixteen/sch/sch_module_repeat_engine.h>

#include <set>
#include <string>
#include <vector>

class SCH_EDIT_FRAME;
class SCH_SHEET;

namespace lixteen::sch_ui
{

enum class RepeatModuleDialogAction
{
    Cancel = 0,
    Apply,
    EnterInternal,
    UnpackToFlat
};

struct ModuleFanoutTarget
{
    SCH_SHEET*                 outer_sheet = nullptr;
    std::string                module_name;
    std::string                port_base;
    int                        repeat_count = 1;
    int                        start_index = 1;
    lixteen::sch::ModuleNetSuffix net_suffix = lixteen::sch::ModuleNetSuffix::Underscore;
    std::set<std::string>      connected_nets;
    int                        missing_count = 0;
};

struct ExternalPinCandidate
{
    std::string pin_number;
    std::string pin_name;
    std::string side; // "left" | "right" | "top" | "bottom"
    bool        already_connected = false;
};

struct ModuleFanoutDialogResult
{
    bool        confirmed = false;
    int         target_index = 0;
    std::string side_filter = "auto"; // "auto" | "left" | "right" | "top" | "bottom"
    int         start_pin_index = 0;  // index in filtered free pins
    int         pin_step = 1;         // 1 or 2
    bool        reverse_order = false;
    bool        only_missing = true;
    bool        draw_bus_spine = false;
    double      stub_length_mm = 5.08;
};

RepeatModuleDialogAction ShowRepeatModuleDialog(
        SCH_EDIT_FRAME*                              aFrame,
        lixteen::sch::RepeatModuleSpec&              aSpec,
        bool                                         aIsEditExisting,
        const lixteen::sch::ModuleConnectivityAudit* aAudit );

ModuleFanoutDialogResult ShowModuleFanoutDialog(
        SCH_EDIT_FRAME*                          aFrame,
        const std::string&                       aTargetSymbolRef,
        const std::vector<ModuleFanoutTarget>&   aTargets,
        const std::vector<ExternalPinCandidate>& aPins );

} // namespace lixteen::sch_ui
