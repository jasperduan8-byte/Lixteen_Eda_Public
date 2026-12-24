#include <lixteen_graphics_profile.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <dxgi.h>
#else
#include <wx/string.h>
#endif

#include <atomic>
#include <initializer_list>
#include <mutex>
#include <string>

namespace
{

std::atomic<int>             g_graphicsPerfMode{ static_cast<int>( LIXTEEN_GRAPHICS_PERF_MODE::AUTO ) };
std::atomic<int>             g_customCanvasType{ 1 }; // 1=GAL_TYPE_OPENGL, 2=GAL_TYPE_CAIRO
std::atomic<int>             g_customAa2dMode{ 2 };   // 0=AA_NONE, 1=AA_FAST, 2=AA_HIGHQUALITY
std::mutex                   g_gpuInfoMutex;
std::once_flag               g_gpuProbeOnce;
LIXTEEN_GPU_HARDWARE_INFO    g_gpuInfo;

std::string AsciiLower( const std::string& aText )
{
    std::string out = aText;
    for( char& c : out )
    {
        if( c >= 'A' && c <= 'Z' )
            c = static_cast<char>( c - 'A' + 'a' );
    }
    return out;
}

bool ContainsAny( const std::string& aHaystack, std::initializer_list<const char*> aNeedles )
{
    for( const char* n : aNeedles )
    {
        if( n && *n && aHaystack.find( n ) != std::string::npos )
            return true;
    }
    return false;
}

std::string WideToUtf8Simple( const wchar_t* aWide )
{
    if( !aWide || !*aWide )
        return {};
#ifdef __WXMSW__
    int needed = ::WideCharToMultiByte( CP_UTF8, 0, aWide, -1, nullptr, 0, nullptr, nullptr );
    if( needed <= 1 )
        return {};
    std::string out( static_cast<size_t>( needed ), '\0' );
    ::WideCharToMultiByte( CP_UTF8, 0, aWide, -1, out.data(), needed, nullptr, nullptr );
    out.pop_back();
    return out;
#else
    return wxString( aWide ).ToUTF8().data();
#endif
}

void ProbeWindowsDxgiAdaptersUnlocked()
{
#ifdef __WXMSW__
    // Dynamically load dxgi.dll so we never introduce a hard link dependency.
    HMODULE hDxgi = ::LoadLibraryW( L"dxgi.dll" );
    if( !hDxgi )
        return;

    using PFN_CreateDXGIFactory1 = HRESULT( WINAPI* )( REFIID, void** );
    auto pCreateFactory = reinterpret_cast<PFN_CreateDXGIFactory1>(
            ::GetProcAddress( hDxgi, "CreateDXGIFactory1" ) );
    if( !pCreateFactory )
    {
        ::FreeLibrary( hDxgi );
        return;
    }

    IDXGIFactory1* factory = nullptr;
    if( SUCCEEDED( pCreateFactory( __uuidof( IDXGIFactory1 ), reinterpret_cast<void**>( &factory ) ) )
        && factory )
    {
        auto tierRank = []( LIXTEEN_GPU_TIER aTier ) -> int
        {
            switch( aTier )
            {
            case LIXTEEN_GPU_TIER::DISCRETE:   return 3;
            case LIXTEEN_GPU_TIER::INTEGRATED: return 2;
            case LIXTEEN_GPU_TIER::SOFTWARE:   return 1;
            default:                           return 0;
            }
        };

        LIXTEEN_GPU_TIER bestTier      = LIXTEEN_GPU_TIER::UNKNOWN;
        std::string      bestName;
        std::uint64_t    bestVramMB    = 0;
        bool             foundDiscrete = false;

        for( UINT idx = 0; idx < 16; ++idx )
        {
            IDXGIAdapter1* adapter = nullptr;
            if( factory->EnumAdapters1( idx, &adapter ) == DXGI_ERROR_NOT_FOUND || !adapter )
                break;

            DXGI_ADAPTER_DESC1 desc{};
            if( SUCCEEDED( adapter->GetDesc1( &desc ) ) )
            {
                const std::string   name   = WideToUtf8Simple( desc.Description );
                const std::uint64_t vramMB = static_cast<std::uint64_t>( desc.DedicatedVideoMemory )
                                             / ( 1024ULL * 1024ULL );
                const bool isSw = ( ( desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) != 0 );

                const LIXTEEN_GPU_TIER t = LixteenClassifyGpuAdapter( name, "", vramMB, isSw );
                if( t == LIXTEEN_GPU_TIER::DISCRETE )
                    foundDiscrete = true;

                if( tierRank( t ) > tierRank( bestTier )
                    || ( tierRank( t ) == tierRank( bestTier ) && vramMB > bestVramMB ) )
                {
                    bestTier   = t;
                    bestName   = name;
                    bestVramMB = vramMB;
                }
            }
            adapter->Release();
        }

        factory->Release();

        if( bestTier != LIXTEEN_GPU_TIER::UNKNOWN )
        {
            g_gpuInfo.tier                = bestTier;
            g_gpuInfo.adapterName         = bestName;
            g_gpuInfo.maxDedicatedVramMB  = bestVramMB;
            g_gpuInfo.hasHardwareDiscrete = foundDiscrete;
        }
    }

    ::FreeLibrary( hDxgi );
#endif
}

} // namespace


