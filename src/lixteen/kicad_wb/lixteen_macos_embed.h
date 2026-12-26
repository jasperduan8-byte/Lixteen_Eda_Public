#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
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

/**
 * Configure a dock drag overlay popup window on macOS with click-through mouse handling,
 * alpha translucency, floating window level, and optional rounded corners.
 */
void LixteenMacConfigureClickThroughOverlayWindow(wxWindow* aPopupWindow,
                                                  bool aRoundedCorners,
                                                  unsigned char aAlpha);

/**
 * Apply native macOS rounded corners and subtle window shadow to a custom borderless popup card.
 */
void LixteenMacApplyRoundedPopupChrome(wxWindow* aPopupWindow, double aCornerRadius = 10.0);

/**
 * Decode PNG/JPEG/WebP/HEIC/GIF/BMP bytes to unpremultiplied 8-bit RGBA via macOS ImageIO.
 */
bool LixteenMacDecodeImageBytesToRgba(const std::uint8_t*        aBytes,
                                      std::size_t                aSize,
                                      int&                       aOutWidth,
                                      int&                       aOutHeight,
                                      std::vector<std::uint8_t>& aOutRgba);

/**
 * Returns true when a popover lost focus to another window in this same process (excluding
 * the popover itself and its owner frame), and false when the user switched to an external app.
 */
bool LixteenMacShouldDismissPopoverOnDeactivate(wxWindow* aPopoverWindow, wxWindow* aOwnerFrame);

/**
 * Returns true when this app is active, the top-level window owning aWindow is key/main (or a child
 * of the key window), and no other window in our app sits in front of aWindow at aScreenPt.
 */
bool LixteenMacIsWindowForegroundAndExposed(wxWindow* aWindow, const wxPoint& aScreenPt);

#endif  // __WXOSX__

}  // namespace lixteen::wb
