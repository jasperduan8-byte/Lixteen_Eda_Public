#include "lixteen_msw_control_skins.h"

#include <lixteen_theme_bridge.h>

#ifdef __WXMSW__
#include <wx/anybutton.h>
#include <wx/app.h>
#include <wx/bitmap.h>
#include <wx/bmpbuttn.h>
#include <wx/bmpcbox.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/display.h>
#include <wx/eventfilter.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/msw/dc.h>
#include <wx/msw/private.h>
#include <wx/notebook.h>
#include <wx/popupwin.h>
#include <wx/propgrid/propgrid.h>
#include <wx/radiobut.h>
#include <wx/textctrl.h>
#include <wx/toplevel.h>
#include <wx/weakref.h>
#include <wx/window.h>

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

namespace lixteen::theme_detail
{

static inline COLORREF ToColorRef( const wxColour& aCol )
{
    return RGB( aCol.Red(), aCol.Green(), aCol.Blue() );
}

static inline UINT GetHwndDpi( HWND aHwnd )
{
    if( aHwnd )
    {
        const UINT d = ::GetDpiForWindow( aHwnd );
        if( d >= 72u && d <= 480u )
        {
            return d;
        }
    }
    return 96u;
}

static inline int ScaleDpi( int aDip, UINT aDpi )
{
    return ::MulDiv( aDip, static_cast<int>( aDpi ), 96 );
}

static inline double ScaleDpiF( double aDip, UINT aDpi )
{
    return aDip * ( static_cast<double>( aDpi ) / 96.0 );
}

static bool IsInsideCompactGrid( HWND aHwnd )
{
    wxWindow* cur = wxFindWinFromHandle( aHwnd );
    cur = cur ? cur->GetParent() : nullptr;
    for( int depth = 0; cur && depth < 5; ++depth, cur = cur->GetParent() )
    {
        if( wxDynamicCast( cur, wxGrid ) || wxDynamicCast( cur, wxPropertyGrid ) )
        {
            return true;
        }
    }
    return false;
}

wxColour ShiftRgb( const wxColour& aCol, int aDelta )
{
    auto cl = []( int v ) -> unsigned char
    {
        return static_cast<unsigned char>( std::clamp( v, 0, 255 ) );
    };
    return wxColour( cl( static_cast<int>( aCol.Red() ) + aDelta ),
                     cl( static_cast<int>( aCol.Green() ) + aDelta ),
                     cl( static_cast<int>( aCol.Blue() ) + aDelta ),
                     aCol.Alpha() );
}

bool IsSaturatedAccentColour( const wxColour& aCol )
{
    if( !aCol.IsOk() )
    {
        return false;
    }
    const int r = aCol.Red();
    const int g = aCol.Green();
    const int b = aCol.Blue();
    const int mx = std::max( { r, g, b } );
    const int mn = std::min( { r, g, b } );
    return ( mx - mn ) >= 48;
}

wxColour ResolveAppleParentBg( HWND aHwnd, const LIXTEEN_UI_PALETTE& aPal )
{
    wxWindow* win = wxFindWinFromHandle( aHwnd );
    wxWindow* cur = win ? win->GetParent() : nullptr;
    for( int depth = 0; cur && depth < 6; ++depth, cur = cur->GetParent() )
    {
        if( cur->GetName() == wxS( "LixteenMacCard" ) )
        {
            return aPal.cardBg;
        }
        if( cur->UseBgCol() && cur->GetBackgroundColour().IsOk() )
        {
            return cur->GetBackgroundColour();
        }
    }
    return aPal.chromeBg;
}

std::wstring StripLegacyMnemonicSuffix( const wchar_t* aText, int aLen )
{
    if( !aText || aLen <= 0 )
    {
        return {};
    }
    std::wstring s( aText, static_cast<size_t>( aLen ) );
    // Strip archaic Windows dialog suffix like " (O)", " (&O)", "(C)", "(&H)" while keeping
    // the underlying Win32 text untouched so Alt+O / Alt+C / Alt+H accelerators still work.
    while( !s.empty() && s.back() == L' ' )
    {
        s.pop_back();
    }
    if( s.size() >= 4 && s.back() == L')' )
    {
        const size_t openPos = s.rfind( L'(' );
        if( openPos != std::wstring::npos && openPos > 0 )
        {
            const std::wstring inner = s.substr( openPos + 1, s.size() - openPos - 2 );
            bool isAccel = false;
            if( inner.size() == 1 && ( ( inner[0] >= L'A' && inner[0] <= L'Z' ) ||
                                       ( inner[0] >= L'a' && inner[0] <= L'z' ) ) )
            {
                isAccel = true;
            }
            else if( inner.size() == 2 && inner[0] == L'&' &&
                     ( ( inner[1] >= L'A' && inner[1] <= L'Z' ) ||
                       ( inner[1] >= L'a' && inner[1] <= L'z' ) ) )
            {
                isAccel = true;
            }
            if( isAccel )
            {
                s.erase( openPos );
                while( !s.empty() && s.back() == L' ' )
                {
                    s.pop_back();
                }
            }
        }
    }
    return s;
}

bool ShouldSkipAppleSkin( HWND aHwnd )
{
    wxWindow* w = wxFindWinFromHandle( aHwnd );
    if( !w )
    {
        return false;
    }
    const wxString name = w->GetName();
    if( name == wxS( "LixteenSkipTheme" ) ||
        name == wxS( "LixteenSkipAppleSkin" ) ||
        name.Find( wxS( "Swatch" ) ) != wxNOT_FOUND )
    {
        return true;
    }
    return false;
}

struct ThreadGdiScratchSurface
{
    HDC     dc   = nullptr;
    HBITMAP bmp  = nullptr;
    int     capW = 0;
    int     capH = 0;

    HDC Acquire( HDC aRefDc, int aMinW, int aMinH, HGDIOBJ* aOutOldBmp )
    {
        if( aOutOldBmp )
            *aOutOldBmp = nullptr;
        if( !aRefDc || aMinW <= 0 || aMinH <= 0 )
            return nullptr;
        if( !dc )
            dc = ::CreateCompatibleDC( aRefDc );
        if( !dc )
            return nullptr;
        if( !bmp || capW < aMinW || capH < aMinH )
        {
            const int nextW = std::max( capW, ( aMinW + 255 ) & ~255 );
            const int nextH = std::max( capH, ( aMinH + 63 ) & ~63 );
            if( bmp )
            {
                ::DeleteObject( bmp );
                bmp = nullptr;
            }
            bmp  = ::CreateCompatibleBitmap( aRefDc, nextW, nextH );
            capW = bmp ? nextW : 0;
            capH = bmp ? nextH : 0;
        }
        if( !bmp )
            return nullptr;
        HGDIOBJ old = ::SelectObject( dc, bmp );
        if( aOutOldBmp )
            *aOutOldBmp = old;
        return dc;
    }

    ~ThreadGdiScratchSurface()
    {
        if( bmp )
            ::DeleteObject( bmp );
        if( dc )
            ::DeleteDC( dc );
    }
};

static ThreadGdiScratchSurface& GetThreadScratchSurface()
{
    thread_local ThreadGdiScratchSurface tl_surface;
    return tl_surface;
}

static void BlitHorizontal3Slice( HDC aDstDc,
                                  int aDstW,
                                  int aDstH,
                                  const wxBitmap& aSpriteBmp,
                                  int aCapLeftW,
                                  int aMidSrcW,
                                  int aCapRightW )
{
    wxMemoryDC srcMem( const_cast<wxBitmap&>( aSpriteBmp ) );
    HDC        srcHdc = static_cast<HDC>( srcMem.GetHDC() );
    if( !srcHdc || !aDstDc )
        return;
    const int spriteW = aCapLeftW + aMidSrcW + aCapRightW;
    if( aDstW <= aCapLeftW + aCapRightW )
    {
        const int leftPart  = aDstW / 2;
        const int rightPart = aDstW - leftPart;
        ::BitBlt( aDstDc, 0, 0, leftPart, aDstH, srcHdc, 0, 0, SRCCOPY );
        ::BitBlt( aDstDc, leftPart, 0, rightPart, aDstH, srcHdc, spriteW - rightPart, 0, SRCCOPY );
    }
    else
    {
        const int prevMode = ::SetStretchBltMode( aDstDc, COLORONCOLOR );
        const int midDstW  = aDstW - aCapLeftW - aCapRightW;
        ::BitBlt( aDstDc, 0, 0, aCapLeftW, aDstH, srcHdc, 0, 0, SRCCOPY );
        ::StretchBlt( aDstDc, aCapLeftW, 0, midDstW, aDstH,
                      srcHdc, aCapLeftW, 0, aMidSrcW, aDstH, SRCCOPY );
        ::BitBlt( aDstDc, aDstW - aCapRightW, 0, aCapRightW, aDstH,
                  srcHdc, spriteW - aCapRightW, 0, SRCCOPY );
        ::SetStretchBltMode( aDstDc, prevMode );
    }
    srcMem.SelectObject( wxNullBitmap );
}

struct AppleCtrlState
{
    bool hovered       = false;
    bool pressed       = false;
    bool trackingMouse = false;
    bool popupOpen     = false;
    int  lastFontH     = -1;

    // Reusable GDI backbuffer for Edit client-area keystroke/caret painting (0 allocs per keystroke)
    HDC     clientMemDc  = nullptr;
    HBITMAP clientMemBmp = nullptr;
    int     clientBmpW   = 0;
    int     clientBmpH   = 0;

    // 3-state (0=idle, 1=hover, 2=focused) cached NC rounded frame bitmaps
    wxBitmap      ncCacheBmp[3];
    int           ncCacheW[3]   = { 0, 0, 0 };
    int           ncCacheH[3]   = { 0, 0, 0 };
    std::uint64_t ncCacheKey[3] = { 0, 0, 0 };

    ~AppleCtrlState()
    {
        if( clientMemBmp )
        {
            ::DeleteObject( clientMemBmp );
            clientMemBmp = nullptr;
        }
        if( clientMemDc )
        {
            ::DeleteDC( clientMemDc );
            clientMemDc = nullptr;
        }
    }
};

void EnsureTrackMouseLeave( HWND aHwnd, AppleCtrlState* aState )
{
    if( !aState || aState->trackingMouse )
    {
        return;
    }
    TRACKMOUSEEVENT tme{};
    tme.cbSize    = sizeof( tme );
    tme.dwFlags   = TME_LEAVE;
    tme.hwndTrack = aHwnd;
    if( ::TrackMouseEvent( &tme ) )
    {
        aState->trackingMouse = true;
    }
}

void DrawAppleFocusRing( wxGraphicsContext* aGc,
                         double             aX,
                         double             aY,
                         double             aW,
                         double             aH,
                         double             aRadius,
                         const wxColour&    aAccent,
                         bool               aDark )
{
    const wxColour ringCol( aAccent.Red(), aAccent.Green(), aAccent.Blue(), aDark ? 96 : 66 );
    aGc->SetBrush( *wxTRANSPARENT_BRUSH );
    aGc->SetPen( wxPen( ringCol, 3.0 ) );
    aGc->DrawRoundedRectangle( aX, aY, aW, aH, aRadius );
}

// ============================================================================
// 1. Apple macOS Rounded Single-Line Text Input Subclass (Edit / wxTextCtrl)
// ============================================================================
constexpr UINT_PTR kAppleEditSubclassId = 0x4C584501u;

int MeasureEditFontHeight( HWND aHwnd )
{
    int textH = 15;
    if( HDC hdc = ::GetDC( aHwnd ) )
    {
        HFONT   hFont = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
        HGDIOBJ old   = hFont ? ::SelectObject( hdc, hFont ) : nullptr;
        TEXTMETRICW tm{};
        if( ::GetTextMetricsW( hdc, &tm ) && tm.tmHeight > 4 )
        {
            textH = tm.tmHeight;
        }
        if( old )
        {
            ::SelectObject( hdc, old );
        }
        ::ReleaseDC( aHwnd, hdc );
    }
    return textH;
}

wxColour ResolveAppleEditFillBg( HWND aHwnd )
{
    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                enabled  = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const bool                readOnly = ( style & ES_READONLY ) != 0;

    if( wxWindow* w = wxFindWinFromHandle( aHwnd ) )
    {
        if( w->UseBgCol() && w->GetBackgroundColour().IsOk() )
        {
            return w->GetBackgroundColour();
        }
    }

    if( !enabled || readOnly )
    {
        if( pal.dark )
        {
            return wxColour( 28, 32, 40 );
        }
        if( pal.mode == LIXTEEN_THEME_MODE::EYECARE )
        {
            return wxColour( 232, 238, 234 );
        }
        const COLORREF sysFace = ::GetSysColor( COLOR_3DFACE );
        return wxColour( GetRValue( sysFace ), GetGValue( sysFace ), GetBValue( sysFace ) );
    }

    return pal.inputBg;
}

void EraseAppleEditInnerBorder( HDC aDc, const RECT& aRc, HBRUSH aFillBrush )
{
    if( !aDc || !aFillBrush )
    {
        return;
    }
    const int w = aRc.right - aRc.left;
    const int h = aRc.bottom - aRc.top;
    if( w <= 2 || h <= 2 )
    {
        return;
    }
    // comctl32 Edit latches ped->fBorder during WM_NCCREATE when WS_BORDER was set,
    // and in unthemed mode SLPaint draws a 1px COLOR_WINDOWFRAME (#646464) rectangle
    // directly around the perimeter of rcClient. Erase those 4 1px edges cleanly.
    const int bx = std::max( 1, ::GetSystemMetrics( SM_CXBORDER ) );
    const int by = std::max( 1, ::GetSystemMetrics( SM_CYBORDER ) );
    RECT      topRc{ aRc.left, aRc.top, aRc.right, aRc.top + by };
    RECT      botRc{ aRc.left, aRc.bottom - by, aRc.right, aRc.bottom };
    RECT      lftRc{ aRc.left, aRc.top, aRc.left + bx, aRc.bottom };
    RECT      rgtRc{ aRc.right - bx, aRc.top, aRc.right, aRc.bottom };
    ::FillRect( aDc, &topRc, aFillBrush );
    ::FillRect( aDc, &botRc, aFillBrush );
    ::FillRect( aDc, &lftRc, aFillBrush );
    ::FillRect( aDc, &rgtRc, aFillBrush );
}

void PaintAppleEditNcFrame( HWND aHwnd, HDC aWinDc, AppleCtrlState* aState )
{
    if( !aWinDc )
    {
        return;
    }

    RECT winRc{};
    RECT cliRc{};
    if( !::GetWindowRect( aHwnd, &winRc ) || !::GetClientRect( aHwnd, &cliRc ) )
    {
        return;
    }
    const int winW = winRc.right - winRc.left;
    const int winH = winRc.bottom - winRc.top;
    if( winW <= 4 || winH <= 4 )
    {
        return;
    }

    POINT cliPts[2] = { { cliRc.left, cliRc.top }, { cliRc.right, cliRc.bottom } };
    ::MapWindowPoints( aHwnd, nullptr, cliPts, 2 );
    RECT cliInWin{
        cliPts[0].x - winRc.left,
        cliPts[0].y - winRc.top,
        cliPts[1].x - winRc.left,
        cliPts[1].y - winRc.top
    };

    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                enabled  = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const bool                readOnly = ( style & ES_READONLY ) != 0;
    const bool                focused  = enabled && ( ::GetFocus() == aHwnd );
    const bool                hovered  = enabled && aState && aState->hovered;
    const wxColour            fillBg   = ResolveAppleEditFillBg( aHwnd );

    const int     slotIdx   = ( focused && !readOnly ) ? 2 : ( ( hovered && !readOnly ) ? 1 : 0 );
    const double  rad       = std::clamp( static_cast<double>( winH ) * 0.28, 5.0, 8.0 );
    const int     capW      = std::max( 12, static_cast<int>( std::ceil( rad ) ) + 6 );
    const int     midSrcW   = 8;
    const int     spriteW   = capW * 2 + midSrcW;
    const bool    use3Slice = ( winW >= spriteW );
    const int     renderW   = use3Slice ? spriteW : winW;

    std::uint64_t ncKey   = 14695981039346656037ULL;
    auto          mixNc   = [&]( std::uint64_t v ) {
        ncKey ^= v;
        ncKey *= 1099511628211ULL;
    };
    mixNc( static_cast<std::uint64_t>( pal.mode ) );
    mixNc( static_cast<std::uint64_t>( parentBg.GetRGBA() ) );
    mixNc( static_cast<std::uint64_t>( fillBg.GetRGBA() ) );
    mixNc( ( enabled ? 1ULL : 0ULL ) | ( readOnly ? 2ULL : 0ULL ) | ( focused ? 4ULL : 0ULL ) |
           ( hovered ? 8ULL : 0ULL ) | ( use3Slice ? 16ULL : 0ULL ) );

    wxBitmap  localBmp;
    wxBitmap* targetBmp = &localBmp;
    bool      cacheHit  = false;
    if( aState )
    {
        targetBmp = &aState->ncCacheBmp[slotIdx];
        if( targetBmp->IsOk() &&
            aState->ncCacheW[slotIdx] == renderW &&
            aState->ncCacheH[slotIdx] == winH &&
            aState->ncCacheKey[slotIdx] == ncKey )
        {
            cacheHit = true;
        }
    }

    if( !cacheHit )
    {
        *targetBmp = wxBitmap( renderW, winH );
        wxMemoryDC memDc( *targetBmp );
        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            // Blend outer corners cleanly into parent surface
            gc->SetBrush( wxBrush( parentBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRectangle( 0.0, 0.0, static_cast<double>( renderW ), static_cast<double>( winH ) );

            const double inset = 1.5;
            const double rw    = std::max( 2.0, static_cast<double>( renderW ) - 2.0 * inset );
            const double rh    = std::max( 2.0, static_cast<double>( winH ) - 2.0 * inset );

            if( focused && !readOnly )
            {
                DrawAppleFocusRing( gc.get(), inset, inset, rw, rh, rad, pal.accentBlue, pal.dark );
            }

            // Light/EyeCare subtle bottom elevation lip (macOS NSTextField signature)
            if( !pal.dark && !focused )
            {
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( wxColour( 0, 0, 0, 14 ), 1.0 ) );
                gc->DrawRoundedRectangle( inset, inset + 0.6, rw, rh, rad );
            }

            // Fill rounded input capsule
            gc->SetBrush( wxBrush( fillBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

            // Inner top subtle recess hairline for tactile depth
            if( !pal.dark && enabled && !readOnly && !focused )
            {
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( wxColour( 0, 0, 0, 10 ), 1.0 ) );
                gc->DrawRoundedRectangle( inset + 0.6, inset + 0.6, std::max( 1.0, rw - 1.2 ),
                                          std::max( 1.0, rh - 1.2 ), std::max( 2.0, rad - 0.6 ) );
            }

            // Crisp anti-aliased rounded border
            wxColour borderCol;
            double   borderW = 1.0;
            if( focused && !readOnly )
            {
                borderCol = pal.accentBlue;
                borderW   = 1.35;
            }
            else if( hovered && !readOnly )
            {
                borderCol = pal.dark ? wxColour( 98, 98, 104 )
                                     : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE ? wxColour( 154, 174, 162 )
                                                                                 : wxColour( 178, 178, 186 ) );
                borderW = 1.15;
            }
            else
            {
                borderCol = pal.dark ? wxColour( 62, 62, 68 )
                                     : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE ? wxColour( 188, 200, 192 )
                                                                                 : wxColour( 210, 210, 216 ) );
                if( !enabled )
                {
                    borderCol = pal.dark ? wxColour( 48, 48, 52 ) : wxColour( 224, 224, 230 );
                }
            }
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( borderCol, borderW ) );
            gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );
        }
        memDc.SelectObject( wxNullBitmap );
        if( aState )
        {
            aState->ncCacheW[slotIdx]   = renderW;
            aState->ncCacheH[slotIdx]   = winH;
            aState->ncCacheKey[slotIdx] = ncKey;
        }
    }

    const int saved = ::SaveDC( aWinDc );
    if( cliInWin.right > cliInWin.left && cliInWin.bottom > cliInWin.top )
    {
        ::ExcludeClipRect( aWinDc, cliInWin.left, cliInWin.top, cliInWin.right, cliInWin.bottom );
    }
    if( use3Slice )
    {
        HGDIOBJ oldScratch = nullptr;
        if( HDC scratchDc = GetThreadScratchSurface().Acquire( aWinDc, winW, winH, &oldScratch ) )
        {
            BlitHorizontal3Slice( scratchDc, winW, winH, *targetBmp, capW, midSrcW, capW );
            ::BitBlt( aWinDc, 0, 0, winW, winH, scratchDc, 0, 0, SRCCOPY );
            if( oldScratch )
                ::SelectObject( scratchDc, oldScratch );
        }
        else
        {
            BlitHorizontal3Slice( aWinDc, winW, winH, *targetBmp, capW, midSrcW, capW );
        }
    }
    else
    {
        wxMemoryDC blitDc( *targetBmp );
        ::BitBlt( aWinDc, 0, 0, winW, winH, static_cast<HDC>( blitDc.GetHDC() ), 0, 0, SRCCOPY );
    }
    if( saved )
    {
        ::RestoreDC( aWinDc, saved );
    }
}

