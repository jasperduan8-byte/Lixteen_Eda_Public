#include <lixteen_ui_fonts.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dataview.h>
#include <wx/dc.h>
#include <wx/display.h>
#include <wx/fontenum.h>
#include <wx/fontutil.h>
#include <wx/grid.h>
#include <wx/listctrl.h>
#include <wx/radiobut.h>
#include <wx/settings.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/treectrl.h>
#include <wx/window.h>
#include <wx/wupdlock.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#elif defined( __WXOSX__ )
#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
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
std::atomic<bool> g_roundedUiLoaded{ false };
std::atomic<bool> g_roundedMediumLoaded{ false };
std::atomic<bool> g_sarasaUiLoaded{ false };
std::mutex        g_uiFaceMutex;
std::wstring      g_resolvedUiFace;
std::wstring      g_resolvedUiMediumFace;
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

    bool loadedRounded       = false;
    bool loadedRoundedMedium = false;
    bool loadedSarasa        = false;
    std::error_code ec;
    for( const auto& dir : candidates )
    {
        // Primary: Resource Han Rounded CN (SIL OFL 1.1, full Mainland SC rounded UI font)
        const auto rhrReg  = dir / L"ResourceHanRoundedCN-Regular.ttf";
        const auto rhrMed  = dir / L"ResourceHanRoundedCN-Medium.ttf";
        const auto rhrBold = dir / L"ResourceHanRoundedCN-Bold.ttf";
        if( std::filesystem::exists( rhrReg, ec ) )
        {
            if( ::AddFontResourceExW( rhrReg.c_str(), FR_PRIVATE, nullptr ) > 0 )
                loadedRounded = true;
            if( std::filesystem::exists( rhrMed, ec ) &&
                ::AddFontResourceExW( rhrMed.c_str(), FR_PRIVATE, nullptr ) > 0 )
                loadedRoundedMedium = true;
            if( std::filesystem::exists( rhrBold, ec ) )
                ::AddFontResourceExW( rhrBold.c_str(), FR_PRIVATE, nullptr );
        }

        // Secondary fallback: Sarasa UI SC (retained for legacy project compatibility)
        const auto sarReg  = dir / L"SarasaUiSC-Regular.ttf";
        const auto sarBold = dir / L"SarasaUiSC-Bold.ttf";
        if( std::filesystem::exists( sarReg, ec ) )
        {
            if( ::AddFontResourceExW( sarReg.c_str(), FR_PRIVATE, nullptr ) > 0 )
                loadedSarasa = true;
            if( std::filesystem::exists( sarBold, ec ) )
                ::AddFontResourceExW( sarBold.c_str(), FR_PRIVATE, nullptr );
        }

        if( loadedRounded || loadedSarasa )
            break;
    }

    if( loadedRounded )
    {
        std::lock_guard<std::mutex> lk( g_uiFaceMutex );
        g_resolvedUiFace       = L"Resource Han Rounded CN";
        g_resolvedUiMediumFace = loadedRoundedMedium ? L"Resource Han Rounded CN Medium"
                                                     : L"Resource Han Rounded CN";
    }
    else if( loadedSarasa )
    {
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
            std::lock_guard<std::mutex> lk( g_uiFaceMutex );
            g_resolvedUiFace       = chosen;
            g_resolvedUiMediumFace = std::move( chosen );
        }
    }
    if( loadedRounded || loadedSarasa )
    {
        wxFontEnumerator::InvalidateCache();
    }
    g_roundedUiLoaded.store( loadedRounded, std::memory_order_release );
    g_roundedMediumLoaded.store( loadedRoundedMedium, std::memory_order_release );
    g_sarasaUiLoaded.store( loadedSarasa, std::memory_order_release );
