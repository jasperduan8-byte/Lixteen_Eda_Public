#include <lixteen_ui_fonts.h>

#include <wx/statusbr.h>
#include <wx/window.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace
{
std::atomic<int>  g_activeUiFontTenths{ 115 }; // Default 11.5pt (continuous 9.0..14.0pt)
std::atomic<bool> g_privateFontsChecked{ false };
std::atomic<bool> g_sarasaUiLoaded{ false };
std::mutex        g_sarasaFaceMutex;
std::wstring      g_resolvedSarasaUiFace;
}  // namespace

void LixteenEnsurePrivateUiFontsLoaded()
{
    if( g_privateFontsChecked.exchange( true, std::memory_order_acq_rel ) )
    {
        return;
    }

#ifdef __WXMSW__
    wchar_t exeBuf[MAX_PATH * 4]{};
    const DWORD exeLen = ::GetModuleFileNameW( nullptr, exeBuf, static_cast<DWORD>( std::size( exeBuf ) - 1 ) );
    if( exeLen == 0 )
    {
        return;
    }

    const std::filesystem::path exeDir = std::filesystem::path( exeBuf ).parent_path();
    const std::filesystem::path candidates[] = {
        exeDir / L".." / L"share" / L"kicad" / L"fonts",
        exeDir / L"share" / L"kicad" / L"fonts",
        exeDir / L"fonts",
        exeDir / L".." / L".." / L".." / L".." / L"assets" / L"fonts",
        exeDir / L".." / L".." / L".." / L"assets" / L"fonts",
    };

    bool loadedAny = false;
    std::error_code ec;
    for( const auto& dir : candidates )
    {
        const auto regPath  = dir / L"SarasaUiSC-Regular.ttf";
        const auto boldPath = dir / L"SarasaUiSC-Bold.ttf";
        if( std::filesystem::exists( regPath, ec ) )
        {
            if( ::AddFontResourceExW( regPath.c_str(), FR_PRIVATE, nullptr ) > 0 )
                loadedAny = true;
            if( std::filesystem::exists( boldPath, ec ) )
            {
                ::AddFontResourceExW( boldPath.c_str(), FR_PRIVATE, nullptr );
            }
            break;
        }
    }

    if( loadedAny )
    {
        // On Chinese Windows (zh-CN), Win32 GDI registers SarasaUiSC under its localized
        // family name "\u66F4\u7EB1\u9ED1\u4F53 UI SC" rather than "Sarasa UI SC".
        // Probe EnumFontFamiliesExW so wxFont/CreateFontIndirectW binds the exact native GDI face
        // instead of falling back to SimSun.
        struct SarasaProbeCtx
        {
            std::wstring exactEn;
            std::wstring exactZh;
            std::wstring partial;
        } ctx;

        auto enumProc = []( const LOGFONTW* aLf, const TEXTMETRICW*, DWORD, LPARAM aLp ) -> int
        {
            if( !aLf || !aLp || aLf->lfFaceName[0] == L'\0' || aLf->lfFaceName[0] == L'@' )
                return 1;
            auto* c = reinterpret_cast<SarasaProbeCtx*>( aLp );
            const std::wstring name( aLf->lfFaceName );
            if( name == L"Sarasa UI SC" )
                c->exactEn = name;
            else if( name == L"\u66F4\u7EB1\u9ED1\u4F53 UI SC" )
                c->exactZh = name;
            else if( c->partial.empty() &&
                     ( name.find( L"Sarasa UI SC" ) != std::wstring::npos ||
                       name.find( L"\u66F4\u7EB1\u9ED1\u4F53 UI SC" ) != std::wstring::npos ) )
                c->partial = name;
            return 1;
        };

        if( HDC hdc = ::GetDC( nullptr ) )
        {
            LOGFONTW lf{};
            lf.lfCharSet = DEFAULT_CHARSET;
            ::EnumFontFamiliesExW( hdc, &lf, enumProc, reinterpret_cast<LPARAM>( &ctx ), 0 );
            ::ReleaseDC( nullptr, hdc );
        }

        std::wstring chosen = !ctx.exactZh.empty() ? ctx.exactZh
                            : !ctx.exactEn.empty() ? ctx.exactEn
                            : !ctx.partial.empty() ? ctx.partial
                                                   : std::wstring( L"Sarasa UI SC" );
        {
            std::lock_guard<std::mutex> lk( g_sarasaFaceMutex );
            g_resolvedSarasaUiFace = std::move( chosen );
        }
    }
    g_sarasaUiLoaded.store( loadedAny, std::memory_order_release );
#endif
}

wxString LixteenGetUiFontFaceName()
{
    LixteenEnsurePrivateUiFontsLoaded();
    if( g_sarasaUiLoaded.load( std::memory_order_acquire ) )
    {
        std::lock_guard<std::mutex> lk( g_sarasaFaceMutex );
        if( !g_resolvedSarasaUiFace.empty() )
            return wxString( g_resolvedSarasaUiFace );
        return wxS( "Sarasa UI SC" );
    }
#ifdef __WXMSW__
    return wxS( "Microsoft YaHei UI" );
#else
    return wxEmptyString;
#endif
}