LRESULT CALLBACK AppleEditSubclassProc( HWND      aHwnd,
                                        UINT      aMsg,
                                        WPARAM    aWParam,
                                        LPARAM    aLParam,
                                        UINT_PTR  aIdSubclass,
                                        DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleCtrlState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleEditSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_NCCALCSIZE && aLParam != 0 )
    {
        RECT* rc = ( aWParam == TRUE )
            ? &reinterpret_cast<NCCALCSIZE_PARAMS*>( aLParam )->rgrc[0]
            : reinterpret_cast<RECT*>( aLParam );
        const int winW = rc->right - rc->left;
        const int winH = rc->bottom - rc->top;
        if( winW > 14 && winH > 10 )
        {
            int textH = ( st && st->lastFontH > 4 ) ? st->lastFontH : 0;
            if( textH <= 4 )
            {
                textH = MeasureEditFontHeight( aHwnd );
                if( st )
                    st->lastFontH = textH;
            }
            const int padX   = std::clamp( winW / 16, 4, 7 );
            int       padTop = ( winH - textH ) / 2;
            if( padTop < 3 )
            {
                padTop = 3;
            }
            int padBot = winH - textH - padTop;
            if( padBot < 3 )
            {
                padBot = 3;
            }
            if( padTop + padBot >= winH - 6 )
            {
                padTop = 2;
                padBot = 2;
            }
            rc->left   += padX;
            rc->right  -= padX;
            rc->top    += padTop;
            rc->bottom -= padBot;
            return 0;
        }
    }

    if( aMsg == WM_NCPAINT )
    {
        if( HDC winDc = ::GetWindowDC( aHwnd ) )
        {
            PaintAppleEditNcFrame( aHwnd, winDc, st );
            ::ReleaseDC( aHwnd, winDc );
        }
        return 0;
    }

    if( aMsg == WM_PAINT )
    {
        RECT cliRc{};
        if( aWParam == 0 && ::GetClientRect( aHwnd, &cliRc ) )
        {
            const int cw = cliRc.right - cliRc.left;
            const int ch = cliRc.bottom - cliRc.top;
            if( cw > 2 && ch > 2 )
            {
                const bool hasCaret = ( ::GetFocus() == aHwnd );
                if( hasCaret )
                {
                    ::HideCaret( aHwnd );
                }
                PAINTSTRUCT ps{};
                HDC         hdc = ::BeginPaint( aHwnd, &ps );
                if( hdc )
                {
                    HDC     memDc      = nullptr;
                    HBITMAP memBmp     = nullptr;
                    bool    ownScratch = false;
                    if( st )
                    {
                        if( !st->clientMemDc )
                        {
                            st->clientMemDc = ::CreateCompatibleDC( hdc );
                        }
                        if( st->clientMemDc && ( !st->clientMemBmp || st->clientBmpW < cw || st->clientBmpH < ch ) )
                        {
                            const int capW = std::max( st->clientBmpW, ( cw + 127 ) & ~127 );
                            const int capH = std::max( st->clientBmpH, ( ch + 31 ) & ~31 );
                            if( st->clientMemBmp )
                            {
                                ::DeleteObject( st->clientMemBmp );
                                st->clientMemBmp = nullptr;
                            }
                            st->clientMemBmp = ::CreateCompatibleBitmap( hdc, capW, capH );
                            st->clientBmpW   = st->clientMemBmp ? capW : 0;
                            st->clientBmpH   = st->clientMemBmp ? capH : 0;
                        }
                        memDc  = st->clientMemDc;
                        memBmp = st->clientMemBmp;
                    }
                    else
                    {
                        memDc      = ::CreateCompatibleDC( hdc );
                        memBmp     = memDc ? ::CreateCompatibleBitmap( hdc, cw, ch ) : nullptr;
                        ownScratch = true;
                    }
                    const wxColour fillBg = ResolveAppleEditFillBg( aHwnd );
                    HBRUSH         fillBr = ::CreateSolidBrush( ToColorRef( fillBg ) );
                    if( memDc && memBmp )
                    {
                        HGDIOBJ oldBmp = ::SelectObject( memDc, memBmp );
                        if( fillBr )
                        {
                            ::FillRect( memDc, &cliRc, fillBr );
                        }
                        ::DefSubclassProc( aHwnd, WM_PRINTCLIENT,
                                           reinterpret_cast<WPARAM>( memDc ),
                                           PRF_CLIENT | PRF_ERASEBKGND );
                        if( fillBr )
                        {
                            EraseAppleEditInnerBorder( memDc, cliRc, fillBr );
                        }
                        ::BitBlt( hdc, 0, 0, cw, ch, memDc, 0, 0, SRCCOPY );
                        ::SelectObject( memDc, oldBmp );
                    }
                    else
                    {
                        ::DefSubclassProc( aHwnd, WM_PRINTCLIENT,
                                           reinterpret_cast<WPARAM>( hdc ),
                                           PRF_CLIENT | PRF_ERASEBKGND );
                        if( fillBr )
                        {
                            EraseAppleEditInnerBorder( hdc, cliRc, fillBr );
                        }
                    }
                    if( fillBr )
                    {
                        ::DeleteObject( fillBr );
                    }
                    if( ownScratch )
                    {
                        if( memBmp )
                            ::DeleteObject( memBmp );
                        if( memDc )
                            ::DeleteDC( memDc );
                    }
                    ::EndPaint( aHwnd, &ps );
                }
                if( hasCaret )
                {
                    ::ShowCaret( aHwnd );
                }
                return 0;
            }
        }
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        if( aWParam != 0 && ::GetClientRect( aHwnd, &cliRc ) )
        {
            const wxColour fillBg = ResolveAppleEditFillBg( aHwnd );
            if( HBRUSH fillBr = ::CreateSolidBrush( ToColorRef( fillBg ) ) )
            {
                EraseAppleEditInnerBorder( reinterpret_cast<HDC>( aWParam ), cliRc, fillBr );
                ::DeleteObject( fillBr );
            }
        }
        return lr;
    }

    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        RECT          cliRc{};
        if( ::GetClientRect( aHwnd, &cliRc ) )
        {
            const wxColour fillBg = ResolveAppleEditFillBg( aHwnd );
            if( HBRUSH fillBr = ::CreateSolidBrush( ToColorRef( fillBg ) ) )
            {
                EraseAppleEditInnerBorder( reinterpret_cast<HDC>( aWParam ), cliRc, fillBr );
                ::DeleteObject( fillBr );
            }
        }
        return lr;
    }

    if( aMsg == WM_PRINT )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        if( aWParam != 0 )
        {
            HDC winDc = reinterpret_cast<HDC>( aWParam );
            if( ( aLParam & PRF_CLIENT ) != 0 )
            {
                RECT winRc{};
                RECT cliRc{};
                if( ::GetWindowRect( aHwnd, &winRc ) && ::GetClientRect( aHwnd, &cliRc ) )
                {
                    POINT cliPts[2] = { { cliRc.left, cliRc.top }, { cliRc.right, cliRc.bottom } };
                    ::MapWindowPoints( aHwnd, nullptr, cliPts, 2 );
                    RECT cliInWin{
                        cliPts[0].x - winRc.left,
                        cliPts[0].y - winRc.top,
                        cliPts[1].x - winRc.left,
                        cliPts[1].y - winRc.top
                    };
                    const wxColour fillBg = ResolveAppleEditFillBg( aHwnd );
                    if( HBRUSH fillBr = ::CreateSolidBrush( ToColorRef( fillBg ) ) )
                    {
                        EraseAppleEditInnerBorder( winDc, cliInWin, fillBr );
                        ::DeleteObject( fillBr );
                    }
                }
            }
            if( ( aLParam & PRF_NONCLIENT ) != 0 )
            {
                PaintAppleEditNcFrame( aHwnd, winDc, st );
            }
        }
        return lr;
    }

    if( aMsg == WM_SIZE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
        return lr;
    }

    if( aMsg == WM_MOUSEMOVE )
    {
        if( st && !st->hovered )
        {
            st->hovered = true;
            EnsureTrackMouseLeave( aHwnd, st );
            ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
        }
        else if( st )
        {
            EnsureTrackMouseLeave( aHwnd, st );
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hovered )
            {
                st->hovered = false;
                ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
            }
        }
    }
    else if( aMsg == WM_SETFOCUS || aMsg == WM_KILLFOCUS || aMsg == WM_ENABLE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::RedrawWindow( aHwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE );
        return lr;
    }
    else if( aMsg == WM_SETFONT )
    {
        const LRESULT lr   = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        const int     newH = MeasureEditFontHeight( aHwnd );
        if( !st || st->lastFontH != newH )
        {
            if( st )
                st->lastFontH = newH;
            ::SetWindowPos( aHwnd, nullptr, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED );
        }
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

bool InstallAppleEditSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return false;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleEditSubclassProc, kAppleEditSubclassId, &existing ) )
    {
        ::SetWindowTheme( aHwnd, L"", L"" );
        return true;
    }

    const LONG_PTR style   = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const LONG_PTR exStyle = ::GetWindowLongPtrW( aHwnd, GWL_EXSTYLE );

    wxWindow* wxWin = wxFindWinFromHandle( aHwnd );
    if( auto* tc = wxDynamicCast( wxWin, wxTextCtrl ) )
    {
        if( tc->IsMultiLine() || tc->GetBorder() == wxBORDER_NONE )
        {
            return false;
        }
    }
    else
    {
        if( ( style & ES_MULTILINE ) != 0 )
        {
            return false;
        }
        if( ( style & WS_BORDER ) == 0 && ( exStyle & WS_EX_CLIENTEDGE ) == 0 )
        {
            return false;
        }
    }

    if( HWND parentHwnd = ::GetParent( aHwnd ) )
    {
        wchar_t pcls[64]{};
        if( ::GetClassNameW( parentHwnd, pcls, 64 ) > 0 )
        {
            if( ::_wcsicmp( pcls, L"ComboBox" ) == 0 ||
                ::_wcsicmp( pcls, L"SysListView32" ) == 0 ||
                ::_wcsicmp( pcls, L"SysTreeView32" ) == 0 )
            {
                return false;
            }
        }
        if( wxWindow* pWin = wxFindWinFromHandle( parentHwnd ) )
        {
            if( pWin->GetName() == wxS( "LixteenMacInputShell" ) ||
                wxDynamicCast( pWin, wxPropertyGrid ) ||
                wxDynamicCast( pWin, wxGrid ) )
            {
                return false;
            }
            if( const wxClassInfo* ci = pWin->GetClassInfo(); ci && ci->GetClassName() )
            {
                if( wxStrcmp( ci->GetClassName(), wxS( "wxGridWindow" ) ) == 0 )
                {
                    return false;
                }
            }
        }
    }

    // Disable uxtheme square border override and strip Win32 hard borders so
    // WM_NCCALCSIZE + WM_NCPAINT exclusively drive our anti-aliased Apple capsule.
    ::SetWindowTheme( aHwnd, L"", L"" );
    if( ( exStyle & WS_EX_CLIENTEDGE ) != 0 )
    {
        ::SetWindowLongPtrW( aHwnd, GWL_EXSTYLE, exStyle & ~WS_EX_CLIENTEDGE );
    }
    if( ( style & WS_BORDER ) != 0 )
    {
        ::SetWindowLongPtrW( aHwnd, GWL_STYLE, style & ~WS_BORDER );
    }

    auto* st = new AppleCtrlState();
    if( !::SetWindowSubclass( aHwnd, &AppleEditSubclassProc, kAppleEditSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
        return false;
    }

    const UINT swpFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                          ( ::IsWindowVisible( aHwnd ) ? 0u : SWP_NOREDRAW );
    ::SetWindowPos( aHwnd, nullptr, 0, 0, 0, 0, swpFlags );
    return true;
}

// ============================================================================
// 2. Apple macOS Rounded Push Button Subclass (Button / wxButton)
// ============================================================================
constexpr UINT_PTR kAppleButtonSubclassId = 0x4C584202u;

void PaintAppleButton( HWND aHwnd, HDC aTargetDc, const AppleCtrlState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 2 || h <= 2 )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                enabled  = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const LRESULT             bmState  = ::SendMessageW( aHwnd, BM_GETSTATE, 0, 0 );
    const bool                pressed  = enabled && ( ( bmState & BST_PUSHED ) != 0 || ( aState && aState->pressed ) );
    const bool                hovered  = enabled && aState && aState->hovered;
    const bool                focused  = enabled && ( ::GetFocus() == aHwnd );

    wxWindow*    wxWin    = wxFindWinFromHandle( aHwnd );
    wxButton*    wxBtn    = wxDynamicCast( wxWin, wxButton );
    wxAnyButton* wxAnyBtn = wxDynamicCast( wxWin, wxAnyButton );
    const wxString winName = wxWin ? wxWin->GetName() : wxString();

    const bool isSoftBlue  = ( winName == wxS( "LixteenSoftBlueBtn" ) );
    const bool isSoftGreen = ( winName == wxS( "LixteenSoftGreenBtn" ) );
    bool       isAccent    = false;
    wxColour   accentBase  = pal.accentBlue;
    if( !isSoftBlue && !isSoftGreen )
    {
        if( wxAnyBtn && wxAnyBtn->UseBgCol() && IsSaturatedAccentColour( wxAnyBtn->GetBackgroundColour() ) )
        {
            isAccent   = true;
            accentBase = wxAnyBtn->GetBackgroundColour();
        }
        else if( ( style & BS_TYPEMASK ) == BS_DEFPUSHBUTTON ||
                 ( wxBtn && ( wxBtn->GetId() == wxID_OK || wxBtn->GetId() == wxID_YES ) ) )
        {
            isAccent   = true;
            accentBase = pal.accentBlue;
        }
    }

    const UINT   dpi     = ::GetDpiForWindow( aHwnd );
    const int    capW    = std::max( 14, ScaleDpi( 12, dpi > 0 ? dpi : 96u ) );
    const int    midSrcW = 8;
    const int    spriteW = capW * 2 + midSrcW;
    const bool   use3Sl  = ( w >= spriteW );
    const int    renderW = use3Sl ? spriteW : w;

    wxColour textCol = enabled ? pal.textPrimary : pal.textSecondary;
    if( isAccent )
    {
        textCol = enabled ? *wxWHITE : wxColour( 232, 234, 240 );
    }
    else if( isSoftBlue || isSoftGreen )
    {
        textCol = enabled ? ( isSoftBlue ? pal.accentBlueSoftFg : pal.accentGreenSoftFg ) : pal.textSecondary;
    }

    struct BtnSpriteCacheEntry
    {
        std::uint64_t key = 0;
        int           w   = 0;
        int           h   = 0;
        wxBitmap      bmp;
    };
    thread_local BtnSpriteCacheEntry tl_btnCache[24];
    thread_local int                 tl_btnNext = 0;

    std::uint64_t bKey = 14695981039346656037ULL;
    auto mixB          = [&]( std::uint64_t v ) {
        bKey ^= v;
        bKey *= 1099511628211ULL;
    };
    mixB( static_cast<std::uint64_t>( pal.mode ) );
    mixB( static_cast<std::uint64_t>( parentBg.GetRGBA() ) );
    mixB( static_cast<std::uint64_t>( accentBase.GetRGBA() ) );
    mixB( static_cast<std::uint64_t>( dpi ) );
    mixB( ( enabled ? 1ULL : 0ULL ) | ( pressed ? 2ULL : 0ULL ) | ( hovered ? 4ULL : 0ULL ) |
          ( focused ? 8ULL : 0ULL ) | ( isAccent ? 16ULL : 0ULL ) | ( isSoftBlue ? 32ULL : 0ULL ) |
          ( isSoftGreen ? 64ULL : 0ULL ) | ( use3Sl ? 128ULL : 0ULL ) );

    const wxBitmap* cachedSprite = nullptr;
    for( const auto& ce : tl_btnCache )
    {
        if( ce.bmp.IsOk() && ce.w == renderW && ce.h == h && ce.key == bKey )
        {
            cachedSprite = &ce.bmp;
            break;
        }
    }

    if( !cachedSprite )
    {
        BtnSpriteCacheEntry& slot = tl_btnCache[tl_btnNext];
        tl_btnNext                = ( tl_btnNext + 1 ) % 24;
        slot.bmp                  = wxBitmap( renderW, h );
        slot.w                    = renderW;
        slot.h                    = h;
        slot.key                  = bKey;
        wxMemoryDC memDc( slot.bmp );

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( parentBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRectangle( 0.0, 0.0, static_cast<double>( renderW ), static_cast<double>( h ) );

            const double inset = 1.5;
            const double rw    = std::max( 2.0, static_cast<double>( renderW ) - 2.0 * inset );
            const double rh    = std::max( 2.0, static_cast<double>( h ) - 2.0 * inset );
            const double rad8  = 8.0 * static_cast<double>( dpi > 0 ? dpi : 96u ) / 96.0;
            const double rad   = std::min( std::clamp( rad8, 6.5, 11.0 ), std::min( rw, rh ) * 0.44 );

            if( focused )
            {
                DrawAppleFocusRing( gc.get(), inset, inset, rw, rh, rad, pal.accentBlue, pal.dark );
            }

            if( isAccent )
            {
                wxColour base = accentBase;
                if( !enabled )
                    base = pal.dark ? wxColour( 52, 62, 78 ) : wxColour( 186, 198, 214 );
                else if( pressed )
                    base = ShiftRgb( base, -18 );
                else if( hovered )
                    base = ShiftRgb( base, +12 );

                const wxColour topCol = ShiftRgb( base, enabled ? +14 : 0 );
                const wxColour botCol = ShiftRgb( base, enabled ? -10 : 0 );

                if( !pal.dark && enabled && !pressed )
                {
                    gc->SetBrush( wxBrush( wxColour( base.Red(), base.Green(), base.Blue(), 38 ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( inset, inset + 1.0, rw, rh, rad );
                }

                gc->SetBrush( gc->CreateLinearGradientBrush( inset, inset, inset, inset + rh, topCol, botCol ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

                if( enabled )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( wxColour( 255, 255, 255, pressed ? 24 : 68 ), 1.0 ) );
                    gc->DrawRoundedRectangle( inset + 0.6, inset + 0.6, std::max( 1.0, rw - 1.2 ),
                                              std::max( 1.0, rh - 1.2 ), std::max( 2.0, rad - 0.6 ) );
                }

                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( ShiftRgb( base, -10 ), 0.8 ) );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );
            }
            else if( isSoftBlue || isSoftGreen )
            {
                const wxColour softBgBase = isSoftBlue ? pal.accentBlueSoftBg : pal.accentGreenSoftBg;
                const wxColour softAccent = isSoftBlue ? pal.accentBlue : pal.accentGreen;
                wxColour       fillCol    = softBgBase;
                if( !enabled )
                    fillCol = pal.dark ? wxColour( 38, 42, 48 ) : wxColour( 242, 244, 248 );
                else if( pressed )
                    fillCol = ShiftRgb( softBgBase, pal.dark ? +14 : -14 );
                else if( hovered )
                    fillCol = ShiftRgb( softBgBase, pal.dark ? +8 : -7 );

                const wxColour bdrCol = !enabled
                    ? pal.hairline
                    : wxColour( softAccent.Red(), softAccent.Green(), softAccent.Blue(),
                                pal.dark ? ( hovered ? 135 : 96 ) : ( hovered ? 115 : 72 ) );

                gc->SetBrush( wxBrush( fillCol ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( bdrCol, 1.0 ) );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );
            }
            else
            {
                wxColour topCol;
                wxColour botCol;
                wxColour borderCol;

                if( pal.dark )
                {
                    if( !enabled )
                    {
                        topCol    = wxColour( 38, 38, 40 );
                        botCol    = wxColour( 34, 34, 36 );
                        borderCol = wxColour( 52, 52, 56 );
                    }
                    else if( pressed )
                    {
                        topCol    = wxColour( 52, 52, 56 );
                        botCol    = wxColour( 58, 58, 62 );
                        borderCol = wxColour( 88, 88, 94 );
                    }
                    else if( hovered )
                    {
                        topCol    = wxColour( 72, 72, 76 );
                        botCol    = wxColour( 60, 60, 64 );
                        borderCol = wxColour( 92, 92, 98 );
                    }
                    else
                    {
                        topCol    = wxColour( 60, 60, 64 );
                        botCol    = wxColour( 50, 50, 54 );
                        borderCol = wxColour( 78, 78, 84 );
                    }
                }
                else if( pal.mode == LIXTEEN_THEME_MODE::EYECARE )
                {
                    if( !enabled )
                    {
                        topCol    = wxColour( 234, 240, 236 );
                        botCol    = wxColour( 229, 235, 231 );
                        borderCol = wxColour( 206, 214, 208 );
                    }
                    else if( pressed )
                    {
                        topCol    = wxColour( 212, 222, 215 );
                        botCol    = wxColour( 220, 229, 223 );
                        borderCol = wxColour( 158, 174, 164 );
                    }
                    else if( hovered )
                    {
                        topCol    = wxColour( 242, 247, 244 );
                        botCol    = wxColour( 232, 239, 234 );
                        borderCol = wxColour( 168, 184, 174 );
                    }
                    else
                    {
                        topCol    = wxColour( 248, 251, 249 );
                        botCol    = wxColour( 240, 245, 242 );
                        borderCol = wxColour( 190, 202, 194 );
                    }
                }
                else
                {
                    if( !enabled )
                    {
                        topCol    = wxColour( 249, 249, 251 );
                        botCol    = wxColour( 245, 245, 248 );
                        borderCol = wxColour( 226, 226, 232 );
                    }
                    else if( pressed )
                    {
                        topCol    = wxColour( 234, 234, 240 );
                        botCol    = wxColour( 240, 240, 245 );
                        borderCol = wxColour( 190, 190, 198 );
                    }
                    else if( hovered )
                    {
                        topCol    = wxColour( 255, 255, 255 );
                        botCol    = wxColour( 245, 245, 249 );
                        borderCol = wxColour( 192, 192, 200 );
                    }
                    else
                    {
                        topCol    = wxColour( 255, 255, 255 );
                        botCol    = wxColour( 250, 250, 252 );
                        borderCol = wxColour( 212, 212, 218 );
                    }
                }

                if( !pal.dark && enabled && !pressed )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( wxColour( 0, 0, 0, 18 ), 1.0 ) );
                    gc->DrawRoundedRectangle( inset, inset + 0.9, rw, rh, rad );
                }

                gc->SetBrush( gc->CreateLinearGradientBrush( inset, inset, inset, inset + rh, topCol, botCol ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

                if( pal.dark && enabled && !pressed )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( wxColour( 255, 255, 255, 22 ), 1.0 ) );
                    gc->DrawRoundedRectangle( inset + 0.6, inset + 0.6, std::max( 1.0, rw - 1.2 ),
                                              std::max( 1.0, rh - 1.2 ), std::max( 2.0, rad - 0.6 ) );
                }

                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( borderCol, 1.0 ) );
                gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );
            }
        }
        memDc.SelectObject( wxNullBitmap );
        cachedSprite = &slot.bmp;
    }

    HGDIOBJ oldScratchBmp = nullptr;
    HDC     memHdc        = GetThreadScratchSurface().Acquire( aTargetDc, w, h, &oldScratchBmp );
    if( !memHdc )
    {
        return;
    }
    if( use3Sl )
    {
        BlitHorizontal3Slice( memHdc, w, h, *cachedSprite, capW, midSrcW, capW );
    }
    else
    {
        wxMemoryDC srcDc( const_cast<wxBitmap&>( *cachedSprite ) );
        ::BitBlt( memHdc, 0, 0, w, h, static_cast<HDC>( srcDc.GetHDC() ), 0, 0, SRCCOPY );
    }

    // Draw optional wxButton/wxBitmapButton bitmap + crisp label text (clean of archaic "(O)" suffix)
    wxBitmap btnBmp;
    if( wxAnyBtn )
    {
        btnBmp = enabled ? wxAnyBtn->GetBitmap() : wxAnyBtn->GetBitmapDisabled();
        if( !btnBmp.IsOk() )
        {
            btnBmp = wxAnyBtn->GetBitmap();
        }
    }

    wchar_t            rawBuf[256]{};
    const int          rawLen   = ::GetWindowTextW( aHwnd, rawBuf, 255 );
    const std::wstring cleanTxt = StripLegacyMnemonicSuffix( rawBuf, rawLen );
    const int          textLen  = static_cast<int>( cleanTxt.size() );
    HFONT              hFont    = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
    if( !hFont )
    {
        hFont = static_cast<HFONT>( ::GetStockObject( DEFAULT_GUI_FONT ) );
    }
    HGDIOBJ oldFont = ::SelectObject( memHdc, hFont );
    ::SetBkMode( memHdc, TRANSPARENT );
    ::SetTextColor( memHdc, ToColorRef( textCol ) );

    const int bmpW = btnBmp.IsOk() ? btnBmp.GetWidth() : 0;
    const int bmpH = btnBmp.IsOk() ? btnBmp.GetHeight() : 0;
    const int gap  = ( bmpW > 0 && textLen > 0 ) ? 5 : 0;

    int textW = 0;
    if( textLen > 0 )
    {
        RECT meas{ 0, 0, std::max( 16, w - 12 ), h };
        ::DrawTextW( memHdc, cleanTxt.c_str(), textLen, &meas,
                     DT_CALCRECT | DT_SINGLELINE | DT_HIDEPREFIX );
        textW = meas.right - meas.left;
    }

    const int totalW = bmpW + gap + textW;
    const int startX = std::max( 4, ( w - totalW ) / 2 );
    const int yShift = pressed ? 1 : 0;

    if( btnBmp.IsOk() )
    {
        wxDCTemp tmpDc( static_cast<WXHDC>( memHdc ), wxSize( w, h ) );
        tmpDc.DrawBitmap( btnBmp, startX, ( h - bmpH ) / 2 + yShift, true );
    }
    if( textLen > 0 )
    {
        RECT trc{
            ( bmpW > 0 ) ? ( startX + bmpW + gap ) : 6,
            yShift,
            w - 6,
            h + yShift
        };
        const DWORD alignFlag = ( bmpW > 0 ) ? DT_LEFT : DT_CENTER;
        ::DrawTextW( memHdc, cleanTxt.c_str(), textLen, &trc,
                     alignFlag | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_HIDEPREFIX );
    }

    if( oldFont )
    {
        ::SelectObject( memHdc, oldFont );
    }

    ::BitBlt( aTargetDc, 0, 0, w, h, memHdc, 0, 0, SRCCOPY );
    if( oldScratchBmp )
    {
        ::SelectObject( memHdc, oldScratchBmp );
    }
}