#elif defined( __WXOSX__ )
    uint32_t sz = 0;
    (void)::_NSGetExecutablePath( nullptr, &sz );
    if( sz == 0 || sz >= 65536 )
        return;
    std::string exeBuf( sz, '\0' );
    if( ::_NSGetExecutablePath( exeBuf.data(), &sz ) != 0 )
        return;

    const std::filesystem::path exeDir    = std::filesystem::path( exeBuf.c_str() ).parent_path();
    const std::filesystem::path parentDir = exeDir.parent_path();
    const std::filesystem::path candidates[] = {
        parentDir / "SharedSupport" / "fonts",
        parentDir / "Resources" / "fonts",
        exeDir / "fonts",
    };

    auto registerMacFont = []( const std::filesystem::path& aPath ) -> bool
    {
        std::error_code ec;
        if( !std::filesystem::is_regular_file( aPath, ec ) || ec )
            return false;
        const std::string utf8 = aPath.string();
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(
                kCFAllocatorDefault,
                reinterpret_cast<const UInt8*>( utf8.data() ),
                static_cast<CFIndex>( utf8.size() ),
                false );
        if( !url )
            return false;
        CFErrorRef err = nullptr;
        const bool ok  = CTFontManagerRegisterFontsForURL( url, kCTFontManagerScopeProcess, &err );
        if( err )
            CFRelease( err );
        CFRelease( url );
        return ok;
    };

    bool loadedRounded       = false;
    bool loadedRoundedMedium = false;
    bool loadedSarasa        = false;
    for( const auto& dir : candidates )
    {
        if( registerMacFont( dir / "ResourceHanRoundedCN-Regular.ttf" ) )
            loadedRounded = true;
        if( registerMacFont( dir / "ResourceHanRoundedCN-Medium.ttf" ) )
            loadedRoundedMedium = true;
        (void) registerMacFont( dir / "ResourceHanRoundedCN-Bold.ttf" );
        (void) registerMacFont( dir / "Inter-Regular.ttf" );
        (void) registerMacFont( dir / "Inter-Bold.ttf" );

        if( !loadedRounded && registerMacFont( dir / "SarasaUiSC-Regular.ttf" ) )
        {
            loadedSarasa = true;
            (void) registerMacFont( dir / "SarasaUiSC-Bold.ttf" );
        }
        if( loadedRounded || loadedSarasa )
            break;
    }

    if( loadedRounded )
    {
        std::lock_guard<std::mutex> lk( g_uiFaceMutex );
        // CoreText indexes OpenType fonts by Typographic Family Name (nameID=16),
        // so ResourceHanRoundedCN-Medium.ttf belongs to "Resource Han Rounded CN"
        // with Medium (500) weight. "Resource Han Rounded CN Medium" is the Windows
        // GDI legacy family (nameID=1) and causes wxFont::SetFaceName() on wxOSX to
        // fail IsValidFacename() and UnRef() the font into wxNullFont.
        g_resolvedUiFace       = L"Resource Han Rounded CN";
        g_resolvedUiMediumFace = L"Resource Han Rounded CN";
    }
    else if( loadedSarasa )
    {
        std::lock_guard<std::mutex> lk( g_uiFaceMutex );
        g_resolvedUiFace       = L"Sarasa UI SC";
        g_resolvedUiMediumFace = L"Sarasa UI SC";
    }
    if( loadedRounded || loadedSarasa )
    {
        wxFontEnumerator::InvalidateCache();
    }
    g_roundedUiLoaded.store( loadedRounded, std::memory_order_release );
    g_roundedMediumLoaded.store( loadedRoundedMedium, std::memory_order_release );
    g_sarasaUiLoaded.store( loadedSarasa, std::memory_order_release );
#endif
}

wxString LixteenGetUiFontFaceName()
{
    LixteenEnsurePrivateUiFontsLoaded();
    if( g_roundedUiLoaded.load( std::memory_order_acquire ) ||
        g_sarasaUiLoaded.load( std::memory_order_acquire ) )
    {
        std::lock_guard<std::mutex> lk( g_uiFaceMutex );
        if( !g_resolvedUiFace.empty() )
            return wxString( g_resolvedUiFace );
    }
#ifdef __WXMSW__
    return wxS( "Microsoft YaHei UI" );
#elif defined( __WXOSX__ )
    return wxS( "PingFang SC" );
#else
    return wxEmptyString;
#endif
}

wxString LixteenGetUiMediumFontFaceName()
{
    LixteenEnsurePrivateUiFontsLoaded();
    if( g_roundedMediumLoaded.load( std::memory_order_acquire ) )
    {
        std::lock_guard<std::mutex> lk( g_uiFaceMutex );
        if( !g_resolvedUiMediumFace.empty() )
            return wxString( g_resolvedUiMediumFace );
    }
    return LixteenGetUiFontFaceName();
}