namespace
{
std::pair<int, int> QueryPhysicalMonitorResolution( wxWindow* aRefWindow )
{
#ifdef __WXMSW__
    HMONITOR hMon = nullptr;
    if( aRefWindow && aRefWindow->GetHWND() )
    {
        hMon = ::MonitorFromWindow( static_cast<HWND>( aRefWindow->GetHWND() ), MONITOR_DEFAULTTONEAREST );
    }
    if( !hMon )
    {
        POINT pt{ 0, 0 };
        hMon = ::MonitorFromPoint( pt, MONITOR_DEFAULTTOPRIMARY );
    }
    if( hMon )
    {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof( mi );
        if( ::GetMonitorInfoW( hMon, &mi ) )
        {
            DEVMODEW dm{};
            dm.dmSize = sizeof( dm );
            if( ::EnumDisplaySettingsW( mi.szDevice, ENUM_CURRENT_SETTINGS, &dm ) &&
                dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0 )
            {
                return { static_cast<int>( dm.dmPelsWidth ), static_cast<int>( dm.dmPelsHeight ) };
            }
            const int mw = static_cast<int>( mi.rcMonitor.right - mi.rcMonitor.left );
            const int mh = static_cast<int>( mi.rcMonitor.bottom - mi.rcMonitor.top );
            if( mw > 0 && mh > 0 )
                return { mw, mh };
        }
    }
    return { std::max( 1, ::GetSystemMetrics( SM_CXSCREEN ) ),
             std::max( 1, ::GetSystemMetrics( SM_CYSCREEN ) ) };
#else
    (void)aRefWindow;
    return { 1920, 1080 };
#endif
}
}  // namespace

double LixteenGetUiFontDefaultPtForResolution( int aPhysWidth, int aPhysHeight )
{
    const int w = std::max( aPhysWidth, aPhysHeight );
    const int h = std::min( aPhysWidth, aPhysHeight );
    // 4K UHD / 4K+ (e.g. 3840x2160, 3840x2400, 3200x2000) -> 11.5pt
    if( w >= 3200 || h >= 2000 )
        return 11.5;
    // 2K / QHD / 2.5K / 2.8K (e.g. 2560x1440, 2560x1600, 2880x1800, 2160x1350) -> 11.0pt
    if( w >= 2300 || h >= 1350 )
        return 11.0;
    // 1080p FHD and below (e.g. 1920x1080, 1920x1200, 1440x900) -> 10.5pt
    return 10.5;
}

double LixteenGetRecommendedUiFontPt( wxWindow* aRefWindow )
{
    const auto [w, h] = QueryPhysicalMonitorResolution( aRefWindow );
    return LixteenGetUiFontDefaultPtForResolution( w, h );
}

std::string LixteenGetDisplayResolutionTierLabel( wxWindow* aRefWindow )
{
    const auto [w, h] = QueryPhysicalMonitorResolution( aRefWindow );
    const int longSide  = std::max( w, h );
    const int shortSide = std::min( w, h );
    if( longSide >= 3200 || shortSide >= 2000 )
        return "4K";
    if( longSide >= 2300 || shortSide >= 1350 )
        return "2K";
    return "1080p";
}

void LixteenSetUiFontPt( double aPt )
{
    const double clamped = std::clamp( aPt, kLixteenUiFontMinPt, kLixteenUiFontMaxPt );
    const int    tenths  = std::clamp( static_cast<int>( std::lround( clamped * 10.0 ) ), 90, 140 );
    g_activeUiFontTenths.store( tenths, std::memory_order_relaxed );
}

double LixteenGetUiFontPt()
{
    const int tenths = std::clamp( g_activeUiFontTenths.load( std::memory_order_relaxed ), 90, 140 );
    return static_cast<double>( tenths ) / 10.0;
}

int LixteenGetUiFontTenths()
{
    return std::clamp( g_activeUiFontTenths.load( std::memory_order_relaxed ), 90, 140 );
}

void LixteenSetUiFontScale( LIXTEEN_UI_FONT_SCALE aScale )
{
    switch( aScale )
    {
    case LIXTEEN_UI_FONT_SCALE::SMALL: LixteenSetUiFontPt( kLixteenUiFontMinPt ); break;
    case LIXTEEN_UI_FONT_SCALE::LARGE: LixteenSetUiFontPt( kLixteenUiFontMaxPt ); break;
    default:                           LixteenSetUiFontPt( kLixteenUiFontDefaultPt ); break;
    }
}

LIXTEEN_UI_FONT_SCALE LixteenGetUiFontScale()
{
    const double pt = LixteenGetUiFontPt();
    if( pt <= 10.2 )
        return LIXTEEN_UI_FONT_SCALE::SMALL;
    if( pt >= 12.8 )
        return LIXTEEN_UI_FONT_SCALE::LARGE;
    return LIXTEEN_UI_FONT_SCALE::MEDIUM;
}