LIXTEEN_GRAPHICS_PERF_MODE LixteenGraphicsPerfModeFromKey( const std::string& aKey )
{
    const std::string k = AsciiLower( aKey );
    if( k == "smooth" || k == "igpu" || k == "performance" || k == "fast" )
        return LIXTEEN_GRAPHICS_PERF_MODE::SMOOTH;
    if( k == "high_quality" || k == "quality" || k == "discrete" || k == "high" )
        return LIXTEEN_GRAPHICS_PERF_MODE::HIGH_QUALITY;
    if( k == "software" || k == "cairo" || k == "compat" )
        return LIXTEEN_GRAPHICS_PERF_MODE::SOFTWARE;
    if( k == "custom" || k == "manual" )
        return LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM;
    return LIXTEEN_GRAPHICS_PERF_MODE::AUTO;
}


std::string LixteenGraphicsPerfModeKey( LIXTEEN_GRAPHICS_PERF_MODE aMode )
{
    switch( aMode )
    {
    case LIXTEEN_GRAPHICS_PERF_MODE::SMOOTH:       return "smooth";
    case LIXTEEN_GRAPHICS_PERF_MODE::HIGH_QUALITY: return "high_quality";
    case LIXTEEN_GRAPHICS_PERF_MODE::SOFTWARE:     return "software";
    case LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM:       return "custom";
    case LIXTEEN_GRAPHICS_PERF_MODE::AUTO:
    default:                                       return "auto";
    }
}


std::string LixteenGraphicsPerfModeDisplayName( LIXTEEN_GRAPHICS_PERF_MODE aMode )
{
    switch( aMode )
    {
    case LIXTEEN_GRAPHICS_PERF_MODE::SMOOTH:       return "核显流畅";
    case LIXTEEN_GRAPHICS_PERF_MODE::HIGH_QUALITY: return "高画质";
    case LIXTEEN_GRAPHICS_PERF_MODE::SOFTWARE:     return "软渲染";
    case LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM:       return "自定义";
    case LIXTEEN_GRAPHICS_PERF_MODE::AUTO:
    default:                                       return "自动";
    }
}


std::string LixteenGpuTierDisplayName( LIXTEEN_GPU_TIER aTier )
{
    switch( aTier )
    {
    case LIXTEEN_GPU_TIER::DISCRETE:   return "独立显卡";
    case LIXTEEN_GPU_TIER::INTEGRATED: return "集成核显";
    case LIXTEEN_GPU_TIER::SOFTWARE:   return "软件渲染";
    case LIXTEEN_GPU_TIER::UNKNOWN:
    default:                           return "核显/兼容";
    }
}