namespace
{
#ifdef __WXOSX__
// Windows 96-DPI points render 1.333x larger in logical pixels than macOS 72-DPI points.
// Scaling logical UI font points by 1.22 aligns Lixteen's 9..14pt hierarchy with native macOS
// typography (~13pt body, ~12.5pt controls, ~14.5pt section titles) while fitting all FromDIP()
// toolbar buttons and badges cleanly.
constexpr double kMacPointScale = 1.22;
#else
constexpr double kMacPointScale = 1.0;
#endif

double ToNativePointSize( double aLogicalPt )
{
    return aLogicalPt * kMacPointScale;
}

double FromNativePointSize( double aNativePt )
{
    return aNativePt / kMacPointScale;
}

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
#elif defined( __WXOSX__ )
    const int dispIdx = aRefWindow ? wxDisplay::GetFromWindow( aRefWindow ) : 0;
    wxDisplay disp( dispIdx != wxNOT_FOUND ? dispIdx : 0 );
    const wxRect geom = disp.GetGeometry();
    const double scale = aRefWindow ? std::max( 1.0, aRefWindow->GetContentScaleFactor() )
                                    : std::max( 1.0, disp.GetScaleFactor() );
    if( geom.width > 0 && geom.height > 0 )
    {
        return { static_cast<int>( std::lround( geom.width * scale ) ),
                 static_cast<int>( std::lround( geom.height * scale ) ) };
    }
    return { 2560, 1600 };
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

namespace
{
struct WindowFontOverride
{
    double       deltaPt        = 0.0;
    wxFontWeight weightOverride = wxFONTWEIGHT_INVALID;
};

std::unordered_map<wxWindow*, WindowFontOverride>& GetWindowFontOverrides()
{
    static std::unordered_map<wxWindow*, WindowFontOverride> s_map;
    return s_map;
}

void ApplySmoothAntialiasedQuality( wxFont& aFont )
{
#ifdef __WXMSW__
    if( !aFont.IsOk() )
        return;
    if( const wxNativeFontInfo* info = aFont.GetNativeFontInfo() )
    {
        wxNativeFontInfo copy = *info;
        // CLEARTYPE_NATURAL_QUALITY preserves smooth subpixel antialiasing across all pixel
        // sizes (100%..200% DPI) and avoids the TTF 'gasp' table dropping CJK rounded glyphs
        // to jagged 1-bit monochrome bitmaps under ANTIALIASED_QUALITY at 13..16px.
#ifdef CLEARTYPE_NATURAL_QUALITY
        copy.lf.lfQuality = CLEARTYPE_NATURAL_QUALITY;
#else
        copy.lf.lfQuality = CLEARTYPE_QUALITY;
#endif
        aFont.SetNativeFontInfo( copy );
    }
#else
    (void)aFont;
#endif
}

#ifdef __WXMSW__
static ATOM GetFontOverrideAtom()
{
    static const ATOM s_atom = ::GlobalAddAtomW( L"LixteenFontOverridePacked" );
    return s_atom;
}
#endif

bool TryReadWindowFontOverride( const wxWindow* aWin, double& aOutDeltaPt, wxFontWeight& aOutWeight )
{
    if( !aWin )
        return false;
#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( aWin->GetHWND() ) )
    {
        const ATOM atom = GetFontOverrideAtom();
        if( atom != 0 )
        {
            const INT_PTR raw = reinterpret_cast<INT_PTR>( ::GetPropW( hwnd, MAKEINTATOM( atom ) ) );
            if( raw != 0 )
            {
                const int tenths = static_cast<int>( ( raw >> 16 ) & 0xFFFF ) - 1000;
                const int wtCode = static_cast<int>( raw & 0x7FFF ) - 1;
                aOutDeltaPt      = static_cast<double>( tenths ) / 10.0;
                aOutWeight       = ( wtCode >= 0 ) ? static_cast<wxFontWeight>( wtCode ) : wxFONTWEIGHT_INVALID;
                return true;
            }
        }
    }
#endif
    auto& map = GetWindowFontOverrides();
    auto  it  = map.find( const_cast<wxWindow*>( aWin ) );
    if( it != map.end() )
    {
        aOutDeltaPt = it->second.deltaPt;
        aOutWeight  = it->second.weightOverride;
        return true;
    }
    return false;
}

void RegisterWindowFontOverride( wxWindow* aWin, double aDeltaPt, wxFontWeight aWeightOverride )
{
    if( !aWin )
        return;
    const double clamped = std::clamp( aDeltaPt, -3.5, 8.0 );
#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( aWin->GetHWND() ) )
    {
        const ATOM atom = GetFontOverrideAtom();
        if( atom != 0 )
        {
            const int     tenths = static_cast<int>( std::lround( clamped * 10.0 ) ) + 1000;
            const int     wtCode = ( aWeightOverride != wxFONTWEIGHT_INVALID )
                                       ? ( static_cast<int>( aWeightOverride ) + 1 )
                                       : 0;
            const INT_PTR packed =
                ( static_cast<INT_PTR>( tenths & 0xFFFF ) << 16 ) |
                static_cast<INT_PTR>( ( wtCode & 0x7FFF ) | 0x8000 );
            ::SetPropW( hwnd, MAKEINTATOM( atom ), reinterpret_cast<HANDLE>( packed ) );
            return;
        }
    }
#endif
    auto& map = GetWindowFontOverrides();
    const bool first = ( map.find( aWin ) == map.end() );
    map[aWin] = WindowFontOverride{ clamped, aWeightOverride };
    if( first )
    {
        aWin->Bind( wxEVT_DESTROY, [w = aWin]( wxWindowDestroyEvent& aEvt )
        {
            if( aEvt.GetWindow() == w )
                GetWindowFontOverrides().erase( w );
            aEvt.Skip();
        } );
    }
}
wxFont MakeCachedUiFont( double aTargetPt, wxFontWeight aWeight, wxFontStyle aStyle )
{
    LixteenEnsurePrivateUiFontsLoaded();
    const double clampedPt = ToNativePointSize( std::max( 8.0, aTargetPt ) );
    const int    ptTenths  = std::clamp( static_cast<int>( std::lround( clampedPt * 10.0 ) ), 80, 400 );
    const bool   hasRoundedMedium = g_roundedMediumLoaded.load( std::memory_order_acquire );
#ifdef __WXMSW__
    const bool   useNativeMedium =
        hasRoundedMedium &&
        ( aWeight == wxFONTWEIGHT_MEDIUM || aWeight == wxFONTWEIGHT_SEMIBOLD );
    const wxFontWeight effectiveWeight = useNativeMedium ? wxFONTWEIGHT_NORMAL : aWeight;
#elif defined( __WXOSX__ )
    // CoreText matches ResourceHanRoundedCN-Medium.ttf via family "Resource Han Rounded CN"
    // + wxFONTWEIGHT_MEDIUM (500). Map SEMIBOLD (600) to native MEDIUM (500) when the bundled
    // rounded Medium face is active so wxOSX does not synthesize faux kCTStrokeWidthAttributeName
    // outlines on CJK glyphs (matching Windows GDI Medium styling).
    const bool         useNativeMedium = false;
    const wxFontWeight effectiveWeight =
        ( hasRoundedMedium && aWeight == wxFONTWEIGHT_SEMIBOLD ) ? wxFONTWEIGHT_MEDIUM : aWeight;
#else
    const bool         useNativeMedium = false;
    const wxFontWeight effectiveWeight = aWeight;
#endif
    const unsigned int faceFlags =
        ( g_roundedUiLoaded.load( std::memory_order_acquire ) ? 1u : 0u ) |
        ( hasRoundedMedium ? 2u : 0u ) |
        ( g_sarasaUiLoaded.load( std::memory_order_acquire ) ? 4u : 0u ) |
        ( useNativeMedium ? 8u : 0u );

    const std::uint64_t cacheKey =
        ( static_cast<std::uint64_t>( ptTenths ) ) |
        ( static_cast<std::uint64_t>( static_cast<unsigned int>( effectiveWeight ) & 0xFFFFu ) << 12 ) |
        ( static_cast<std::uint64_t>( static_cast<unsigned int>( aStyle ) & 0xFFu ) << 28 ) |
        ( static_cast<std::uint64_t>( faceFlags ) << 36 );

    // Lock-free thread-local fast cache (GUI thread avoids mutex acquisition on every paint!)
    thread_local std::unordered_map<std::uint64_t, wxFont> tl_fontCache;
    if( auto it = tl_fontCache.find( cacheKey ); it != tl_fontCache.end() && it->second.IsOk() )
    {
        return it->second;
    }

    const wxString face = useNativeMedium ? LixteenGetUiMediumFontFaceName() : LixteenGetUiFontFaceName();
#ifdef __WXOSX__
    // Passing FaceName via wxFontInfo sets m_info.m_familyName directly in wxFontRefData
    // without calling wxFontBase::SetFaceName() / wxFontEnumerator::IsValidFacename(), which
    // avoids UnRef() into wxNullFont if CTFontManagerCopyAvailableFontFamilyNames() lags or
    // omits kCTFontManagerScopeProcess private fonts.
    wxFontInfo info( static_cast<double>( ptTenths ) / 10.0 );
    info.Family( wxFONTFAMILY_SWISS ).Weight( effectiveWeight );
    if( aStyle != wxFONTSTYLE_NORMAL )
    {
        info.Style( aStyle );
    }
    if( !face.IsEmpty() )
    {
        info.FaceName( face );
    }
    wxFont f( info );
#else
    wxFont f( wxFontInfo( static_cast<double>( ptTenths ) / 10.0 )
                  .Family( wxFONTFAMILY_SWISS )
                  .Weight( effectiveWeight ) );
    if( aStyle != wxFONTSTYLE_NORMAL )
    {
        f.SetStyle( aStyle );
    }
    if( !face.IsEmpty() )
    {
        // Guard against wxFontBase::SetFaceName() calling UnRef() when IsValidFacename() fails,
        // which would otherwise turn `f` into an invalid wxNullFont and draw blank text.
        wxFont withFace( f );
        if( withFace.SetFaceName( face ) && withFace.IsOk() )
        {
            f = withFace;
        }
    }
#endif
    ApplySmoothAntialiasedQuality( f );

    if( tl_fontCache.size() > 256 )
    {
        tl_fontCache.clear();
    }
    tl_fontCache.emplace( cacheKey, f );
    return f;
}

bool FontAlreadyMatches( const wxFont& aCur, const wxFont& aTarget )
{
    if( !aCur.IsOk() || !aTarget.IsOk() )
        return false;
    if( aCur.GetWeight() != aTarget.GetWeight() || aCur.GetStyle() != aTarget.GetStyle() )
        return false;
    if( std::abs( aCur.GetFractionalPointSize() - aTarget.GetFractionalPointSize() ) >= 0.05 )
        return false;
    if( aCur.GetFaceName().CmpNoCase( aTarget.GetFaceName() ) != 0 )
        return false;
#ifdef __WXMSW__
    const wxNativeFontInfo* curInfo = aCur.GetNativeFontInfo();
    const wxNativeFontInfo* tgtInfo = aTarget.GetNativeFontInfo();
    if( curInfo && tgtInfo && curInfo->lf.lfQuality != tgtInfo->lf.lfQuality )
        return false;
#endif
    return true;
}
}  // namespace

double LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE aRole )
{
    switch( aRole )
    {
    case LIXTEEN_FONT_ROLE::HERO_TITLE:     return +5.0;
    case LIXTEEN_FONT_ROLE::DIALOG_TITLE:   return +2.5;
    case LIXTEEN_FONT_ROLE::SECTION_TITLE:  return +0.5;
    case LIXTEEN_FONT_ROLE::BODY_PRIMARY:   return -0.5;
    case LIXTEEN_FONT_ROLE::CONTROL:        return -1.0;
    case LIXTEEN_FONT_ROLE::BODY_SECONDARY: return -1.5;
    case LIXTEEN_FONT_ROLE::CAPTION:        return -2.0;
    case LIXTEEN_FONT_ROLE::BADGE_MICRO:    return -2.5;
    case LIXTEEN_FONT_ROLE::MONO_CODE:      return -1.2;
    default:                                return -0.5;
    }
}