LRESULT CALLBACK AppleButtonSubclassProc( HWND      aHwnd,
                                          UINT      aMsg,
                                          WPARAM    aWParam,
                                          LPARAM    aLParam,
                                          UINT_PTR  aIdSubclass,
                                          DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleCtrlState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleButtonSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }

    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleButton( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }

    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleButton( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }

    if( aMsg == WM_MOUSEMOVE )
    {
        if( st && !st->hovered )
        {
            st->hovered = true;
            EnsureTrackMouseLeave( aHwnd, st );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( st )
        {
            EnsureTrackMouseLeave( aHwnd, st );
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hovered || st->pressed )
            {
                st->hovered = false;
                st->pressed = false;
                ::InvalidateRect( aHwnd, nullptr, FALSE );
            }
        }
    }
    else if( aMsg == WM_LBUTTONDOWN || aMsg == WM_LBUTTONDBLCLK )
    {
        if( st )
        {
            st->pressed = true;
        }
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == WM_LBUTTONUP || aMsg == WM_CAPTURECHANGED )
    {
        if( st )
        {
            st->pressed = false;
        }
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == BM_SETSTATE || aMsg == WM_SETFOCUS || aMsg == WM_KILLFOCUS ||
             aMsg == WM_ENABLE || aMsg == WM_SETTEXT )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleButtonSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleButtonSubclassProc, kAppleButtonSubclassId, &existing ) )
    {
        return;
    }

    const LONG_PTR style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const LONG_PTR btnType  = ( style & BS_TYPEMASK );
    wxWindow*      wxWin    = wxFindWinFromHandle( aHwnd );
    // Never hijack wxCheckBox or wxRadioButton as push buttons (even when wxMSW converts
    // them to BS_OWNERDRAW after SetForegroundColour!).
    if( wxDynamicCast( wxWin, wxCheckBox ) != nullptr ||
        wxDynamicCast( wxWin, wxRadioButton ) != nullptr )
    {
        return;
    }
    const bool isWxBtn = ( wxDynamicCast( wxWin, wxAnyButton ) != nullptr );
    // wxButton::SetBackgroundColour() and STD_BITMAP_BUTTON/wxBitmapButton use BS_OWNERDRAW or
    // BS_BITMAP in wxMSW; skin all push/bitmap buttons consistently with Sequoia rounded edges.
    if( btnType != BS_PUSHBUTTON && btnType != BS_DEFPUSHBUTTON &&
        !( ( btnType == BS_OWNERDRAW || ( style & ( BS_BITMAP | BS_ICON ) ) != 0 ) && isWxBtn ) )
    {
        return;
    }

    auto* st = new AppleCtrlState();
    if( !::SetWindowSubclass( aHwnd, &AppleButtonSubclassProc, kAppleButtonSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
    }
}

// ============================================================================
// 3. Apple macOS Pop-Up / Dropdown Subclass + Global Sequoia Floating Popover
//    (ComboBox / wxChoice / wxBitmapComboBox)
// ============================================================================
constexpr UINT_PTR kAppleComboSubclassId = 0x4C584303u;

namespace
{

static void SyncAppleComboEditHeight( HWND aHwnd )
{
    if( !aHwnd || !::IsWindow( aHwnd ) || IsInsideCompactGrid( aHwnd ) )
    {
        return;
    }
    const UINT dpi         = GetHwndDpi( aHwnd );
    const int  targetDip   = std::clamp( LixteenScaleUiDip( 30 ), 26, 44 );
    const int  targetOuter = ScaleDpi( targetDip, dpi );
    RECT       winRc{};
    ::GetWindowRect( aHwnd, &winRc );
    const int     curOuter = winRc.bottom - winRc.top;
    const LRESULT curInner = ::SendMessageW( aHwnd, CB_GETITEMHEIGHT, static_cast<WPARAM>( -1 ), 0 );
    const int     chrome   = ( curInner > 0 && curOuter > static_cast<int>( curInner ) &&
                               ( curOuter - static_cast<int>( curInner ) ) <= ScaleDpi( 12, dpi ) )
                                 ? ( curOuter - static_cast<int>( curInner ) )
                                 : std::max( 4, ScaleDpi( 6, dpi ) );
    const int     wantInner = std::max( ScaleDpi( 20, dpi ), targetOuter - chrome );
    if( curInner <= 0 || std::abs( static_cast<int>( curInner ) - wantInner ) >= 2 )
    {
        ::SendMessageW( aHwnd, CB_SETITEMHEIGHT, static_cast<WPARAM>( -1 ), wantInner );
    }
    const int wantDropRow = ScaleDpi( std::clamp( LixteenScaleUiDip( 28 ), 24, 42 ), dpi );
    ::SendMessageW( aHwnd, CB_SETITEMHEIGHT, 0, wantDropRow );
}

struct ComboPopupDismissGuard
{
    std::chrono::steady_clock::time_point tick{};
    HWND                                  comboHwnd = nullptr;
};

static ComboPopupDismissGuard& LastComboPopupDismiss()
{
    static ComboPopupDismissGuard s_guard;
    return s_guard;
}

class AppleComboPopupCard;
class AppleComboPopupSession;

static std::shared_ptr<AppleComboPopupSession>& ActiveComboPopupSession()
{
    static std::shared_ptr<AppleComboPopupSession> s_session;
    return s_session;
}

static int g_comboPopupDismisserTag = 0;

struct AppleComboPopupItem
{
    wxString label;
    wxBitmap bitmap;
};

class AppleComboPopupSession final : public wxEventFilter
{
public:
    AppleComboPopupSession()
    {
        if( wxTheApp )
        {
            wxEvtHandler::AddFilter( this );
            m_filterInstalled = true;
        }
    }

    ~AppleComboPopupSession() override
    {
        UninstallFilter();
        Dismiss();
    }

    void UninstallFilter()
    {
        if( m_filterInstalled )
        {
            m_filterInstalled = false;
            if( wxTheApp )
            {
                wxEvtHandler::RemoveFilter( this );
            }
        }
    }

    void Attach( AppleComboPopupCard* aCard, HWND aComboHwnd, AppleCtrlState* aState )
    {
        m_card       = aCard;
        m_comboHwnd  = aComboHwnd;
        m_comboState = aState;
    }

    void DetachCard( AppleComboPopupCard* aCard )
    {
        if( m_card == aCard )
        {
            m_card = nullptr;
        }
        if( !m_dismissed )
        {
            m_dismissed = true;
            UninstallFilter();
            if( m_comboState )
            {
                m_comboState->popupOpen = false;
                m_comboState            = nullptr;
            }
            if( m_comboHwnd && ::IsWindow( m_comboHwnd ) )
            {
                ::InvalidateRect( m_comboHwnd, nullptr, FALSE );
            }
            if( ActiveComboPopupSession().get() == this )
            {
                ActiveComboPopupSession().reset();
            }
        }
    }

    void ClearComboStatePtr( HWND aComboHwnd )
    {
        if( m_comboHwnd == aComboHwnd )
        {
            m_comboState = nullptr;
        }
    }

    HWND GetComboHwnd() const { return m_comboHwnd; }

    void Dismiss();
    int  FilterEvent( wxEvent& aEvent ) override;

private:
    AppleComboPopupCard* m_card            = nullptr;
    HWND                 m_comboHwnd       = nullptr;
    AppleCtrlState*      m_comboState      = nullptr;
    bool                 m_dismissed       = false;
    bool                 m_filterInstalled = false;
};

class AppleComboPopupCard final : public wxPopupWindow
{
public:
    AppleComboPopupCard( wxWindow*                               aParent,
                         std::shared_ptr<AppleComboPopupSession> aSession,
                         HWND                                    aComboHwnd,
                         AppleCtrlState*                         aComboState,
                         std::vector<AppleComboPopupItem>        aItems,
                         int                                     aCurrentSel,
                         const wxFont&                           aFont ) :
            wxPopupWindow( aParent, wxBORDER_NONE ),
            m_session( std::move( aSession ) ),
            m_comboHwnd( aComboHwnd ),
            m_items( std::move( aItems ) ),
            m_selectedIdx( aCurrentSel ),
            m_hoverIdx( aCurrentSel ),
            m_baseFont( aFont )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );

        if( !m_baseFont.IsOk() )
        {
            m_baseFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL );
        }
        SetFont( m_baseFont );

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        SetBackgroundColour( pal.cardBg );
        SetForegroundColour( pal.textPrimary );

        m_dpi = GetHwndDpi( aComboHwnd );
        if( m_session )
        {
            m_session->Attach( this, aComboHwnd, aComboState );
        }
        if( aComboState )
        {
            aComboState->popupOpen = true;
        }
        if( aComboHwnd && ::IsWindow( aComboHwnd ) )
        {
            ::InvalidateRect( aComboHwnd, nullptr, FALSE );
        }

        layoutAndPosition();

        if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
        {
            // Authentic macOS Sequoia rounded popup card + native Windows 11 drop shadow
            const DWM_WINDOW_CORNER_PREFERENCE roundPref = DWMWCP_ROUND;
            ::DwmSetWindowAttribute( hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                                     &roundPref, sizeof( roundPref ) );
            const COLORREF borderRef = ToColorRef( pal.hairline );
            ::DwmSetWindowAttribute( hwnd, 34 /* DWMWA_BORDER_COLOR */,
                                     &borderRef, sizeof( borderRef ) );
            const ULONG_PTR clsStyle = ::GetClassLongPtrW( hwnd, GCL_STYLE );
            if( ( clsStyle & CS_DROPSHADOW ) == 0 )
            {
                ::SetClassLongPtrW( hwnd, GCL_STYLE, clsStyle | CS_DROPSHADOW );
            }
        }

        Bind( wxEVT_PAINT, &AppleComboPopupCard::onPaint, this );
        Bind( wxEVT_MOTION, &AppleComboPopupCard::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, &AppleComboPopupCard::onLeave, this );
        Bind( wxEVT_LEFT_DOWN, &AppleComboPopupCard::onLeftDown, this );
        Bind( wxEVT_LEFT_UP, &AppleComboPopupCard::onLeftUp, this );
        Bind( wxEVT_MOUSEWHEEL, &AppleComboPopupCard::onMouseWheel, this );

        Show();
        Raise();
    }

    ~AppleComboPopupCard() override
    {
        if( m_session )
        {
            m_session->DetachCard( this );
        }
    }

    void MoveHighlight( int aDelta )
    {
        if( m_items.empty() )
        {
            return;
        }
        int next = m_hoverIdx;
        if( next < 0 )
        {
            next = ( aDelta >= 0 ) ? 0 : static_cast<int>( m_items.size() ) - 1;
        }
        else
        {
            next = std::clamp( next + aDelta, 0, static_cast<int>( m_items.size() ) - 1 );
        }
        if( next != m_hoverIdx )
        {
            m_hoverIdx = next;
            ensureRowVisible( m_hoverIdx );
            Refresh( false );
        }
    }

    void JumpHighlight( int aIdx )
    {
        if( m_items.empty() )
        {
            return;
        }
        const int next = std::clamp( aIdx, 0, static_cast<int>( m_items.size() ) - 1 );
        if( next != m_hoverIdx )
        {
            m_hoverIdx = next;
            ensureRowVisible( m_hoverIdx );
            Refresh( false );
        }
    }

    void CommitHighlighted()
    {
        if( m_hoverIdx >= 0 && m_hoverIdx < static_cast<int>( m_items.size() ) )
        {
            commitIndex( m_hoverIdx );
        }
        else if( m_session )
        {
            m_session->Dismiss();
        }
    }

    void ScrollByWheel( int aWheelRotation )
    {
        if( m_maxScrollY <= 0 )
        {
            return;
        }
        const int step = std::max( m_rowH, ScaleDpi( 32, m_dpi ) );
        const int delta = ( aWheelRotation > 0 ) ? -step : step;
        const int next  = std::clamp( m_scrollY + delta, 0, m_maxScrollY );
        if( next != m_scrollY )
        {
            m_scrollY = next;
            Refresh( false );
        }
    }

    void CloseCard()
    {
        Hide();
        Destroy();
    }

