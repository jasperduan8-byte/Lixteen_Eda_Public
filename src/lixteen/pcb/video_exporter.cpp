#include "lixteen/pcb/video_exporter.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace lixteen::pcb
{

#if defined(__APPLE__)
namespace detail
{
void* MacMp4WriterOpen(const std::string& aPath,
                       int                aWidth,
                       int                aHeight,
                       int                aFps,
                       std::string*       aOutError);
bool  MacMp4WriterWriteRgb24(void*          aCtx,
                             const uint8_t* aRgbTopDown,
                             int            aSrcWidth,
                             int            aSrcHeight,
                             std::string*   aOutError);
bool  MacMp4WriterFinalize(void* aCtx, std::string* aOutError);
void  MacMp4WriterDestroy(void* aCtx);
}  // namespace detail
#endif

namespace
{

void writeLe16(std::ofstream& aOs, uint16_t aVal)
{
    const uint8_t b[2] = { static_cast<uint8_t>(aVal & 0xFF), static_cast<uint8_t>((aVal >> 8) & 0xFF) };
    aOs.write(reinterpret_cast<const char*>(b), 2);
}

void writeLe32(std::ofstream& aOs, uint32_t aVal)
{
    const uint8_t b[4] = {
        static_cast<uint8_t>(aVal & 0xFF),
        static_cast<uint8_t>((aVal >> 8) & 0xFF),
        static_cast<uint8_t>((aVal >> 16) & 0xFF),
        static_cast<uint8_t>((aVal >> 24) & 0xFF)
    };
    aOs.write(reinterpret_cast<const char*>(b), 4);
}

void writeFourCc(std::ofstream& aOs, const char aTag[4])
{
    aOs.write(aTag, 4);
}

} // namespace

struct BendVideoWriter::Impl
{
    BendVideoFormat format     = BendVideoFormat::Mp4H264;
    int             width      = 0;
    int             height     = 0;
    int             fps        = 30;
    int             frameCount = 0;
    bool            opened     = false;
    bool            finalized  = false;

    // AVI raw writer state
    std::ofstream        aviFile;
    std::streampos       riffSizePos       = 0;
    std::streampos       avihTotalFramesPos = 0;
    std::streampos       strhLengthPos     = 0;
    std::streampos       moviSizePos       = 0;
    std::streampos       moviDataStartPos  = 0;
    uint32_t             aviStrideBytes    = 0;
    uint32_t             aviFrameBytes     = 0;
    std::vector<uint8_t> aviFrameBuf;

#if defined(_WIN32)
    bool           comInited    = false;
    bool           mfStarted    = false;
    IMFSinkWriter* sinkWriter   = nullptr;
    DWORD          streamIndex  = 0;
    LONGLONG       frameDurHns  = 333333; // 100ns units
#elif defined(__APPLE__)
    void*          macCtx       = nullptr;
#endif

    void cleanupNative()
    {
#if defined(_WIN32)
        if (sinkWriter)
        {
            sinkWriter->Release();
            sinkWriter = nullptr;
        }
        if (mfStarted)
        {
            MFShutdown();
            mfStarted = false;
        }
        if (comInited)
        {
            CoUninitialize();
            comInited = false;
        }
#elif defined(__APPLE__)
        if (macCtx)
        {
            detail::MacMp4WriterDestroy(macCtx);
            macCtx = nullptr;
        }
#endif
    }

    ~Impl()
    {
        if (opened && !finalized)
        {
            if (aviFile.is_open())
                aviFile.close();
        }
        cleanupNative();
    }
};

BendVideoWriter::BendVideoWriter()
    : m_impl(std::make_unique<Impl>())
{
}

BendVideoWriter::~BendVideoWriter() = default;

int BendVideoWriter::FrameCount() const noexcept { return m_impl ? m_impl->frameCount : 0; }
int BendVideoWriter::Width() const noexcept { return m_impl ? m_impl->width : 0; }
int BendVideoWriter::Height() const noexcept { return m_impl ? m_impl->height : 0; }

bool BendVideoWriter::Open(const std::filesystem::path& aOutputPath,
                           int                          aWidth,
                           int                          aHeight,
                           int                          aFps,
                           BendVideoFormat              aFormat,
                           std::string*                 aOutError)
{
    auto setErr = [&](const std::string& aMsg) -> bool
    {
        if (aOutError)
            *aOutError = aMsg;
        return false;
    };

    if (aWidth < 16 || aHeight < 16)
        return setErr("视频分辨率过小（需至少 16x16）。");

    m_impl->width      = (aWidth & ~1);
    m_impl->height     = (aHeight & ~1);
    m_impl->fps        = std::clamp(aFps, 5, 60);
    m_impl->format     = aFormat;
    m_impl->frameCount = 0;
    m_impl->opened     = false;
    m_impl->finalized  = false;

    if (aFormat == BendVideoFormat::AviRaw)
    {
        m_impl->aviFile.open(aOutputPath, std::ios::binary | std::ios::trunc);
        if (!m_impl->aviFile.is_open())
            return setErr("无法创建输出 AVI 文件：" + aOutputPath.string());

        m_impl->aviStrideBytes = static_cast<uint32_t>((m_impl->width * 3 + 3) & ~3);
        m_impl->aviFrameBytes  = m_impl->aviStrideBytes * static_cast<uint32_t>(m_impl->height);
        m_impl->aviFrameBuf.assign(m_impl->aviFrameBytes, 0);

        auto& os = m_impl->aviFile;
        writeFourCc(os, "RIFF");
        m_impl->riffSizePos = os.tellp();
        writeLe32(os, 0);
        writeFourCc(os, "AVI ");

        // LIST hdrl
        writeFourCc(os, "LIST");
        const std::streampos hdrlSizePos = os.tellp();
        writeLe32(os, 0);
        const std::streampos hdrlStart = os.tellp();
        writeFourCc(os, "hdrl");

        // avih (56 bytes)
        writeFourCc(os, "avih");
        writeLe32(os, 56);
        writeLe32(os, static_cast<uint32_t>(1000000 / m_impl->fps)); // dwMicroSecPerFrame
        writeLe32(os, m_impl->aviFrameBytes * static_cast<uint32_t>(m_impl->fps));
        writeLe32(os, 0);
        writeLe32(os, 0x10); // AVIF_HASINDEX (0x00 safe without idx1 -> use 0)
        m_impl->avihTotalFramesPos = os.tellp();
        writeLe32(os, 0); // dwTotalFrames (patched on Finalize)
        writeLe32(os, 0);
        writeLe32(os, 1); // dwStreams
        writeLe32(os, m_impl->aviFrameBytes);
        writeLe32(os, static_cast<uint32_t>(m_impl->width));
        writeLe32(os, static_cast<uint32_t>(m_impl->height));
        writeLe32(os, 0); writeLe32(os, 0); writeLe32(os, 0); writeLe32(os, 0);

        // LIST strl
        writeFourCc(os, "LIST");
        const std::streampos strlSizePos = os.tellp();
        writeLe32(os, 0);
        const std::streampos strlStart = os.tellp();
        writeFourCc(os, "strl");

        // strh (56 bytes)
        writeFourCc(os, "strh");
        writeLe32(os, 56);
        writeFourCc(os, "vids");
        writeFourCc(os, "DIB ");
        writeLe32(os, 0);
        writeLe16(os, 0); writeLe16(os, 0);
        writeLe32(os, 0);
        writeLe32(os, 1);                             // dwScale
        writeLe32(os, static_cast<uint32_t>(m_impl->fps)); // dwRate
        writeLe32(os, 0);
        m_impl->strhLengthPos = os.tellp();
        writeLe32(os, 0); // dwLength (patched on Finalize)
        writeLe32(os, m_impl->aviFrameBytes);
        writeLe32(os, 0xFFFFFFFFu);
        writeLe32(os, 0);
        writeLe16(os, 0); writeLe16(os, 0);
        writeLe16(os, static_cast<uint16_t>(m_impl->width));
        writeLe16(os, static_cast<uint16_t>(m_impl->height));

        // strf (BITMAPINFOHEADER 40 bytes)
        writeFourCc(os, "strf");
        writeLe32(os, 40);
        writeLe32(os, 40);
        writeLe32(os, static_cast<uint32_t>(m_impl->width));
        writeLe32(os, static_cast<uint32_t>(m_impl->height)); // positive = bottom-up BGR24 DIB
        writeLe16(os, 1);
        writeLe16(os, 24);
        writeLe32(os, 0); // BI_RGB
        writeLe32(os, m_impl->aviFrameBytes);
        writeLe32(os, 0); writeLe32(os, 0); writeLe32(os, 0); writeLe32(os, 0);

        const std::streampos strlEnd = os.tellp();
        os.seekp(strlSizePos);
        writeLe32(os, static_cast<uint32_t>(strlEnd - strlStart));
        os.seekp(strlEnd);

        const std::streampos hdrlEnd = os.tellp();
        os.seekp(hdrlSizePos);
        writeLe32(os, static_cast<uint32_t>(hdrlEnd - hdrlStart));
        os.seekp(hdrlEnd);

        // LIST movi
        writeFourCc(os, "LIST");
        m_impl->moviSizePos = os.tellp();
        writeLe32(os, 0);
        m_impl->moviDataStartPos = os.tellp();
        writeFourCc(os, "movi");

        m_impl->opened = os.good();
        return m_impl->opened ? true : setErr("写入 AVI 文件头失败。");
    }

#if defined(_WIN32)
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr))
        m_impl->comInited = true;
    else if (hr != RPC_E_CHANGED_MODE)
        return setErr("初始化 COM 失败，无法启动 MP4 编码器。");

    hr = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
    if (FAILED(hr))
    {
        m_impl->cleanupNative();
        return setErr("启动 Windows Media Foundation 失败。");
    }
    m_impl->mfStarted   = true;
    m_impl->frameDurHns = 10000000LL / static_cast<LONGLONG>(m_impl->fps);

    IMFAttributes* attrs = nullptr;
    MFCreateAttributes(&attrs, 2);
    if (attrs)
    {
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    }

    const std::wstring wPath = aOutputPath.wstring();
    hr = MFCreateSinkWriterFromURL(wPath.c_str(), nullptr, attrs, &m_impl->sinkWriter);
    if (attrs)
        attrs->Release();
    if (FAILED(hr) || !m_impl->sinkWriter)
    {
        m_impl->cleanupNative();
        return setErr("创建 MP4 H.264 写入器失败（可改选 AVI 无损格式导出）。");
    }

    // Configure Output H.264 stream
    IMFMediaType* outType = nullptr;
    hr = MFCreateMediaType(&outType);
    if (SUCCEEDED(hr))
    {
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, 8000000);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(outType, MF_MT_FRAME_SIZE,
                           static_cast<UINT32>(m_impl->width),
                           static_cast<UINT32>(m_impl->height));
        MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, static_cast<UINT32>(m_impl->fps), 1);
        MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_impl->sinkWriter->AddStream(outType, &m_impl->streamIndex);
        outType->Release();
    }
    if (FAILED(hr))
    {
        m_impl->cleanupNative();
        return setErr("配置 H.264 输出流失败。");
    }

    // Configure Input RGB32 (BGRA) stream
    IMFMediaType* inType = nullptr;
    hr = MFCreateMediaType(&inType);
    if (SUCCEEDED(hr))
    {
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inType, MF_MT_FRAME_SIZE,
                           static_cast<UINT32>(m_impl->width),
                           static_cast<UINT32>(m_impl->height));
        MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, static_cast<UINT32>(m_impl->fps), 1);
        MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = m_impl->sinkWriter->SetInputMediaType(m_impl->streamIndex, inType, nullptr);
        inType->Release();
    }
    if (FAILED(hr))
    {
        m_impl->cleanupNative();
        return setErr("配置 RGB32 编码输入格式失败。");
    }

    hr = m_impl->sinkWriter->BeginWriting();
    if (FAILED(hr))
    {
        m_impl->cleanupNative();
        return setErr("启动 MP4 视频写入失败。");
    }

    m_impl->opened = true;
    return true;
