#pragma once

#include <bitmaps.h>
#include <kicommon.h>
#include <lixteen_theme_bridge.h>

#include <wx/bitmap.h>
#include <wx/bmpbndl.h>

class wxMenu;

/**
 * Lixteen Plan B+ ("Apple SF-Symbols Hierarchical Duotone — Sequoia Pro Studio")
 * unified vector icon engine for KiCad native menus, context menus, toolbars, and editors.
 */

/// Returns true if aBitmap has a bespoke Lixteen Plan B+ Duotone vector renderer.
KICOMMON_API bool LixteenHasVectorIcon( BITMAPS aBitmap );

/// Renders (or retrieves from thread-safe theme cache) a crisp HiDPI multi-resolution
/// wxBitmapBundle (16px, 24px, 32px) for aBitmap in the current active Lixteen theme.
/// Returns an empty bundle if aBitmap is not mapped (caller falls back to BITMAP_STORE).
KICOMMON_API wxBitmapBundle LixteenTryGetVectorIconBundle( BITMAPS aBitmap,
                                                           int     aTargetHeight = 16,
                                                           bool    aDisabled     = false );

/// Renders (or retrieves from cache) a single-size supersampled 32-bit ARGB wxBitmap.
KICOMMON_API wxBitmap LixteenTryGetVectorBitmap( BITMAPS aBitmap,
                                                 int     aHeightPx = 16,
                                                 bool    aDisabled = false );

/// Clears cached vector icons (rarely needed since cache is keyed by theme mode).
KICOMMON_API void LixteenClearVectorIconCache();

/// Refreshes all ACTION_MENU / submenu item icons recursively to match the active theme
/// without destroying or rebuilding native Win32 menu bars (implemented in common/tool/action_menu.cpp).
void LixteenRefreshActionMenuIcons( wxMenu* aMenu );