private:
    void layoutAndPosition()
    {
        RECT comboRc{};
        if( !m_comboHwnd || !::GetWindowRect( m_comboHwnd, &comboRc ) )
        {
            return;
        }
        const int comboW = std::max( ScaleDpi( 64, m_dpi ), static_cast<int>( comboRc.right - comboRc.left ) );

        wxFont boldFont = m_baseFont;
        boldFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );

        wxClientDC infoDc( this );
        m_cachedNormFont = LixteenScaleFontForMemoryDC( this, infoDc, m_baseFont );
        m_cachedBoldFont = LixteenScaleFontForMemoryDC( this, infoDc, boldFont );
        infoDc.SetFont( m_cachedBoldFont );

        int maxTextW   = 0;
        int maxTextH   = ScaleDpi( 16, m_dpi );
        int maxSwatchW = 0;
        if( m_items.size() <= 64 )
        {
            for( const auto& it : m_items )
            {
                int tw = 0;
                int th = 0;
                infoDc.GetTextExtent( it.label, &tw, &th );
                maxTextW = std::max( maxTextW, tw );
                maxTextH = std::max( maxTextH, th );
                if( it.bitmap.IsOk() )
                {
                    maxSwatchW = std::max( maxSwatchW, it.bitmap.GetWidth() );
                }
            }
        }
        else
        {
            // Fast top-K longest-string width estimation for huge dropdown lists (up to 4096 items)
            std::vector<size_t> idxs( m_items.size() );
            for( size_t i = 0; i < m_items.size(); ++i )
            {
                idxs[i] = i;
                if( m_items[i].bitmap.IsOk() )
                    maxSwatchW = std::max( maxSwatchW, m_items[i].bitmap.GetWidth() );
            }
            const size_t sampleN = std::min<size_t>( 20, idxs.size() );
            std::partial_sort( idxs.begin(), idxs.begin() + sampleN, idxs.end(),
                               [&]( size_t a, size_t b ) { return m_items[a].label.length() > m_items[b].label.length(); } );
            for( size_t k = 0; k < sampleN; ++k )
            {
                int tw = 0, th = 0;
                infoDc.GetTextExtent( m_items[idxs[k]].label, &tw, &th );
                maxTextW = std::max( maxTextW, tw );
                maxTextH = std::max( maxTextH, th );
            }
        }

        m_pad       = ScaleDpi( 5, m_dpi );
        m_checkColW = ScaleDpi( 22, m_dpi );
        m_swatchW   = ( maxSwatchW > 0 ) ? ( maxSwatchW + ScaleDpi( 6, m_dpi ) ) : 0;
        m_rowH      = std::max( ScaleDpi( std::clamp( LixteenScaleUiDip( 30 ), 26, 44 ), m_dpi ),
                                maxTextH + ScaleDpi( 12, m_dpi ) );
        const int rightPad = ScaleDpi( 16, m_dpi );

        const int contentH = static_cast<int>( m_items.size() ) * m_rowH + m_pad * 2;
        const int dispIdx  = wxDisplay::GetFromPoint( wxPoint( comboRc.left, comboRc.bottom ) );
        wxDisplay disp( dispIdx != wxNOT_FOUND ? static_cast<unsigned>( dispIdx ) : 0u );
        const wxRect work = disp.GetClientArea();

        const int gap        = ScaleDpi( 5, m_dpi );
        const int maxCapRows = 12;
        const int maxHByRows = maxCapRows * m_rowH + m_pad * 2;
        const int availBelow = std::max( m_rowH * 2, work.GetBottom() - static_cast<int>( comboRc.bottom ) - gap * 2 );
        const int availAbove = std::max( m_rowH * 2, static_cast<int>( comboRc.top ) - work.GetTop() - gap * 2 );

        bool openAbove = false;
        int  availH    = availBelow;
        if( contentH > availBelow && availAbove > availBelow )
        {
            openAbove = true;
            availH    = availAbove;
        }
        const int popupH = std::min( { contentH, maxHByRows, availH } );
        m_maxScrollY     = std::max( 0, contentH - popupH );
        m_scrollBarW     = ( m_maxScrollY > 0 ) ? ScaleDpi( 10, m_dpi ) : 0;

        const int idealW = m_pad * 2 + ScaleDpi( 8, m_dpi ) + m_checkColW + m_swatchW + maxTextW +
                           rightPad + m_scrollBarW;
        const int maxWorkW = std::max( comboW, work.GetWidth() - ScaleDpi( 20, m_dpi ) );
        const int popupW   = std::clamp( std::max( comboW, idealW ), comboW, maxWorkW );

        int posX = static_cast<int>( comboRc.left );
        if( posX + popupW > work.GetRight() - gap )
        {
            posX = std::max( work.GetLeft() + gap, work.GetRight() - popupW - gap );
        }
        if( posX < work.GetLeft() + gap )
        {
            posX = work.GetLeft() + gap;
        }

        int posY = openAbove ? ( static_cast<int>( comboRc.top ) - gap - popupH )
                             : ( static_cast<int>( comboRc.bottom ) + gap );
        if( posY < work.GetTop() + gap )
        {
            posY = work.GetTop() + gap;
        }
        if( posY + popupH > work.GetBottom() - gap )
        {
            posY = std::max( work.GetTop() + gap, work.GetBottom() - popupH - gap );
        }

        SetSize( posX, posY, popupW, popupH );

        if( m_selectedIdx >= 0 && m_maxScrollY > 0 )
        {
            const int rowCenter = m_pad + m_selectedIdx * m_rowH + m_rowH / 2;
            m_scrollY = std::clamp( rowCenter - popupH / 2, 0, m_maxScrollY );
        }
    }

    void ensureRowVisible( int aIdx )
    {
        if( m_maxScrollY <= 0 || aIdx < 0 )
        {
            return;
        }
        const int viewH  = GetClientSize().y;
        const int rowTop = m_pad + aIdx * m_rowH;
        const int rowBot = rowTop + m_rowH;
        if( rowTop - m_scrollY < m_pad )
        {
            m_scrollY = std::max( 0, rowTop - m_pad );
        }
        else if( rowBot - m_scrollY > viewH - m_pad )
        {
            m_scrollY = std::min( m_maxScrollY, rowBot - viewH + m_pad );
        }
    }

    int hitTestRow( const wxPoint& aPos ) const
    {
        const wxSize sz = GetClientSize();
        if( aPos.x < m_pad || aPos.x > sz.x - m_pad - m_scrollBarW ||
            aPos.y < m_pad || aPos.y > sz.y - m_pad )
        {
            return -1;
        }
        const int contentY = aPos.y + m_scrollY - m_pad;
        if( contentY < 0 )
        {
            return -1;
        }
        const int idx = contentY / std::max( 1, m_rowH );
        if( idx >= 0 && idx < static_cast<int>( m_items.size() ) )
        {
            return idx;
        }
        return -1;
    }

    void commitIndex( int aIdx )
    {
        const HWND combo = m_comboHwnd;
        const int  prev  = ( combo && ::IsWindow( combo ) )
                               ? static_cast<int>( ::SendMessageW( combo, CB_GETCURSEL, 0, 0 ) )
                               : -1;
        if( m_session )
        {
            m_session->Dismiss();
        }
        if( combo && ::IsWindow( combo ) && aIdx >= 0 )
        {
            ::SendMessageW( combo, CB_SETCURSEL, static_cast<WPARAM>( aIdx ), 0 );
            if( HWND parent = ::GetParent( combo ) )
            {
                const WORD ctrlId = static_cast<WORD>( ::GetDlgCtrlID( combo ) );
                ::SendMessageW( parent, WM_COMMAND, MAKEWPARAM( ctrlId, CBN_SELENDOK ),
                                reinterpret_cast<LPARAM>( combo ) );
                if( aIdx != prev )
                {
                    ::SendMessageW( parent, WM_COMMAND, MAKEWPARAM( ctrlId, CBN_SELCHANGE ),
                                    reinterpret_cast<LPARAM>( combo ) );
                }
            }
            ::InvalidateRect( combo, nullptr, FALSE );
        }
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        const int hit = hitTestRow( aEvt.GetPosition() );
        if( hit != m_hoverIdx )
        {
            const int prev = m_hoverIdx;
            m_hoverIdx     = hit;
            if( ( hit >= 0 ) != m_cursorIsHand )
            {
                m_cursorIsHand = ( hit >= 0 );
                SetCursor( m_cursorIsHand ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
            }
            const int w = GetClientSize().x;
            if( prev >= 0 )
            {
                const int ry = m_pad + prev * m_rowH - m_scrollY;
                RefreshRect( wxRect( 0, ry - 2, w, m_rowH + 4 ), false );
            }
            if( hit >= 0 )
            {
                const int ry = m_pad + hit * m_rowH - m_scrollY;
                RefreshRect( wxRect( 0, ry - 2, w, m_rowH + 4 ), false );
            }
        }
    }

    void onLeave( wxMouseEvent& )
    {
        if( m_cursorIsHand )
        {
            m_cursorIsHand = false;
            SetCursor( wxNullCursor );
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        m_pressedRow = hitTestRow( aEvt.GetPosition() );
    }

    void onLeftUp( wxMouseEvent& aEvt )
    {
        const int hit = hitTestRow( aEvt.GetPosition() );
        if( hit >= 0 && ( m_pressedRow == hit || m_pressedRow < 0 ) )
        {
            commitIndex( hit );
        }
        m_pressedRow = -1;
    }

    void onMouseWheel( wxMouseEvent& aEvt )
    {
        ScrollByWheel( aEvt.GetWheelRotation() );
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        if( sz.x <= 4 || sz.y <= 4 )
        {
            return;
        }

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        const wxFont& normFont = m_cachedNormFont.IsOk() ? m_cachedNormFont : m_baseFont;
        const wxFont& boldFont = m_cachedBoldFont.IsOk() ? m_cachedBoldFont : normFont;
        if( m_ellipsizeCacheW != sz.x )
        {
            m_ellipsizeCacheW = sz.x;
            m_ellipsizedLabels.clear();
            m_ellipsizedLabels.resize( m_items.size() );
            m_cachedRowTextH = 0;
        }
        if( m_cachedRowTextH <= 0 )
        {
            dc.SetFont( normFont );
            int tw = 0, th = 0;
            dc.GetTextExtent( wxS( "Ag中" ), &tw, &th );
            m_cachedRowTextH = std::max( 10, th );
        }

        struct TextItem
        {
            int      idx  = 0;
            wxColour col;
            bool     bold = false;
            int      x    = 0;
            int      y    = 0;
            int      maxW = 0;
        };
        std::vector<TextItem> textRuns;

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
            {
                return;
            }
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            const double pillRad  = ScaleDpiF( 6.0, m_dpi );
            const int    pillX    = m_pad;
            const int    pillW    = std::max( 16, sz.x - m_pad * 2 - m_scrollBarW );
            const int    innerPad = ScaleDpi( 8, m_dpi );
            const int    textX    = pillX + innerPad + m_checkColW + m_swatchW;
            const int    textMaxW = std::max( 20, pillX + pillW - textX - ScaleDpi( 10, m_dpi ) );

            const int safeRowH = std::max( 1, m_rowH );
            const int firstIdx = std::max( 0, ( m_scrollY - m_pad ) / safeRowH );
            const int lastIdx  = std::min( static_cast<int>( m_items.size() ) - 1,
                                           ( m_scrollY + sz.y - m_pad ) / safeRowH + 1 );
            textRuns.reserve( static_cast<size_t>( std::max( 0, lastIdx - firstIdx + 1 ) ) );

            for( int i = firstIdx; i <= lastIdx; ++i )
            {
                const int ry = m_pad + i * m_rowH - m_scrollY;
                if( ry + m_rowH < 0 || ry > sz.y )
                {
                    continue;
                }

                const bool isSel = ( i == m_selectedIdx );
                const bool isHov = ( i == m_hoverIdx );

                if( isHov || isSel )
                {
                    wxColour pillBg = pal.accentBlueSoftBg;
                    if( isSel && !isHov && m_hoverIdx >= 0 )
                    {
                        pillBg = pal.dark ? wxColour( 255, 255, 255, 14 ) : wxColour( 0, 122, 255, 14 );
                    }
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->SetBrush( gc->CreateBrush( wxBrush( pillBg ) ) );
                    gc->DrawRoundedRectangle( pillX, ry + ScaleDpiF( 1.0, m_dpi ), pillW,
                                              std::max( 4.0, static_cast<double>( m_rowH ) - ScaleDpiF( 2.0, m_dpi ) ),
                                              pillRad );
                }

                // Crisp Sequoia checkmark for the active selection
                if( isSel )
                {
                    const double cx = pillX + innerPad + m_checkColW * 0.42;
                    const double cy = ry + m_rowH * 0.50;
                    const double u  = ScaleDpiF( 1.0, m_dpi );
                    wxGraphicsPath ck = gc->CreatePath();
                    ck.MoveToPoint( cx - 4.0 * u, cy + 0.2 * u );
                    ck.AddLineToPoint( cx - 1.1 * u, cy + 3.2 * u );
                    ck.AddLineToPoint( cx + 4.4 * u, cy - 3.1 * u );
                    gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( pal.accentBlue, ScaleDpiF( 1.75, m_dpi ) )
                            .Cap( wxCAP_ROUND )
                            .Join( wxJOIN_ROUND ) ) );
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->StrokePath( ck );
                }

                if( m_items[static_cast<size_t>( i )].bitmap.IsOk() )
                {
                    const wxBitmap& bmp = m_items[static_cast<size_t>( i )].bitmap;
                    const int       sx  = pillX + innerPad + m_checkColW;
                    const int       sy  = ry + ( m_rowH - bmp.GetHeight() ) / 2;
                    gc->DrawBitmap( bmp, sx, sy, bmp.GetWidth(), bmp.GetHeight() );
                }

                const bool     useBold = isSel;
                const wxColour fgCol   = ( isHov || isSel ) ? pal.accentBlueSoftFg : pal.textPrimary;
                textRuns.push_back( { i, fgCol, useBold,
                                      textX, ry + ( m_rowH - m_cachedRowTextH ) / 2, textMaxW } );
            }

            // Sleek Sequoia pill scrollbar thumb when scrollable
            if( m_maxScrollY > 0 && m_scrollBarW > 0 )
            {
                const int    trackTop = m_pad + ScaleDpi( 3, m_dpi );
                const int    trackH   = std::max( 20, sz.y - trackTop * 2 );
                const int    totalH   = static_cast<int>( m_items.size() ) * m_rowH + m_pad * 2;
                const double ratio    = std::clamp( static_cast<double>( sz.y ) / static_cast<double>( std::max( 1, totalH ) ), 0.15, 0.92 );
                const double thumbH   = std::max( ScaleDpiF( 24.0, m_dpi ), trackH * ratio );
                const double frac     = static_cast<double>( m_scrollY ) / static_cast<double>( std::max( 1, m_maxScrollY ) );
                const double thumbY   = trackTop + ( trackH - thumbH ) * frac;
                const double thumbW   = ScaleDpiF( 4.5, m_dpi );
                const double thumbX   = sz.x - m_pad - thumbW - ScaleDpiF( 1.0, m_dpi );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->SetBrush( gc->CreateBrush( wxBrush( pal.dark ? wxColour( 255, 255, 255, 68 )
                                                                 : wxColour( 15, 23, 42, 54 ) ) ) );
                gc->DrawRoundedRectangle( thumbX, thumbY, thumbW, thumbH, thumbW * 0.5 );
            }

            // Crisp hairline perimeter
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                      std::max( 2.0, sz.y - 1.0 ), ScaleDpiF( 8.0, m_dpi ) );
        }

        // Native ClearType crisp text pass (outside wxGraphicsContext lifetime!)
        dc.SetBackgroundMode( wxTRANSPARENT );
        for( const auto& run : textRuns )
        {
            dc.SetFont( run.bold ? boldFont : normFont );
            dc.SetTextForeground( run.col );
            wxString& cachedLbl = m_ellipsizedLabels[static_cast<size_t>( run.idx )];
            if( cachedLbl.IsEmpty() && !m_items[static_cast<size_t>( run.idx )].label.IsEmpty() )
            {
                cachedLbl = wxControl::Ellipsize( m_items[static_cast<size_t>( run.idx )].label,
                                                  dc, wxELLIPSIZE_END, run.maxW );
            }
            dc.DrawText( cachedLbl, run.x, run.y );
        }
    }

    std::shared_ptr<AppleComboPopupSession> m_session;
    HWND                                    m_comboHwnd   = nullptr;
    std::vector<AppleComboPopupItem>        m_items;
    int                                     m_selectedIdx = -1;
    int                                     m_hoverIdx    = -1;
    int                                     m_pressedRow  = -1;
    wxFont                                  m_baseFont;
    wxFont                                  m_cachedNormFont;
    wxFont                                  m_cachedBoldFont;
    std::vector<wxString>                   m_ellipsizedLabels;
    int                                     m_ellipsizeCacheW = -1;
    int                                     m_cachedRowTextH  = 0;
    bool                                    m_cursorIsHand    = false;
    UINT                                    m_dpi         = 96u;
    int                                     m_pad         = 5;
    int                                     m_checkColW   = 22;
    int                                     m_swatchW     = 0;
    int                                     m_rowH        = 30;
    int                                     m_scrollBarW  = 0;
    int                                     m_scrollY     = 0;
    int                                     m_maxScrollY  = 0;
};

void AppleComboPopupSession::Dismiss()
{
    if( m_dismissed )
    {
        return;
    }
    m_dismissed = true;
    UninstallFilter();

    HWND            combo = m_comboHwnd;
    AppleCtrlState* st    = m_comboState;
    m_comboState          = nullptr;
    if( st )
    {
        st->popupOpen = false;
    }
    if( AppleComboPopupCard* card = m_card )
    {
        m_card = nullptr;
        card->CloseCard();
    }
    if( combo && ::IsWindow( combo ) )
    {
        ::InvalidateRect( combo, nullptr, FALSE );
    }
    if( ActiveComboPopupSession().get() == this )
    {
        ActiveComboPopupSession().reset();
    }
}

int AppleComboPopupSession::FilterEvent( wxEvent& aEvent )
{
    if( m_dismissed || !m_card )
    {
        return Event_Skip;
    }
    const wxEventType t = aEvent.GetEventType();
    if( t == wxEVT_KEY_DOWN )
    {
        if( auto* keyEvt = dynamic_cast<wxKeyEvent*>( &aEvent ) )
        {
            const int kc = keyEvt->GetKeyCode();
            if( kc == WXK_ESCAPE )
            {
                Dismiss();
                return Event_Processed;
            }
            if( kc == WXK_DOWN )
            {
                m_card->MoveHighlight( +1 );
                return Event_Processed;
            }
            if( kc == WXK_UP )
            {
                m_card->MoveHighlight( -1 );
                return Event_Processed;
            }
            if( kc == WXK_PAGEUP )
            {
                m_card->MoveHighlight( -6 );
                return Event_Processed;
            }
            if( kc == WXK_PAGEDOWN )
            {
                m_card->MoveHighlight( +6 );
                return Event_Processed;
            }
            if( kc == WXK_HOME )
            {
                m_card->JumpHighlight( 0 );
                return Event_Processed;
            }
            if( kc == WXK_END )
            {
                m_card->JumpHighlight( 100000 );
                return Event_Processed;
            }
            if( kc == WXK_RETURN || kc == WXK_NUMPAD_ENTER || kc == WXK_SPACE )
            {
                m_card->CommitHighlighted();
                return Event_Processed;
            }
        }
    }
    else if( t == wxEVT_LEFT_DOWN || t == wxEVT_RIGHT_DOWN || t == wxEVT_MIDDLE_DOWN )
    {
        const wxPoint pt = ::wxGetMousePosition();
        if( !m_card->IsShown() || !m_card->GetScreenRect().Contains( pt ) )
        {
            auto& guard     = LastComboPopupDismiss();
            guard.tick      = std::chrono::steady_clock::now();
            guard.comboHwnd = m_comboHwnd;
            Dismiss();
        }
    }
    else if( t == wxEVT_MOUSEWHEEL )
    {
        const wxPoint pt = ::wxGetMousePosition();
        if( m_card->IsShown() && m_card->GetScreenRect().Contains( pt ) )
        {
            if( auto* wEvt = dynamic_cast<wxMouseEvent*>( &aEvent ) )
            {
                m_card->ScrollByWheel( wEvt->GetWheelRotation() );
                return Event_Processed;
            }
        }
        else
        {
            Dismiss();
        }
    }
    else if( t == wxEVT_ACTIVATE_APP )
    {
        if( auto* actEvt = dynamic_cast<wxActivateEvent*>( &aEvent ) )
        {
            if( !actEvt->GetActive() )
            {
                Dismiss();
            }
        }
    }
    return Event_Skip;
}

static void DismissActiveAppleComboPopupCb( void* )
{
    if( auto sess = ActiveComboPopupSession() )
    {
        sess->Dismiss();
    }
}

static void DismissAppleComboPopupFor( HWND aHwnd )
{
    if( auto sess = ActiveComboPopupSession() )
    {
        if( !aHwnd || sess->GetComboHwnd() == aHwnd )
        {
            sess->ClearComboStatePtr( aHwnd );
            sess->Dismiss();
        }
    }
}

