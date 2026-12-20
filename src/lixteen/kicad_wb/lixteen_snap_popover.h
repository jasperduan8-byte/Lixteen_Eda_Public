#pragma once

#include <frame_type.h>
#include <wx/gdicmn.h>

class wxWindow;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

/// Shows the restrained single-accent Sequoia floating Object Snap popover
/// anchored directly above the bottom strip trigger pill (or next to a Settings button).
/// Clicking items applies and persists changes immediately without auto-closing;
/// pressing Esc or clicking outside dismisses the popover cleanly.
void ShowLixteenSnapPopover(FRAME_T                 aFrameType,
                            wxWindow*               aAnchor,
                            const wxPoint&          aAnchorClientPos,
                            LIXTEEN_WORKBENCH_HOST* aHost);

}  // namespace lixteen::wb
