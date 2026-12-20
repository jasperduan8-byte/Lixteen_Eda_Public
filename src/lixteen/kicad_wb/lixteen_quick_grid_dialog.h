#pragma once

#include <frame_type.h>

class wxWindow;
class EDA_DRAW_FRAME;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

// Silky-smooth Sequoia quick grid properties dialog triggered by Shift+G or bottom Grid picker menu.
bool ShowLixteenQuickGridDialog(wxWindow* aParent,
                                EDA_DRAW_FRAME* aDrawFrame,
                                LIXTEEN_WORKBENCH_HOST* aHost = nullptr);

}  // namespace lixteen::wb