static bool ShowAppleComboPopup( HWND aHwnd, AppleCtrlState* aState )
{
    if( !aHwnd || !::IsWindow( aHwnd ) || !::IsWindowEnabled( aHwnd ) )
    {
        return false;
    }
    const LRESULT count = ::SendMessageW( aHwnd, CB_GETCOUNT, 0, 0 );
    if( count <= 0 || count > 4096 )
    {
        return false;
    }

    wxWindow* wxWin = wxFindWinFromHandle( aHwnd );
    if( !wxWin )
    {
        return false;
    }

    // Toggle-close if user clicked the same trigger while its popup was already open
    if( auto existing = ActiveComboPopupSession() )
    {
        const bool sameCombo = ( existing->GetComboHwnd() == aHwnd );
        existing->Dismiss();
        if( sameCombo )
        {
            return true;
        }
    }
    {
        const auto& guard = LastComboPopupDismiss();
        if( guard.comboHwnd == aHwnd )
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - guard.tick )
                                     .count();
            if( elapsed >= 0 && elapsed < 220 )
            {
                return true;
            }
        }
    }

    // Ensure global overlay dismisser is registered once
    static bool s_dismisserRegistered = false;
    if( !s_dismisserRegistered )
    {
        LixteenRegisterFloatingOverlayDismisser( &g_comboPopupDismisserTag, &DismissActiveAppleComboPopupCb );
        s_dismisserRegistered = true;
    }

    auto* bcb = wxDynamicCast( wxWin, wxBitmapComboBox );
    std::vector<AppleComboPopupItem> items;
    items.reserve( static_cast<size_t>( count ) );
    for( int i = 0; i < static_cast<int>( count ); ++i )
    {
        const LRESULT len = ::SendMessageW( aHwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>( i ), 0 );
        std::wstring  txt;
        if( len > 0 && len < 4096 )
        {
            txt.resize( static_cast<size_t>( len ) + 1u, L'\0' );
            ::SendMessageW( aHwnd, CB_GETLBTEXT, static_cast<WPARAM>( i ),
                            reinterpret_cast<LPARAM>( txt.data() ) );
            txt.resize( ::wcslen( txt.c_str() ) );
        }
        AppleComboPopupItem it;
        it.label = wxString( txt.c_str(), txt.size() );
        if( bcb )
        {
            it.bitmap = bcb->GetItemBitmap( static_cast<unsigned int>( i ) );
        }
        items.push_back( std::move( it ) );
    }

    const int sel = static_cast<int>( ::SendMessageW( aHwnd, CB_GETCURSEL, 0, 0 ) );
    wxWindow* topParent = wxGetTopLevelParent( wxWin );
    wxWindow* owner     = topParent ? topParent : wxWin;

    wxFont popFont = wxWin->GetFont();
    if( !popFont.IsOk() )
    {
        popFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL );
    }

    auto session = std::make_shared<AppleComboPopupSession>();
    ActiveComboPopupSession() = session;
    new AppleComboPopupCard( owner, session, aHwnd, aState, std::move( items ), sel, popFont );
    return true;
}

} // namespace

void PaintAppleComboBox( HWND aHwnd, HDC aTargetDc, const AppleCtrlState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const UINT                dpi        = GetHwndDpi( aHwnd );
    const LIXTEEN_UI_PALETTE& pal        = LixteenGetActiveUiPalette();
    const wxColour            parentBg   = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style      = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                enabled    = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const bool                dropped    = ( aState && aState->popupOpen ) ||
                                           ( ::SendMessageW( aHwnd, CB_GETDROPPEDSTATE, 0, 0 ) != 0 );
    const bool                hovered    = enabled && aState && aState->hovered;
    const bool                isDropList = ( ( style & 0x0003L ) == CBS_DROPDOWNLIST );

    COMBOBOXINFO cbi{};
    cbi.cbSize        = sizeof( cbi );
    const bool hasCbi = ( ::GetComboBoxInfo( aHwnd, &cbi ) != FALSE );
    const bool focused =
        enabled && ( ::GetFocus() == aHwnd || ( hasCbi && cbi.hwndItem && ::GetFocus() == cbi.hwndItem ) );

    const int  chevronAreaW = std::clamp( ScaleDpi( 26, dpi ), 20, std::max( 22, w / 3 ) );
    const int  capLeftW     = std::max( 14, ScaleDpi( 13, dpi ) );
    const int  capRightW    = std::max( capLeftW, chevronAreaW + ScaleDpi( 6, dpi ) );
    const int  midSrcW      = 8;
    const int  spriteW      = capLeftW + midSrcW + capRightW;
    const bool use3Sl       = ( w >= spriteW );
    const int  renderW      = use3Sl ? spriteW : w;

    struct ComboSpriteCacheEntry
    {
        std::uint64_t key = 0;
        int           w   = 0;
        int           h   = 0;
        wxBitmap      bmp;
    };
    thread_local ComboSpriteCacheEntry tl_cbCache[16];
    thread_local int                   tl_cbNext = 0;

    std::uint64_t cKey = 14695981039346656037ULL;
    auto mixC          = [&]( std::uint64_t v ) {
        cKey ^= v;
        cKey *= 1099511628211ULL;
    };
    mixC( static_cast<std::uint64_t>( pal.mode ) );
    mixC( static_cast<std::uint64_t>( parentBg.GetRGBA() ) );
    mixC( static_cast<std::uint64_t>( dpi ) );
    mixC( static_cast<std::uint64_t>( chevronAreaW ) );
    mixC( ( enabled ? 1ULL : 0ULL ) | ( dropped ? 2ULL : 0ULL ) | ( hovered ? 4ULL : 0ULL ) |
          ( focused ? 8ULL : 0ULL ) | ( use3Sl ? 16ULL : 0ULL ) );

    const wxBitmap* cachedSprite = nullptr;
    for( const auto& ce : tl_cbCache )
    {
        if( ce.bmp.IsOk() && ce.w == renderW && ce.h == h && ce.key == cKey )
        {
            cachedSprite = &ce.bmp;
            break;
        }
    }

    if( !cachedSprite )
    {
        ComboSpriteCacheEntry& slot = tl_cbCache[tl_cbNext];
        tl_cbNext                   = ( tl_cbNext + 1 ) % 16;
        slot.bmp                    = wxBitmap( renderW, h );
        slot.w                      = renderW;
        slot.h                      = h;
        slot.key                    = cKey;
        wxMemoryDC spriteDc( slot.bmp );

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( spriteDc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( parentBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRectangle( 0.0, 0.0, static_cast<double>( renderW ), static_cast<double>( h ) );

            const double inset = ScaleDpiF( 1.2, dpi );
            const double rw    = std::max( 2.0, static_cast<double>( renderW ) - 2.0 * inset );
            const double rh    = std::max( 2.0, static_cast<double>( h ) - 2.0 * inset );
            const double rad   = std::min( ScaleDpiF( 8.0, dpi ), std::min( rw, rh ) * 0.42 );

            if( focused || dropped )
            {
                DrawAppleFocusRing( gc.get(), inset, inset, rw, rh, rad, pal.accentBlue, pal.dark );
            }

            wxColour fillCol;
            wxColour borderCol;
            if( pal.dark )
            {
                fillCol   = !enabled ? wxColour( 35, 37, 42 )
                                     : ( hovered || dropped ? wxColour( 48, 52, 62 ) : wxColour( 40, 44, 53 ) );
                borderCol = ( focused || dropped ) ? pal.accentBlue
                                                   : ( hovered ? wxColour( 92, 99, 116 ) : wxColour( 64, 70, 84 ) );
            }
            else if( pal.mode == LIXTEEN_THEME_MODE::EYECARE )
            {
                fillCol   = !enabled ? wxColour( 236, 242, 238 )
                                     : ( hovered || dropped ? wxColour( 244, 249, 246 ) : wxColour( 250, 252, 250 ) );
                borderCol = ( focused || dropped ) ? pal.accentBlue
                                                   : ( hovered ? wxColour( 150, 178, 161 ) : wxColour( 184, 203, 191 ) );
            }
            else
            {
                fillCol   = !enabled ? wxColour( 248, 249, 252 )
                                     : ( hovered || dropped ? wxColour( 250, 251, 253 ) : wxColour( 255, 255, 255 ) );
                borderCol = ( focused || dropped ) ? pal.accentBlue
                                                   : ( hovered ? wxColour( 174, 186, 205 ) : wxColour( 210, 216, 227 ) );
            }

            gc->SetBrush( wxBrush( fillCol ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( borderCol, ( focused || dropped ) ? ScaleDpiF( 1.25, dpi ) : 1.0 ) );
            gc->DrawRoundedRectangle( inset, inset, rw, rh, rad );

            const wxColour chevCol = !enabled
                ? pal.textSecondary
                : ( dropped ? pal.accentBlue : ( hovered ? pal.textPrimary : pal.textSecondary ) );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( chevCol, ScaleDpiF( 1.55, dpi ) )
                    .Cap( wxCAP_ROUND )
                    .Join( wxJOIN_ROUND ) ) );
            gc->SetBrush( *wxTRANSPARENT_BRUSH );

            const double ccx = static_cast<double>( renderW ) - static_cast<double>( chevronAreaW ) * 0.52;
            const double ccy = static_cast<double>( h ) * 0.50;
            const double hw  = ScaleDpiF( 3.6, dpi );
            const double hh  = ScaleDpiF( 2.0, dpi );
            wxGraphicsPath chev = gc->CreatePath();
            if( dropped )
            {
                chev.MoveToPoint( ccx - hw, ccy + hh );
                chev.AddLineToPoint( ccx, ccy - hh );
                chev.AddLineToPoint( ccx + hw, ccy + hh );
            }
            else
            {
                chev.MoveToPoint( ccx - hw, ccy - hh );
                chev.AddLineToPoint( ccx, ccy + hh );
                chev.AddLineToPoint( ccx + hw, ccy - hh );
            }
            gc->StrokePath( chev );
        }
        spriteDc.SelectObject( wxNullBitmap );
        cachedSprite = &slot.bmp;
    }

    HGDIOBJ oldScratchBmp = nullptr;
    HDC     memHdc        = GetThreadScratchSurface().Acquire( aTargetDc, w, h, &oldScratchBmp );
    if( !memHdc )
    {
        return;
    }
    if( use3Sl )
    {
        BlitHorizontal3Slice( memHdc, w, h, *cachedSprite, capLeftW, midSrcW, capRightW );
    }
    else
    {
        wxMemoryDC srcDc( const_cast<wxBitmap&>( *cachedSprite ) );
        ::BitBlt( memHdc, 0, 0, w, h, static_cast<HDC>( srcDc.GetHDC() ), 0, 0, SRCCOPY );
    }

    if( isDropList )
    {
        int       textLeft = ScaleDpi( 11, dpi );
        wxWindow* wObj     = wxFindWinFromHandle( aHwnd );
        const int sel      = static_cast<int>( ::SendMessageW( aHwnd, CB_GETCURSEL, 0, 0 ) );

        // Preserve color swatches in wxBitmapComboBox (e.g. Stackup layer color column)
        if( auto* bcb = wxDynamicCast( wObj, wxBitmapComboBox ); bcb && sel >= 0 )
        {
            const wxBitmap itemBmp = bcb->GetItemBitmap( static_cast<unsigned int>( sel ) );
            if( itemBmp.IsOk() )
            {
                const int bw = itemBmp.GetWidth();
                const int bh = itemBmp.GetHeight();
                wxDCTemp tmpDc( static_cast<WXHDC>( memHdc ), wxSize( w, h ) );
                tmpDc.DrawBitmap( itemBmp, textLeft, ( h - bh ) / 2, true );
                textLeft += bw + ScaleDpi( 6, dpi );
            }
        }

        std::wstring label;
        if( sel != CB_ERR )
        {
            const LRESULT len = ::SendMessageW( aHwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>( sel ), 0 );
            if( len > 0 && len < 2048 )
            {
                label.resize( static_cast<size_t>( len ) + 1u, L'\0' );
                ::SendMessageW( aHwnd, CB_GETLBTEXT, static_cast<WPARAM>( sel ),
                                reinterpret_cast<LPARAM>( label.data() ) );
                label.resize( ::wcslen( label.c_str() ) );
            }
        }
        else if( wObj )
        {
            wchar_t buf[256]{};
            const int len = ::GetWindowTextW( aHwnd, buf, 255 );
            if( len > 0 )
            {
                label.assign( buf, static_cast<size_t>( len ) );
            }
        }

        if( !label.empty() )
        {
            HFONT hFont = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
            if( !hFont )
            {
                hFont = static_cast<HFONT>( ::GetStockObject( DEFAULT_GUI_FONT ) );
            }
            HGDIOBJ oldFont = ::SelectObject( memHdc, hFont );
            ::SetBkMode( memHdc, TRANSPARENT );
            ::SetTextColor( memHdc, ToColorRef( enabled ? pal.textPrimary : pal.textSecondary ) );
            RECT trc{ textLeft, 1, std::max( textLeft + 4, w - chevronAreaW - ScaleDpi( 2, dpi ) ), h - 1 };
            ::DrawTextW( memHdc, label.c_str(), static_cast<int>( label.size() ), &trc,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX );
            if( oldFont )
            {
                ::SelectObject( memHdc, oldFont );
            }
        }

        ::BitBlt( aTargetDc, 0, 0, w, h, memHdc, 0, 0, SRCCOPY );
    }
    else
    {
        // Editable ComboBox: exclude child Edit rectangle so native typing stays sharp
        const int saved = ::SaveDC( aTargetDc );
        if( hasCbi && cbi.hwndItem && ::IsWindowVisible( cbi.hwndItem ) )
        {
            RECT editRc{};
            if( ::GetWindowRect( cbi.hwndItem, &editRc ) )
            {
                POINT pts[2] = { { editRc.left, editRc.top }, { editRc.right, editRc.bottom } };
                ::MapWindowPoints( nullptr, aHwnd, pts, 2 );
                ::ExcludeClipRect( aTargetDc, pts[0].x, pts[0].y, pts[1].x, pts[1].y );
            }
        }
        ::BitBlt( aTargetDc, 0, 0, w, h, memHdc, 0, 0, SRCCOPY );
        if( saved )
        {
            ::RestoreDC( aTargetDc, saved );
        }
    }
    if( oldScratchBmp )
    {
        ::SelectObject( memHdc, oldScratchBmp );
    }
}

LRESULT CALLBACK AppleComboSubclassProc( HWND      aHwnd,
                                         UINT      aMsg,
                                         WPARAM    aWParam,
                                         LPARAM    aLParam,
                                         UINT_PTR  aIdSubclass,
                                         DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleCtrlState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        DismissAppleComboPopupFor( aHwnd );
        ::RemoveWindowSubclass( aHwnd, &AppleComboSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }

    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleComboBox( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }

    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleComboBox( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }

    const LONG_PTR style      = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool     isDropList = ( ( style & 0x0003L ) == CBS_DROPDOWNLIST );

    if( aMsg == WM_LBUTTONDOWN || aMsg == WM_LBUTTONDBLCLK )
    {
        if( ::IsWindowEnabled( aHwnd ) )
        {
            bool openSequoiaPopup = isDropList;
            if( !openSequoiaPopup )
            {
                // Editable CBS_DROPDOWN: clicking the right chevron button also opens Sequoia popover
                RECT cli{};
                if( ::GetClientRect( aHwnd, &cli ) )
                {
                    const int  x        = static_cast<short>( LOWORD( aLParam ) );
                    const UINT dpi      = GetHwndDpi( aHwnd );
                    const int  chevArea = std::clamp( ScaleDpi( 26, dpi ), 20, std::max( 22, static_cast<int>( cli.right - cli.left ) / 3 ) );
                    if( x >= ( cli.right - chevArea - ScaleDpi( 4, dpi ) ) )
                    {
                        openSequoiaPopup = true;
                    }
                }
            }
            if( openSequoiaPopup && ::SendMessageW( aHwnd, CB_GETCOUNT, 0, 0 ) > 0 )
            {
                ::SetFocus( aHwnd );
                if( ShowAppleComboPopup( aHwnd, st ) )
                {
                    return 0;
                }
            }
        }
    }
    else if( aMsg == WM_KEYDOWN )
    {
        const bool altDown = ( ( ::GetKeyState( VK_MENU ) & 0x8000 ) != 0 );
        const bool wantPop = ( aWParam == VK_F4 ) ||
                             ( altDown && ( aWParam == VK_DOWN || aWParam == VK_UP ) ) ||
                             ( isDropList && aWParam == VK_SPACE );
        if( wantPop && ::IsWindowEnabled( aHwnd ) && ::SendMessageW( aHwnd, CB_GETCOUNT, 0, 0 ) > 0 )
        {
            if( ShowAppleComboPopup( aHwnd, st ) )
            {
                return 0;
            }
        }
    }
    else if( aMsg == WM_SHOWWINDOW && aWParam == FALSE )
    {
        DismissAppleComboPopupFor( aHwnd );
    }
    else if( aMsg == WM_MOUSEMOVE )
    {
        if( st && !st->hovered )
        {
            st->hovered = true;
            EnsureTrackMouseLeave( aHwnd, st );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( st )
        {
            EnsureTrackMouseLeave( aHwnd, st );
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hovered )
            {
                st->hovered = false;
                ::InvalidateRect( aHwnd, nullptr, FALSE );
            }
        }
    }
    else if( aMsg == WM_SETFONT || aMsg == WM_DPICHANGED )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        SyncAppleComboEditHeight( aHwnd );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == WM_SETFOCUS || aMsg == WM_KILLFOCUS || aMsg == WM_ENABLE ||
             aMsg == CB_SETCURSEL || aMsg == WM_SETTEXT || aMsg == CB_SHOWDROPDOWN )
    {
        if( aMsg == CB_SHOWDROPDOWN )
        {
            if( aWParam == 0 )
            {
                DismissAppleComboPopupFor( aHwnd );
            }
            else if( isDropList && ::SendMessageW( aHwnd, CB_GETCOUNT, 0, 0 ) > 0 )
            {
                if( ShowAppleComboPopup( aHwnd, st ) )
                {
                    return TRUE;
                }
            }
            else
            {
                COMBOBOXINFO cbi{};
                cbi.cbSize = sizeof( cbi );
                if( ::GetComboBoxInfo( aHwnd, &cbi ) && cbi.hwndList )
                {
                    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
                    ::SetWindowTheme( cbi.hwndList, pal.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
                    const DWM_WINDOW_CORNER_PREFERENCE roundPref = DWMWCP_ROUND;
                    ::DwmSetWindowAttribute( cbi.hwndList, 33, &roundPref, sizeof( roundPref ) );
                    const COLORREF borderRef = ToColorRef( pal.hairline );
                    ::DwmSetWindowAttribute( cbi.hwndList, 34, &borderRef, sizeof( borderRef ) );
                    const UINT dpi = GetHwndDpi( aHwnd );
                    ::SendMessageW( aHwnd, CB_SETITEMHEIGHT, 0,
                                    ScaleDpi( std::clamp( LixteenScaleUiDip( 28 ), 24, 42 ), dpi ) );
                }
            }
        }
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

bool InstallAppleComboSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return false;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleComboSubclassProc, kAppleComboSubclassId, &existing ) )
    {
        SyncAppleComboEditHeight( aHwnd );
        return true;
    }
    const LONG_PTR style = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    // Skip simple (non-dropdown) comboboxes
    if( ( style & 0x0003L ) == CBS_SIMPLE )
    {
        return false;
    }

    auto* st = new AppleCtrlState();
    if( !::SetWindowSubclass( aHwnd, &AppleComboSubclassProc, kAppleComboSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
        return false;
    }
    SyncAppleComboEditHeight( aHwnd );
    return true;
}

// ============================================================================
// 4. Apple macOS Sequoia CheckBox & RadioButton Subclass (native wxCheckBox/wxRadioButton)
// ============================================================================
constexpr UINT_PTR kAppleCheckRadioSubclassId = 0x4C584304u;

