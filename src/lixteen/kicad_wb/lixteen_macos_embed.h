#pragma once

#include <wx/gdicmn.h>

class wxTopLevelWindow;
class wxWindow;

namespace lixteen::wb
{

#ifdef __WXOSX__

/**
 * Strip window chrome (title bar, shadow, movable behavior) from a KiCad editor frame
 * so it can be hosted seamlessly as a borderless AppKit child window inside the workbench.
 */
void LixteenMacPrepareEmbeddedChildFrame(wxTopLevelWindow* aChildFrame);

/**
 * Synchronize an embedded KiCad editor NSWindow to the exact screen rectangle of aLocalRect
 * inside aHostContainer, attaching via [parentWindow addChildWindow:ordered:NSWindowAbove]
 * when visible, or detaching & hiding when invisible/minimized.
 *
 * Returns true if the child window frame or visibility changed.
 */
bool LixteenMacSyncEmbeddedChildFrame(wxWindow* aHostContainer,
                                      wxTopLevelWindow* aChildFrame,
                                      const wxRect& aLocalRect,
                                      bool aWantVisible);

/**
 * Detach an embedded KiCad editor NSWindow from its parent window and hide it.
 */
void LixteenMacDetachAndHideEmbeddedChildFrame(wxTopLevelWindow* aChildFrame);

/**
 * Make a floating tooltip popup window click-through and non-activating on macOS.
 */
void LixteenMacMakeTooltipNonActivatingClickThrough(wxWindow* aPopupWindow);

#endif  // __WXOSX__

}  // namespace lixteen::wb
