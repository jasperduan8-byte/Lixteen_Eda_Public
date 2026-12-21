#pragma once

#include <kicommon.h>

#include <cstdint>
#include <string>

// Adaptive graphics performance tier & GPU capability detection (iGPU / dGPU / software).
enum class LIXTEEN_GPU_TIER : int
{
    UNKNOWN    = 0,
    DISCRETE   = 1,
    INTEGRATED = 2,
    SOFTWARE   = 3
};

enum class LIXTEEN_GRAPHICS_PERF_MODE : int
{
    AUTO         = 0,  // Auto-detect discrete / integrated / software GPU
    SMOOTH       = 1,  // Low VRAM & max smoothness (1x FBO, AA_NONE, 3D AA_NONE)
    HIGH_QUALITY = 2,  // Full discrete-GPU fidelity (4x SSAA 2D, 8x MSAA 3D)
    SOFTWARE     = 3,  // Compatible Cairo software rendering (no OpenGL requirement)
    CUSTOM       = 4   // Explicit user-selected renderer & AA from Settings Center
};

struct KICOMMON_API LIXTEEN_GPU_HARDWARE_INFO
{
    LIXTEEN_GPU_TIER tier                 = LIXTEEN_GPU_TIER::UNKNOWN;
    std::string      adapterName;
    std::string      glVendor;
    std::string      glRenderer;
    std::uint64_t    maxDedicatedVramMB   = 0;
    bool             detectedFromOpenGL   = false;
    bool             hasHardwareDiscrete  = false;
};

struct KICOMMON_API LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE
{
    LIXTEEN_GRAPHICS_PERF_MODE requestedMode      = LIXTEEN_GRAPHICS_PERF_MODE::AUTO;
    LIXTEEN_GPU_TIER           detectedTier       = LIXTEEN_GPU_TIER::UNKNOWN;
    int                        canvasType         = 1;     // 1=GAL_TYPE_OPENGL, 2=GAL_TYPE_CAIRO
    int                        aa2dMode           = 1;     // 0=AA_NONE, 1=AA_FAST, 2=AA_HIGHQUALITY
    int                        aa3dMode           = 1;     // 0=AA_NONE, 1=AA_2X, 2=AA_4X, 3=AA_8X
    bool                       disable3dAaOnMove  = true;
    std::string                summaryZh;
};

KICOMMON_API LIXTEEN_GRAPHICS_PERF_MODE LixteenGraphicsPerfModeFromKey( const std::string& aKey );
KICOMMON_API std::string                LixteenGraphicsPerfModeKey( LIXTEEN_GRAPHICS_PERF_MODE aMode );
KICOMMON_API std::string                LixteenGraphicsPerfModeDisplayName( LIXTEEN_GRAPHICS_PERF_MODE aMode );
KICOMMON_API std::string                LixteenGpuTierDisplayName( LIXTEEN_GPU_TIER aTier );
KICOMMON_API std::string                LixteenGpuTierBadgeLabel( const LIXTEEN_GPU_HARDWARE_INFO& aInfo );

KICOMMON_API LIXTEEN_GPU_TIER LixteenClassifyGpuAdapter( const std::string& aAdapterOrRenderer,
                                                         const std::string& aVendor,
                                                         std::uint64_t      aDedicatedVramMB,
                                                         bool               aIsSoftwareFlag );

KICOMMON_API LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE LixteenResolveEffectiveGraphicsProfile(
        LIXTEEN_GRAPHICS_PERF_MODE aMode, LIXTEEN_GPU_TIER aDetectedTier );

KICOMMON_API LIXTEEN_GPU_HARDWARE_INFO          LixteenDetectGraphicsHardware();
KICOMMON_API void                               LixteenReportOpenGLRenderer( const std::string& aVendor,
                                                                             const std::string& aRenderer );
KICOMMON_API void                               LixteenSetGraphicsPerfMode( LIXTEEN_GRAPHICS_PERF_MODE aMode );
KICOMMON_API LIXTEEN_GRAPHICS_PERF_MODE         LixteenGetGraphicsPerfMode();
KICOMMON_API void                               LixteenSetCustomGraphicsOverride( int aCanvasType, int aAa2dMode );
KICOMMON_API void                               LixteenGetCustomGraphicsOverride( int& aOutCanvasType, int& aOutAa2dMode );
KICOMMON_API LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE LixteenGetEffectiveGraphicsProfile();