void PaintAppleCheckRadio( HWND aHwnd, HDC aTargetDc, const AppleCtrlState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const UINT                dpi      = GetHwndDpi( aHwnd );
    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const LONG_PTR            btnType  = ( style & BS_TYPEMASK );
    wxWindow*                 wxWin    = wxFindWinFromHandle( aHwnd );
    auto*                     wxCb     = wxDynamicCast( wxWin, wxCheckBox );
    auto*                     wxRb     = wxDynamicCast( wxWin, wxRadioButton );
    const bool                isRadio  = ( btnType == BS_RADIOBUTTON || btnType == BS_AUTORADIOBUTTON ||
                                           wxRb != nullptr );
    const bool                rightBtn = ( ( style & BS_RIGHTBUTTON ) != 0 );
    const bool                multiLn  = ( ( style & BS_MULTILINE ) != 0 );
    const bool                enabled  = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const bool                hovered  = enabled && aState && aState->hovered;
    const bool                pressed  = enabled && aState && aState->pressed;
    const bool                focused  = enabled && ( ::GetFocus() == aHwnd );

    // Read state via wxCheckBox/wxRadioButton when available because wxMSW switches
    // GWL_STYLE to BS_OWNERDRAW on SetForegroundColour, making Win32 BM_GETCHECK return 0!
    bool checked = false;
    bool indet   = false;
    if( wxCb )
    {
        const wxCheckBoxState st3 = wxCb->Get3StateValue();
        checked = ( st3 == wxCHK_CHECKED );
        indet   = ( st3 == wxCHK_UNDETERMINED );
    }
    else if( wxRb )
    {
        checked = wxRb->GetValue();
    }
    else
    {
        const LRESULT chkState = ::SendMessageW( aHwnd, BM_GETCHECK, 0, 0 );
        checked = ( chkState == BST_CHECKED );
        indet   = ( !isRadio && chkState == BST_INDETERMINATE );
    }

    HGDIOBJ oldScratchBmp = nullptr;
    HDC     memHdc        = GetThreadScratchSurface().Acquire( aTargetDc, w, h, &oldScratchBmp );
    if( !memHdc )
    {
        return;
    }
    HFONT hFont = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
    if( !hFont )
    {
        hFont = static_cast<HFONT>( ::GetStockObject( DEFAULT_GUI_FONT ) );
    }
    int fontPixelH = ( aState && aState->lastFontH > 4 ) ? aState->lastFontH : 0;
    if( fontPixelH <= 4 )
    {
        fontPixelH      = ScaleDpi( 16, dpi );
        HGDIOBJ     old = ::SelectObject( memHdc, hFont );
        TEXTMETRICW tm{};
        if( ::GetTextMetricsW( memHdc, &tm ) && tm.tmHeight > 0 )
        {
            fontPixelH = tm.tmHeight;
        }
        if( old )
            ::SelectObject( memHdc, old );
        if( aState )
            const_cast<AppleCtrlState*>( aState )->lastFontH = fontPixelH;
    }

    const int gapPx   = ScaleDpi( 5, dpi );
    const int idealBx = std::max( ScaleDpi( 15, dpi ), static_cast<int>( std::lround( fontPixelH * 0.80 ) ) );
    const int boxSz   = std::clamp( std::min( idealBx, h - 2 ), ScaleDpi( 13, dpi ), ScaleDpi( 24, dpi ) );
    const int boxX    = rightBtn ? std::max( 1, w - boxSz - ScaleDpi( 1, dpi ) ) : ScaleDpi( 1, dpi );
    const int boxY    = std::max( 1, ( h - boxSz ) / 2 );

    // Fill entire row background with hardware GDI brush (0 allocations during resize!)
    {
        static COLORREF s_chkBgRef   = CLR_INVALID;
        static HBRUSH   s_chkBgBrush = nullptr;
        const COLORREF  wantRef      = ToColorRef( parentBg );
        if( !s_chkBgBrush || s_chkBgRef != wantRef )
        {
            if( s_chkBgBrush )
                ::DeleteObject( s_chkBgBrush );
            s_chkBgBrush = ::CreateSolidBrush( wantRef );
            s_chkBgRef   = wantRef;
        }
        RECT fullRc{ 0, 0, w, h };
        ::FillRect( memHdc, &fullRc, s_chkBgBrush );
    }

    // Cache tiny (boxSz + 8) x (boxSz + 8) anti-aliased checkbox/radio glyph sprite!
    const int glyphPad = 4;
    const int glyphDim = boxSz + glyphPad * 2;
    struct CheckGlyphEntry
    {
        std::uint64_t key = 0;
        int           dim = 0;
        wxBitmap      bmp;
    };
    thread_local CheckGlyphEntry tl_glyphCache[24];
    thread_local int             tl_glyphNext = 0;

    std::uint64_t gKey = 14695981039346656037ULL;
    auto mixG          = [&]( std::uint64_t v ) {
        gKey ^= v;
        gKey *= 1099511628211ULL;
    };
    mixG( static_cast<std::uint64_t>( pal.mode ) );
    mixG( static_cast<std::uint64_t>( parentBg.GetRGBA() ) );
    mixG( static_cast<std::uint64_t>( boxSz ) );
    mixG( ( isRadio ? 1ULL : 0ULL ) | ( checked ? 2ULL : 0ULL ) | ( indet ? 4ULL : 0ULL ) |
          ( enabled ? 8ULL : 0ULL ) | ( hovered ? 16ULL : 0ULL ) | ( pressed ? 32ULL : 0ULL ) |
          ( focused ? 64ULL : 0ULL ) );

    const wxBitmap* cachedGlyph = nullptr;
    for( const auto& ge : tl_glyphCache )
    {
        if( ge.bmp.IsOk() && ge.dim == glyphDim && ge.key == gKey )
        {
            cachedGlyph = &ge.bmp;
            break;
        }
    }

    if( !cachedGlyph )
    {
        CheckGlyphEntry& slot = tl_glyphCache[tl_glyphNext];
        tl_glyphNext          = ( tl_glyphNext + 1 ) % 24;
        slot.bmp              = wxBitmap( glyphDim, glyphDim );
        slot.dim              = glyphDim;
        slot.key              = gKey;
        wxMemoryDC gDc( slot.bmp );

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( gDc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( parentBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRectangle( 0.0, 0.0, static_cast<double>( glyphDim ), static_cast<double>( glyphDim ) );

            const double bx  = static_cast<double>( glyphPad );
            const double by  = static_cast<double>( glyphPad );
            const double bs  = static_cast<double>( boxSz );
            const double rad = isRadio ? ( bs * 0.5 ) : std::clamp( bs * 0.28, 3.5, 5.0 );

            if( focused )
            {
                DrawAppleFocusRing( gc.get(), bx, by, bs, bs, rad, pal.accentBlue, pal.dark );
            }

            if( checked || indet )
            {
                wxColour base = enabled ? pal.accentBlue : ( pal.dark ? wxColour( 58, 72, 92 ) : wxColour( 168, 194, 226 ) );
                if( enabled && pressed )
                    base = ShiftRgb( base, -16 );
                else if( enabled && hovered )
                    base = ShiftRgb( base, +12 );

                const wxColour topCol = ShiftRgb( base, enabled ? +12 : 0 );
                const wxColour botCol = ShiftRgb( base, enabled ? -8 : 0 );
                gc->SetBrush( gc->CreateLinearGradientBrush( bx, by, bx, by + bs, topCol, botCol ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                if( isRadio )
                    gc->DrawEllipse( bx, by, bs, bs );
                else
                    gc->DrawRoundedRectangle( bx, by, bs, bs, rad );

                if( enabled )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( wxColour( 255, 255, 255, 54 ), 1.0 ) );
                    if( isRadio )
                        gc->DrawEllipse( bx + 0.6, by + 0.6, std::max( 1.0, bs - 1.2 ), std::max( 1.0, bs - 1.2 ) );
                    else
                        gc->DrawRoundedRectangle( bx + 0.6, by + 0.6, std::max( 1.0, bs - 1.2 ),
                                                  std::max( 1.0, bs - 1.2 ), std::max( 1.5, rad - 0.6 ) );
                }

                if( isRadio )
                {
                    const double dotD = std::max( 4.5, bs * 0.38 );
                    gc->SetBrush( wxBrush( *wxWHITE ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawEllipse( bx + ( bs - dotD ) * 0.5, by + ( bs - dotD ) * 0.5, dotD, dotD );
                }
                else if( indet )
                {
                    const double cy = by + bs * 0.5;
                    gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( *wxWHITE, std::max( 1.8, bs * 0.13 ) ).Cap( wxCAP_ROUND ) ) );
                    gc->StrokeLine( bx + bs * 0.25, cy, bx + bs * 0.75, cy );
                }
                else
                {
                    wxGraphicsPath ck = gc->CreatePath();
                    ck.MoveToPoint( bx + bs * 0.23, by + bs * 0.53 );
                    ck.AddLineToPoint( bx + bs * 0.43, by + bs * 0.73 );
                    ck.AddLineToPoint( bx + bs * 0.78, by + bs * 0.29 );
                    gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( *wxWHITE, std::max( 1.75, bs * 0.13 ) )
                            .Cap( wxCAP_ROUND )
                            .Join( wxJOIN_ROUND ) ) );
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->StrokePath( ck );
                }
            }
            else
            {
                wxColour fillCol = pal.dark
                    ? ( hovered ? wxColour( 56, 56, 60 ) : wxColour( 44, 44, 48 ) )
                    : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                            ? ( hovered ? wxColour( 242, 248, 244 ) : wxColour( 248, 251, 249 ) )
                            : ( hovered ? wxColour( 248, 249, 252 ) : wxColour( 255, 255, 255 ) ) );
                wxColour edgeCol = hovered
                    ? pal.accentBlue
                    : ( pal.dark ? wxColour( 82, 82, 88 )
                                 : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE ? wxColour( 176, 190, 180 )
                                                                             : wxColour( 196, 196, 204 ) ) );
                if( !enabled )
                {
                    fillCol = pal.dark ? wxColour( 36, 36, 38 ) : pal.chromeBg;
                    edgeCol = pal.hairline;
                }

                if( !pal.dark && enabled )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( wxColour( 0, 0, 0, 16 ), 1.0 ) );
                    if( isRadio )
                        gc->DrawEllipse( bx, by + 0.7, bs, bs );
                    else
                        gc->DrawRoundedRectangle( bx, by + 0.7, bs, bs, rad );
                }

                gc->SetBrush( wxBrush( fillCol ) );
                gc->SetPen( wxPen( edgeCol, 1.0 ) );
                if( isRadio )
                    gc->DrawEllipse( bx + 0.5, by + 0.5, bs - 1.0, bs - 1.0 );
                else
                    gc->DrawRoundedRectangle( bx + 0.5, by + 0.5, bs - 1.0, bs - 1.0, rad );
            }
        }
        gDc.SelectObject( wxNullBitmap );
        cachedGlyph = &slot.bmp;
    }

    {
        wxMemoryDC srcDc( const_cast<wxBitmap&>( *cachedGlyph ) );
        ::BitBlt( memHdc, boxX - glyphPad, boxY - glyphPad, glyphDim, glyphDim,
                  static_cast<HDC>( srcDc.GetHDC() ), 0, 0, SRCCOPY );
    }

    wchar_t textBuf[256]{};
    const int textLen = ::GetWindowTextW( aHwnd, textBuf, 255 );
    if( textLen > 0 )
    {
        HGDIOBJ oldFont = ::SelectObject( memHdc, hFont );
        ::SetBkMode( memHdc, TRANSPARENT );
        ::SetTextColor( memHdc, ToColorRef( enabled ? pal.textPrimary : pal.textSecondary ) );

        RECT trc = rightBtn ? RECT{ 1, 0, std::max( 4, boxX - gapPx ), h }
                            : RECT{ boxX + boxSz + gapPx, 0, w, h };
        DWORD flags = DT_LEFT | DT_HIDEPREFIX;
        if( multiLn )
            flags |= DT_WORDBREAK;
        else
            flags |= DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
        ::DrawTextW( memHdc, textBuf, textLen, &trc, flags );

        if( oldFont )
            ::SelectObject( memHdc, oldFont );
    }

    ::BitBlt( aTargetDc, 0, 0, w, h, memHdc, 0, 0, SRCCOPY );
    if( oldScratchBmp )
    {
        ::SelectObject( memHdc, oldScratchBmp );
    }
}

LRESULT CALLBACK AppleCheckRadioSubclassProc( HWND      aHwnd,
                                              UINT      aMsg,
                                              WPARAM    aWParam,
                                              LPARAM    aLParam,
                                              UINT_PTR  aIdSubclass,
                                              DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleCtrlState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleCheckRadioSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }
    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }
    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleCheckRadio( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }
    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleCheckRadio( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }
    if( aMsg == WM_MOUSEMOVE )
    {
        if( st && !st->hovered )
        {
            st->hovered = true;
            EnsureTrackMouseLeave( aHwnd, st );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( st )
        {
            EnsureTrackMouseLeave( aHwnd, st );
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hovered || st->pressed )
            {
                st->hovered = false;
                st->pressed = false;
                ::InvalidateRect( aHwnd, nullptr, FALSE );
            }
        }
    }
    else if( aMsg == WM_LBUTTONDOWN )
    {
        if( st )
            st->pressed = true;
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == WM_LBUTTONUP || aMsg == WM_CAPTURECHANGED )
    {
        if( st )
            st->pressed = false;
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == BM_SETCHECK || aMsg == BM_SETSTATE || aMsg == WM_SETFOCUS ||
             aMsg == WM_KILLFOCUS || aMsg == WM_ENABLE || aMsg == WM_SETTEXT ||
             aMsg == WM_SETFONT || aMsg == WM_DPICHANGED || aMsg == WM_KEYUP )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleCheckboxRadioSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleCheckRadioSubclassProc, kAppleCheckRadioSubclassId, &existing ) )
    {
        return;
    }
    const LONG_PTR style   = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const LONG_PTR btnType = ( style & BS_TYPEMASK );
    if( ( style & BS_PUSHLIKE ) != 0 )
    {
        return;
    }
    wxWindow*  wxWin   = wxFindWinFromHandle( aHwnd );
    const bool isWxChk = ( wxDynamicCast( wxWin, wxCheckBox ) != nullptr );
    const bool isWxRad = ( wxDynamicCast( wxWin, wxRadioButton ) != nullptr );
    const bool isChkOrRadio = ( btnType == BS_CHECKBOX || btnType == BS_AUTOCHECKBOX ||
                                btnType == BS_3STATE || btnType == BS_AUTO3STATE ||
                                btnType == BS_RADIOBUTTON || btnType == BS_AUTORADIOBUTTON ||
                                isWxChk || isWxRad );
    if( !isChkOrRadio )
    {
        return;
    }
    // Remove any accidental push-button subclass if wxMSW converted this checkbox to BS_OWNERDRAW
    DWORD_PTR btnRef = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleButtonSubclassProc, kAppleButtonSubclassId, &btnRef ) )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleButtonSubclassProc, kAppleButtonSubclassId );
        delete reinterpret_cast<AppleCtrlState*>( btnRef );
    }
    auto* st = new AppleCtrlState();
    if( !::SetWindowSubclass( aHwnd, &AppleCheckRadioSubclassProc, kAppleCheckRadioSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
    }
}

// ============================================================================
// 5. Apple macOS Sequoia Segmented TabControl Subclass (SysTabControl32 / wxNotebook)
// ============================================================================
constexpr UINT_PTR kAppleTabControlSubclassId = 0x4C585405u;

struct AppleTabState : AppleCtrlState
{
    int   hoverTab       = -1;
    int   stripH         = 0;
    bool  isTopTabCached = false;
    bool  isTopTab       = true;
    HFONT srcFont        = nullptr;
    HFONT boldFont       = nullptr;

    ~AppleTabState()
    {
        if( boldFont )
        {
            ::DeleteObject( boldFont );
            boldFont = nullptr;
        }
    }
};

