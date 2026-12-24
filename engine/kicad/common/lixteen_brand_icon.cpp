#include <lixteen_theme_bridge.h>

#include <kiplatform/environment.h>

#include <wx/bitmap.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/image.h>
#include <wx/toplevel.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace
{
std::unique_ptr<wxIconBundle> g_cachedAppIconBundle;
}  // namespace

void LixteenResetAppIconCache()
{
    g_cachedAppIconBundle.reset();
}

wxBitmap LixteenRenderBrandBitmap( int aSizePx )
{
    // ViaLeap master mark, in its original 100 x 100 coordinate system.
    const int size = std::clamp( aSizePx, 16, 512 );
    const int samples = size < 96 ? 4 : 2;
    wxImage image( size * samples, size * samples, true );
    image.InitAlpha();
    std::memset( image.GetAlpha(), 0, size * size * samples * samples );
    const auto mode = LixteenGetActiveThemeMode();
    const bool dark = mode == LIXTEEN_THEME_MODE::DARK;
    const bool eye = mode == LIXTEEN_THEME_MODE::EYECARE;
    const wxColour ink = eye ? wxColour( 94, 120, 103 ) :
                         dark ? wxColour( 255, 254, 247 ) : wxColour( 21, 21, 18 );
    const double scale = size * samples / 100.0;
    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( image ) );
        if( !gc )
            return wxNullBitmap;

        gc->Scale( scale, scale );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->SetBrush( wxBrush( ink ) );
        auto facet = [&]( int x, int y, int rise, int width )
        {
            auto path = gc->CreatePath();
            path.MoveToPoint( x, y );
            path.AddLineToPoint( x + rise, y - rise );
            path.AddLineToPoint( x + rise + width, y - rise );
            path.AddLineToPoint( x + width, y );
            path.CloseSubpath();
            gc->FillPath( path );
        };
        facet( 4, 89, 30, 25 );
        facet( 4, 51, 24, 34 );
        facet( 39, 89, 30, 25 );
        gc->SetBrush( wxBrush( dark ? wxColour( 255, 218, 38 ) : wxColour( 240, 187, 0 ) ) );
        gc->DrawEllipse( 66, 13, 30, 30 );
    }
    return wxBitmap( image.Scale( size, size, wxIMAGE_QUALITY_HIGH ) );
}

const wxIconBundle& LixteenGetAppIconBundle()
{
    if( !g_cachedAppIconBundle )
    {
        auto bundle = std::make_unique<wxIconBundle>();
#ifdef __WXMSW__
        HMODULE exeMod     = ::GetModuleHandleW( nullptr );
        WORD    foundResId = 0;
        if( exeMod )
        {
            for( WORD candidate : { WORD( 100 ), WORD( 101 ), WORD( 102 ), WORD( 103 ),
                                    WORD( 104 ), WORD( 105 ), WORD( 106 ) } )
            {
                if( ::FindResourceW( exeMod, MAKEINTRESOURCEW( candidate ), RT_GROUP_ICON ) != nullptr )
                {
                    foundResId = candidate;
                    break;
                }
            }
        }
#endif
        for( int sz : { 16, 20, 24, 32, 40, 48, 64, 96, 128, 256 } )
        {
            bool added = false;
#ifdef __WXMSW__
            if( exeMod && foundResId != 0 )
            {
                HICON hIcon = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR ) );
                if( hIcon )
                {
                    wxIcon ic;
                    if( ic.CreateFromHICON( reinterpret_cast<WXHICON>( hIcon ) ) && ic.IsOk() )
                    {
                        bundle->AddIcon( ic );
                        added = true;
                    }
                    else
                    {
                        ::DestroyIcon( hIcon );
                    }
                }
            }
#endif
            if( !added )
            {
                wxBitmap bmp = LixteenRenderBrandBitmap( sz );
                if( bmp.IsOk() )
                {
                    wxIcon ic;
                    ic.CopyFromBitmap( bmp );
                    if( ic.IsOk() )
                    {
                        bundle->AddIcon( ic );
                    }
                }
            }
        }
        g_cachedAppIconBundle = std::move( bundle );
    }
    return *g_cachedAppIconBundle;
}

void LixteenApplyAppWindowIcon( wxTopLevelWindow* aTopLevel )
{
    if( !aTopLevel )
    {
        return;
    }

#ifdef __WXMSW__
    static ATOM s_iconStampedAtom = ::GlobalAddAtomW( L"LixteenAppIconStampedV1" );
    HWND        hwnd              = static_cast<HWND>( aTopLevel->GetHWND() );
    const bool  alreadyStamped =
        ( hwnd && s_iconStampedAtom != 0 &&
          ::GetPropW( hwnd, MAKEINTATOM( s_iconStampedAtom ) ) != nullptr );
    if( !alreadyStamped )
    {
        aTopLevel->SetIcons( LixteenGetAppIconBundle() );
        if( hwnd )
        {
            HMODULE exeMod     = ::GetModuleHandleW( nullptr );
            WORD    foundResId = 0;
            if( exeMod )
            {
                for( WORD candidate : { WORD( 100 ), WORD( 101 ), WORD( 102 ), WORD( 103 ),
                                        WORD( 104 ), WORD( 105 ), WORD( 106 ) } )
                {
                    if( ::FindResourceW( exeMod, MAKEINTRESOURCEW( candidate ), RT_GROUP_ICON ) != nullptr )
                    {
                        foundResId = candidate;
                        break;
                    }
                }
            }
            if( exeMod && foundResId != 0 )
            {
                const int smW = std::max( 16, ::GetSystemMetrics( SM_CXSMICON ) );
                const int smH = std::max( 16, ::GetSystemMetrics( SM_CYSMICON ) );
                const int lgW = std::max( 32, ::GetSystemMetrics( SM_CXICON ) );
                const int lgH = std::max( 32, ::GetSystemMetrics( SM_CYICON ) );
                HICON     hSmall = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, smW, smH,
                    LR_DEFAULTCOLOR | LR_SHARED ) );
                HICON     hBig = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, lgW, lgH,
                    LR_DEFAULTCOLOR | LR_SHARED ) );
                if( hSmall )
                {
                    ::SendMessageW( hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>( hSmall ) );
                }
                if( hBig )
                {
                    ::SendMessageW( hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>( hBig ) );
                }
            }

            if( wxDynamicCast( aTopLevel, wxFrame ) != nullptr )
            {
                KIPLATFORM::ENV::SetAppDetailsForWindow( aTopLevel, wxEmptyString,
                                                         wxS( "ViaLeap" ) );
            }
            if( s_iconStampedAtom != 0 )
            {
                ::SetPropW( hwnd, MAKEINTATOM( s_iconStampedAtom ), reinterpret_cast<HANDLE>( 1 ) );
            }
        }
    }
#else
    aTopLevel->SetIcons( LixteenGetAppIconBundle() );
#endif
}