std::string LixteenGpuTierBadgeLabel( const LIXTEEN_GPU_HARDWARE_INFO& aInfo )
{
    switch( aInfo.tier )
    {
    case LIXTEEN_GPU_TIER::DISCRETE:   return "检测到独显";
    case LIXTEEN_GPU_TIER::INTEGRATED: return "检测到核显";
    case LIXTEEN_GPU_TIER::SOFTWARE:   return "检测到软渲染";
    case LIXTEEN_GPU_TIER::UNKNOWN:
    default:                           return "自适应检测";
    }
}


LIXTEEN_GPU_TIER LixteenClassifyGpuAdapter( const std::string& aAdapterOrRenderer,
                                            const std::string& aVendor,
                                            std::uint64_t      aDedicatedVramMB,
                                            bool               aIsSoftwareFlag )
{
    if( aIsSoftwareFlag )
        return LIXTEEN_GPU_TIER::SOFTWARE;

    const std::string name   = AsciiLower( aAdapterOrRenderer );
    const std::string vendor = AsciiLower( aVendor );
    const std::string both   = vendor.empty() ? name : ( vendor + " " + name );

    if( both.empty() && aDedicatedVramMB == 0 )
        return LIXTEEN_GPU_TIER::UNKNOWN;

    // 1. Software / virtualized CPU OpenGL renderers (must fallback to Cairo or disable heavy FBOs)
    if( ContainsAny( both, { "microsoft basic render", "gdi generic", "llvmpipe", "softpipe",
                             "swiftshader", "mesa offscreen", "swrast", "swr", "warp",
                             "virtualbox", "vmware svga", "parallels", "qxl" } ) )
    {
        return LIXTEEN_GPU_TIER::SOFTWARE;
    }

    // 2. Known discrete GPU models (NVIDIA GeForce/RTX/GTX/Quadro/Tesla, AMD Radeon RX/Pro/W, Intel Arc A/B)
    const bool isKnownDiscreteName = ContainsAny( both, {
            "nvidia", "geforce", "rtx", "gtx", "quadro", "tesla", "titan",
            "radeon rx", "radeon pro", "radeon vii", "firepro", "radeon (tm) rx",
            "arc a", "arc b", "arc pro" } );

    // 3. Known integrated GPU models (Intel HD/UHD/Iris/Arc Graphics iGPU, AMD APU Vega/Radeon Graphics, ARM/Qualcomm)
    const bool isKnownIntegratedName = ContainsAny( both, {
            "uhd graphics", "hd graphics", "iris", "intel(r) graphics", "intel(r) arc(tm) graphics",
            "intel(r) arc(tm) pro graphics", "arc(tm) 130", "arc(tm) 140",
            "intel(r) raptor", "intel(r) alder", "intel(r) meteor", "intel(r) arrow",
            "amd radeon(tm) graphics", "amd radeon graphics", "radeon(tm) vega", "radeon vega",
            "vega 3", "vega 6", "vega 7", "vega 8", "vega 9", "vega 10", "vega 11",
            "radeon 610m", "radeon 660m", "radeon 680m", "radeon 740m", "radeon 760m",
            "radeon 780m", "radeon 880m", "radeon 890m", "adreno", "qualcomm", "mali", "apple m" } );

    if( isKnownDiscreteName && !isKnownIntegratedName )
    {
        // On DXGI, verify dedicated VRAM isn't tiny (< 512MB) when VRAM is known (> 0)
        if( aDedicatedVramMB == 0 || aDedicatedVramMB >= 512 )
            return LIXTEEN_GPU_TIER::DISCRETE;
    }

    if( isKnownIntegratedName )
    {
        // Even APUs with 2GB UMA carveout are still integrated GPUs sharing system memory bandwidth
        return LIXTEEN_GPU_TIER::INTEGRATED;
    }

    // 4. Generic fallback by dedicated VRAM size (DXGI) or vendor name
    if( aDedicatedVramMB >= 1024 )
        return LIXTEEN_GPU_TIER::DISCRETE;

    if( aDedicatedVramMB > 0 || ContainsAny( both, { "intel", "amd", "ati" } ) )
        return LIXTEEN_GPU_TIER::INTEGRATED;

    return LIXTEEN_GPU_TIER::UNKNOWN;
}


LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE LixteenResolveEffectiveGraphicsProfile(
        LIXTEEN_GRAPHICS_PERF_MODE aMode, LIXTEEN_GPU_TIER aDetectedTier )
{
    LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE p;
    p.requestedMode = aMode;
    p.detectedTier  = aDetectedTier;

    switch( aMode )
    {
    case LIXTEEN_GRAPHICS_PERF_MODE::SMOOTH:
        p.canvasType        = 1; // GAL_TYPE_OPENGL
        p.aa2dMode          = 0; // AA_NONE (1x FBO, zero AA shader pass)
        p.aa3dMode          = 0; // AA_NONE
        p.disable3dAaOnMove = true;
        p.summaryZh         = "生效：OpenGL 流畅 · 1×无抗锯齿 · 3D无AA";
        return p;

    case LIXTEEN_GRAPHICS_PERF_MODE::HIGH_QUALITY:
        p.canvasType        = 1; // GAL_TYPE_OPENGL
        p.aa2dMode          = 2; // AA_HIGHQUALITY (4x SSAA)
        p.aa3dMode          = 3; // AA_8X
        p.disable3dAaOnMove = false;
        p.summaryZh         = "生效：OpenGL 高画质 · 4×超采样 · 3D 8×MSAA";
        return p;

    case LIXTEEN_GRAPHICS_PERF_MODE::SOFTWARE:
        p.canvasType        = 2; // GAL_TYPE_CAIRO
        p.aa2dMode          = 0; // AA_NONE
        p.aa3dMode          = 0; // AA_NONE
        p.disable3dAaOnMove = true;
        p.summaryZh         = "二维使用 Cairo，三维优先使用可用的 OpenGL 驱动，失败时使用 CPU 预览";
        return p;

    case LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM:
    {
        const int cType = ( g_customCanvasType.load( std::memory_order_relaxed ) == 2 ) ? 2 : 1;
        const int rawAa = g_customAa2dMode.load( std::memory_order_relaxed );
        const int aa2d  = ( rawAa <= 0 ) ? 0 : ( rawAa >= 2 ? 2 : 1 );
        p.canvasType        = cType;
        p.aa2dMode          = aa2d;
        p.aa3dMode          = ( cType == 2 || aa2d == 0 ) ? 0 : ( aa2d == 1 ? 1 : 2 );
        p.disable3dAaOnMove = ( cType == 2 || aa2d <= 1 );
        const char* engStr  = ( cType == 2 ) ? "Cairo 软件兼容" : "OpenGL 硬件加速";
        const char* aaStr   = ( aa2d == 0 ) ? "关闭抗锯齿" : ( aa2d == 1 ? "快速抗锯齿" : "高品质抗锯齿" );
        p.summaryZh         = std::string( "自定义：" ) + engStr + " · " + aaStr;
        return p;
    }

    case LIXTEEN_GRAPHICS_PERF_MODE::AUTO:
    default:
        if( aDetectedTier == LIXTEEN_GPU_TIER::DISCRETE )
        {
            p.canvasType        = 1; // GAL_TYPE_OPENGL
            p.aa2dMode          = 2; // AA_HIGHQUALITY (4x SSAA)
            p.aa3dMode          = 2; // AA_4X (balanced high quality on discrete)
            p.disable3dAaOnMove = false;
            p.summaryZh         = "自动(独显)：OpenGL · 4×超采样 · 3D 4×MSAA";
            return p;
        }
        if( aDetectedTier == LIXTEEN_GPU_TIER::SOFTWARE )
        {
            p.canvasType        = 2; // GAL_TYPE_CAIRO
            p.aa2dMode          = 0; // AA_NONE
            p.aa3dMode          = 0; // AA_NONE
            p.disable3dAaOnMove = true;
            p.summaryZh         = "自动(软渲染)：Cairo 兼容渲染";
            return p;
        }
        // INTEGRATED or UNKNOWN: conservative integrated-friendly tier (75% less FBO VRAM than 4x SSAA)
        p.canvasType        = 1; // GAL_TYPE_OPENGL
        p.aa2dMode          = 1; // AA_FAST (FXAA, 1x resolution FBO)
        p.aa3dMode          = 1; // AA_2X
        p.disable3dAaOnMove = true;
        p.summaryZh         = "自动(核显)：OpenGL · 1×轻量FXAA · 3D 2×";
        return p;
    }
}