void PaintAppleTabControl( HWND aHwnd, HDC aTargetDc, AppleTabState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const int                 count    = TabCtrl_GetItemCount( aHwnd );
    const int                 selIdx   = TabCtrl_GetCurSel( aHwnd );
    const int                 hoverIdx = aState ? aState->hoverTab : -1;

    std::vector<RECT> tabRects( static_cast<size_t>( std::max( 0, count ) ) );
    int minL = w;
    int minT = h;
    int maxR = 0;
    int maxB = 0;
    for( int i = 0; i < count; ++i )
    {
        if( TabCtrl_GetItemRect( aHwnd, i, &tabRects[static_cast<size_t>( i )] ) )
        {
            const RECT& tr = tabRects[static_cast<size_t>( i )];
            minL = std::min( minL, static_cast<int>( tr.left ) );
            minT = std::min( minT, static_cast<int>( tr.top ) );
            maxR = std::max( maxR, static_cast<int>( tr.right ) );
            maxB = std::max( maxB, static_cast<int>( tr.bottom ) );
        }
    }

    // Allocate offscreen bitmap ONLY for the top tab-strip band (20x smaller than full notebook!)
    const int stripH = ( maxB > 0 ) ? std::min( h, maxB + 4 ) : std::min( h, 40 );
    if( aState )
    {
        aState->stripH = stripH;
    }

    wxBitmap   bmp( w, stripH );
    wxMemoryDC memDc( bmp );
    if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( parentBg ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRectangle( 0.0, 0.0, static_cast<double>( w ), static_cast<double>( stripH ) );

        if( count > 0 )
        {
            if( maxR > minL && maxB > minT )
            {
                const double trackX = std::max( 2.0, static_cast<double>( minL ) - 2.0 );
                const double trackY = std::max( 1.0, static_cast<double>( minT ) );
                const double trackW = std::min( static_cast<double>( w ) - trackX - 2.0,
                                                static_cast<double>( maxR - minL ) + 4.0 );
                const double trackH = static_cast<double>( maxB - minT );
                const double trRad  = std::clamp( trackH * 0.30, 6.0, 8.5 );

                // Recessed macOS Sequoia segmented track
                gc->SetBrush( wxBrush( pal.pillSlotBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( trackX, trackY, trackW, trackH, trRad );

                // Subtle divider hairlines between unselected adjacent tabs
                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                for( int i = 1; i < count; ++i )
                {
                    if( i == selIdx || ( i - 1 ) == selIdx || i == hoverIdx || ( i - 1 ) == hoverIdx )
                        continue;
                    const RECT& prevR = tabRects[static_cast<size_t>( i - 1 )];
                    const RECT& curR  = tabRects[static_cast<size_t>( i )];
                    if( prevR.top == curR.top && curR.right > curR.left )
                    {
                        const double dx = static_cast<double>( curR.left );
                        gc->StrokeLine( dx, static_cast<double>( curR.top ) + 5.0,
                                        dx, static_cast<double>( curR.bottom ) - 5.0 );
                    }
                }

                // Draw active & hovered thumbs
                for( int i = 0; i < count; ++i )
                {
                    const RECT& tr = tabRects[static_cast<size_t>( i )];
                    if( tr.right <= tr.left || tr.bottom <= tr.top )
                        continue;
                    const double ix = static_cast<double>( tr.left ) + 1.5;
                    const double iy = static_cast<double>( tr.top ) + 2.0;
                    const double iw = std::max( 2.0, static_cast<double>( tr.right - tr.left ) - 3.0 );
                    const double ih = std::max( 2.0, static_cast<double>( tr.bottom - tr.top ) - 4.0 );
                    const double ir = std::max( 4.0, trRad - 1.5 );

                    if( i == selIdx )
                    {
                        if( !pal.dark )
                        {
                            gc->SetBrush( wxBrush( wxColour( 0, 0, 0, 20 ) ) );
                            gc->SetPen( *wxTRANSPARENT_PEN );
                            gc->DrawRoundedRectangle( ix, iy + 1.0, iw, ih, ir );
                        }
                        gc->SetBrush( wxBrush( pal.pillActiveBg ) );
                        gc->SetPen( wxPen( pal.dark ? wxColour( 255, 255, 255, 26 ) : wxColour( 0, 0, 0, 14 ), 1.0 ) );
                        gc->DrawRoundedRectangle( ix, iy, iw, ih, ir );
                    }
                    else if( i == hoverIdx )
                    {
                        gc->SetBrush( wxBrush( pal.btnHoverBg ) );
                        gc->SetPen( *wxTRANSPARENT_PEN );
                        gc->DrawRoundedRectangle( ix, iy, iw, ih, ir );
                    }
                }

                // Crisp subtle separator below tab bar
                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                gc->StrokeLine( 0.0, static_cast<double>( maxB ) + 2.5,
                                static_cast<double>( w ), static_cast<double>( maxB ) + 2.5 );
            }

            // Draw crisp ClearType labels with cached bold HFONT
            HDC   memHdc = static_cast<HDC>( memDc.GetHDC() );
            HFONT hFont  = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
            if( !hFont )
                hFont = static_cast<HFONT>( ::GetStockObject( DEFAULT_GUI_FONT ) );

            HFONT boldFont = nullptr;
            if( aState )
            {
                if( aState->srcFont != hFont || !aState->boldFont )
                {
                    if( aState->boldFont )
                    {
                        ::DeleteObject( aState->boldFont );
                        aState->boldFont = nullptr;
                    }
                    aState->srcFont = hFont;
                    LOGFONTW lf{};
                    if( hFont && ::GetObjectW( hFont, sizeof( lf ), &lf ) > 0 )
                    {
                        lf.lfWeight      = FW_SEMIBOLD;
                        aState->boldFont = ::CreateFontIndirectW( &lf );
                    }
                }
                boldFont = aState->boldFont;
            }

            ::SetBkMode( memHdc, TRANSPARENT );
            for( int i = 0; i < count; ++i )
            {
                const RECT& tr = tabRects[static_cast<size_t>( i )];
                if( tr.right <= tr.left || tr.bottom <= tr.top )
                    continue;
                wchar_t  buf[256]{};
                TCITEMW  tci{};
                tci.mask       = TCIF_TEXT;
                tci.pszText    = buf;
                tci.cchTextMax = 255;
                if( !TabCtrl_GetItem( aHwnd, i, &tci ) || buf[0] == L'\0' )
                    continue;

                const bool     active  = ( i == selIdx );
                const bool     hovered = ( i == hoverIdx );
                HGDIOBJ        oldF    = ::SelectObject( memHdc, ( active && boldFont ) ? boldFont : hFont );
                const wxColour col     = active ? pal.textPrimary : ( hovered ? pal.textPrimary : pal.textToolbarIdle );
                ::SetTextColor( memHdc, ToColorRef( col ) );
                RECT drawRc = tr;
                ::DrawTextW( memHdc, buf, -1, &drawRc,
                             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_HIDEPREFIX );
                if( oldF )
                    ::SelectObject( memHdc, oldF );
            }
        }
    }

    // Clip out visible direct child page windows via O(direct children) GW_CHILD loop
    const int saved = ::SaveDC( aTargetDc );
    for( HWND child = ::GetWindow( aHwnd, GW_CHILD ); child != nullptr; child = ::GetWindow( child, GW_HWNDNEXT ) )
    {
        if( ::IsWindowVisible( child ) )
        {
            RECT cr{};
            if( ::GetWindowRect( child, &cr ) )
            {
                POINT pts[2] = { { cr.left, cr.top }, { cr.right, cr.bottom } };
                ::MapWindowPoints( nullptr, aHwnd, pts, 2 );
                ::ExcludeClipRect( aTargetDc, pts[0].x, pts[0].y, pts[1].x, pts[1].y );
            }
        }
    }

    ::BitBlt( aTargetDc, 0, 0, w, stripH, static_cast<HDC>( memDc.GetHDC() ), 0, 0, SRCCOPY );
    if( stripH < h )
    {
        // Fill any exposed notebook perimeter outside visible child pages with pure GDI
        static COLORREF s_tabBgCol   = CLR_INVALID;
        static HBRUSH   s_tabBgBrush = nullptr;
        const COLORREF  wantCol      = ToColorRef( parentBg );
        if( !s_tabBgBrush || s_tabBgCol != wantCol )
        {
            if( s_tabBgBrush )
                ::DeleteObject( s_tabBgBrush );
            s_tabBgBrush = ::CreateSolidBrush( wantCol );
            s_tabBgCol   = wantCol;
        }
        RECT belowRc{ 0, stripH, w, h };
        ::FillRect( aTargetDc, &belowRc, s_tabBgBrush );
    }
    if( saved )
        ::RestoreDC( aTargetDc, saved );
}

LRESULT CALLBACK AppleTabControlSubclassProc( HWND      aHwnd,
                                              UINT      aMsg,
                                              WPARAM    aWParam,
                                              LPARAM    aLParam,
                                              UINT_PTR  aIdSubclass,
                                              DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleTabState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleTabControlSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( st && !st->isTopTabCached )
    {
        st->isTopTabCached = true;
        st->isTopTab       = true;
        if( wxWindow* w = wxFindWinFromHandle( aHwnd ) )
        {
            if( ( w->GetWindowStyleFlag() & ( wxNB_BOTTOM | wxNB_LEFT | wxNB_RIGHT ) ) != 0 )
                st->isTopTab = false;
        }
        else if( ( ::GetWindowLongPtrW( aHwnd, GWL_STYLE ) & ( TCS_VERTICAL | TCS_BOTTOM ) ) != 0 )
        {
            st->isTopTab = false;
        }
    }
    if( st && !st->isTopTab )
    {
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }
    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleTabControl( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }
    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleTabControl( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }
    if( aMsg == WM_PRINT && aWParam != 0 )
    {
        HDC hdc = reinterpret_cast<HDC>( aWParam );
        if( ( aLParam & ( PRF_ERASEBKGND | PRF_CLIENT ) ) != 0 )
        {
            PaintAppleTabControl( aHwnd, hdc, st );
        }
        if( ( aLParam & PRF_CHILDREN ) != 0 )
        {
            for( HWND child = ::GetWindow( aHwnd, GW_CHILD ); child != nullptr; child = ::GetWindow( child, GW_HWNDNEXT ) )
            {
                if( ::IsWindowVisible( child ) )
                {
                    RECT cr{};
                    if( ::GetWindowRect( child, &cr ) )
                    {
                        POINT pt{ cr.left, cr.top };
                        ::ScreenToClient( aHwnd, &pt );
                        const int saved = ::SaveDC( hdc );
                        ::OffsetViewportOrgEx( hdc, pt.x, pt.y, nullptr );
                        ::SendMessageW( child, WM_PRINT, reinterpret_cast<WPARAM>( hdc ),
                                        PRF_CLIENT | PRF_NONCLIENT | PRF_ERASEBKGND | PRF_CHILDREN );
                        if( saved )
                            ::RestoreDC( hdc, saved );
                    }
                }
            }
        }
        return 0;
    }
    if( aMsg == WM_MOUSEMOVE )
    {
        if( st )
        {
            const int y = static_cast<short>( HIWORD( aLParam ) );
            if( st->stripH > 0 && y > st->stripH + 4 )
            {
                if( st->hoverTab != -1 )
                {
                    st->hoverTab = -1;
                    RECT stripRc{};
                    if( ::GetClientRect( aHwnd, &stripRc ) )
                    {
                        stripRc.bottom = st->stripH;
                        ::InvalidateRect( aHwnd, &stripRc, FALSE );
                    }
                }
                return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
            }
            TCHITTESTINFO hti{};
            hti.pt.x = static_cast<short>( LOWORD( aLParam ) );
            hti.pt.y = y;
            const int hit = static_cast<int>( ::SendMessageW( aHwnd, TCM_HITTEST, 0, reinterpret_cast<LPARAM>( &hti ) ) );
            EnsureTrackMouseLeave( aHwnd, st );
            if( hit != st->hoverTab )
            {
                st->hoverTab = hit;
                RECT stripRc{};
                if( ::GetClientRect( aHwnd, &stripRc ) && st->stripH > 0 )
                {
                    stripRc.bottom = st->stripH;
                    ::InvalidateRect( aHwnd, &stripRc, FALSE );
                }
                else
                {
                    ::InvalidateRect( aHwnd, nullptr, FALSE );
                }
            }
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hoverTab != -1 )
            {
                st->hoverTab = -1;
                RECT stripRc{};
                if( ::GetClientRect( aHwnd, &stripRc ) && st->stripH > 0 )
                {
                    stripRc.bottom = st->stripH;
                    ::InvalidateRect( aHwnd, &stripRc, FALSE );
                }
                else
                {
                    ::InvalidateRect( aHwnd, nullptr, FALSE );
                }
            }
        }
    }
    else if( aMsg == WM_SIZE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        RECT stripRc{};
        if( st && st->stripH > 0 && ::GetClientRect( aHwnd, &stripRc ) )
        {
            stripRc.bottom = std::min( stripRc.bottom, static_cast<LONG>( st->stripH + 4 ) );
            ::InvalidateRect( aHwnd, &stripRc, FALSE );
        }
        else
        {
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        return lr;
    }
    else if( aMsg == TCM_SETCURSEL || aMsg == TCM_INSERTITEMW || aMsg == TCM_DELETEITEM ||
             aMsg == WM_LBUTTONDOWN )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleTabControlSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleTabControlSubclassProc, kAppleTabControlSubclassId, &existing ) )
    {
        return;
    }
    if( wxWindow* w = wxFindWinFromHandle( aHwnd ) )
    {
        if( ( w->GetWindowStyleFlag() & ( wxNB_BOTTOM | wxNB_LEFT | wxNB_RIGHT ) ) != 0 )
        {
            return;
        }
    }
    else
    {
        const LONG_PTR style = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
        if( ( style & ( TCS_VERTICAL | TCS_BOTTOM ) ) != 0 )
        {
            return;
        }
    }
    auto* st = new AppleTabState();
    if( !::SetWindowSubclass( aHwnd, &AppleTabControlSubclassProc, kAppleTabControlSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
    }
}

// ============================================================================
// 6. Apple macOS Sequoia Clean Footer StatusBar Subclass (msctls_statusbar32 / KISTATUSBAR)
// ============================================================================
constexpr UINT_PTR kAppleStatusBarSubclassId = 0x4C585306u;

struct AppleStatusBarState
{
    HDC          memDc      = nullptr;
    HBITMAP      memBmp     = nullptr;
    HGDIOBJ      oldBmp     = nullptr;
    int          bufW       = 0;
    int          bufH       = 0;
    HBRUSH       bgBrush    = nullptr;
    COLORREF     bgCol      = CLR_INVALID;
    HPEN         hlPen      = nullptr;
    COLORREF     hlCol      = CLR_INVALID;
    HFONT        font       = nullptr;
    UINT         fontDpi    = 0;
    int          fontScale  = 0;
    std::wstring txtScratch;

    ~AppleStatusBarState()
    {
        if( memDc && oldBmp )
            ::SelectObject( memDc, oldBmp );
        if( memBmp )
            ::DeleteObject( memBmp );
        if( memDc )
            ::DeleteDC( memDc );
        if( bgBrush )
            ::DeleteObject( bgBrush );
        if( hlPen )
            ::DeleteObject( hlPen );
        if( font )
            ::DeleteObject( font );
    }

    HDC EnsureBuffer( HDC aRefDc, int aW, int aH )
    {
        if( !memDc )
            memDc = ::CreateCompatibleDC( aRefDc );
        if( !memDc )
            return nullptr;
        if( !memBmp || bufW != aW || bufH != aH )
        {
            if( oldBmp )
            {
                ::SelectObject( memDc, oldBmp );
                oldBmp = nullptr;
            }
            if( memBmp )
            {
                ::DeleteObject( memBmp );
                memBmp = nullptr;
            }
            memBmp = ::CreateCompatibleBitmap( aRefDc, aW, aH );
            if( memBmp )
            {
                oldBmp = ::SelectObject( memDc, memBmp );
                bufW   = aW;
                bufH   = aH;
            }
        }
        return memBmp ? memDc : nullptr;
    }

    HFONT EnsurePerMonitorFont( HWND aHwnd )
    {
        const UINT dpi      = GetHwndDpi( aHwnd );
        const int  scaleKey = LixteenGetUiFontTenths();
        if( !font || fontDpi != dpi || fontScale != scaleKey )
        {
            if( font )
            {
                ::DeleteObject( font );
                font = nullptr;
            }
            LOGFONTW lf{};
            const double pt = std::clamp( LixteenGetUiBaseFontPt() - 1.5, 8.5, 10.5 );
            lf.lfHeight     = -static_cast<LONG>( std::lround( pt * static_cast<double>( dpi ) / 72.0 ) );
            lf.lfWeight     = FW_NORMAL;
            lf.lfCharSet    = DEFAULT_CHARSET;
#ifdef CLEARTYPE_NATURAL_QUALITY
            lf.lfQuality    = CLEARTYPE_NATURAL_QUALITY;
#else
            lf.lfQuality    = CLEARTYPE_QUALITY;
#endif
            const wxString face = LixteenGetUiFontFaceName();
            std::wcsncpy( lf.lfFaceName, face.wc_str(), LF_FACESIZE - 1 );
            lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
            font      = ::CreateFontIndirectW( &lf );
            fontDpi   = dpi;
            fontScale = scaleKey;
        }
        return font;
    }
};

void PaintAppleStatusBar( HWND aHwnd, HDC aTargetDc, AppleStatusBarState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    AppleStatusBarState       fallbackState;
    AppleStatusBarState*      st     = aState ? aState : &fallbackState;
    HDC                       memHdc = st->EnsureBuffer( aTargetDc, w, h );
    if( !memHdc )
    {
        return;
    }

    const COLORREF wantBg = ToColorRef( pal.chromeBg );
    if( !st->bgBrush || st->bgCol != wantBg )
    {
        if( st->bgBrush )
            ::DeleteObject( st->bgBrush );
        st->bgBrush = ::CreateSolidBrush( wantBg );
        st->bgCol   = wantBg;
    }
    ::FillRect( memHdc, &rc, st->bgBrush );

    // Whisper-thin Sequoia top divider hairline
    const COLORREF wantHl = ToColorRef( pal.hairline );
    if( !st->hlPen || st->hlCol != wantHl )
    {
        if( st->hlPen )
            ::DeleteObject( st->hlPen );
        st->hlPen = ::CreatePen( PS_SOLID, 1, wantHl );
        st->hlCol = wantHl;
    }
    HGDIOBJ oldPen = ::SelectObject( memHdc, st->hlPen );
    ::MoveToEx( memHdc, 0, 0, nullptr );
    ::LineTo( memHdc, w, 0 );

    HFONT hFont = st->EnsurePerMonitorFont( aHwnd );
    if( !hFont )
        hFont = reinterpret_cast<HFONT>( ::SendMessageW( aHwnd, WM_GETFONT, 0, 0 ) );
    if( !hFont )
        hFont = static_cast<HFONT>( ::GetStockObject( DEFAULT_GUI_FONT ) );
    HGDIOBJ oldFont = ::SelectObject( memHdc, hFont );
    ::SetBkMode( memHdc, TRANSPARENT );

    const bool isSimple = ( ::SendMessageW( aHwnd, SB_ISSIMPLE, 0, 0 ) != 0 );
    if( isSimple )
    {
        const LRESULT lenInfo = ::SendMessageW( aHwnd, SB_GETTEXTLENGTHW, SB_SIMPLEID, 0 );
        const int     tLen    = LOWORD( lenInfo );
        if( tLen > 0 && tLen < 1024 && ( HIWORD( lenInfo ) & SBT_OWNERDRAW ) == 0 )
        {
            st->txtScratch.assign( static_cast<size_t>( tLen ) + 1u, L'\0' );
            ::SendMessageW( aHwnd, SB_GETTEXTW, SB_SIMPLEID, reinterpret_cast<LPARAM>( st->txtScratch.data() ) );
            ::SetTextColor( memHdc, ToColorRef( pal.textToolbarIdle ) );
            RECT trc{ 10, 1, w - 10, h };
            ::DrawTextW( memHdc, st->txtScratch.c_str(), -1, &trc,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX );
        }
    }
    else
    {
        const int partCount = std::min( 32, static_cast<int>( ::SendMessageW( aHwnd, SB_GETPARTS, 0, 0 ) ) );
        bool      drewAny   = false;
        for( int i = 0; i < partCount; ++i )
        {
            RECT prc{};
            if( !::SendMessageW( aHwnd, SB_GETRECT, static_cast<WPARAM>( i ), reinterpret_cast<LPARAM>( &prc ) ) )
                continue;
            if( prc.right <= prc.left + 2 )
                continue;

            const LRESULT lenInfo = ::SendMessageW( aHwnd, SB_GETTEXTLENGTHW, static_cast<WPARAM>( i ), 0 );
            const int     tLen    = LOWORD( lenInfo );
            if( tLen <= 0 || tLen >= 1024 || ( HIWORD( lenInfo ) & SBT_OWNERDRAW ) != 0 )
                continue;

            st->txtScratch.assign( static_cast<size_t>( tLen ) + 1u, L'\0' );
            ::SendMessageW( aHwnd, SB_GETTEXTW, static_cast<WPARAM>( i ), reinterpret_cast<LPARAM>( st->txtScratch.data() ) );
            // Trim whitespace-only panes so empty slots never emit stray dividers
            const bool hasNonSpace = ( st->txtScratch.find_first_not_of( L" \t\r\n\0" ) != std::wstring::npos );
            if( !hasNonSpace )
                continue;

            if( drewAny )
            {
                const int divPad = std::max( 4, h / 4 );
                ::MoveToEx( memHdc, prc.left, divPad, nullptr );
                ::LineTo( memHdc, prc.left, std::max( divPad + 2, h - divPad ) );
            }
            drewAny = true;

            ::SetTextColor( memHdc, ToColorRef( i == 0 ? pal.textPrimary : pal.textToolbarIdle ) );
            RECT trc{ prc.left + 8, 1, std::max( prc.left + 10, prc.right - 6 ), h };
            ::DrawTextW( memHdc, st->txtScratch.c_str(), -1, &trc,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX );
        }
    }

    if( oldFont )
        ::SelectObject( memHdc, oldFont );
    if( oldPen )
        ::SelectObject( memHdc, oldPen );

    // Exclude visible direct child controls via fast O(direct children) GW_CHILD loop
    const int saved = ::SaveDC( aTargetDc );
    for( HWND child = ::GetWindow( aHwnd, GW_CHILD ); child != nullptr; child = ::GetWindow( child, GW_HWNDNEXT ) )
    {
        if( ::IsWindowVisible( child ) )
        {
            RECT cr{};
            if( ::GetWindowRect( child, &cr ) )
            {
                POINT pts[2] = { { cr.left, cr.top }, { cr.right, cr.bottom } };
                ::MapWindowPoints( nullptr, aHwnd, pts, 2 );
                ::ExcludeClipRect( aTargetDc, pts[0].x, pts[0].y, pts[1].x, pts[1].y );
            }
        }
    }

    ::BitBlt( aTargetDc, 0, 0, w, h, memHdc, 0, 0, SRCCOPY );
    if( saved )
        ::RestoreDC( aTargetDc, saved );
}

LRESULT CALLBACK AppleStatusBarSubclassProc( HWND      aHwnd,
                                             UINT      aMsg,
                                             WPARAM    aWParam,
                                             LPARAM    aLParam,
                                             UINT_PTR  aIdSubclass,
                                             DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleStatusBarState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleStatusBarSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }
    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }
    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleStatusBar( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }
    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleStatusBar( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }
    if( aMsg == SB_SETTEXTW || aMsg == SB_SETTEXTA )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        const int partIdx = LOBYTE( aWParam );
        RECT prc{};
        if( partIdx != SB_SIMPLEID &&
            ::SendMessageW( aHwnd, SB_GETRECT, static_cast<WPARAM>( partIdx ), reinterpret_cast<LPARAM>( &prc ) ) )
        {
            prc.left = std::max( 0L, prc.left - 2L );
            ::InvalidateRect( aHwnd, &prc, FALSE );
        }
        else
        {
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        return lr;
    }
    if( aMsg == SB_SETPARTS || aMsg == SB_SIMPLE || aMsg == WM_SIZE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleStatusBarSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    const UINT dpi  = GetHwndDpi( aHwnd );
    const int  minH = ::MulDiv( LixteenScaleUiDip( 26 ), static_cast<int>( dpi ), 96 );
    ::SendMessageW( aHwnd, SB_SETMINHEIGHT, static_cast<WPARAM>( minH ), 0 );
    ::SendMessageW( aHwnd, WM_SIZE, 0, 0 );

    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleStatusBarSubclassProc, kAppleStatusBarSubclassId, &existing ) )
    {
        return;
    }
    auto* st = new AppleStatusBarState();
    if( !::SetWindowSubclass( aHwnd, &AppleStatusBarSubclassProc, kAppleStatusBarSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
    }
}

constexpr wchar_t kUpDownOrigProcProp[] = L"LixteenOrigUpDownProc";

ATOM GetUpDownOrigProcAtom()
{
    static const ATOM s_atom = ::GlobalAddAtomW( kUpDownOrigProcProp );
    return s_atom;
}