LIXTEEN_UI_FONT_SCALE LixteenUiFontScaleFromKey( const std::string& aKey )
{
    if( aKey == "small" )
        return LIXTEEN_UI_FONT_SCALE::SMALL;
    if( aKey == "large" )
        return LIXTEEN_UI_FONT_SCALE::LARGE;
    return LIXTEEN_UI_FONT_SCALE::MEDIUM;
}

std::string LixteenUiFontScaleKey( LIXTEEN_UI_FONT_SCALE aScale )
{
    switch( aScale )
    {
    case LIXTEEN_UI_FONT_SCALE::SMALL: return "small";
    case LIXTEEN_UI_FONT_SCALE::LARGE: return "large";
    default:                           return "medium";
    }
}

std::string LixteenUiFontScaleDisplayName( LIXTEEN_UI_FONT_SCALE aScale )
{
    switch( aScale )
    {
    case LIXTEEN_UI_FONT_SCALE::SMALL: return "小";
    case LIXTEEN_UI_FONT_SCALE::LARGE: return "大";
    default:                           return "中";
    }
}

double LixteenGetUiBaseFontPt()
{
    return LixteenGetUiFontPt();
}

double LixteenGetUiScaleFactor()
{
    // Smooth stepless scale factor relative to 10.0pt baseline:
    // 9.0pt -> 0.915x, 10.0pt -> 1.000x, 11.5pt (default) -> 1.1275x, 14.0pt (max) -> 1.340x
    const double pt = LixteenGetUiFontPt();
    return std::clamp( 1.0 + ( pt - 10.0 ) * 0.085, 0.88, 1.40 );
}

int LixteenScaleUiDip( int aMediumDip )
{
    if( aMediumDip <= 0 )
        return aMediumDip;
    const double scaled = static_cast<double>( aMediumDip ) * LixteenGetUiScaleFactor();
    return std::max( 1, static_cast<int>( std::lround( scaled ) ) );
}

wxFont LixteenMakeUiFont( wxFontWeight aWeight, double aDeltaPt )
{
    LixteenEnsurePrivateUiFontsLoaded();
    const double targetPt = std::max( 8.0, LixteenGetUiBaseFontPt() + aDeltaPt );
    wxFont       f( wxFontInfo( targetPt ).Family( wxFONTFAMILY_SWISS ).Weight( aWeight ) );
    const wxString face = LixteenGetUiFontFaceName();
    if( !face.IsEmpty() )
    {
        f.SetFaceName( face );
    }
    return f;
}

void LixteenApplyUiFontToWindowTree( wxWindow* aRoot )
{
    if( !aRoot )
        return;

    static std::unordered_map<wxWindow*, double> s_windowFontDeltaPt;

    const double basePt = LixteenGetUiBaseFontPt();
    const wxString face = LixteenGetUiFontFaceName();

    auto walk = [&]( wxWindow* aWin, auto& self ) -> void
    {
        if( !aWin )
            return;

        wxFont cur = aWin->GetFont();
        double deltaPt = 0.0;
        auto   it      = s_windowFontDeltaPt.find( aWin );
        if( it != s_windowFontDeltaPt.end() )
        {
            deltaPt = it->second;
        }
        else
        {
            if( wxDynamicCast( aWin, wxStatusBar ) )
            {
                deltaPt = -0.5;
            }
            else if( cur.IsOk() )
            {
                const double curPt = cur.GetFractionalPointSize();
                // Preserve intentional heading/caption hierarchy relative to the 9.5pt neutral baseline
                if( curPt >= 12.5 )
                {
                    deltaPt = std::clamp( curPt - 9.5, 2.0, 8.0 );
                }
                else if( curPt >= 11.0 && cur.GetWeight() >= wxFONTWEIGHT_SEMIBOLD )
                {
                    deltaPt = std::clamp( curPt - 9.5, 1.0, 3.0 );
                }
            }
            s_windowFontDeltaPt.emplace( aWin, deltaPt );
            aWin->Bind( wxEVT_DESTROY, [w = aWin]( wxWindowDestroyEvent& aEvt )
            {
                if( aEvt.GetWindow() == w )
                    s_windowFontDeltaPt.erase( w );
                aEvt.Skip();
            } );
        }

        const wxFontWeight wt = cur.IsOk() ? cur.GetWeight() : wxFONTWEIGHT_NORMAL;
        const wxFontStyle  st = cur.IsOk() ? cur.GetStyle() : wxFONTSTYLE_NORMAL;
        wxFont updated( wxFontInfo( std::max( 8.0, basePt + deltaPt ) )
                            .Family( wxFONTFAMILY_SWISS )
                            .Weight( wt ) );
        updated.SetStyle( st );
        if( !face.IsEmpty() )
        {
            updated.SetFaceName( face );
        }
        aWin->SetFont( updated );
        if( wxStatusBar* sb = wxDynamicCast( aWin, wxStatusBar ) )
        {
            sb->SetMinHeight( sb->FromDIP( LixteenScaleUiDip( 26 ) ) );
        }
        aWin->InvalidateBestSize();

        for( wxWindow* child : aWin->GetChildren() )
        {
            self( child, self );
        }
    };
    walk( aRoot, walk );
}