wxFontWeight LixteenGetFontRoleDefaultWeight( LIXTEEN_FONT_ROLE aRole )
{
    switch( aRole )
    {
    case LIXTEEN_FONT_ROLE::HERO_TITLE:
    case LIXTEEN_FONT_ROLE::DIALOG_TITLE:
    case LIXTEEN_FONT_ROLE::BADGE_MICRO:
        return wxFONTWEIGHT_BOLD;
    case LIXTEEN_FONT_ROLE::SECTION_TITLE:
    case LIXTEEN_FONT_ROLE::CONTROL:
        return wxFONTWEIGHT_SEMIBOLD;
    default:
        return wxFONTWEIGHT_NORMAL;
    }
}

wxFont LixteenMakeUiFont( wxFontWeight aWeight, double aDeltaPt )
{
    const double targetPt = std::max( 8.5, LixteenGetUiBaseFontPt() + aDeltaPt );
    return MakeCachedUiFont( targetPt, aWeight, wxFONTSTYLE_NORMAL );
}

wxFont LixteenMakeUiFontForBasePt( double aBasePt, wxFontWeight aWeight, double aDeltaPt )
{
    const double targetPt = std::max( 8.0, aBasePt + aDeltaPt );
    return MakeCachedUiFont( targetPt, aWeight, wxFONTSTYLE_NORMAL );
}

