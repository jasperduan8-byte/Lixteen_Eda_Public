#pragma once

#include <kicommon.h>

// Re-export cohesive common domain headers for full backward compatibility.
// Callers needing only a single domain may include the focused header directly.
#include <lixteen_brand_icon.h>
#include <lixteen_graphics_profile.h>
#include <lixteen_session_staging.h>
#include <lixteen_ui_fonts.h>

#include <wx/colour.h>
#include <wx/string.h>

#include <cstdint>
#include <string>

class wxMenu;
class wxWindow;

enum class LIXTEEN_THEME_MODE : int
{
    DARK    = 0,
    LIGHT   = 1,
    EYECARE = 2
};

struct KICOMMON_API LIXTEEN_UI_PALETTE
{
    LIXTEEN_THEME_MODE mode = LIXTEEN_THEME_MODE::DARK;
    bool               dark = true;

    wxColour chromeBg;
    wxColour subBarBg;
    wxColour surfaceBg;
    wxColour cardBg;
    wxColour inputBg;
    wxColour pillSlotBg;
    wxColour pillActiveBg;
    wxColour pillActiveBorder;
    wxColour btnCapsuleBg;
    wxColour btnCapsuleBorder;
    wxColour btnHoverBg;
    wxColour btnPressBg;

    wxColour textPrimary;
    wxColour textToolbarIdle;
    wxColour textSecondary;
    wxColour hairline;

    // Semantic multi-color reminder tokens
    wxColour accentBlue;
    wxColour accentBlueSoftBg;
    wxColour accentBlueSoftFg;

    wxColour accentTeal;
    wxColour accentTealSoftBg;
    wxColour accentTealSoftFg;

    wxColour accentAmber;
    wxColour accentAmberSoftBg;
    wxColour accentAmberSoftFg;

    wxColour accentGreen;
    wxColour accentGreenSoftBg;
    wxColour accentGreenSoftFg;

    wxColour accentRed;
    wxColour accentRedSoftBg;
    wxColour accentRedSoftFg;

    wxColour accentViolet;
    wxColour accentVioletSoftBg;
    wxColour accentVioletSoftFg;

    wxColour accentCopper;
    wxColour accentCopperSoftBg;
    wxColour accentCopperSoftFg;
};

KICOMMON_API void               LixteenSetActiveThemeMode( LIXTEEN_THEME_MODE aMode );
KICOMMON_API LIXTEEN_THEME_MODE LixteenGetActiveThemeMode();
KICOMMON_API LIXTEEN_THEME_MODE LixteenThemeModeFromKey( const std::string& aKey );
KICOMMON_API std::string        LixteenThemeModeKey( LIXTEEN_THEME_MODE aMode );
KICOMMON_API std::string        LixteenThemeDisplayName( LIXTEEN_THEME_MODE aMode );

KICOMMON_API const LIXTEEN_UI_PALETTE& LixteenGetUiPalette( LIXTEEN_THEME_MODE aMode );
KICOMMON_API const LIXTEEN_UI_PALETTE& LixteenGetActiveUiPalette();

KICOMMON_API void LixteenApplyWindowChromeTheme( wxWindow* aTopLevel );
KICOMMON_API void LixteenPrepareWindowForPopupMenu( wxWindow* aOwner );
KICOMMON_API void LixteenSyncMswControlSubtree( wxWindow* aRoot );
KICOMMON_API void LixteenApplyRecursiveDialogTheme( wxWindow* aDialogOrPage, bool aIsTopDialog = true );

KICOMMON_API void LixteenInstallGlobalThemeEventFilter();
KICOMMON_API void LixteenRemoveGlobalThemeEventFilter();

KICOMMON_API void LixteenRegisterFloatingOverlayDismisser( void* aOwnerTag, void ( *aFn )( void* ) );
KICOMMON_API void LixteenUnregisterFloatingOverlayDismisser( void* aOwnerTag );
KICOMMON_API void LixteenDismissAllFloatingOverlays();


KICOMMON_API bool LixteenHandleMswMenuBarPaint( void*          aHwnd,
                                                unsigned int   aMsg,
                                                std::uintptr_t aWParam,
                                                std::intptr_t  aLParam,
                                                std::intptr_t* aOutResult );

/// Controls the Sequoia red notification dot drawn on the top-level "帮助" menu bar item
/// of the main workbench frame when a new version or hotfix patch is available.
KICOMMON_API void LixteenSetPendingUpdateBadge( void* aMainFrameHwnd, bool aAvailable );
KICOMMON_API bool LixteenHasPendingUpdateBadge();
