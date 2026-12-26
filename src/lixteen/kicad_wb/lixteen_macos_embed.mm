#include "kicad_wb/lixteen_macos_embed.h"

#ifdef __WXOSX__

#import <Cocoa/Cocoa.h>

#include <wx/toplevel.h>
#include <wx/window.h>

#include <algorithm>
#include <cmath>

namespace lixteen::wb
{
namespace
{

NSWindow* GetNSWindow(wxTopLevelWindow* aWin)
{
    if (!aWin || aWin->IsBeingDeleted())
    {
        return nil;
    }
    return aWin->GetWXWindow();
}

}  // namespace

void LixteenMacPrepareEmbeddedChildFrame(wxTopLevelWindow* aChildFrame)
{
    NSWindow* childWin = GetNSWindow(aChildFrame);
    if (!childWin)
    {
        return;
    }

    if ([childWin styleMask] != NSWindowStyleMaskBorderless)
    {
        [childWin setStyleMask:NSWindowStyleMaskBorderless];
    }
    [childWin setHasShadow:NO];
    [childWin setMovable:NO];
    [childWin setMovableByWindowBackground:NO];
    [childWin setExcludedFromWindowsMenu:YES];
    [childWin setOpaque:YES];
    [childWin setContentMinSize:NSMakeSize(120.0, 60.0)];
    [childWin setCollectionBehavior:(NSWindowCollectionBehaviorMoveToActiveSpace |
                                     NSWindowCollectionBehaviorFullScreenAuxiliary)];
}

void LixteenMacDetachAndHideEmbeddedChildFrame(wxTopLevelWindow* aChildFrame)
{
    if (!aChildFrame || aChildFrame->IsBeingDeleted())
    {
        return;
    }

    NSWindow* childWin = GetNSWindow(aChildFrame);
    if (childWin)
    {
        NSWindow* curParent = [childWin parentWindow];
        if (curParent)
        {
            [curParent removeChildWindow:childWin];
        }
        NSView* contentView = [childWin contentView];
        if (contentView)
        {
            [contentView setHidden:YES];
        }
        NSView* wxView = (NSView*)aChildFrame->GetHandle();
        if (wxView && wxView != contentView)
        {
            [wxView setHidden:YES];
        }
        if ([childWin isVisible])
        {
            [childWin orderOut:nil];
        }
    }

    if (aChildFrame->IsShown())
    {
        aChildFrame->Show(false);
    }

    // EDA_BASE_FRAME::Show(false) skips wxFrame::Show(false) when embedded in the workbench,
    // so unconditionally ensure the backing NSWindow is detached and ordered out afterwards too.
    if (childWin)
    {
        NSWindow* curParent = [childWin parentWindow];
        if (curParent)
        {
            [curParent removeChildWindow:childWin];
        }
        if ([childWin isVisible])
        {
            [childWin orderOut:nil];
        }
    }
}

bool LixteenMacSyncEmbeddedChildFrame(wxWindow* aHostContainer,
                                      wxTopLevelWindow* aChildFrame,
                                      const wxRect& aLocalRect,
                                      bool aWantVisible)
{
    if (!aChildFrame || aChildFrame->IsBeingDeleted())
    {
        return false;
    }

    if (!aHostContainer || aHostContainer->IsBeingDeleted())
    {
        LixteenMacDetachAndHideEmbeddedChildFrame(aChildFrame);
        return false;
    }

    NSView*   hostView  = (NSView*)aHostContainer->GetHandle();
    NSWindow* parentWin = hostView ? [hostView window] : nil;
    NSWindow* childWin  = GetNSWindow(aChildFrame);
    if (!childWin)
    {
        return false;
    }

    const bool hostVisible = aWantVisible && parentWin != nil && ![parentWin isMiniaturized] &&
                             [parentWin isVisible] && aHostContainer->IsShownOnScreen() &&
                             aLocalRect.width > 10 && aLocalRect.height > 10;

    if (!hostVisible)
    {
        LixteenMacDetachAndHideEmbeddedChildFrame(aChildFrame);
        return false;
    }

    if ([childWin styleMask] != NSWindowStyleMaskBorderless)
    {
        LixteenMacPrepareEmbeddedChildFrame(aChildFrame);
    }

    NSRect viewRect;
    if ([hostView isFlipped])
    {
        viewRect = NSMakeRect(aLocalRect.x, aLocalRect.y, aLocalRect.width, aLocalRect.height);
    }
    else
    {
        const CGFloat h = [hostView bounds].size.height;
        viewRect = NSMakeRect(aLocalRect.x, h - (aLocalRect.y + aLocalRect.height),
                              aLocalRect.width, aLocalRect.height);
    }

    const NSRect winRect    = [hostView convertRect:viewRect toView:nil];
    NSRect       screenRect = [parentWin convertRectToScreen:winRect];
    screenRect.origin.x     = std::floor(screenRect.origin.x + 0.5);
    screenRect.origin.y     = std::floor(screenRect.origin.y + 0.5);
    screenRect.size.width   = std::max<CGFloat>(120.0, std::floor(screenRect.size.width + 0.5));
    screenRect.size.height  = std::max<CGFloat>(60.0, std::floor(screenRect.size.height + 0.5));

    const NSRect prevFrame = [childWin frame];
    const bool   frameChanged =
        (std::fabs(prevFrame.origin.x - screenRect.origin.x) > 0.5 ||
         std::fabs(prevFrame.origin.y - screenRect.origin.y) > 0.5 ||
         std::fabs(prevFrame.size.width - screenRect.size.width) > 0.5 ||
         std::fabs(prevFrame.size.height - screenRect.size.height) > 0.5);

    const bool wasShown           = aChildFrame->IsShown();
    const bool wasVisibleOnScreen = ([childWin isVisible] == YES);

    // wxNonOwnedWindow::Create() initializes its wxNSView contentView with setHidden:YES
    // (wxWidgetCocoaImpl ctor when !peer->IsShown()). Because EDA_BASE_FRAME::Show(true)
    // skips wxFrame::Show(true) when embedded in the workbench, wxWindowMac::Show(true) ->
    // GetPeer()->SetVisibility(true) never runs, leaving contentView hidden forever unless
    // we explicitly unhide it here before ordering childWin on screen.
    NSView*    contentView      = [childWin contentView];
    NSView*    wxView           = (NSView*)aChildFrame->GetHandle();
    const bool wasContentHidden = (contentView != nil && [contentView isHidden]) ||
                                  (wxView != nil && [wxView isHidden]);
    if (contentView && [contentView isHidden])
    {
        [contentView setHidden:NO];
    }
    if (wxView && wxView != contentView && [wxView isHidden])
    {
        [wxView setHidden:NO];
    }

    // Keep child window at the same window level as the workbench so modal dialogs & popups
    // always remain above the embedded editor canvas.
    if ([childWin level] != [parentWin level])
    {
        [childWin setLevel:[parentWin level]];
    }

    // Apply target screen geometry BEFORE revealing to avoid any visible flash at old bounds.
    if (frameChanged || !wasShown || !wasVisibleOnScreen || wasContentHidden)
    {
        [childWin setFrame:screenRect display:NO];
    }

    if (!wasShown)
    {
        aChildFrame->Show(true);
    }

    // EDA_BASE_FRAME::Show(true) intentionally skips wxFrame::Show(true) when embedded in the
    // workbench, so childWin stays ordered-out until we explicitly order it on screen here.
    NSWindow* curParent = [childWin parentWindow];
    if (curParent && curParent != parentWin)
    {
        [curParent removeChildWindow:childWin];
        curParent = nil;
    }
    if (![childWin isVisible])
    {
        [childWin orderWindow:NSWindowAbove relativeTo:[parentWin windowNumber]];
    }
    if (curParent != parentWin)
    {
        [parentWin addChildWindow:childWin ordered:NSWindowAbove];
    }
    else
    {
        [childWin orderWindow:NSWindowAbove relativeTo:[parentWin windowNumber]];
    }

    const NSRect postFrame = [childWin frame];
    const bool   postDiff  = (std::fabs(postFrame.origin.x - screenRect.origin.x) > 0.5 ||
                              std::fabs(postFrame.origin.y - screenRect.origin.y) > 0.5 ||
                              std::fabs(postFrame.size.width - screenRect.size.width) > 0.5 ||
                              std::fabs(postFrame.size.height - screenRect.size.height) > 0.5);
    if (postDiff || frameChanged || !wasShown || !wasVisibleOnScreen || wasContentHidden)
    {
        [childWin setFrame:screenRect display:YES];
        if (contentView)
        {
            [contentView setHidden:NO];
            [contentView setFrame:NSMakeRect(0.0, 0.0, screenRect.size.width, screenRect.size.height)];
            [contentView setNeedsDisplay:YES];
            for (NSView* sub in [contentView subviews])
            {
                [sub setNeedsDisplay:YES];
            }
        }
        [childWin displayIfNeeded];
        // Synchronously notify wxFrame / wxAuiManager of the new client size before caller runs
        // GetAuiManager().Update() and ResizeGal() so the canvas gets its real non-zero size immediately.
        wxSizeEvent szEvt(wxSize(static_cast<int>(screenRect.size.width),
                                 static_cast<int>(screenRect.size.height)),
                          aChildFrame->GetId());
        szEvt.SetEventObject(aChildFrame);
        aChildFrame->ProcessWindowEvent(szEvt);
        aChildFrame->Layout();
        aChildFrame->SendSizeEvent();
        return true;
    }

    return false;
}

void LixteenMacMakeTooltipNonActivatingClickThrough(wxWindow* aPopupWindow)
{
    if (!aPopupWindow || aPopupWindow->IsBeingDeleted())
    {
        return;
    }
    NSView*   v   = (NSView*)aPopupWindow->GetHandle();
    NSWindow* win = v ? [v window] : nil;
    if (!win)
    {
        return;
    }
    [win setIgnoresMouseEvents:YES];
    [win setHasShadow:YES];
    [win setLevel:NSPopUpMenuWindowLevel];
}

void LixteenMacConfigureClickThroughOverlayWindow(wxWindow* aPopupWindow,
                                                  bool aRoundedCorners,
                                                  unsigned char aAlpha)
{
    if (!aPopupWindow || aPopupWindow->IsBeingDeleted())
    {
        return;
    }
    NSView*   v   = (NSView*)aPopupWindow->GetHandle();
    NSWindow* win = v ? [v window] : nil;
    if (!win)
    {
        return;
    }
    [win setIgnoresMouseEvents:YES];
    [win setOpaque:NO];
    [win setBackgroundColor:[NSColor clearColor]];
    [win setAlphaValue:static_cast<CGFloat>(aAlpha) / 255.0];
    [win setHasShadow:(aAlpha >= 200)];
    [win setLevel:NSFloatingWindowLevel];
    if (aRoundedCorners)
    {
        NSView* cv = [win contentView];
        if (cv)
        {
            [cv setWantsLayer:YES];
            if ([cv layer])
            {
                [[cv layer] setCornerRadius:10.0];
                [[cv layer] setMasksToBounds:YES];
            }
        }
    }
}

void LixteenMacApplyRoundedPopupChrome(wxWindow* aPopupWindow, double aCornerRadius)
{
    if (!aPopupWindow || aPopupWindow->IsBeingDeleted())
    {
        return;
    }
    NSView*   v   = (NSView*)aPopupWindow->GetHandle();
    NSWindow* win = v ? [v window] : nil;
    if (!win)
    {
        return;
    }
    [win setOpaque:NO];
    [win setBackgroundColor:[NSColor clearColor]];
    [win setHasShadow:YES];
    NSView* cv = [win contentView];
    if (cv)
    {
        [cv setWantsLayer:YES];
        if ([cv layer])
        {
            [[cv layer] setCornerRadius:static_cast<CGFloat>(aCornerRadius)];
            [[cv layer] setMasksToBounds:YES];
        }
    }
}

bool LixteenMacDecodeImageBytesToRgba(const std::uint8_t*        aBytes,
                                      std::size_t                aSize,
                                      int&                       aOutWidth,
                                      int&                       aOutHeight,
                                      std::vector<std::uint8_t>& aOutRgba)
{
    aOutWidth  = 0;
    aOutHeight = 0;
    aOutRgba.clear();
    if (!aBytes || aSize == 0)
    {
        return false;
    }

    @autoreleasepool
    {
        NSData* data = [NSData dataWithBytesNoCopy:const_cast<std::uint8_t*>(aBytes)
                                            length:aSize
                                      freeWhenDone:NO];
        if (!data)
        {
            return false;
        }
        NSImage* image = [[NSImage alloc] initWithData:data];
        if (!image)
        {
            return false;
        }
        CGImageRef cgImg = [image CGImageForProposedRect:nil context:nil hints:nil];
        if (!cgImg)
        {
            [image release];
            return false;
        }

        const size_t w = CGImageGetWidth(cgImg);
        const size_t h = CGImageGetHeight(cgImg);
        if (w == 0 || h == 0 || w > 4096 || h > 4096)
        {
            [image release];
            return false;
        }

        std::vector<std::uint8_t> rgba(w * h * 4, 0);
        CGColorSpaceRef           cs = CGColorSpaceCreateDeviceRGB();
        if (!cs)
        {
            [image release];
            return false;
        }
        CGContextRef ctx = CGBitmapContextCreate(
            rgba.data(),
            w,
            h,
            8,
            w * 4,
            cs,
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(cs);
        if (!ctx)
        {
            [image release];
            return false;
        }

        CGContextDrawImage(ctx, CGRectMake(0, 0, static_cast<CGFloat>(w), static_cast<CGFloat>(h)), cgImg);
        CGContextRelease(ctx);
        [image release];

        // Unpremultiply RGB channels so wxImage receives straight RGBA pixels
        const size_t pxCount = w * h;
        for (size_t i = 0; i < pxCount; ++i)
        {
            const unsigned int a = rgba[i * 4 + 3];
            if (a > 0 && a < 255)
            {
                rgba[i * 4 + 0] = static_cast<std::uint8_t>(std::min(255u, (rgba[i * 4 + 0] * 255u + a / 2u) / a));
                rgba[i * 4 + 1] = static_cast<std::uint8_t>(std::min(255u, (rgba[i * 4 + 1] * 255u + a / 2u) / a));
                rgba[i * 4 + 2] = static_cast<std::uint8_t>(std::min(255u, (rgba[i * 4 + 2] * 255u + a / 2u) / a));
            }
        }

        aOutWidth  = static_cast<int>(w);
        aOutHeight = static_cast<int>(h);
        aOutRgba   = std::move(rgba);
        return true;
    }
}

bool LixteenMacShouldDismissPopoverOnDeactivate(wxWindow* aPopoverWindow, wxWindow* aOwnerFrame)
{
    if (!aPopoverWindow || aPopoverWindow->IsBeingDeleted())
    {
        return false;
    }
    // Switching to another macOS app (e.g. browser/email for 2FA code) must keep popover open.
    if (![NSApp isActive])
    {
        return false;
    }
    NSWindow* keyWin = [NSApp keyWindow];
    if (!keyWin)
    {
        return false;
    }
    NSView*   popView  = (NSView*)aPopoverWindow->GetHandle();
    NSWindow* popWin   = popView ? [popView window] : nil;
    NSView*   ownView  = (aOwnerFrame && !aOwnerFrame->IsBeingDeleted()) ? (NSView*)aOwnerFrame->GetHandle() : nil;
    NSWindow* ownerWin = ownView ? [ownView window] : nil;
    if (keyWin == popWin || keyWin == ownerWin)
    {
        return false;
    }
    // Also don't dismiss if a child sheet/window of the popover itself is key (e.g. file open dialog)
    if (popWin && [keyWin sheetParent] == popWin)
    {
        return false;
    }
    return true;
}

bool LixteenMacIsWindowForegroundAndExposed(wxWindow* aWindow, const wxPoint& aScreenPt)
{
    if (!aWindow || aWindow->IsBeingDeleted())
    {
        return false;
    }
    if (![NSApp isActive])
    {
        return false;
    }

    NSView*   view = (NSView*)aWindow->GetHandle();
    NSWindow* win  = view ? [view window] : nil;
    if (!win || ![win isVisible] || [win isMiniaturized])
    {
        return false;
    }

    // Allow either the owning workbench window or one of its attached embedded editor child windows
    // to be key/main, while hiding tooltips when a modal dialog, 3D Viewer, or another window is key.
    NSWindow* keyWin  = [NSApp keyWindow];
    NSWindow* mainWin = [NSApp mainWindow];
    auto belongsToSameWorkbench = [&](NSWindow* candidate) -> bool
    {
        if (!candidate)
        {
            return false;
        }
        if (candidate == win || [candidate parentWindow] == win || [win parentWindow] == candidate)
        {
            return true;
        }
        NSWindow* winParent = [win parentWindow];
        if (winParent && [candidate parentWindow] == winParent)
        {
            return true;
        }
        return false;
    };

    if (keyWin && !belongsToSameWorkbench(keyWin))
    {
        return false;
    }
    if (!keyWin && mainWin && !belongsToSameWorkbench(mainWin))
    {
        return false;
    }

    // Verify no floating pane, menu, 3D Viewer, or dialog occludes the bar at aScreenPt.
    // wxGetMousePosition() uses top-left origin of the primary display; AppKit uses bottom-left.
    NSArray<NSScreen*>* screens = [NSScreen screens];
    if (!screens || [screens count] == 0)
    {
        return true;
    }
    const CGFloat primaryHeight = [[screens objectAtIndex:0] frame].size.height;
    const NSPoint cocoaPt       = NSMakePoint(static_cast<CGFloat>(aScreenPt.x),
                                              primaryHeight - static_cast<CGFloat>(aScreenPt.y));

    const NSInteger topWinNum = [NSWindow windowNumberAtPoint:cocoaPt belowWindowWithWindowNumber:0];
    if (topWinNum == 0)
    {
        return false;
    }
    return topWinNum == [win windowNumber];
}

}  // namespace lixteen::wb

#endif  // __WXOSX__
