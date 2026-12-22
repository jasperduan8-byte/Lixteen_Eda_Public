#include <lixteen_theme_bridge.h>
#include "lixteen_msw_control_skins.h"

#include <wx/app.h>
#include <wx/bitmap.h>
#include <wx/bmpcbox.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choice.h>
#include <wx/collpane.h>
#include <wx/combobox.h>
#include <wx/dataview.h>
#include <wx/dcmemory.h>
#include <wx/dialog.h>
#include <wx/eventfilter.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/image.h>
#include <wx/listbox.h>
#include <wx/listctrl.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/propgrid/propgrid.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/stc/stc.h>
#include <wx/textctrl.h>
#include <wx/thread.h>
#include <wx/toplevel.h>
#include <wx/treebase.h>
#include <wx/treebook.h>
#include <wx/treectrl.h>
#include <wx/weakref.h>
#include <wx/window.h>
#include <wx/wupdlock.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <wx/msw/private.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <richedit.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment( lib, "comctl32.lib" )
#pragma comment( lib, "dwmapi.lib" )
#pragma comment( lib, "uxtheme.lib" )
#endif
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <kiplatform/environment.h>

namespace
{

std::atomic<int>             g_activeThemeMode{ static_cast<int>( LIXTEEN_THEME_MODE::LIGHT ) };
std::atomic<bool>            g_updateBadgeAvailable{ false };
std::atomic<void*>           g_updateBadgeMainHwnd{ nullptr };
bool                         g_eventFilterInstalled = false;
#ifdef __WXMSW__
HHOOK                        g_menuCallWndHook      = nullptr;
HHOOK                        g_menuCbtHook          = nullptr;
#endif

LIXTEEN_UI_PALETTE BuildDarkPalette()
{
    LIXTEEN_UI_PALETTE p;
    p.mode = LIXTEEN_THEME_MODE::DARK;
    p.dark = true;

    // Authentic macOS Sequoia Dark Mode neutral graphite surface hierarchy
    // (all primary container surfaces strictly satisfy R<=40, G<=45, B<=55)
    p.chromeBg         = wxColour( 34, 34, 36 );
    p.subBarBg         = wxColour( 30, 30, 32 );
    p.surfaceBg        = wxColour( 26, 26, 28 );
    p.cardBg           = wxColour( 40, 40, 42 );
    p.inputBg          = wxColour( 28, 28, 30 );
    p.pillSlotBg       = wxColour( 46, 46, 49 );
    p.pillActiveBg     = wxColour( 68, 68, 72 );
    p.pillActiveBorder = wxColour( 86, 86, 92 );
    p.btnCapsuleBg     = wxColour( 46, 46, 50 );
    p.btnCapsuleBorder = wxColour( 66, 66, 72 );
    p.btnHoverBg       = wxColour( 54, 54, 58 );
    p.btnPressBg       = wxColour( 64, 64, 70 );

    p.textPrimary     = wxColour( 250, 251, 254 );
    p.textToolbarIdle = wxColour( 236, 238, 244 );
    p.textSecondary   = wxColour( 190, 194, 202 );
    p.hairline        = wxColour( 52, 52, 56 );

    p.accentBlue       = wxColour( 10, 132, 255 );
    p.accentBlueSoftBg = wxColour( 22, 46, 78 );
    p.accentBlueSoftFg = wxColour( 140, 200, 255 );

    // Restrained macOS Sequoia semantic tokens
    p.accentTeal       = wxColour( 100, 210, 255 );
    p.accentTealSoftBg = wxColour( 26, 46, 58 );
    p.accentTealSoftFg = wxColour( 168, 232, 255 );

    p.accentAmber       = wxColour( 255, 159, 10 );
    p.accentAmberSoftBg = wxColour( 62, 44, 18 );
    p.accentAmberSoftFg = wxColour( 255, 220, 134 );

    p.accentGreen       = wxColour( 48, 209, 88 );
    p.accentGreenSoftBg = wxColour( 22, 52, 34 );
    p.accentGreenSoftFg = wxColour( 130, 240, 162 );

    p.accentRed       = wxColour( 255, 69, 58 );
    p.accentRedSoftBg = wxColour( 66, 26, 28 );
    p.accentRedSoftFg = wxColour( 255, 174, 168 );

    p.accentViolet       = wxColour( 158, 162, 182 );
    p.accentVioletSoftBg = wxColour( 42, 43, 50 );
    p.accentVioletSoftFg = wxColour( 222, 226, 240 );

    p.accentCopper       = wxColour( 164, 164, 174 );
    p.accentCopperSoftBg = wxColour( 44, 44, 48 );
    p.accentCopperSoftFg = wxColour( 226, 226, 234 );
    return p;
}

LIXTEEN_UI_PALETTE BuildLightPalette()
{
    LIXTEEN_UI_PALETTE p;
    p.mode = LIXTEEN_THEME_MODE::LIGHT;
    p.dark = false;

    // Authentic macOS Sequoia Light Mode layered depth:
    // #F2F2F7 cool-neutral sidebar & toolbar chrome vs pure #FFFFFF elevated cards & canvas
    p.chromeBg         = wxColour( 242, 242, 247 );
    p.subBarBg         = wxColour( 249, 249, 251 );
    p.surfaceBg        = wxColour( 255, 255, 255 );
    p.cardBg           = wxColour( 255, 255, 255 );
    p.inputBg          = wxColour( 255, 255, 255 );
    p.pillSlotBg       = wxColour( 229, 229, 234 );
    p.pillActiveBg     = wxColour( 255, 255, 255 );
    p.pillActiveBorder = wxColour( 214, 214, 220 );
    p.btnCapsuleBg     = wxColour( 255, 255, 255 );
    p.btnCapsuleBorder = wxColour( 212, 212, 218 );
    p.btnHoverBg       = wxColour( 232, 232, 238 );
    p.btnPressBg       = wxColour( 220, 220, 228 );

    p.textPrimary     = wxColour( 12, 14, 18 );
    p.textToolbarIdle = wxColour( 24, 26, 32 );
    p.textSecondary   = wxColour( 66, 70, 78 );
    p.hairline        = wxColour( 222, 222, 228 );

    p.accentBlue       = wxColour( 0, 122, 255 );
    p.accentBlueSoftBg = wxColour( 229, 241, 255 );
    p.accentBlueSoftFg = wxColour( 0, 76, 176 );

    p.accentTeal       = wxColour( 48, 126, 152 );
    p.accentTealSoftBg = wxColour( 232, 243, 248 );
    p.accentTealSoftFg = wxColour( 14, 76, 100 );

    p.accentAmber       = wxColour( 214, 126, 8 );
    p.accentAmberSoftBg = wxColour( 255, 244, 216 );
    p.accentAmberSoftFg = wxColour( 136, 68, 0 );

    p.accentGreen       = wxColour( 40, 167, 78 );
    p.accentGreenSoftBg = wxColour( 228, 246, 234 );
    p.accentGreenSoftFg = wxColour( 12, 94, 40 );

    p.accentRed       = wxColour( 255, 59, 48 );
    p.accentRedSoftBg = wxColour( 255, 234, 233 );
    p.accentRedSoftFg = wxColour( 180, 20, 16 );

    p.accentViolet       = wxColour( 92, 96, 118 );
    p.accentVioletSoftBg = wxColour( 236, 237, 244 );
    p.accentVioletSoftFg = wxColour( 42, 46, 68 );

    p.accentCopper       = wxColour( 98, 100, 110 );
    p.accentCopperSoftBg = wxColour( 238, 238, 242 );
    p.accentCopperSoftFg = wxColour( 46, 48, 60 );
    return p;
}

LIXTEEN_UI_PALETTE BuildEyeCarePalette()
{
    LIXTEEN_UI_PALETTE p;
    p.mode = LIXTEEN_THEME_MODE::EYECARE;
    p.dark = false;

    // Apple-calibrated low-saturation warm sage-mist palette
    // (strictly satisfies 225<=R<=248, 232<=G<=252, 225<=B<=248, G>=R and G>=B on surfaces)
    p.chromeBg         = wxColour( 227, 234, 229 );
    p.subBarBg         = wxColour( 234, 240, 236 );
    p.surfaceBg        = wxColour( 240, 245, 241 );
    p.cardBg           = wxColour( 245, 249, 246 );
    p.inputBg          = wxColour( 246, 250, 247 );
    p.pillSlotBg       = wxColour( 212, 221, 215 );
    p.pillActiveBg     = wxColour( 246, 250, 247 );
    p.pillActiveBorder = wxColour( 188, 200, 192 );
    p.btnCapsuleBg     = wxColour( 243, 247, 244 );
    p.btnCapsuleBorder = wxColour( 192, 204, 196 );
    p.btnHoverBg       = wxColour( 218, 227, 221 );
    p.btnPressBg       = wxColour( 206, 217, 210 );

    p.textPrimary     = wxColour( 14, 24, 18 );
    p.textToolbarIdle = wxColour( 24, 38, 30 );
    p.textSecondary   = wxColour( 52, 68, 58 );
    p.hairline        = wxColour( 198, 209, 201 );

    p.accentBlue       = wxColour( 24, 108, 220 );
    p.accentBlueSoftBg = wxColour( 220, 234, 246 );
    p.accentBlueSoftFg = wxColour( 10, 66, 154 );

    p.accentTeal       = wxColour( 42, 114, 102 );
    p.accentTealSoftBg = wxColour( 220, 236, 231 );
    p.accentTealSoftFg = wxColour( 14, 70, 60 );

    p.accentAmber       = wxColour( 184, 108, 14 );
    p.accentAmberSoftBg = wxColour( 244, 234, 208 );
    p.accentAmberSoftFg = wxColour( 122, 62, 4 );

    p.accentGreen       = wxColour( 34, 140, 74 );
    p.accentGreenSoftBg = wxColour( 218, 240, 226 );
    p.accentGreenSoftFg = wxColour( 12, 84, 40 );

    p.accentRed       = wxColour( 212, 52, 48 );
    p.accentRedSoftBg = wxColour( 244, 222, 222 );
    p.accentRedSoftFg = wxColour( 150, 22, 20 );

    p.accentViolet       = wxColour( 76, 90, 82 );
    p.accentVioletSoftBg = wxColour( 224, 233, 228 );
    p.accentVioletSoftFg = wxColour( 32, 46, 38 );

    p.accentCopper       = wxColour( 82, 96, 88 );
    p.accentCopperSoftBg = wxColour( 226, 234, 229 );
    p.accentCopperSoftFg = wxColour( 36, 48, 42 );
    return p;
}

#ifdef __WXMSW__
struct UxThemeApi
{
    using AllowDarkModeForWindowFn = BOOLEAN( WINAPI* )( HWND, BOOL );
    using SetPreferredAppModeFn    = int( WINAPI* )( int );
    using FlushMenuThemesFn        = void( WINAPI* )();

