#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/eventfilter.h>
#include <wx/graphics.h>
#include <wx/icon.h>
#include <wx/image.h>
#include <wx/popupwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/timer.h>
#include <wx/toplevel.h>
#include <wx/weakref.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <wx/msw/private.h>
#if wxCHECK_VERSION(3, 3, 0)
#include <wx/msw/darkmode.h>
#endif
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#endif
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace lixteen::wb
{

namespace mac_widgets_detail
{
inline void MixHash64(std::uint64_t& aHash, std::uint64_t aVal)
{
    aHash ^= aVal;
    aHash *= 1099511628211ULL;
}

inline std::uint64_t PackColourRgba(const wxColour& aCol)
{
    if (!aCol.IsOk())
    {
        return 0ULL;
    }
    return (static_cast<std::uint64_t>(aCol.Red()) << 24) |
           (static_cast<std::uint64_t>(aCol.Green()) << 16) |
           (static_cast<std::uint64_t>(aCol.Blue()) << 8) |
           static_cast<std::uint64_t>(aCol.Alpha()) |
           0x100000000ULL;
}

inline wxFont MakeUiFont(const wxWindow* /*aWin*/, wxFontWeight aWeight, int aDeltaPt = 0)
{
    // Align custom Mac controls (buttons, segmented tabs, status badges) to the crisp CONTROL
    // scale (basePt - 0.8) while faithfully preserving Regular (400), Medium (500), and Bold (700).
    return LixteenMakeUiFont(aWeight, static_cast<double>(aDeltaPt) - 0.8);
}

inline wxBitmap CreatePaintCacheBitmap(const wxWindow* aWin, const wxSize& aLogicalSize)
{
    wxBitmap bmp;
#ifdef __WXOSX__
    const double scale = aWin ? std::max(1.0, aWin->GetContentScaleFactor()) : 1.0;
    bmp.CreateWithDIPSize(aLogicalSize, scale, wxBITMAP_SCREEN_DEPTH);
#else
    (void)aWin;
    bmp.Create(aLogicalSize.x, aLogicalSize.y, 24);
#endif
    return bmp;
}

inline std::uint64_t PaintCacheScaleKey(const wxWindow* aWin)
{
#ifdef __WXOSX__
    const double scale = aWin ? std::max(1.0, aWin->GetContentScaleFactor()) : 1.0;
    return static_cast<std::uint64_t>(std::lround(scale * 100.0));
#else
    return aWin ? static_cast<std::uint64_t>(aWin->FromDIP(100)) : 100ULL;
#endif
}

struct CrispTextRun
{
    wxString text;
    wxFont   font;
    wxColour color;
    int      x = 0;
    int      y = 0;
};

inline void DrawCrispTextRuns(wxDC& aDc, const std::vector<CrispTextRun>& aRuns)
{
    if (aRuns.empty())
    {
        return;
    }
    aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
    for (const auto& run : aRuns)
    {
        if (run.text.IsEmpty())
        {
            continue;
        }
        aDc.SetFont(run.font);
        aDc.SetTextForeground(run.color);
        aDc.DrawText(run.text, run.x, run.y);
    }
}

inline void StrokePts(wxGraphicsContext& aGc, std::initializer_list<wxPoint2DDouble> aPts)
{
    if (aPts.size() < 2)
    {
        return;
    }
    aGc.StrokeLines(aPts.size(), aPts.begin());
}

inline void ResolveSemanticTintColours(const MacThemePalette& aPal,
                                MacSemanticTint aTint,
                                wxColour& aOutMain,
                                wxColour& aOutSoftBg,
                                wxColour& aOutSoftFg)
{
    switch (aTint)
    {
        case MacSemanticTint::Blue:
            aOutMain   = aPal.accentBlue;
            aOutSoftBg = aPal.accentBlueSoftBg;
            aOutSoftFg = aPal.accentBlueSoftFg;
            return;
        case MacSemanticTint::Teal:
            aOutMain   = aPal.accentTeal;
            aOutSoftBg = aPal.accentTealSoftBg;
            aOutSoftFg = aPal.accentTealSoftFg;
            return;
        case MacSemanticTint::Amber:
            aOutMain   = aPal.accentAmber;
            aOutSoftBg = aPal.accentAmberSoftBg;
            aOutSoftFg = aPal.accentAmberSoftFg;
            return;
        case MacSemanticTint::Green:
            aOutMain   = aPal.accentGreen;
            aOutSoftBg = aPal.accentGreenSoftBg;
            aOutSoftFg = aPal.accentGreenSoftFg;
            return;
        case MacSemanticTint::Red:
            aOutMain   = aPal.accentRed;
            aOutSoftBg = aPal.accentRedSoftBg;
            aOutSoftFg = aPal.accentRedSoftFg;
            return;
        case MacSemanticTint::Violet:
            aOutMain   = aPal.accentViolet;
            aOutSoftBg = aPal.accentVioletSoftBg;
            aOutSoftFg = aPal.accentVioletSoftFg;
            return;
        case MacSemanticTint::Copper:
            aOutMain   = aPal.accentCopper;
            aOutSoftBg = aPal.accentCopperSoftBg;
            aOutSoftFg = aPal.accentCopperSoftFg;
            return;
        case MacSemanticTint::None:
        default:
            aOutMain   = aPal.accent;
            aOutSoftBg = aPal.accentSoftBg;
            aOutSoftFg = aPal.accentSoftFg;
            return;
    }
}

inline wxColour BlendCol(const wxColour& aA, const wxColour& aB, double aT)
{
    const double t = std::clamp(aT, 0.0, 1.0);
    auto mix = [&](int aC0, int aC1) -> unsigned char
    {
        return static_cast<unsigned char>(std::clamp(
            static_cast<int>(std::lround(aC0 + (aC1 - aC0) * t)), 0, 255));
    };
    return wxColour(mix(aA.Red(), aB.Red()),
                    mix(aA.Green(), aB.Green()),
                    mix(aA.Blue(), aB.Blue()));
}

inline LIXTEEN_THEME_MODE ResolveModeFromBool(bool aDark)
{
    if (aDark)
    {
        return LIXTEEN_THEME_MODE::DARK;
    }
    return (LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::EYECARE)
               ? LIXTEEN_THEME_MODE::EYECARE
               : LIXTEEN_THEME_MODE::LIGHT;
}

}  // namespace mac_widgets_detail
}  // namespace lixteen::wb