LRESULT CALLBACK LixteenUpDownWndProc( HWND aHwnd, UINT aMsg, WPARAM aWParam, LPARAM aLParam )
{
    const ATOM origAtom = GetUpDownOrigProcAtom();
    WNDPROC    origProc = reinterpret_cast<WNDPROC>(
        origAtom != 0 ? ::GetPropW( aHwnd, MAKEINTATOM( origAtom ) )
                      : ::GetPropW( aHwnd, kUpDownOrigProcProp ) );
    if( !origProc )
    {
        return ::DefWindowProcW( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_NCDESTROY )
    {
        ::SetWindowLongPtrW( aHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( origProc ) );
        if( origAtom != 0 )
            ::RemovePropW( aHwnd, MAKEINTATOM( origAtom ) );
        else
            ::RemovePropW( aHwnd, kUpDownOrigProcProp );
        return ::CallWindowProcW( origProc, aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }

    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        RECT        rc{};
        ::GetClientRect( aHwnd, &rc );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;

        if( w > 2 && h > 4 )
        {
            const wxColour parentBg = ResolveAppleParentBg( aHwnd, pal );
            wxBitmap       bmp( w, h );
            wxMemoryDC     memDc( bmp );
            if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                gc->SetBrush( wxBrush( parentBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRectangle( 0.0, 0.0, static_cast<double>( w ), static_cast<double>( h ) );

                const double rad = std::clamp( static_cast<double>( w ) * 0.28, 4.0, 6.0 );
                gc->SetBrush( wxBrush( pal.btnCapsuleBg ) );
                gc->SetPen( wxPen( pal.btnCapsuleBorder, 1.0 ) );
                gc->DrawRoundedRectangle( 1.0, 1.0, static_cast<double>( w ) - 2.0,
                                          static_cast<double>( h ) - 2.0, rad );

                const double midY = static_cast<double>( h ) * 0.5;
                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                gc->StrokeLine( 2.0, midY, static_cast<double>( w ) - 2.0, midY );

                const wxColour chevCol = ::IsWindowEnabled( aHwnd ) ? pal.textPrimary : pal.textSecondary;
                gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( chevCol, 1.35 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
                gc->SetBrush( *wxTRANSPARENT_BRUSH );

                const double cx    = static_cast<double>( w ) * 0.5;
                const double topCy = midY * 0.5 + 0.5;
                const double botCy = midY + ( static_cast<double>( h ) - midY ) * 0.5 - 0.5;

                wxGraphicsPath upP = gc->CreatePath();
                upP.MoveToPoint( cx - 3.0, topCy + 1.5 );
                upP.AddLineToPoint( cx, topCy - 1.8 );
                upP.AddLineToPoint( cx + 3.0, topCy + 1.5 );
                gc->StrokePath( upP );

                wxGraphicsPath dnP = gc->CreatePath();
                dnP.MoveToPoint( cx - 3.0, botCy - 1.5 );
                dnP.AddLineToPoint( cx, botCy + 1.8 );
                dnP.AddLineToPoint( cx + 3.0, botCy - 1.5 );
                gc->StrokePath( dnP );
            }
            ::BitBlt( hdc, 0, 0, w, h, static_cast<HDC>( memDc.GetHDC() ), 0, 0, SRCCOPY );
        }

        ::EndPaint( aHwnd, &ps );
        return 0;
    }

    if( aMsg == WM_LBUTTONDOWN || aMsg == WM_LBUTTONUP || aMsg == WM_ENABLE )
    {
        const LRESULT lr = ::CallWindowProcW( origProc, aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::CallWindowProcW( origProc, aHwnd, aMsg, aWParam, aLParam );
}

// ============================================================================
// 7. Apple macOS Sequoia Rounded Slider / TrackBar Subclass (msctls_trackbar32)
// ============================================================================
constexpr UINT_PTR kAppleTrackBarSubclassId = 0x4C585307u;

void PaintAppleTrackBar( HWND aHwnd, HDC aTargetDc, const AppleCtrlState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                isVert   = ( style & TBS_VERT ) != 0;
    const bool                enabled  = ( ::IsWindowEnabled( aHwnd ) != FALSE );
    const bool                hovered  = enabled && aState && aState->hovered;
    const bool                pressed  = enabled && aState && aState->pressed;
    const bool                focused  = enabled && ( ::GetFocus() == aHwnd );

    const int minVal = static_cast<int>( ::SendMessageW( aHwnd, TBM_GETRANGEMIN, 0, 0 ) );
    const int maxVal = static_cast<int>( ::SendMessageW( aHwnd, TBM_GETRANGEMAX, 0, 0 ) );
    const int curVal = static_cast<int>( ::SendMessageW( aHwnd, TBM_GETPOS, 0, 0 ) );
    const double frac = ( maxVal > minVal )
                            ? std::clamp( static_cast<double>( curVal - minVal ) /
                                              static_cast<double>( maxVal - minVal ),
                                          0.0, 1.0 )
                            : 0.0;

    const UINT   dpi      = ::GetDpiForWindow( aHwnd );
    const double dpiScale = static_cast<double>( dpi > 0 ? dpi : 96u ) / 96.0;
    const double trackThk = std::max( 4.0, 4.5 * dpiScale );
    const double thumbDia = std::clamp( 15.0 * dpiScale, 13.0, static_cast<double>( std::min( w, h ) ) - 2.0 );
    const double thumbR   = thumbDia * 0.5;
    const double pad      = thumbR + 2.0 * dpiScale;

    wxBitmap   bmp( w, h );
    wxMemoryDC memDc( bmp );
    if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( parentBg ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRectangle( 0.0, 0.0, static_cast<double>( w ), static_cast<double>( h ) );

        const wxColour trackInactive = pal.dark
                                           ? wxColour( 58, 66, 82 )
                                           : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                                   ? wxColour( 206, 214, 192 )
                                                   : wxColour( 218, 224, 234 ) );
        const wxColour trackActive   = enabled ? pal.accentBlue : trackInactive;

        double thumbCx = static_cast<double>( w ) * 0.5;
        double thumbCy = static_cast<double>( h ) * 0.5;

        if( !isVert )
        {
            const double x0   = pad;
            const double x1   = std::max( x0 + 2.0, static_cast<double>( w ) - pad );
            const double ty   = ( static_cast<double>( h ) - trackThk ) * 0.5;
            const double tr   = trackThk * 0.5;
            thumbCx           = x0 + frac * ( x1 - x0 );
            thumbCy           = static_cast<double>( h ) * 0.5;

            // Inactive full track
            gc->SetBrush( wxBrush( trackInactive ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( x0, ty, x1 - x0, trackThk, tr );

            // Active filled left track
            if( thumbCx > x0 + 0.5 )
            {
                gc->SetBrush( wxBrush( trackActive ) );
                gc->DrawRoundedRectangle( x0, ty, std::max( trackThk, thumbCx - x0 ), trackThk, tr );
            }
        }
        else
        {
            const double y0   = pad;
            const double y1   = std::max( y0 + 2.0, static_cast<double>( h ) - pad );
            const double tx   = ( static_cast<double>( w ) - trackThk ) * 0.5;
            const double tr   = trackThk * 0.5;
            thumbCx           = static_cast<double>( w ) * 0.5;
            thumbCy           = y0 + frac * ( y1 - y0 );

            gc->SetBrush( wxBrush( trackInactive ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( tx, y0, trackThk, y1 - y0, tr );

            if( thumbCy > y0 + 0.5 )
            {
                gc->SetBrush( wxBrush( trackActive ) );
                gc->DrawRoundedRectangle( tx, y0, trackThk, std::max( trackThk, thumbCy - y0 ), tr );
            }
        }

        // Circular Apple elevated thumb
        const double kx = thumbCx - thumbR;
        const double ky = thumbCy - thumbR;
        if( focused || pressed )
        {
            DrawAppleFocusRing( gc.get(), kx, ky, thumbDia, thumbDia, thumbR, pal.accentBlue, pal.dark );
        }
        if( !pal.dark && enabled )
        {
            gc->SetBrush( wxBrush( wxColour( 0, 0, 0, pressed ? 24 : 34 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( kx, ky + 1.0, thumbDia, thumbDia );
        }
        const wxColour thumbFill = enabled
                                       ? ( pressed ? ShiftRgb( *wxWHITE, -12 ) : *wxWHITE )
                                       : ( pal.dark ? wxColour( 80, 86, 98 ) : wxColour( 236, 239, 244 ) );
        const wxColour thumbRim  = ( hovered || pressed || focused )
                                       ? pal.accentBlue
                                       : ( pal.dark ? wxColour( 120, 130, 148 ) : wxColour( 186, 194, 208 ) );
        gc->SetBrush( wxBrush( thumbFill ) );
        gc->SetPen( wxPen( thumbRim, ( hovered || pressed ) ? 1.5 : 1.0 ) );
        gc->DrawEllipse( kx + 0.5, ky + 0.5, thumbDia - 1.0, thumbDia - 1.0 );
    }

    ::BitBlt( aTargetDc, 0, 0, w, h, static_cast<HDC>( memDc.GetHDC() ), 0, 0, SRCCOPY );
}

LRESULT CALLBACK AppleTrackBarSubclassProc( HWND      aHwnd,
                                            UINT      aMsg,
                                            WPARAM    aWParam,
                                            LPARAM    aLParam,
                                            UINT_PTR  aIdSubclass,
                                            DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleCtrlState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        ::RemoveWindowSubclass( aHwnd, &AppleTrackBarSubclassProc, aIdSubclass );
        delete st;
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }
    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }
    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        PaintAppleTrackBar( aHwnd, hdc, st );
        ::EndPaint( aHwnd, &ps );
        return 0;
    }
    if( aMsg == WM_PRINTCLIENT && aWParam != 0 )
    {
        PaintAppleTrackBar( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }
    if( aMsg == WM_MOUSEMOVE )
    {
        if( st && !st->hovered )
        {
            st->hovered = true;
            EnsureTrackMouseLeave( aHwnd, st );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
        }
        else if( st )
        {
            EnsureTrackMouseLeave( aHwnd, st );
        }
        if( st && st->pressed )
        {
            const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
            ::InvalidateRect( aHwnd, nullptr, FALSE );
            return lr;
        }
    }
    else if( aMsg == WM_MOUSELEAVE )
    {
        if( st )
        {
            st->trackingMouse = false;
            if( st->hovered )
            {
                st->hovered = false;
                ::InvalidateRect( aHwnd, nullptr, FALSE );
            }
        }
    }
    else if( aMsg == WM_LBUTTONDOWN )
    {
        if( st )
            st->pressed = true;
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == WM_LBUTTONUP || aMsg == WM_CAPTURECHANGED )
    {
        if( st )
            st->pressed = false;
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }
    else if( aMsg == TBM_SETPOS || aMsg == TBM_SETRANGE || aMsg == TBM_SETRANGEMIN ||
             aMsg == TBM_SETRANGEMAX || aMsg == WM_KEYDOWN || aMsg == WM_MOUSEWHEEL ||
             aMsg == WM_SETFOCUS || aMsg == WM_KILLFOCUS || aMsg == WM_ENABLE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleTrackBarSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleTrackBarSubclassProc, kAppleTrackBarSubclassId, &existing ) )
    {
        return;
    }
    auto* st = new AppleCtrlState();
    if( !::SetWindowSubclass( aHwnd, &AppleTrackBarSubclassProc, kAppleTrackBarSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
    }
}

// ============================================================================
// 8. Apple macOS Sequoia Rounded Progress Bar Subclass (msctls_progress32)
// ============================================================================
constexpr UINT_PTR kAppleProgressBarSubclassId = 0x4C585308u;
constexpr UINT_PTR kAppleProgressMarqueeTimer  = 0x4C585399u;

struct AppleProgressState
{
    bool   marqueeOn = false;
    double phase     = 0.0;
};

void PaintAppleProgressBar( HWND aHwnd, HDC aTargetDc, const AppleProgressState* aState )
{
    RECT rc{};
    if( !aTargetDc || !::GetClientRect( aHwnd, &rc ) )
    {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if( w <= 4 || h <= 4 )
    {
        return;
    }

    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxColour            parentBg = ResolveAppleParentBg( aHwnd, pal );
    const LONG_PTR            style    = ::GetWindowLongPtrW( aHwnd, GWL_STYLE );
    const bool                isVert   = ( style & PBS_VERTICAL ) != 0;
    const bool                isMarq   = ( style & PBS_MARQUEE ) != 0;

    PBRANGE range{ 0, 100 };
    ::SendMessageW( aHwnd, PBM_GETRANGE, FALSE, reinterpret_cast<LPARAM>( &range ) );
    const int pos = static_cast<int>( ::SendMessageW( aHwnd, PBM_GETPOS, 0, 0 ) );
    const double span = static_cast<double>( range.iHigh - range.iLow );
    const double frac = ( span > 0.0 )
                            ? std::clamp( static_cast<double>( pos - range.iLow ) / span, 0.0, 1.0 )
                            : 0.0;

    const UINT   dpi      = ::GetDpiForWindow( aHwnd );
    const double dpiScale = static_cast<double>( dpi > 0 ? dpi : 96u ) / 96.0;

    wxBitmap   bmp( w, h );
    wxMemoryDC memDc( bmp );
    if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( parentBg ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRectangle( 0.0, 0.0, static_cast<double>( w ), static_cast<double>( h ) );

        const wxColour trackBg = pal.dark
                                     ? wxColour( 48, 55, 68 )
                                     : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                             ? wxColour( 214, 224, 202 )
                                             : wxColour( 226, 232, 240 ) );
        const wxColour trackBd = pal.dark
                                     ? wxColour( 64, 73, 89 )
                                     : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                             ? wxColour( 194, 206, 180 )
                                             : wxColour( 206, 214, 226 ) );
        const wxColour barTop  = ShiftRgb( pal.accentBlue, pal.dark ? 14 : 18 );
        const wxColour barBot  = pal.accentBlue;

        if( !isVert )
        {
            const double trackH = std::clamp( 8.5 * dpiScale, 7.0, std::max( 8.0, static_cast<double>( h ) - 4.0 ) );
            const double padX   = 1.0;
            const double trackW = std::max( trackH, static_cast<double>( w ) - padX * 2.0 );
            const double trackY = ( static_cast<double>( h ) - trackH ) * 0.5;
            const double rad    = trackH * 0.5;

            gc->SetBrush( wxBrush( trackBg ) );
            gc->SetPen( wxPen( trackBd, 1.0 ) );
            gc->DrawRoundedRectangle( padX + 0.5, trackY + 0.5, trackW - 1.0, trackH - 1.0, rad );

            auto drawBarSegment = [&]( double segX, double segW )
            {
                if( segW <= 1.0 )
                    return;
                const double clampedX = std::max( padX, segX );
                const double clampedR = std::min( padX + trackW, segX + segW );
                const double finalW   = clampedR - clampedX;
                if( finalW <= 1.0 )
                    return;
                gc->SetBrush( gc->CreateLinearGradientBrush(
                    clampedX, trackY, clampedX, trackY + trackH, barTop, barBot ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( clampedX, trackY, finalW, trackH, std::min( rad, finalW * 0.5 ) );
            };

            if( isMarq )
            {
                const double phase = aState ? aState->phase : 0.25;
                const double barW  = std::max( trackH * 2.0, trackW * 0.30 );
                const double segX  = padX - barW + phase * ( trackW + barW );
                drawBarSegment( segX, barW );
            }
            else if( frac > 0.001 )
            {
                const double barW = std::max( trackH, trackW * frac );
                drawBarSegment( padX, barW );
            }
        }
        else
        {
            const double trackW = std::clamp( 8.5 * dpiScale, 7.0, std::max( 8.0, static_cast<double>( w ) - 4.0 ) );
            const double padY   = 1.0;
            const double trackH = std::max( trackW, static_cast<double>( h ) - padY * 2.0 );
            const double trackX = ( static_cast<double>( w ) - trackW ) * 0.5;
            const double rad    = trackW * 0.5;

            gc->SetBrush( wxBrush( trackBg ) );
            gc->SetPen( wxPen( trackBd, 1.0 ) );
            gc->DrawRoundedRectangle( trackX + 0.5, padY + 0.5, trackW - 1.0, trackH - 1.0, rad );

            if( frac > 0.001 )
            {
                const double barH = std::max( trackW, trackH * frac );
                const double segY = padY + trackH - barH;
                gc->SetBrush( wxBrush( barBot ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( trackX, segY, trackW, barH, std::min( rad, barH * 0.5 ) );
            }
        }
    }
    ::BitBlt( aTargetDc, 0, 0, w, h, static_cast<HDC>( memDc.GetHDC() ), 0, 0, SRCCOPY );
}

LRESULT CALLBACK AppleProgressBarSubclassProc( HWND      aHwnd,
                                               UINT      aMsg,
                                               WPARAM    aWParam,
                                               LPARAM    aLParam,
                                               UINT_PTR  aSubclassId,
                                               DWORD_PTR aRefData )
{
    auto* st = reinterpret_cast<AppleProgressState*>( aRefData );

    if( aMsg == WM_NCDESTROY )
    {
        if( st && st->marqueeOn )
        {
            ::KillTimer( aHwnd, kAppleProgressMarqueeTimer );
        }
        delete st;
        ::RemoveWindowSubclass( aHwnd, &AppleProgressBarSubclassProc, aSubclassId );
        return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
    }

    if( aMsg == WM_ERASEBKGND )
    {
        return 1;
    }

    if( aMsg == WM_PAINT )
    {
        PAINTSTRUCT ps{};
        HDC         hdc = ::BeginPaint( aHwnd, &ps );
        if( hdc )
        {
            PaintAppleProgressBar( aHwnd, hdc, st );
        }
        ::EndPaint( aHwnd, &ps );
        return 0;
    }

    if( aMsg == WM_PRINTCLIENT && aWParam )
    {
        PaintAppleProgressBar( aHwnd, reinterpret_cast<HDC>( aWParam ), st );
        return 0;
    }

    if( aMsg == PBM_SETMARQUEE )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        if( st )
        {
            const bool wantOn = ( aWParam != 0 );
            if( wantOn && !st->marqueeOn )
            {
                st->marqueeOn = true;
                ::SetTimer( aHwnd, kAppleProgressMarqueeTimer, 33, nullptr );
            }
            else if( !wantOn && st->marqueeOn )
            {
                st->marqueeOn = false;
                ::KillTimer( aHwnd, kAppleProgressMarqueeTimer );
            }
        }
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    if( aMsg == WM_TIMER && aWParam == kAppleProgressMarqueeTimer )
    {
        if( !::IsWindowVisible( aHwnd ) )
        {
            return 0;
        }
        if( st )
        {
            st->phase += 0.025;
            if( st->phase > 1.0 )
                st->phase -= 1.0;
        }
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return 0;
    }

    if( aMsg == PBM_SETPOS || aMsg == PBM_DELTAPOS || aMsg == PBM_STEPIT ||
        aMsg == PBM_SETRANGE || aMsg == PBM_SETRANGE32 || aMsg == PBM_SETSTATE ||
        aMsg == WM_SIZE || aMsg == WM_THEMECHANGED )
    {
        const LRESULT lr = ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
        ::InvalidateRect( aHwnd, nullptr, FALSE );
        return lr;
    }

    return ::DefSubclassProc( aHwnd, aMsg, aWParam, aLParam );
}

void InstallAppleProgressBarSubclass( HWND aHwnd )
{
    if( !aHwnd || ShouldSkipAppleSkin( aHwnd ) )
    {
        return;
    }
    DWORD_PTR existing = 0;
    if( ::GetWindowSubclass( aHwnd, &AppleProgressBarSubclassProc, kAppleProgressBarSubclassId, &existing ) )
    {
        return;
    }
    auto* st = new AppleProgressState();
    if( !::SetWindowSubclass( aHwnd, &AppleProgressBarSubclassProc, kAppleProgressBarSubclassId,
                              reinterpret_cast<DWORD_PTR>( st ) ) )
    {
        delete st;
        return;
    }
    if( ( ::GetWindowLongPtrW( aHwnd, GWL_STYLE ) & PBS_MARQUEE ) != 0 )
    {
        st->marqueeOn = true;
        ::SetTimer( aHwnd, kAppleProgressMarqueeTimer, 33, nullptr );
    }
}

void InstallUpDownThemeSubclass( HWND aHwnd )
{
    const ATOM origAtom = GetUpDownOrigProcAtom();
    if( !aHwnd || ( origAtom != 0 ? ::GetPropW( aHwnd, MAKEINTATOM( origAtom ) )
                                  : ::GetPropW( aHwnd, kUpDownOrigProcProp ) ) )
    {
        return;
    }
    // Only subclass wxWidgets-owned spin controls (wxSpinCtrl / wxSpinButton);
    // never touch raw SysTabControl32 internal up-down arrows (which share a
    // global gs_prevSpinBtnWndProc inside wxNotebookSpinBtnWndProc).
    if( !wxFindWinFromHandle( aHwnd ) )
    {
        return;
    }
    if( HWND parentHwnd = ::GetParent( aHwnd ) )
    {
        wchar_t pcls[64]{};
        if( ::GetClassNameW( parentHwnd, pcls, 64 ) > 0 && ::_wcsicmp( pcls, L"SysTabControl32" ) == 0 )
        {
            return;
        }
    }
    const LONG_PTR curProc = ::GetWindowLongPtrW( aHwnd, GWLP_WNDPROC );
    if( !curProc || curProc == reinterpret_cast<LONG_PTR>( &LixteenUpDownWndProc ) )
    {
        return;
    }
    const LONG_PTR prev = ::SetWindowLongPtrW(
        aHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>( &LixteenUpDownWndProc ) );
    if( prev && prev != reinterpret_cast<LONG_PTR>( &LixteenUpDownWndProc ) )
    {
        if( origAtom != 0 )
            ::SetPropW( aHwnd, MAKEINTATOM( origAtom ), reinterpret_cast<HANDLE>( prev ) );
        else
            ::SetPropW( aHwnd, kUpDownOrigProcProp, reinterpret_cast<HANDLE>( prev ) );
    }
}

}  // namespace lixteen::theme_detail
#endif
