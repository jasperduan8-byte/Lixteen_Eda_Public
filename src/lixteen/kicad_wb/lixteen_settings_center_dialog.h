#pragma once

#include <string>

class wxWindow;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

enum class SettingsCenterScope
{
    Common = 0,
    Schematic,
    Pcb
};

/// Shows the unified Apple Sequoia zero-flicker Settings Center covering
/// General (Common + Auto-Save + Language/Font + AI + Mouse + VCS/Plugins + Maintenance),
/// Schematic (Illustrated Wires/Drag + Hop-Over/Junction Dot + Grid + Theme + Fields),
/// and PCB (Illustrated Dynamic Copper/Via/Dead-Copper + Routing/Teardrops + Serpentine Meander
/// + Global Opacity + Grid/Origin + Colors + 3D).
bool ShowLixteenSettingsCenterDialog(wxWindow* aParent,
                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                     SettingsCenterScope aInitialScope = SettingsCenterScope::Common,
                                     const std::string& aInitialPage = {});

}  // namespace lixteen::wb