wxFont LixteenScaleFontForMemoryDC( const wxWindow* aWin, const wxDC& aMemDc, const wxFont& aFont )
{
#ifdef __WXOSX__
    // On macOS Cocoa, logical coordinates and wxFont point sizes are already in 72-DPI points
    // and CoreGraphics applies the Retina backing scale factor automatically. Scaling by
    // GetDPI()/GetPPI() would double-scale fonts (2x) on Retina displays.
    (void)aWin;
    (void)aMemDc;
    return aFont;
#else
    if( !aWin || !aFont.IsOk() )
        return aFont;
    const int winDpi = aWin->GetDPI().y;
    const int dcDpi  = aMemDc.GetPPI().y;
    if( winDpi > 0 && dcDpi > 0 && winDpi != dcDpi )
    {
        // Cache DPI-compensated wxFont per (face, scaledPtTenths, weight, style, underlined)
        // so high-DPI (125%..200%) paint hot paths do ZERO per-frame CreateFontIndirectW calls.
        const double ratio        = static_cast<double>( winDpi ) / static_cast<double>( dcDpi );
        const double scaledPt     = std::max( 6.0, aFont.GetFractionalPointSize() * ratio );
        const int    scaledTenths = std::clamp( static_cast<int>( std::lround( scaledPt * 10.0 ) ), 60, 600 );
        const wxString face       = aFont.GetFaceName();
        std::uint64_t  h          = 14695981039346656037ULL;
        for( wxUniChar ch : face )
        {
            h ^= static_cast<std::uint64_t>( ch.GetValue() );
            h *= 1099511628211ULL;
        }
        h ^= ( static_cast<std::uint64_t>( scaledTenths ) << 1 ) ^
             ( static_cast<std::uint64_t>( static_cast<unsigned int>( aFont.GetWeight() ) ) << 13 ) ^
             ( static_cast<std::uint64_t>( static_cast<unsigned int>( aFont.GetStyle() ) ) << 29 ) ^
             ( static_cast<std::uint64_t>( aFont.GetUnderlined() ? 1u : 0u ) << 37 );

        thread_local std::unordered_map<std::uint64_t, wxFont> tl_scaledCache;
        if( auto it = tl_scaledCache.find( h ); it != tl_scaledCache.end() && it->second.IsOk() )
        {
            return it->second;
        }

        wxFont scaled( aFont );
        scaled.SetFractionalPointSize( static_cast<double>( scaledTenths ) / 10.0 );
        if( tl_scaledCache.size() > 256 )
        {
            tl_scaledCache.clear();
        }
        tl_scaledCache.emplace( h, scaled );
        return scaled;
    }
    return aFont;
#endif
}

