#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_VIDEO_API
#elif defined(LIXTEEN_BUILD_KICAD_HOST)
#include <kicommon.h>
#define LIXTEEN_VIDEO_API KICOMMON_API
#else
#include <kicommon.h>
#define LIXTEEN_VIDEO_API KICOMMON_API
#endif

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace lixteen::pcb
{

enum class BendVideoFormat : int
{
    Mp4H264 = 0, // Windows Media Foundation H.264 MP4 (recommended)
    AviRaw  = 1  // Lossless uncompressed BGR24 AVI (zero-codec universal fallback)
};

class LIXTEEN_VIDEO_API BendVideoWriter
{
public:
    BendVideoWriter();
    ~BendVideoWriter();

    BendVideoWriter(const BendVideoWriter&) = delete;
    BendVideoWriter& operator=(const BendVideoWriter&) = delete;

    // Opens output file for encoding. Width and height are rounded down to even >= 16 for H.264 safety.
    bool Open(const std::filesystem::path& aOutputPath,
              int                          aWidth,
              int                          aHeight,
              int                          aFps,
              BendVideoFormat              aFormat,
              std::string*                 aOutError = nullptr);

    // Appends one top-down RGB24 frame (size >= aSrcWidth * aSrcHeight * 3).
    bool WriteFrameRgb24(const uint8_t* aRgbTopDown,
                         int            aSrcWidth,
                         int            aSrcHeight,
                         std::string*   aOutError = nullptr);

    bool Finalize(std::string* aOutError = nullptr);

    int  FrameCount() const noexcept;
    int  Width() const noexcept;
    int  Height() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace lixteen::pcb