#elif defined(__APPLE__)
    m_impl->macCtx = detail::MacMp4WriterOpen(
        aOutputPath.string(), m_impl->width, m_impl->height, m_impl->fps, aOutError);
    if (!m_impl->macCtx)
    {
        return false;
    }
    m_impl->opened = true;
    return true;
#else
    return setErr("当前平台不支持原生 MP4 编码，请改选 AVI 无损格式导出。");
#endif
}

bool BendVideoWriter::WriteFrameRgb24(const uint8_t* aRgbTopDown,
                                      int            aSrcWidth,
                                      int            aSrcHeight,
                                      std::string*   aOutError)
{
    auto setErr = [&](const std::string& aMsg) -> bool
    {
        if (aOutError)
            *aOutError = aMsg;
        return false;
    };

    if (!m_impl->opened || m_impl->finalized || !aRgbTopDown)
        return setErr("视频写入器未就绪或帧缓冲为空。");

    const int dstW = m_impl->width;
    const int dstH = m_impl->height;

    if (m_impl->format == BendVideoFormat::AviRaw)
    {
        // Bottom-up BGR24 DIB with 4-byte row padding
        std::fill(m_impl->aviFrameBuf.begin(), m_impl->aviFrameBuf.end(), 0);
        for (int y = 0; y < dstH; ++y)
        {
            const int      srcY = std::clamp((y * aSrcHeight) / dstH, 0, aSrcHeight - 1);
            const int      dibY = (dstH - 1) - y;
            uint8_t*       dst  = m_impl->aviFrameBuf.data() + static_cast<size_t>(dibY) * m_impl->aviStrideBytes;
            const uint8_t* srcRow = aRgbTopDown + static_cast<size_t>(srcY) * static_cast<size_t>(aSrcWidth) * 3;
            for (int x = 0; x < dstW; ++x)
            {
                const int srcX = std::clamp((x * aSrcWidth) / dstW, 0, aSrcWidth - 1);
                const uint8_t* sp = srcRow + static_cast<size_t>(srcX) * 3;
                dst[x * 3 + 0]    = sp[2]; // B
                dst[x * 3 + 1]    = sp[1]; // G
                dst[x * 3 + 2]    = sp[0]; // R
            }
        }

        writeFourCc(m_impl->aviFile, "00db");
        writeLe32(m_impl->aviFile, m_impl->aviFrameBytes);
        m_impl->aviFile.write(reinterpret_cast<const char*>(m_impl->aviFrameBuf.data()), m_impl->aviFrameBytes);
        if (m_impl->aviFrameBytes & 1u)
        {
            const char pad = 0;
            m_impl->aviFile.write(&pad, 1);
        }
        ++m_impl->frameCount;
        return m_impl->aviFile.good() ? true : setErr("写入 AVI 视频帧失败。");
    }

#if defined(_WIN32)
    const DWORD     cbStride = static_cast<DWORD>(dstW) * 4;
    const DWORD     cbBuffer = cbStride * static_cast<DWORD>(dstH);
    IMFMediaBuffer* pBuffer  = nullptr;
    HRESULT         hr       = MFCreateMemoryBuffer(cbBuffer, &pBuffer);
    if (FAILED(hr) || !pBuffer)
        return setErr("分配视频帧缓冲失败。");

    BYTE* pData = nullptr;
    hr          = pBuffer->Lock(&pData, nullptr, nullptr);
    if (SUCCEEDED(hr) && pData)
    {
        // Media Foundation RGB32 expects bottom-up BGRA32 when stride > 0
        for (int y = 0; y < dstH; ++y)
        {
            const int      srcY   = std::clamp((y * aSrcHeight) / dstH, 0, aSrcHeight - 1);
            const int      dibY   = (dstH - 1) - y;
            BYTE*          dst    = pData + static_cast<size_t>(dibY) * cbStride;
            const uint8_t* srcRow = aRgbTopDown + static_cast<size_t>(srcY) * static_cast<size_t>(aSrcWidth) * 3;
            for (int x = 0; x < dstW; ++x)
            {
                const int      srcX = std::clamp((x * aSrcWidth) / dstW, 0, aSrcWidth - 1);
                const uint8_t* sp   = srcRow + static_cast<size_t>(srcX) * 3;
                dst[x * 4 + 0]      = sp[2]; // B
                dst[x * 4 + 1]      = sp[1]; // G
                dst[x * 4 + 2]      = sp[0]; // R
                dst[x * 4 + 3]      = 0xFF;  // A
            }
        }
        pBuffer->Unlock();
        pBuffer->SetCurrentLength(cbBuffer);
    }
    else
    {
        pBuffer->Release();
        return setErr("锁定视频帧内存失败。");
    }

    IMFSample* pSample = nullptr;
    hr                 = MFCreateSample(&pSample);
    if (SUCCEEDED(hr) && pSample)
    {
        pSample->AddBuffer(pBuffer);
        pSample->SetSampleTime(static_cast<LONGLONG>(m_impl->frameCount) * m_impl->frameDurHns);
        pSample->SetSampleDuration(m_impl->frameDurHns);
        hr = m_impl->sinkWriter->WriteSample(m_impl->streamIndex, pSample);
        pSample->Release();
    }
    pBuffer->Release();

    if (FAILED(hr))
        return setErr("H.264 写入帧失败。");

    ++m_impl->frameCount;
    return true;
#elif defined(__APPLE__)
    if (!detail::MacMp4WriterWriteRgb24(m_impl->macCtx, aRgbTopDown, aSrcWidth, aSrcHeight, aOutError))
    {
        return false;
    }
    ++m_impl->frameCount;
    return true;
#else
    return setErr("不支持当前平台编码。");
#endif
}