LIXTEEN_GPU_HARDWARE_INFO LixteenDetectGraphicsHardware()
{
    std::call_once( g_gpuProbeOnce, []()
    {
        std::lock_guard<std::mutex> lock( g_gpuInfoMutex );
        ProbeWindowsDxgiAdaptersUnlocked();
    } );

    std::lock_guard<std::mutex> lock( g_gpuInfoMutex );
    return g_gpuInfo;
}


void LixteenReportOpenGLRenderer( const std::string& aVendor, const std::string& aRenderer )
{
    // Ensure DXGI probe has already run so we don't clobber later
    (void) LixteenDetectGraphicsHardware();

    const LIXTEEN_GPU_TIER glTier = LixteenClassifyGpuAdapter( aRenderer, aVendor, 0, false );

    std::lock_guard<std::mutex> lock( g_gpuInfoMutex );
    g_gpuInfo.glVendor           = aVendor;
    g_gpuInfo.glRenderer         = aRenderer;
    g_gpuInfo.detectedFromOpenGL = true;

    // On hybrid (Optimus / switchable) laptops, DXGI may see a discrete GPU even though the
    // active OpenGL context actually landed on the integrated GPU (or software fallback).
    // Always trust the actual active OpenGL renderer tier when known.
    if( glTier != LIXTEEN_GPU_TIER::UNKNOWN )
    {
        g_gpuInfo.tier = glTier;
        if( !aRenderer.empty() )
            g_gpuInfo.adapterName = aRenderer;
    }
}


void LixteenSetGraphicsPerfMode( LIXTEEN_GRAPHICS_PERF_MODE aMode )
{
    g_graphicsPerfMode.store( static_cast<int>( aMode ), std::memory_order_relaxed );
}


LIXTEEN_GRAPHICS_PERF_MODE LixteenGetGraphicsPerfMode()
{
    const int raw = g_graphicsPerfMode.load( std::memory_order_relaxed );
    if( raw < static_cast<int>( LIXTEEN_GRAPHICS_PERF_MODE::AUTO )
        || raw > static_cast<int>( LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM ) )
    {
        return LIXTEEN_GRAPHICS_PERF_MODE::AUTO;
    }
    return static_cast<LIXTEEN_GRAPHICS_PERF_MODE>( raw );
}


void LixteenSetCustomGraphicsOverride( int aCanvasType, int aAa2dMode )
{
    const int cType = ( aCanvasType == 2 ) ? 2 : 1;
    const int aa2d  = ( aAa2dMode <= 0 ) ? 0 : ( aAa2dMode >= 2 ? 2 : 1 );
    g_customCanvasType.store( cType, std::memory_order_relaxed );
    g_customAa2dMode.store( aa2d, std::memory_order_relaxed );
}


void LixteenGetCustomGraphicsOverride( int& aOutCanvasType, int& aOutAa2dMode )
{
    aOutCanvasType = ( g_customCanvasType.load( std::memory_order_relaxed ) == 2 ) ? 2 : 1;
    const int raw  = g_customAa2dMode.load( std::memory_order_relaxed );
    aOutAa2dMode   = ( raw <= 0 ) ? 0 : ( raw >= 2 ? 2 : 1 );
}


LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE LixteenGetEffectiveGraphicsProfile()
{
    const LIXTEEN_GPU_HARDWARE_INFO  hw   = LixteenDetectGraphicsHardware();
    const LIXTEEN_GRAPHICS_PERF_MODE mode = LixteenGetGraphicsPerfMode();
    return LixteenResolveEffectiveGraphicsProfile( mode, hw.tier );
}