wxFont LixteenMakeRoleFont( LIXTEEN_FONT_ROLE aRole, wxFontWeight aWeightOverride )
{
    const wxFontWeight wt = ( aWeightOverride != wxFONTWEIGHT_INVALID )
                                ? aWeightOverride
                                : LixteenGetFontRoleDefaultWeight( aRole );
    return LixteenMakeUiFont( wt, LixteenGetFontRoleDeltaPt( aRole ) );
}

void LixteenSetWindowFontRole( wxWindow* aWin, LIXTEEN_FONT_ROLE aRole, wxFontWeight aWeightOverride )
{
    if( !aWin )
        return;
    const wxFontWeight wt    = ( aWeightOverride != wxFONTWEIGHT_INVALID )
                                   ? aWeightOverride
                                   : LixteenGetFontRoleDefaultWeight( aRole );
    const double       delta = LixteenGetFontRoleDeltaPt( aRole );
    RegisterWindowFontOverride( aWin, delta, wt );
    aWin->SetFont( LixteenMakeUiFont( wt, delta ) );
    aWin->InvalidateBestSize();
}

void LixteenSetWindowFontDelta( wxWindow* aWin, double aDeltaPt, wxFontWeight aWeightOverride )
{
    if( !aWin )
        return;
    const wxFont cur = aWin->GetFont();
    const wxFontWeight wt = ( aWeightOverride != wxFONTWEIGHT_INVALID )
                                ? aWeightOverride
                                : ( cur.IsOk() ? cur.GetWeight() : wxFONTWEIGHT_NORMAL );
    RegisterWindowFontOverride( aWin, aDeltaPt, aWeightOverride );
    aWin->SetFont( LixteenMakeUiFont( wt, aDeltaPt ) );
    aWin->InvalidateBestSize();
}