bool BendVideoWriter::Finalize(std::string* aOutError)
{
    if (!m_impl->opened || m_impl->finalized)
        return true;

    m_impl->finalized = true;

    if (m_impl->format == BendVideoFormat::AviRaw)
    {
        auto& os = m_impl->aviFile;
        const std::streampos endPos = os.tellp();

        os.seekp(m_impl->moviSizePos);
        writeLe32(os, static_cast<uint32_t>(endPos - m_impl->moviDataStartPos));

        os.seekp(m_impl->avihTotalFramesPos);
        writeLe32(os, static_cast<uint32_t>(m_impl->frameCount));

        os.seekp(m_impl->strhLengthPos);
        writeLe32(os, static_cast<uint32_t>(m_impl->frameCount));

        os.seekp(m_impl->riffSizePos);
        writeLe32(os, static_cast<uint32_t>(endPos - std::streampos(8)));

        os.flush();
        const bool ok = os.good();
        os.close();
        if (!ok && aOutError)
            *aOutError = "关闭并回写 AVI 文件头失败。";
        return ok;
    }

#if defined(_WIN32)
    HRESULT hr = S_OK;
    if (m_impl->sinkWriter)
        hr = m_impl->sinkWriter->Finalize();
    m_impl->cleanupNative();
    if (FAILED(hr))
    {
        if (aOutError)
            *aOutError = "封装 MP4 视频文件失败。";
        return false;
    }
    return true;
#elif defined(__APPLE__)
    const bool ok = detail::MacMp4WriterFinalize(m_impl->macCtx, aOutError);
    m_impl->cleanupNative();
    return ok;
#else
    return true;
#endif
}

} // namespace lixteen::pcb