    AllowDarkModeForWindowFn allowDarkModeForWindow = nullptr;
    SetPreferredAppModeFn    setPreferredAppMode    = nullptr;
    FlushMenuThemesFn        flushMenuThemes        = nullptr;
    bool                     initialized            = false;
};

const UxThemeApi& GetUxTheme()
{
    static UxThemeApi s_api;
    if( !s_api.initialized )
    {
        s_api.initialized = true;
        if( HMODULE hUx = ::LoadLibraryW( L"uxtheme.dll" ) )
        {
            s_api.allowDarkModeForWindow = reinterpret_cast<UxThemeApi::AllowDarkModeForWindowFn>(
                ::GetProcAddress( hUx, MAKEINTRESOURCEA( 133 ) ) );
            s_api.setPreferredAppMode = reinterpret_cast<UxThemeApi::SetPreferredAppModeFn>(
                ::GetProcAddress( hUx, MAKEINTRESOURCEA( 135 ) ) );
            s_api.flushMenuThemes = reinterpret_cast<UxThemeApi::FlushMenuThemesFn>(
                ::GetProcAddress( hUx, MAKEINTRESOURCEA( 136 ) ) );
        }
    }
    return s_api;
}

COLORREF ToColorRef( const wxColour& aCol )
{
    return RGB( aCol.Red(), aCol.Green(), aCol.Blue() );
}


void SyncSingleHwndTheme( HWND aHwnd, const LIXTEEN_UI_PALETTE& aPal )
{
    if( !aHwnd )
    {
        return;
    }

    static const ATOM s_themePropAtom = ::GlobalAddAtomW( L"LixteenAppliedThemeMode" );
    static const ATOM s_subPropAtom   = ::GlobalAddAtomW( L"LixteenAppleSubclassed" );
    const INT_PTR     modeVal         = static_cast<INT_PTR>( static_cast<int>( aPal.mode ) + 1 );
    const bool        cached          = s_themePropAtom != 0
                                        && ( reinterpret_cast<INT_PTR>( ::GetPropW(
                                                 aHwnd, MAKEINTATOM( s_themePropAtom ) ) )
                                             == modeVal );
    const bool        subCached       = s_subPropAtom != 0
                                        && ( ::GetPropW( aHwnd, MAKEINTATOM( s_subPropAtom ) ) != nullptr );

    // Fast O(1) exit BEFORE GetClassNameW / uxtheme calls for already-themed & subclassed HWNDs!
    if( cached && subCached )
    {
        return;
    }

    wchar_t cls[64]{};
    if( ::GetClassNameW( aHwnd, cls, 64 ) <= 0 )
    {
        return;
    }

    const UxThemeApi& ux     = GetUxTheme();
    const bool        isDark = aPal.dark;
    auto              allow  = [&]( bool aEn )
    {
        if( ux.allowDarkModeForWindow )
        {
            ux.allowDarkModeForWindow( aHwnd, aEn ? TRUE : FALSE );
        }
    };

    allow( isDark );

    if( cached )
    {
        if( ::_wcsicmp( cls, L"Edit" ) == 0 || ::_wcsicmp( cls, L"RICHEDIT50W" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleEditSubclass( aHwnd );
            ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
        }
        else if( ::_wcsicmp( cls, L"Button" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleButtonSubclass( aHwnd );
            lixteen::theme_detail::InstallAppleCheckboxRadioSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( ::_wcsicmp( cls, L"ComboBox" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleComboSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( ::_wcsicmp( cls, L"SysTabControl32" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleTabControlSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( ::_wcsicmp( cls, L"msctls_statusbar32" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleStatusBarSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( ::_wcsicmp( cls, L"msctls_progress32" ) == 0 )
        {
            lixteen::theme_detail::InstallAppleProgressBarSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( ::_wcsicmp( cls, L"msctls_updown32" ) == 0 )
        {
            lixteen::theme_detail::InstallUpDownThemeSubclass( aHwnd );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        if( s_subPropAtom != 0 )
        {
            ::SetPropW( aHwnd, MAKEINTATOM( s_subPropAtom ), reinterpret_cast<HANDLE>( static_cast<INT_PTR>( 1 ) ) );
        }
        return;
    }

    auto markApplied = [&]( bool aMarkSubCached = true )
    {
        if( s_themePropAtom != 0 )
        {
            ::SetPropW( aHwnd, MAKEINTATOM( s_themePropAtom ), reinterpret_cast<HANDLE>( modeVal ) );
        }
        if( aMarkSubCached && s_subPropAtom != 0 )
        {
            ::SetPropW( aHwnd, MAKEINTATOM( s_subPropAtom ), reinterpret_cast<HANDLE>( static_cast<INT_PTR>( 1 ) ) );
        }
    };

    if( ::_wcsicmp( cls, L"ComboBox" ) == 0 )
    {
        allow( isDark );
        if( lixteen::theme_detail::InstallAppleComboSubclass( aHwnd ) )
        {
            // InstallAppleComboSubclass + AppleComboPopupCard own 100% of closed capsule painting
            // and dropdown popup rendering; skip costly uxtheme reloads on both aHwnd and cbi.hwndList.
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else
        {
            ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_CFD" : L"Explorer", nullptr );
            ::InvalidateRect( aHwnd, nullptr, TRUE );
        }
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"ComboLBox" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        ::InvalidateRect( aHwnd, nullptr, TRUE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"SysHeader32" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_ItemsView" : L"ItemsView", nullptr );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        ::InvalidateRect( aHwnd, nullptr, TRUE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"SysTreeView32" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        TreeView_SetBkColor( aHwnd, ToColorRef( aPal.chromeBg ) );
        TreeView_SetTextColor( aHwnd, ToColorRef( aPal.textPrimary ) );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"SysListView32" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        ListView_SetBkColor( aHwnd, ToColorRef( aPal.surfaceBg ) );
        ListView_SetTextBkColor( aHwnd, ToColorRef( aPal.surfaceBg ) );
        ListView_SetTextColor( aHwnd, ToColorRef( aPal.textPrimary ) );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"ListBox" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"msctls_updown32" ) == 0 )
    {
        allow( isDark );
        lixteen::theme_detail::InstallUpDownThemeSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"Edit" ) == 0 || ::_wcsicmp( cls, L"RICHEDIT50W" ) == 0 )
    {
        allow( isDark );
        const bool isRich = ( ::_wcsicmp( cls, L"RICHEDIT50W" ) == 0 );
        const LONG_PTR st = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
        const UINT     dpi = ::GetDpiForWindow( aHwnd );
        const WORD     padPx = static_cast<WORD>( ::MulDiv( 7, static_cast<int>( dpi > 0 ? dpi : 96u ), 96 ) );
        if( !lixteen::theme_detail::InstallAppleEditSubclass( aHwnd ) )
        {
            ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
            ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
            if( ( st & ES_MULTILINE ) != 0 || isRich )
            {
                ::SendMessageW( aHwnd, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                                MAKELPARAM( padPx, padPx ) );
            }
            if( isRich )
            {
                // Comfortable 1.38x multi-line reading rhythm (20 = single space, 27..28 = ~1.38x)
                PARAFORMAT2 pf{};
                pf.cbSize           = sizeof( pf );
                pf.dwMask           = PFM_LINESPACING | PFM_SPACEAFTER;
                pf.bLineSpacingRule = 5;
                pf.dyLineSpacing    = 27;
                pf.dySpaceAfter     = 60;  // 3pt subtle paragraph gap
                ::SendMessageW( aHwnd, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>( &pf ) );
            }
        }
        if( ::IsWindowVisible( aHwnd ) )
            ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"Button" ) == 0 )
    {
        allow( isDark );
        const LONG_PTR btnType = ::GetWindowLongPtrW( aHwnd, GWL_STYLE ) & BS_TYPEMASK;
        if( btnType == BS_GROUPBOX )
        {
            ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
            ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        }
        lixteen::theme_detail::InstallAppleButtonSubclass( aHwnd );
        lixteen::theme_detail::InstallAppleCheckboxRadioSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"SysTabControl32" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : nullptr, nullptr );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        lixteen::theme_detail::InstallAppleTabControlSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"msctls_statusbar32" ) == 0 )
    {
        allow( isDark );
        lixteen::theme_detail::InstallAppleStatusBarSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"msctls_trackbar32" ) == 0 )
    {
        allow( isDark );
        lixteen::theme_detail::InstallAppleTrackBarSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"msctls_progress32" ) == 0 )
    {
        allow( isDark );
        lixteen::theme_detail::InstallAppleProgressBarSubclass( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"tooltips_class32" ) == 0 ||
             ::_wcsicmp( cls, L"ScrollBar" ) == 0 )
    {
        allow( isDark );
        ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        ::InvalidateRect( aHwnd, nullptr, TRUE );
        markApplied();
    }
    else if( ::_wcsicmp( cls, L"wxWindowNR" ) == 0 )
    {
        allow( isDark );
        wxWindow* w = wxFindWinFromHandle( aHwnd );
        if( w && w->GetName() == wxS( "wxHeaderCtrl" ) )
        {
            ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_ItemsView" : L"ItemsView", nullptr );
            w->Refresh();
        }
        else if( ( ::GetWindowLongPtrW( aHwnd, GWL_STYLE ) & ( WS_VSCROLL | WS_HSCROLL ) ) != 0 )
        {
            ::SetWindowTheme( aHwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
            ::SendMessageW( aHwnd, WM_THEMECHANGED, 0, 0 );
        }
        markApplied();
    }
    else
    {
        allow( isDark );
        markApplied();
    }
}

void EnforceMenuUxThemeForHwnd( HWND aHwnd, HWND aExplicitOwnerHwnd, bool aIsMenuWindow )
{
    static const ATOM        s_menuSyncAtom     = ::GlobalAddAtomW( L"LixteenMenuUxSyncedMode" );
    static std::atomic<int>  s_lastMenuFlushVal{ -1 };
    const LIXTEEN_UI_PALETTE& pal               = LixteenGetActiveUiPalette();
    const bool                isDark            = pal.dark;
    const BOOL                useDark           = isDark ? TRUE : FALSE;
    const int                 appModeVal        = isDark ? 2 : 3;
    const INT_PTR             modeTag           = static_cast<INT_PTR>( static_cast<int>( pal.mode ) + 1 );

    const UxThemeApi& ux = GetUxTheme();
    const bool        appModeChanged =
        ( s_lastMenuFlushVal.exchange( appModeVal, std::memory_order_relaxed ) != appModeVal );
    if( appModeChanged )
    {
        if( ux.setPreferredAppMode )
        {
            // 2 = ForceDark, 3 = ForceLight
            ux.setPreferredAppMode( appModeVal );
        }
        if( ux.flushMenuThemes )
        {
            ux.flushMenuThemes();
        }
    }

    auto syncOne = [&]( HWND h, bool aForceDwm ) -> bool
    {
        if( !h )
        {
            return false;
        }
        if( !aForceDwm && s_menuSyncAtom != 0 &&
            reinterpret_cast<INT_PTR>( ::GetPropW( h, MAKEINTATOM( s_menuSyncAtom ) ) ) == modeTag )
        {
            return false;
        }
        if( ux.allowDarkModeForWindow )
        {
            ux.allowDarkModeForWindow( h, useDark );
        }
        if( aForceDwm || ( ::GetWindowLongPtrW( h, GWL_STYLE ) & WS_CHILD ) == 0 )
        {
            static std::atomic<int> s_dwmDarkAttr{ 20 };
            const DWORD attr = static_cast<DWORD>( s_dwmDarkAttr.load( std::memory_order_relaxed ) );
            if( FAILED( ::DwmSetWindowAttribute( h, attr, &useDark, sizeof( useDark ) ) ) && attr == 20 )
            {
                if( SUCCEEDED( ::DwmSetWindowAttribute( h, 19, &useDark, sizeof( useDark ) ) ) )
                {
                    s_dwmDarkAttr.store( 19, std::memory_order_relaxed );
                }
            }
            if( aForceDwm )
            {
                constexpr DWORD kCornerAttr = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
                const DWORD     kRound      = 2;   // DWMWCP_ROUND
                const COLORREF  borderRef   = ToColorRef( pal.hairline );
                ::DwmSetWindowAttribute( h, kCornerAttr, &kRound, sizeof( kRound ) );
                ::DwmSetWindowAttribute( h, 34 /* DWMWA_BORDER_COLOR */, &borderRef, sizeof( borderRef ) );
            }
        }
        if( s_menuSyncAtom != 0 )
        {
            ::SetPropW( h, MAKEINTATOM( s_menuSyncAtom ), reinterpret_cast<HANDLE>( modeTag ) );
        }
        return true;
    };

    auto syncChain = [&]( HWND aStart, bool aStartIsMenu )
    {
        if( !aStart )
        {
            return;
        }
        if( !syncOne( aStart, aStartIsMenu ) && !aStartIsMenu )
        {
            return;
        }

        HWND cur = aStart;
        for( int depth = 0; depth < 16; ++depth )
        {
            HWND parent = ::GetParent( cur );
            if( !parent || parent == cur )
            {
                break;
            }
            if( !syncOne( parent, false ) )
            {
                break;
            }
            cur = parent;
        }

        if( HWND owner = ::GetWindow( aStart, GW_OWNER ) )
        {
            syncOne( owner, false );
        }
        if( HWND root = ::GetAncestor( aStart, GA_ROOT ) )
        {
            syncOne( root, false );
        }
        if( HWND rootOwner = ::GetAncestor( aStart, GA_ROOTOWNER ) )
        {
            syncOne( rootOwner, false );
        }
    };

    syncChain( aExplicitOwnerHwnd, false );
    syncChain( aHwnd, aIsMenuWindow );
}

LRESULT CALLBACK LixteenMenuCallWndProc( int aCode, WPARAM aWParam, LPARAM aLParam )
{
    if( aCode >= 0 && aLParam != 0 )
    {
        const auto* cwp = reinterpret_cast<const CWPSTRUCT*>( aLParam );
        if( cwp->message == WM_ENTERMENULOOP ||
            cwp->message == WM_INITMENUPOPUP ||
            cwp->message == WM_CONTEXTMENU )
        {
            EnforceMenuUxThemeForHwnd( cwp->hwnd, nullptr, false );
        }
    }
    return ::CallNextHookEx( g_menuCallWndHook, aCode, aWParam, aLParam );
}

LRESULT CALLBACK LixteenMenuCbtHookProc( int aCode, WPARAM aWParam, LPARAM aLParam )
{
    if( aCode == HCBT_CREATEWND && aWParam != 0 )
    {
        HWND    hwnd = reinterpret_cast<HWND>( aWParam );
        wchar_t cls[32]{};
        if( ::GetClassNameW( hwnd, cls, 32 ) > 0 && ::wcscmp( cls, L"#32768" ) == 0 )
        {
            const auto* cbt       = reinterpret_cast<const CBT_CREATEWNDW*>( aLParam );
            HWND        ownerHwnd = ( cbt && cbt->lpcs ) ? cbt->lpcs->hwndParent : nullptr;
            EnforceMenuUxThemeForHwnd( hwnd, ownerHwnd, true );
        }
    }
    return ::CallNextHookEx( g_menuCbtHook, aCode, aWParam, aLParam );
}
#endif

bool ShouldSkipWindowForTheme( const wxWindow* aWin )
{
    if( !aWin )
    {
        return true;
    }
    const wxString name = aWin->GetName();
    if( name == wxS( "LixteenSkipTheme" ) ||
        name == wxS( "LixteenCustomStyledDialog" ) ||
        name.Find( wxS( "Swatch" ) ) != wxNOT_FOUND )
    {
        return true;
    }

    if( const wxClassInfo* ci = aWin->GetClassInfo() )
    {
        if( const wxChar* cls = ci->GetClassName() )
        {
            if( wxStrcmp( cls, wxS( "EDA_DRAW_PANEL_GAL" ) ) == 0 ||
                wxStrcmp( cls, wxS( "COLOR_SWATCH" ) ) == 0 ||
                wxStrcmp( cls, wxS( "BITMAP_TOGGLE" ) ) == 0 ||
                wxStrcmp( cls, wxS( "MacToolbarButton" ) ) == 0 ||
                wxStrcmp( cls, wxS( "MacSegmentedControl" ) ) == 0 ||
                wxStrcmp( cls, wxS( "MacStatusBadge" ) ) == 0 ||
                wxStrcmp( cls, wxS( "LIXTEEN_CANVAS_LINK_BAR" ) ) == 0 ||
                wxStrcmp( cls, wxS( "LIXTEEN_CANVAS_TOOL_DOCK" ) ) == 0 )
            {
                return true;
            }
        }
    }
    return false;
}

class LixteenGlobalThemeEventFilter final : public wxEventFilter
{
public:
    int FilterEvent( wxEvent& aEvent ) override
    {
        const wxEventType evtType = aEvent.GetEventType();

#ifdef __WXMSW__
        if( evtType == wxEVT_CREATE )
        {
            if( wxThread::IsMain() && wxTheApp )
            {
                if( wxWindow* win = wxDynamicCast( aEvent.GetEventObject(), wxWindow ) )
                {
                    // Only queue controls dynamically created inside an ALREADY-VISIBLE top-level
                    // window! Note that wxDialog::Show(true) sets top->m_isShown = true BEFORE
                    // InitDialog()/TransferDataToWindow() runs, while ::IsWindowVisible(topHwnd)
                    // is still FALSE — and LixteenCustomStyledDialog manages its own lazy page
                    // theming synchronously. Checking ::IsWindowVisible avoids hundreds of
                    // wxWeakRef + wxEVT_DESTROY allocations and redundant CallAfter passes!
                    wxWindow* top = win;
                    while( top->GetParent() && !top->IsTopLevel() )
                        top = top->GetParent();
                    const HWND topHwnd = top ? reinterpret_cast<HWND>( top->GetHandle() ) : nullptr;
                    const wxString topName = top ? top->GetName() : wxString();
                    if( top && topHwnd && ::IsWindowVisible( topHwnd ) &&
                        topName != wxS( "LixteenCustomStyledDialog" ) &&
                        topName != wxS( "LixteenSkipTheme" ) &&
                        wxDynamicCast( win, wxStaticText ) == nullptr &&
                        !ShouldSkipWindowForTheme( win ) )
                    {
                        const wxString name = win->GetName();
                        if( name != wxS( "LixteenPopupMenu" ) )
                        {
                            m_pendingCreateQueue.emplace_back( win );
                            if( !m_createFlushScheduled )
                            {
                                m_createFlushScheduled = true;
                                wxTheApp->CallAfter(
                                    [this]()
                                    {
                                        flushPendingCreateQueue();
                                    } );
                            }
                        }
                    }
                }
            }
            return Event_Skip;
        }
#endif

        if( evtType == wxEVT_ACTIVATE )
        {
            if( wxTopLevelWindow* tlw = wxDynamicCast( aEvent.GetEventObject(), wxTopLevelWindow ) )
            {
                const wxString name = tlw->GetName();
                if( name != wxS( "LixteenSkipTheme" ) && name != wxS( "LixteenPopupMenu" ) )
                {
                    if( auto* actEvt = dynamic_cast<wxActivateEvent*>( &aEvent );
                        actEvt && !actEvt->GetActive() )
                    {
                        LixteenDismissAllFloatingOverlays();
                    }
                }
            }
            return Event_Skip;
        }

        if( evtType != wxEVT_INIT_DIALOG && evtType != wxEVT_SHOW )
        {
            return Event_Skip;
        }

        if( evtType == wxEVT_SHOW && !static_cast<wxShowEvent&>( aEvent ).IsShown() )
        {
            return Event_Skip;
        }

        wxObject* obj = aEvent.GetEventObject();
        if( wxDialog* dlg = wxDynamicCast( obj, wxDialog ) )
        {
            const wxString name = dlg->GetName();
            if( name == wxS( "LixteenSkipTheme" ) || name == wxS( "LixteenPopupMenu" ) )
            {
                return Event_Skip;
            }

            // Avoid running full recursive dialog theming multiple times back-to-back on
            // DIALOG_SHIM::Show + wxEVT_INIT_DIALOG + DIALOG_SHIM::onInitDialog + wxEVT_SHOW.
#ifdef __WXMSW__
            static const ATOM s_dlgInitAtom = ::GlobalAddAtomW( L"LixteenDialogAutoThemedMode" );
            const INT_PTR     modeTag =
                static_cast<INT_PTR>( static_cast<int>( LixteenGetActiveThemeMode() ) + 1 ) |
                ( static_cast<INT_PTR>( dlg->GetChildren().GetCount() & 0xFFFF ) << 4 );
            HWND              dlgHwnd       = static_cast<HWND>( dlg->GetHWND() );
            if( dlgHwnd && s_dlgInitAtom != 0 &&
                reinterpret_cast<INT_PTR>( ::GetPropW( dlgHwnd, MAKEINTATOM( s_dlgInitAtom ) ) ) == modeTag )
            {
                return Event_Skip;
            }
#endif
            LixteenApplyWindowChromeTheme( dlg );
            if( name == wxS( "LixteenCustomStyledDialog" ) )
            {
                LixteenSyncMswControlSubtree( dlg );
            }
            else
            {
                LixteenApplyRecursiveDialogTheme( dlg, true );
            }
#ifdef __WXMSW__
            if( dlgHwnd && s_dlgInitAtom != 0 )
            {
                ::SetPropW( dlgHwnd, MAKEINTATOM( s_dlgInitAtom ), reinterpret_cast<HANDLE>( modeTag ) );
            }
#endif
            return Event_Skip;
        }

        if( evtType == wxEVT_SHOW )
        {
            if( wxTopLevelWindow* tlw = wxDynamicCast( obj, wxTopLevelWindow ) )
            {
                const wxString name = tlw->GetName();
                if( name != wxS( "LixteenSkipTheme" ) && name != wxS( "LixteenPopupMenu" ) )
                {
                    if( auto* showEvt = dynamic_cast<wxShowEvent*>( &aEvent );
                        !showEvt || showEvt->IsShown() )
                    {
                        LixteenDismissAllFloatingOverlays();
                    }
                    LixteenApplyWindowChromeTheme( tlw );
#ifdef __WXMSW__
                    static const ATOM s_tlwSubAtom = ::GlobalAddAtomW( L"LixteenTlwSubtreeThemeMode" );
                    const INT_PTR     modeVal      = static_cast<INT_PTR>( static_cast<int>( LixteenGetActiveThemeMode() ) + 1 );
                    HWND              tlwHwnd      = static_cast<HWND>( tlw->GetHWND() );
                    if( !tlwHwnd || s_tlwSubAtom == 0 ||
                        reinterpret_cast<INT_PTR>( ::GetPropW( tlwHwnd, MAKEINTATOM( s_tlwSubAtom ) ) ) != modeVal )
                    {
                        LixteenSyncMswControlSubtree( tlw );
                        if( tlwHwnd && s_tlwSubAtom != 0 )
                        {
                            ::SetPropW( tlwHwnd, MAKEINTATOM( s_tlwSubAtom ), reinterpret_cast<HANDLE>( modeVal ) );
                        }
                    }
#else
                    LixteenSyncMswControlSubtree( tlw );
#endif
                }
            }
        }
        else if( evtType == wxEVT_ACTIVATE )
        {
            if( wxTopLevelWindow* tlw = wxDynamicCast( obj, wxTopLevelWindow ) )
            {
                const wxString name = tlw->GetName();
                if( name != wxS( "LixteenSkipTheme" ) && name != wxS( "LixteenPopupMenu" ) )
                {
                    if( auto* actEvt = dynamic_cast<wxActivateEvent*>( &aEvent );
                        actEvt && !actEvt->GetActive() )
                    {
                        LixteenDismissAllFloatingOverlays();
                    }
                }
            }
        }
        return Event_Skip;
    }

    void ResetPendingQueue()
    {
        m_pendingCreateQueue.clear();
        m_createFlushScheduled = false;
    }

private:
#ifdef __WXMSW__
    void flushPendingCreateQueue()
    {
        m_createFlushScheduled = false;
        if( !g_eventFilterInstalled || m_pendingCreateQueue.empty() )
        {
            return;
        }

        std::vector<wxWeakRef<wxWindow>> queue;
        queue.swap( m_pendingCreateQueue );

        const LIXTEEN_UI_PALETTE& curPal = LixteenGetActiveUiPalette();
        const UxThemeApi&         ux     = GetUxTheme();
        const BOOL                useDark = curPal.dark ? TRUE : FALSE;

        for( const wxWeakRef<wxWindow>& wr : queue )
        {
            wxWindow* w = wr.get();
            if( !w || w->IsBeingDeleted() )
            {
                continue;
            }
            const wxString name = w->GetName();
            if( name == wxS( "LixteenSkipTheme" ) || name == wxS( "LixteenPopupMenu" ) )
            {
                continue;
            }
            if( wxDynamicCast( w, wxTopLevelWindow ) )
            {
                LixteenApplyWindowChromeTheme( w );
            }
            if( ShouldSkipWindowForTheme( w ) )
            {
                if( HWND hwnd = static_cast<HWND>( w->GetHWND() );
                    hwnd && ux.allowDarkModeForWindow )
                {
                    ux.allowDarkModeForWindow( hwnd, useDark );
                }
            }
            else if( HWND hwnd = static_cast<HWND>( w->GetHWND() ) )
            {
                SyncSingleHwndTheme( hwnd, curPal );
            }
        }
    }

    std::vector<wxWeakRef<wxWindow>> m_pendingCreateQueue;
    bool                             m_createFlushScheduled = false;
#endif
};

LixteenGlobalThemeEventFilter& GetGlobalFilter()
{
    static LixteenGlobalThemeEventFilter s_filter;
    return s_filter;
}

}  // namespace

void LixteenSetActiveThemeMode( LIXTEEN_THEME_MODE aMode )
{
    const int modeInt = static_cast<int>( aMode );
    g_activeThemeMode.store( modeInt, std::memory_order_relaxed );

#ifdef __WXMSW__
    static std::atomic<int> s_lastFlushedAppMode{ -1 };
    const int               targetAppMode = ( aMode == LIXTEEN_THEME_MODE::DARK ) ? 2 : 3;
    if( s_lastFlushedAppMode.exchange( targetAppMode, std::memory_order_relaxed ) != targetAppMode )
    {
        const UxThemeApi& ux = GetUxTheme();
        if( ux.setPreferredAppMode )
        {
            // 2 = ForceDark, 3 = ForceLight (controls Win32 submenus & native popups)
            ux.setPreferredAppMode( targetAppMode );
        }
        if( ux.flushMenuThemes )
        {
            ux.flushMenuThemes();
        }
    }
#endif
}

LIXTEEN_THEME_MODE LixteenGetActiveThemeMode()
{
    const int val = g_activeThemeMode.load( std::memory_order_relaxed );
    switch( val )
    {
    case 1:  return LIXTEEN_THEME_MODE::LIGHT;
    case 2:  return LIXTEEN_THEME_MODE::EYECARE;
    default: return LIXTEEN_THEME_MODE::DARK;
    }
}

LIXTEEN_THEME_MODE LixteenThemeModeFromKey( const std::string& aKey )
{
    if( aKey == "dark" || aKey == "_lixteen_ad_dark" )
    {
        return LIXTEEN_THEME_MODE::DARK;
    }
    if( aKey == "eyecare" || aKey == "_lixteen_ad_eyecare" )
    {
        return LIXTEEN_THEME_MODE::EYECARE;
    }
    return LIXTEEN_THEME_MODE::LIGHT;
}

std::string LixteenThemeModeKey( LIXTEEN_THEME_MODE aMode )
{
    switch( aMode )
    {
    case LIXTEEN_THEME_MODE::DARK:    return "dark";
    case LIXTEEN_THEME_MODE::EYECARE: return "eyecare";
    default:                          return "light";
    }
}

std::string LixteenThemeDisplayName( LIXTEEN_THEME_MODE aMode )
{
    switch( aMode )
    {
    case LIXTEEN_THEME_MODE::DARK:    return "暗色";
    case LIXTEEN_THEME_MODE::EYECARE: return "护眼";
    default:                          return "亮色";
    }
}


const LIXTEEN_UI_PALETTE& LixteenGetUiPalette( LIXTEEN_THEME_MODE aMode )
{
    static const LIXTEEN_UI_PALETTE kDark    = BuildDarkPalette();
    static const LIXTEEN_UI_PALETTE kLight   = BuildLightPalette();
    static const LIXTEEN_UI_PALETTE kEyeCare = BuildEyeCarePalette();

    switch( aMode )
    {
    case LIXTEEN_THEME_MODE::LIGHT:   return kLight;
    case LIXTEEN_THEME_MODE::EYECARE: return kEyeCare;
    default:                          return kDark;
    }
}

const LIXTEEN_UI_PALETTE& LixteenGetActiveUiPalette()
{
    return LixteenGetUiPalette( LixteenGetActiveThemeMode() );
}

void LixteenApplyWindowChromeTheme( wxWindow* aTopLevel )
{
#ifdef __WXMSW__
    if( !aTopLevel )
    {
        return;
    }

    HWND hwnd = static_cast<HWND>( aTopLevel->GetHWND() );
    if( !hwnd )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal     = LixteenGetActiveUiPalette();
    static const ATOM         s_chromeModeAtom = ::GlobalAddAtomW( L"LixteenChromeThemeMode" );
    const INT_PTR             modeTag = static_cast<INT_PTR>( static_cast<int>( pal.mode ) + 1 );
    if( s_chromeModeAtom != 0 &&
        reinterpret_cast<INT_PTR>( ::GetPropW( hwnd, MAKEINTATOM( s_chromeModeAtom ) ) ) == modeTag )
    {
        return;
    }

    const bool        isDark = pal.dark;
    const UxThemeApi& ux     = GetUxTheme();
    if( ux.allowDarkModeForWindow )
    {
        ux.allowDarkModeForWindow( hwnd, isDark ? TRUE : FALSE );
    }

    const BOOL useDark = isDark ? TRUE : FALSE;
    if( FAILED( ::DwmSetWindowAttribute( hwnd, 20, &useDark, sizeof( useDark ) ) ) )
    {
        ::DwmSetWindowAttribute( hwnd, 19, &useDark, sizeof( useDark ) );
    }

    constexpr DWORD kDwmwaCornerPref   = 33;
    constexpr DWORD kDwmwaBorderColor  = 34;
    constexpr DWORD kDwmwaCaptionColor = 35;
    constexpr DWORD kDwmwaTextColor    = 36;
    const DWORD     cornerRound        = 2;  // DWMWCP_ROUND (macOS smooth window corners on Win11)
    const COLORREF  borderRef          = ToColorRef( pal.hairline );
    const COLORREF  captionRef         = ToColorRef( pal.chromeBg );
    const COLORREF  textRef            = ToColorRef( pal.textPrimary );
    ::DwmSetWindowAttribute( hwnd, kDwmwaCornerPref, &cornerRound, sizeof( cornerRound ) );
    ::DwmSetWindowAttribute( hwnd, kDwmwaBorderColor, &borderRef, sizeof( borderRef ) );
    ::DwmSetWindowAttribute( hwnd, kDwmwaCaptionColor, &captionRef, sizeof( captionRef ) );
    ::DwmSetWindowAttribute( hwnd, kDwmwaTextColor, &textRef, sizeof( textRef ) );

    if( ::GetMenu( hwnd ) != nullptr )
    {
        ::DrawMenuBar( hwnd );
    }
    ::RedrawWindow( hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );

    if( wxFrame* topFrame = wxDynamicCast( aTopLevel, wxFrame ) )
    {
        LixteenApplyAppWindowIcon( topFrame );
    }
    if( s_chromeModeAtom != 0 )
    {
        ::SetPropW( hwnd, MAKEINTATOM( s_chromeModeAtom ), reinterpret_cast<HANDLE>( modeTag ) );
    }
#else
    (void)aTopLevel;
#endif
}


void LixteenPrepareWindowForPopupMenu( wxWindow* aOwner )
{
#ifdef __WXMSW__
    HWND ownerHwnd = aOwner ? static_cast<HWND>( aOwner->GetHWND() ) : nullptr;
    EnforceMenuUxThemeForHwnd( ownerHwnd, nullptr, false );
#else
    (void)aOwner;
#endif
}

void LixteenSyncMswControlSubtree( wxWindow* aRoot )
{
#ifdef __WXMSW__
    if( !aRoot )
    {
        return;
    }

    HWND rootHwnd = static_cast<HWND>( aRoot->GetHWND() );
    if( !rootHwnd )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    SyncSingleHwndTheme( rootHwnd, pal );

    struct EnumCtx
    {
        const LIXTEEN_UI_PALETTE& pal;
    } ctx{ pal };

    ::EnumChildWindows(
        rootHwnd,
        []( HWND aChild, LPARAM aParam ) -> BOOL
        {
            const auto* c = reinterpret_cast<const EnumCtx*>( aParam );
            SyncSingleHwndTheme( aChild, c->pal );
            return TRUE;
        },
        reinterpret_cast<LPARAM>( &ctx ) );
#else
    (void)aRoot;
#endif
}

void LixteenApplyRecursiveDialogTheme( wxWindow* aDialogOrPage, bool aIsTopDialog )
{
    if( !aDialogOrPage || ShouldSkipWindowForTheme( aDialogOrPage ) )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

#ifdef __WXMSW__
    static const ATOM s_dlgInitAtom = ::GlobalAddAtomW( L"LixteenDialogAutoThemedMode" );
    const INT_PTR     dlgModeTag =
        static_cast<INT_PTR>( static_cast<int>( pal.mode ) + 1 ) |
        ( static_cast<INT_PTR>( aDialogOrPage->GetChildren().GetCount() & 0xFFFF ) << 4 );
    HWND              dlgHwnd = static_cast<HWND>( aDialogOrPage->GetHWND() );
    if( dlgHwnd && s_dlgInitAtom != 0 &&
        reinterpret_cast<INT_PTR>( ::GetPropW( dlgHwnd, MAKEINTATOM( s_dlgInitAtom ) ) ) == dlgModeTag )
    {
        return;
    }
#endif

    wxWindowUpdateLocker freezeGuard( aDialogOrPage );

    auto setBgIfNeeded = []( wxWindow* aW, const wxColour& aCol )
    {
        if( !aW )
            return;
        if( !aCol.IsOk() )
        {
            if( aW->UseBgCol() )
                aW->SetBackgroundColour( wxNullColour );
            return;
        }
        if( !aW->UseBgCol() || aW->GetBackgroundColour() != aCol )
            aW->SetBackgroundColour( aCol );
    };
    auto setFgIfNeeded = []( wxWindow* aW, const wxColour& aCol )
    {
        if( !aW || !aCol.IsOk() )
            return;
        if( aW->GetForegroundColour() != aCol )
            aW->SetForegroundColour( aCol );
    };

    if( aIsTopDialog )
    {
        setBgIfNeeded( aDialogOrPage, pal.chromeBg );
        setFgIfNeeded( aDialogOrPage, pal.textPrimary );
    }

    auto walk = [&]( wxWindow* aWin, const wxColour& aContainerBg, auto& self ) -> void
    {
        if( !aWin || ShouldSkipWindowForTheme( aWin ) )
        {
            return;
        }

        const wxString name   = aWin->GetName();
        wxColour       nextBg = aContainerBg;

        if( name == wxS( "LixteenHairline" ) )
        {
            setBgIfNeeded( aWin, pal.hairline );
            return;
        }
        else if( name == wxS( "LixteenMacCard" ) )
        {
            nextBg = pal.cardBg;
            setBgIfNeeded( aWin, nextBg );
            setFgIfNeeded( aWin, pal.textPrimary );
        }
        else if( wxDynamicCast( aWin, wxStaticBitmap ) != nullptr )
        {
            return;
        }
        else if( wxDynamicCast( aWin, wxTextCtrl ) ||
                 wxDynamicCast( aWin, wxSpinCtrl ) ||
                 wxDynamicCast( aWin, wxSpinCtrlDouble ) )
        {
            setBgIfNeeded( aWin, pal.inputBg );
            setFgIfNeeded( aWin, pal.textPrimary );
            return;
        }
        else if( wxDynamicCast( aWin, wxComboBox ) ||
                 wxDynamicCast( aWin, wxChoice ) )
        {
            setBgIfNeeded( aWin, pal.dark ? pal.inputBg : wxNullColour );
            setFgIfNeeded( aWin, pal.textPrimary );
            return;
        }
        else if( wxDynamicCast( aWin, wxListBox ) || wxDynamicCast( aWin, wxCheckListBox ) )
        {
            setBgIfNeeded( aWin, pal.surfaceBg );
            setFgIfNeeded( aWin, pal.textPrimary );
            return;
        }
        else if( auto* pg = wxDynamicCast( aWin, wxPropertyGrid ) )
        {
            setBgIfNeeded( pg, pal.surfaceBg );
            setFgIfNeeded( pg, pal.textPrimary );
            pg->SetEmptySpaceColour( pal.surfaceBg );
            pg->SetMarginColour( pal.subBarBg );
            pg->SetCaptionBackgroundColour( pal.subBarBg );
            pg->SetCaptionTextColour( pal.textPrimary );
            pg->SetCellBackgroundColour( pal.surfaceBg );
            pg->SetCellTextColour( pal.textPrimary );
            pg->SetCellDisabledTextColour( pal.textSecondary );
            pg->SetLineColour( pal.hairline );
            pg->SetSelectionBackgroundColour( pal.accentBlue );
            pg->SetSelectionTextColour( *wxWHITE );
            pg->RefreshEditor();
            return;
        }
        else if( auto* grid = wxDynamicCast( aWin, wxGrid ) )
        {
            grid->UseNativeColHeader( false );
            setBgIfNeeded( grid, pal.cardBg );
            grid->SetDefaultCellBackgroundColour( pal.cardBg );
            grid->SetDefaultCellTextColour( pal.textPrimary );
            grid->SetGridLineColour( pal.hairline );
            grid->SetLabelBackgroundColour( pal.chromeBg );
            grid->SetLabelTextColour( pal.textSecondary );
            grid->SetSelectionBackground( pal.accentBlueSoftBg );
            grid->SetSelectionForeground( pal.textPrimary );
            grid->SetCellHighlightPenWidth( 1 );
            grid->SetDefaultCellAlignment( wxALIGN_LEFT, wxALIGN_CENTRE );
            setBgIfNeeded( grid->GetGridWindow(), pal.cardBg );
            setBgIfNeeded( grid->GetGridColLabelWindow(), pal.chromeBg );
            setBgIfNeeded( grid->GetGridRowLabelWindow(), pal.chromeBg );
            setBgIfNeeded( grid->GetGridCornerLabelWindow(), pal.chromeBg );
            return;
        }
        else if( auto* lc = wxDynamicCast( aWin, wxListCtrl ) )
        {
            setBgIfNeeded( lc, pal.surfaceBg );
            setFgIfNeeded( lc, pal.textPrimary );
            lc->SetHeaderAttr( wxItemAttr( pal.textToolbarIdle, pal.subBarBg, lc->GetFont() ) );
            return;
        }
        else if( auto* tc = wxDynamicCast( aWin, wxTreeCtrl ) )
        {
            setBgIfNeeded( tc, pal.surfaceBg );
            setFgIfNeeded( tc, pal.textPrimary );
            return;
        }
        else if( auto* dvc = wxDynamicCast( aWin, wxDataViewCtrl ) )
        {
            setBgIfNeeded( dvc, pal.surfaceBg );
            setFgIfNeeded( dvc, pal.textPrimary );
            return;
        }
        else if( auto* stc = wxDynamicCast( aWin, wxStyledTextCtrl ) )
        {
            stc->StyleSetBackground( wxSTC_STYLE_DEFAULT, pal.surfaceBg );
            stc->StyleSetForeground( wxSTC_STYLE_DEFAULT, pal.textPrimary );
            return;
        }
        else if( auto* btn = wxDynamicCast( aWin, wxButton ) )
        {
            const bool isPrimary = ( btn->GetId() == wxID_OK || btn->GetId() == wxID_YES );
            if( isPrimary )
            {
                setBgIfNeeded( btn, pal.accentBlue );
                setFgIfNeeded( btn, *wxWHITE );
            }
            else if( pal.mode == LIXTEEN_THEME_MODE::EYECARE )
            {
                setBgIfNeeded( btn, pal.btnCapsuleBg );
                setFgIfNeeded( btn, pal.textPrimary );
            }
            return;
        }
        else if( auto* st = wxDynamicCast( aWin, wxStaticText ) )
        {
            const bool isMuted = ( name == wxS( "LixteenMacMuted" ) );
            setBgIfNeeded( st, aContainerBg );
            setFgIfNeeded( st, isMuted ? pal.textSecondary : pal.textPrimary );
            return;
        }
        else if( wxDynamicCast( aWin, wxCheckBox ) || wxDynamicCast( aWin, wxRadioButton ) )
        {
            setBgIfNeeded( aWin, aContainerBg );
            setFgIfNeeded( aWin, pal.textPrimary );
            return;
        }
        else if( auto* cp = wxDynamicCast( aWin, wxCollapsiblePane ) )
        {
            setBgIfNeeded( cp, aContainerBg );
            setFgIfNeeded( cp, pal.textPrimary );
            if( wxWindow* pane = cp->GetPane() )
            {
                setBgIfNeeded( pane, aContainerBg );
                setFgIfNeeded( pane, pal.textPrimary );
                if( pane->GetParent() != cp )
                {
                    self( pane, aContainerBg, self );
                }
            }
        }
        else if( wxDynamicCast( aWin, wxNotebook ) || wxDynamicCast( aWin, wxTreebook ) )
        {
            nextBg = pal.chromeBg;
            setBgIfNeeded( aWin, nextBg );
            setFgIfNeeded( aWin, pal.textPrimary );
        }
        else if( wxDynamicCast( aWin, wxScrolledWindow ) || wxDynamicCast( aWin, wxScrolledCanvas ) ||
                 wxDynamicCast( aWin, wxPanel ) )
        {
            nextBg = ( aWin == aDialogOrPage ) ? pal.chromeBg : aContainerBg;
            setBgIfNeeded( aWin, nextBg );
            setFgIfNeeded( aWin, pal.textPrimary );
        }

        for( wxWindow* child : aWin->GetChildren() )
        {
            self( child, nextBg, self );
        }
    };

    for( wxWindow* child : aDialogOrPage->GetChildren() )
    {
        walk( child, pal.chromeBg, walk );
    }

    LixteenSyncMswControlSubtree( aDialogOrPage );
#ifdef __WXMSW__
    if( dlgHwnd && s_dlgInitAtom != 0 )
    {
        ::SetPropW( dlgHwnd, MAKEINTATOM( s_dlgInitAtom ), reinterpret_cast<HANDLE>( dlgModeTag ) );
    }
#endif
    aDialogOrPage->Refresh( false );
}

void LixteenInstallGlobalThemeEventFilter()
{
    if( !g_eventFilterInstalled )
    {
        wxEvtHandler::AddFilter( &GetGlobalFilter() );
        g_eventFilterInstalled = true;
    }
#ifdef __WXMSW__
    // Note: Do NOT install WH_CALLWNDPROC here — hooking every synchronous SendMessageW on the UI
    // thread adds measurable latency across layout, mouse motion, and painting. WH_CBT catches
    // #32768 popup menu creation directly, and LixteenPrepareWindowForPopupMenu handles owners.
    if( !g_menuCbtHook )
    {
        g_menuCbtHook = ::SetWindowsHookExW(
            WH_CBT, &LixteenMenuCbtHookProc, nullptr, ::GetCurrentThreadId() );
    }
#endif
}

#ifdef __WXMSW__
namespace
{
int   g_cachedMenuBarScaleKey = -1;
int   g_cachedMenuBarDpi      = 0;
HFONT g_cachedMenuBarFont     = nullptr;
} // namespace
#endif

void LixteenRemoveGlobalThemeEventFilter()
{
    if( g_eventFilterInstalled )
    {
        GetGlobalFilter().ResetPendingQueue();
        wxEvtHandler::RemoveFilter( &GetGlobalFilter() );
        g_eventFilterInstalled = false;
    }
#ifdef __WXMSW__
    if( g_menuCallWndHook )
    {
        ::UnhookWindowsHookEx( g_menuCallWndHook );
        g_menuCallWndHook = nullptr;
    }
    if( g_menuCbtHook )
    {
        ::UnhookWindowsHookEx( g_menuCbtHook );
        g_menuCbtHook = nullptr;
    }
    if( g_cachedMenuBarFont )
    {
        ::DeleteObject( g_cachedMenuBarFont );
        g_cachedMenuBarFont     = nullptr;
        g_cachedMenuBarScaleKey = -1;
        g_cachedMenuBarDpi      = 0;
    }
#endif
    LixteenResetAppIconCache();
}

void LixteenSetPendingUpdateBadge( void* aMainFrameHwnd, bool aAvailable )
{
    void* prevHwnd = g_updateBadgeMainHwnd.exchange( aMainFrameHwnd, std::memory_order_relaxed );
    const bool prevAvail = g_updateBadgeAvailable.exchange( aAvailable, std::memory_order_relaxed );
#ifdef __WXMSW__
    if( aMainFrameHwnd && ( prevAvail != aAvailable || prevHwnd != aMainFrameHwnd ) )
    {
        HWND hwnd = static_cast<HWND>( aMainFrameHwnd );
        if( ::IsWindow( hwnd ) )
        {
            ::DrawMenuBar( hwnd );
        }
    }
    else if( !aMainFrameHwnd && prevHwnd && prevAvail )
    {
        HWND hwnd = static_cast<HWND>( prevHwnd );
        if( ::IsWindow( hwnd ) )
        {
            ::DrawMenuBar( hwnd );
        }
    }
#else
    (void)prevHwnd;
    (void)prevAvail;
#endif
}

bool LixteenHasPendingUpdateBadge()
{
    return g_updateBadgeAvailable.load( std::memory_order_relaxed );
}

bool LixteenHandleMswMenuBarPaint( void*          aHwnd,
                                   unsigned int   aMsg,
                                   std::uintptr_t aWParam,
                                   std::intptr_t  aLParam,
                                   std::intptr_t* aOutResult )
{
    (void)aWParam;
#ifdef __WXMSW__
    constexpr unsigned int kWmUahDrawMenu     = 0x0091U;
    constexpr unsigned int kWmUahDrawMenuItem = 0x0092U;

    if( !aHwnd || ( aMsg != kWmUahDrawMenu && aMsg != kWmUahDrawMenuItem ) )
    {
        return false;
    }

    struct LixteenUahMenu
    {
        HMENU hmenu;
        HDC   hdc;
        DWORD dwFlags;
    };
    struct LixteenUahMenuItemMetrics
    {
        DWORD rgsizeBar[2];
        DWORD rgsizePopup[4];
    };
    struct LixteenUahMenuPopupMetrics
    {
        DWORD rgcx[4];
        DWORD fUpdateMaxWidths : 2;
    };
    struct LixteenUahMenuItem
    {
        int                        iPosition;
        LixteenUahMenuItemMetrics  umim;
        LixteenUahMenuPopupMetrics umpm;
    };
    struct LixteenUahDrawMenuItem
    {
        DRAWITEMSTRUCT     dis;
        LixteenUahMenu     um;
        LixteenUahMenuItem umi;
    };

    HWND                      hwnd = static_cast<HWND>( aHwnd );
    const LIXTEEN_UI_PALETTE& pal  = LixteenGetActiveUiPalette();

    if( aMsg == kWmUahDrawMenu )
    {
        const auto* pMenu = reinterpret_cast<const LixteenUahMenu*>( aLParam );
        if( !pMenu || !pMenu->hmenu || !pMenu->hdc )
        {
            return false;
        }

        MENUBARINFO mbi{};
        mbi.cbSize = sizeof( mbi );
        if( !::GetMenuBarInfo( hwnd, OBJID_MENU, 0, &mbi ) )
        {
            return false;
        }

        RECT rcWin{};
        if( !::GetWindowRect( hwnd, &rcWin ) )
        {
            return false;
        }

        RECT rcBar{};
        rcBar.left   = mbi.rcBar.left - rcWin.left;
        rcBar.top    = mbi.rcBar.top - rcWin.top;
        rcBar.right  = mbi.rcBar.right - rcWin.left;
        rcBar.bottom = mbi.rcBar.bottom - rcWin.top + 1;

        static COLORREF s_cachedBarBgCol   = CLR_INVALID;
        static HBRUSH   s_cachedBarBgBrush = nullptr;
        static COLORREF s_cachedHlCol      = CLR_INVALID;
        static HPEN     s_cachedHlPen      = nullptr;
        const COLORREF  wantBgCol          = ToColorRef( pal.chromeBg );
        const COLORREF  wantHlCol          = ToColorRef( pal.hairline );
        if( !s_cachedBarBgBrush || s_cachedBarBgCol != wantBgCol )
        {
            if( s_cachedBarBgBrush )
                ::DeleteObject( s_cachedBarBgBrush );
            s_cachedBarBgBrush = ::CreateSolidBrush( wantBgCol );
            s_cachedBarBgCol   = wantBgCol;
        }
        if( !s_cachedHlPen || s_cachedHlCol != wantHlCol )
        {
            if( s_cachedHlPen )
                ::DeleteObject( s_cachedHlPen );
            s_cachedHlPen = ::CreatePen( PS_SOLID, 1, wantHlCol );
            s_cachedHlCol = wantHlCol;
        }
        ::FillRect( pMenu->hdc, &rcBar, s_cachedBarBgBrush );

        // Whisper-clean macOS Sequoia bottom separator hairline under menu bar
        HGDIOBJ oldPen = ::SelectObject( pMenu->hdc, s_cachedHlPen );
        ::MoveToEx( pMenu->hdc, rcBar.left, rcBar.bottom - 1, nullptr );
        ::LineTo( pMenu->hdc, rcBar.right, rcBar.bottom - 1 );
        if( oldPen )
            ::SelectObject( pMenu->hdc, oldPen );

        if( aOutResult )
        {
            *aOutResult = 0;
        }
        return true;
    }

    const auto* pUah = reinterpret_cast<const LixteenUahDrawMenuItem*>( aLParam );
    if( !pUah || !pUah->um.hmenu || !pUah->dis.hDC )
    {
        return false;
    }

    HDC        hdc    = pUah->dis.hDC;
    const RECT rcItem = pUah->dis.rcItem;
    const int  iw     = rcItem.right - rcItem.left;
    const int  ih     = rcItem.bottom - rcItem.top;

    const bool selected = ( pUah->dis.itemState & ODS_SELECTED ) != 0;
    const bool hot      = ( pUah->dis.itemState & ODS_HOTLIGHT ) != 0;
    const bool disabled = ( pUah->dis.itemState & ( ODS_DISABLED | ODS_GRAYED ) ) != 0;

    if( iw > 0 && ih > 0 )
    {
        auto ensureMenuBarFont = [&]( HDC aRefDc )
        {
            const int  curScaleKey = LixteenGetUiFontTenths();
            const UINT winDpi      = hwnd ? ::GetDpiForWindow( hwnd ) : 0u;
            const int  curDpi      = ( winDpi >= 72u && winDpi <= 480u )
                                         ? static_cast<int>( winDpi )
                                         : std::max( 96, static_cast<int>( ::GetDeviceCaps( aRefDc, LOGPIXELSY ) ) );
            const double pt        = std::min( std::max( 8.5, LixteenGetUiBaseFontPt() - 1.5 ), 9.5 );
            const int    wantPx    = std::clamp(
                static_cast<int>( std::lround( pt * static_cast<double>( curDpi ) / 72.0 ) ),
                10, std::max( 10, ih - 5 ) );
            static int s_cachedMenuBarPx = 0;
            if( !g_cachedMenuBarFont || g_cachedMenuBarScaleKey != curScaleKey ||
                g_cachedMenuBarDpi != curDpi || s_cachedMenuBarPx != wantPx )
            {
                if( g_cachedMenuBarFont )
                {
                    ::DeleteObject( g_cachedMenuBarFont );
                    g_cachedMenuBarFont = nullptr;
                }
                LOGFONTW lf{};
                lf.lfHeight            = -static_cast<LONG>( wantPx );
                const wxString face    = LixteenGetUiMediumFontFaceName();
                const wxString regFace = LixteenGetUiFontFaceName();
                lf.lfWeight            = ( face != regFace ) ? FW_NORMAL : FW_MEDIUM;
                lf.lfCharSet           = DEFAULT_CHARSET;
#ifdef CLEARTYPE_NATURAL_QUALITY
                lf.lfQuality           = CLEARTYPE_NATURAL_QUALITY;
#else
                lf.lfQuality           = CLEARTYPE_QUALITY;
#endif
                std::wcsncpy( lf.lfFaceName, face.wc_str(), LF_FACESIZE - 1 );
                lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
                g_cachedMenuBarFont     = ::CreateFontIndirectW( &lf );
                g_cachedMenuBarScaleKey = curScaleKey;
                g_cachedMenuBarDpi      = curDpi;
                s_cachedMenuBarPx       = wantPx;
            }
        };

        wchar_t       buf[256]{};
        MENUITEMINFOW mii{};
        mii.cbSize     = sizeof( mii );
        mii.fMask      = MIIM_STRING;
        mii.dwTypeData = buf;
        mii.cch        = static_cast<UINT>( sizeof( buf ) / sizeof( buf[0] ) - 1 );
        const bool hasText =
            ::GetMenuItemInfoW( pUah->um.hmenu, static_cast<UINT>( pUah->umi.iPosition ), TRUE, &mii ) &&
            mii.cch > 0;

        const bool drawPill = ( selected || hot ) && !disabled;
        const bool showHelpUpdateDot =
            hasText && !disabled &&
            g_updateBadgeAvailable.load( std::memory_order_relaxed ) &&
            ( g_updateBadgeMainHwnd.load( std::memory_order_relaxed ) == nullptr ||
              g_updateBadgeMainHwnd.load( std::memory_order_relaxed ) == aHwnd ) &&
            std::wcscmp( buf, L"帮助" ) == 0;

        if( !drawPill && !showHelpUpdateDot )
        {
            // Fast pure-GDI path for idle top-level menu items: zero wxBitmap / wxGraphicsContext!
            static COLORREF s_idleBgCol   = CLR_INVALID;
            static HBRUSH   s_idleBgBrush = nullptr;
            const COLORREF  wantCol       = ToColorRef( pal.chromeBg );
            if( !s_idleBgBrush || s_idleBgCol != wantCol )
            {
                if( s_idleBgBrush )
                    ::DeleteObject( s_idleBgBrush );
                s_idleBgBrush = ::CreateSolidBrush( wantCol );
                s_idleBgCol   = wantCol;
            }
            ::FillRect( hdc, &rcItem, s_idleBgBrush );
            if( hasText )
            {
                ensureMenuBarFont( hdc );
                HGDIOBJ oldFont = g_cachedMenuBarFont ? ::SelectObject( hdc, g_cachedMenuBarFont ) : nullptr;
                ::SetBkMode( hdc, TRANSPARENT );
                const wxColour txtCol = disabled ? pal.textSecondary : pal.textPrimary;
                ::SetTextColor( hdc, ToColorRef( txtCol ) );
                RECT rcText = rcItem;
                if( rcText.bottom > rcText.top + 1 )
                    --rcText.bottom;
                ::DrawTextW( hdc, buf, -1, &rcText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_HIDEPREFIX );
                if( oldFont )
                    ::SelectObject( hdc, oldFont );
            }
        }
        else
        {
            wxBitmap   bmp( iw, ih );
            wxMemoryDC memDc( bmp );
            if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                gc->SetBrush( wxBrush( pal.chromeBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRectangle( 0.0, 0.0, static_cast<double>( iw ), static_cast<double>( ih ) );

                if( drawPill )
                {
                    const wxColour pillCol = selected ? pal.accentBlue : pal.btnHoverBg;
                    gc->SetBrush( wxBrush( pillCol ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( 2.0, 2.0,
                                              std::max( 2.0, static_cast<double>( iw ) - 4.0 ),
                                              std::max( 2.0, static_cast<double>( ih ) - 5.0 ),
                                              6.0 );
                }
            }

            int measuredW = 0;
            int measuredH = 0;
            if( hasText )
            {
                ensureMenuBarFont( hdc );
                HDC     memHdc  = static_cast<HDC>( memDc.GetHDC() );
                HGDIOBJ oldFont = g_cachedMenuBarFont ? ::SelectObject( memHdc, g_cachedMenuBarFont ) : nullptr;
                ::SetBkMode( memHdc, TRANSPARENT );
                const wxColour txtCol = ( drawPill && selected ) ? *wxWHITE : pal.textPrimary;
                ::SetTextColor( memHdc, ToColorRef( txtCol ) );

                RECT  rcText{ 0, 0, iw, std::max( 1, ih - 1 ) };
                DWORD flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_HIDEPREFIX;
                ::DrawTextW( memHdc, buf, -1, &rcText, flags );

                if( showHelpUpdateDot )
                {
                    RECT rcMeas{ 0, 0, 0, 0 };
                    ::DrawTextW( memHdc, buf, -1, &rcMeas, DT_CALCRECT | DT_SINGLELINE | DT_HIDEPREFIX );
                    measuredW = rcMeas.right - rcMeas.left;
                    measuredH = rcMeas.bottom - rcMeas.top;
                }

                if( oldFont )
                {
                    ::SelectObject( memHdc, oldFont );
                }
            }

            if( showHelpUpdateDot )
            {
                if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
                {
                    gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                    const UINT   winDpi = hwnd ? ::GetDpiForWindow( hwnd ) : 96u;
                    const double scale  = std::clamp( static_cast<double>( winDpi ) / 96.0, 1.0, 3.0 );
                    const double dotD   = std::clamp( std::round( 6.5 * scale ), 6.0, 14.0 );
                    const double dotR   = dotD * 0.5;
                    const double textRight = ( static_cast<double>( iw ) + static_cast<double>( measuredW ) ) * 0.5;
                    const double textTop   = ( static_cast<double>( std::max( 1, ih - 1 ) ) - static_cast<double>( measuredH ) ) * 0.5;
                    const double cx = std::min( static_cast<double>( iw ) - dotR - 2.0 * scale,
                                                textRight + dotR * 0.55 + 1.0 * scale );
                    const double cy = std::max( dotR + 2.0 * scale,
                                                textTop + dotR * 0.35 );
                    const wxColour haloCol = drawPill ? ( selected ? pal.accentBlue : pal.btnHoverBg ) : pal.chromeBg;
                    const double   haloR   = dotR + 1.15 * scale;
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->SetBrush( wxBrush( haloCol ) );
                    gc->DrawEllipse( cx - haloR, cy - haloR, haloR * 2.0, haloR * 2.0 );
                    const wxColour dotCol = pal.dark ? wxColour( 255, 69, 58 ) : wxColour( 255, 59, 48 );
                    gc->SetBrush( wxBrush( dotCol ) );
                    gc->DrawEllipse( cx - dotR, cy - dotR, dotD, dotD );
                }
            }

            ::BitBlt( hdc, rcItem.left, rcItem.top, iw, ih, static_cast<HDC>( memDc.GetHDC() ), 0, 0, SRCCOPY );
        }
    }

    if( aOutResult )
    {
        *aOutResult = 0;
    }
    return true;
#else
    (void)aHwnd;
    (void)aMsg;
    (void)aLParam;
    (void)aOutResult;
    return false;
#endif
}

bool LixteenVerifyNativePopupMenuTheme( wxWindow*       aOwner,
                                      wxMenu*         aMenu,
                                      std::string*    aOutDiag,
                                      const wxString& aSavePngPath )
{
    (void)aOwner;
    (void)aMenu;
    (void)aSavePngPath;
    if( aOutDiag )
    {
        *aOutDiag = "autotest_disabled";
    }
    return false;
}

namespace
{
struct FloatingOverlayEntry
{
    void* owner = nullptr;
    void ( *fn )( void* ) = nullptr;
};

std::mutex& FloatingOverlayMutex()
{
    static std::mutex s_mtx;
    return s_mtx;
}

std::vector<FloatingOverlayEntry>& FloatingOverlayList()
{
    static std::vector<FloatingOverlayEntry> s_entries;
    return s_entries;
}
}  // namespace

void LixteenRegisterFloatingOverlayDismisser( void* aOwnerTag, void ( *aFn )( void* ) )
{
    if( !aOwnerTag || !aFn )
        return;
    std::lock_guard<std::mutex> lk( FloatingOverlayMutex() );
    auto&                       list = FloatingOverlayList();
    for( auto& e : list )
    {
        if( e.owner == aOwnerTag )
        {
            e.fn = aFn;
            return;
        }
    }
    list.push_back( { aOwnerTag, aFn } );
}

void LixteenUnregisterFloatingOverlayDismisser( void* aOwnerTag )
{
    if( !aOwnerTag )
        return;
    std::lock_guard<std::mutex> lk( FloatingOverlayMutex() );
    auto&                       list = FloatingOverlayList();
    list.erase( std::remove_if( list.begin(), list.end(),
                                [aOwnerTag]( const FloatingOverlayEntry& e )
                                { return e.owner == aOwnerTag; } ),
                list.end() );
}

void LixteenDismissAllFloatingOverlays()
{
    std::vector<FloatingOverlayEntry> snapshot;
    {
        std::lock_guard<std::mutex> lk( FloatingOverlayMutex() );
        snapshot = FloatingOverlayList();
    }
    for( const auto& e : snapshot )
    {
        if( e.fn )
        {
            e.fn( e.owner );
        }
    }
}