void LixteenApplyUiFontToWindowTree( wxWindow* aRoot )
{
    if( !aRoot )
        return;

#ifndef __WXOSX__
    // An embedded editor is still hidden on its initial pass. Recursively
    // sending WM_SETREDRAW to hundreds of invisible HWNDs buys no repaint.
    wxWindowUpdateLocker freezeGuard;
    if( aRoot->IsShownOnScreen() && !aRoot->IsFrozen() )
        freezeGuard.Lock( aRoot );
#endif

    const double   basePt    = LixteenGetUiBaseFontPt();
    const wxString face      = LixteenGetUiFontFaceName();
    const wxString medFace   = LixteenGetUiMediumFontFaceName();
    const bool     hasDistinctMediumFace =
        g_roundedMediumLoaded.load( std::memory_order_acquire ) &&
        !medFace.IsEmpty() && !medFace.IsSameAs( face, false );
    const wxFont   sysGuiFont      = wxSystemSettings::GetFont( wxSYS_DEFAULT_GUI_FONT );
    const double   sysDefaultPt    = ( sysGuiFont.IsOk() && sysGuiFont.GetFractionalPointSize() > 5.0 )
                                         ? sysGuiFont.GetFractionalPointSize()
                                         : 9.5;

    auto walk = [&]( wxWindow* aWin, auto& self ) -> void
    {
        if( !aWin )
            return;

        wxFont       cur     = aWin->GetFont();
        double       deltaPt = -0.5;  // BODY_PRIMARY default
        wxFontWeight wt      = cur.IsOk() ? cur.GetWeight() : wxFONTWEIGHT_NORMAL;
        if( cur.IsOk() && hasDistinctMediumFace &&
            cur.GetFaceName().CmpNoCase( medFace ) == 0 && wt == wxFONTWEIGHT_NORMAL )
        {
            wt = wxFONTWEIGHT_SEMIBOLD;
        }

        double       ovDelta = 0.0;
        wxFontWeight ovWt    = wxFONTWEIGHT_INVALID;
        if( TryReadWindowFontOverride( aWin, ovDelta, ovWt ) )
        {
            deltaPt = ovDelta;
            if( ovWt != wxFONTWEIGHT_INVALID )
            {
                wt = ovWt;
            }
        }
        else
        {
            const wxString curFace = cur.IsOk() ? cur.GetFaceName() : wxString();
            const bool alreadyLixteenFace =
                !curFace.IsEmpty() &&
                ( ( !face.IsEmpty() && curFace.CmpNoCase( face ) == 0 ) ||
                  ( !medFace.IsEmpty() && curFace.CmpNoCase( medFace ) == 0 ) );
            const double curPt        = cur.IsOk() ? cur.GetFractionalPointSize() : 0.0;
            const double curLogicalPt = FromNativePointSize( curPt );

            if( wxDynamicCast( aWin, wxStatusBar ) )
            {
                deltaPt = LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE::BODY_SECONDARY );
            }
            else if( alreadyLixteenFace && curLogicalPt >= 6.5 && std::abs( curLogicalPt - basePt ) >= 0.2 )
            {
                // Preserve BOTH intentional positive headings and negative secondary/caption deltas
                // already set via LixteenMakeUiFont / LixteenMakeRoleFont before tree sync.
                deltaPt = std::clamp( curLogicalPt - basePt, -3.5, 8.0 );
            }
            else if( wxDynamicCast( aWin, wxButton ) ||
                     wxDynamicCast( aWin, wxChoice ) ||
                     wxDynamicCast( aWin, wxComboBox ) )
            {
                deltaPt = LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE::CONTROL );
            }
            else if( wxDynamicCast( aWin, wxCheckBox ) || wxDynamicCast( aWin, wxRadioButton ) )
            {
                deltaPt = -1.2;
            }
            else if( wxDynamicCast( aWin, wxTextCtrl ) ||
                     wxDynamicCast( aWin, wxSpinCtrl ) ||
                     wxDynamicCast( aWin, wxSpinCtrlDouble ) )
            {
                deltaPt = -0.8;
            }
            else if( wxDynamicCast( aWin, wxGrid ) ||
                     wxDynamicCast( aWin, wxListCtrl ) ||
                     wxDynamicCast( aWin, wxTreeCtrl ) ||
                     wxDynamicCast( aWin, wxDataViewCtrl ) )
            {
                deltaPt = LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE::CONTROL );
            }
            else if( wxDynamicCast( aWin, wxStaticText ) )
            {
                if( aWin->GetName() == wxS( "LixteenMacMuted" ) )
                {
                    deltaPt = LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE::BODY_SECONDARY );
                }
                else if( curPt >= sysDefaultPt + 3.0 )
                {
                    deltaPt = std::clamp( FromNativePointSize( curPt - sysDefaultPt ), 2.0, 8.0 );
                }
                else if( curPt >= sysDefaultPt + 1.5 && wt >= wxFONTWEIGHT_SEMIBOLD )
                {
                    deltaPt = std::clamp( FromNativePointSize( curPt - sysDefaultPt ), 0.5, 3.0 );
                }
                else
                {
                    deltaPt = LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE::BODY_PRIMARY );
                }
            }
            else if( curPt >= sysDefaultPt + 3.0 )
            {
                deltaPt = std::clamp( FromNativePointSize( curPt - sysDefaultPt ), 2.0, 8.0 );
            }
            else if( curPt >= sysDefaultPt + 1.5 && wt >= wxFONTWEIGHT_SEMIBOLD )
            {
                deltaPt = std::clamp( FromNativePointSize( curPt - sysDefaultPt ), 0.5, 3.0 );
            }

            if( std::abs( deltaPt - ( -0.5 ) ) >= 0.01 )
            {
                RegisterWindowFontOverride( aWin, deltaPt, wxFONTWEIGHT_INVALID );
            }
        }

        const wxFontStyle st = cur.IsOk() ? cur.GetStyle() : wxFONTSTYLE_NORMAL;
        const wxFont updated = MakeCachedUiFont( std::max( 8.0, basePt + deltaPt ), wt, st );
        const bool   changed = !FontAlreadyMatches( cur, updated );
        if( changed )
        {
            aWin->SetFont( updated );
        }

        if( wxGrid* grid = wxDynamicCast( aWin, wxGrid ) )
        {
            const int rowH = grid->FromDIP( LixteenScaleUiDip( 28 ) );
            const int colH = grid->FromDIP( LixteenScaleUiDip( 26 ) );
            if( changed || grid->GetDefaultRowSize() != rowH || grid->GetColLabelSize() != colH )
            {
                wxFont hdrFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD );
                grid->SetDefaultCellFont( updated );
                grid->SetLabelFont( hdrFont );
                grid->SetDefaultRowSize( rowH, true );
                grid->SetColLabelSize( colH );
                aWin->InvalidateBestSize();
            }
        }
        else if( wxStatusBar* sb = wxDynamicCast( aWin, wxStatusBar ) )
        {
            const int minH = sb->FromDIP( LixteenScaleUiDip( 26 ) );
            if( changed || sb->GetMinSize().y != minH )
            {
                sb->SetMinHeight( minH );
                aWin->InvalidateBestSize();
            }
        }
        else if( changed )
        {
            aWin->InvalidateBestSize();
        }

        for( wxWindow* child : aWin->GetChildren() )
        {
            self( child, self );
        }
    };
    walk( aRoot, walk );
}
