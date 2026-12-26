#if defined(__APPLE__)

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace lixteen::pcb::detail
{

namespace
{
struct MacMp4WriterCtx
{
    AVAssetWriter*                       writer    = nil;
    AVAssetWriterInput*                  input     = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor  = nil;
    int                                  width     = 0;
    int                                  height    = 0;
    int                                  fps       = 30;
    int64_t                              frameIdx  = 0;
    bool                                 finalized = false;
};

void ReleaseMacWriterCtx(MacMp4WriterCtx* aCtx)
{
    if (!aCtx)
    {
        return;
    }
    @autoreleasepool
    {
        if (aCtx->adaptor)
        {
            [aCtx->adaptor release];
            aCtx->adaptor = nil;
        }
        if (aCtx->input)
        {
            [aCtx->input release];
            aCtx->input = nil;
        }
        if (aCtx->writer)
        {
            [aCtx->writer release];
            aCtx->writer = nil;
        }
    }
    delete aCtx;
}
}  // namespace

void* MacMp4WriterOpen(const std::string& aPath,
                       int                aWidth,
                       int                aHeight,
                       int                aFps,
                       std::string*       aOutError)
{
    @autoreleasepool
    {
        NSString* nsPath = [NSString stringWithUTF8String:aPath.c_str()];
        if (!nsPath || [nsPath length] == 0)
        {
            if (aOutError) *aOutError = "无效的 MP4 输出路径。";
            return nullptr;
        }

        // AVAssetWriter fails if the destination file already exists.
        NSFileManager* fm = [NSFileManager defaultManager];
        if ([fm fileExistsAtPath:nsPath])
        {
            [fm removeItemAtPath:nsPath error:nil];
        }

        NSURL*   url = [NSURL fileURLWithPath:nsPath];
        NSError* err = nil;
        AVAssetWriter* writer = [[AVAssetWriter alloc] initWithURL:url
                                                          fileType:AVFileTypeMPEG4
                                                             error:&err];
        if (!writer || err)
        {
            if (aOutError)
            {
                const char* msg = err ? [[err localizedDescription] UTF8String] : nullptr;
                *aOutError = msg ? ("创建 AVAssetWriter 失败：" + std::string(msg))
                                 : "创建 macOS MP4 H.264 写入器失败（可改选 AVI 无损格式）。";
            }
            if (writer) [writer release];
            return nullptr;
        }

        NSDictionary* compressionProps = @{
            AVVideoAverageBitRateKey : @(8000000),
            AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel,
        };
        NSDictionary* videoSettings = @{
            AVVideoCodecKey : AVVideoCodecTypeH264,
            AVVideoWidthKey : @(aWidth),
            AVVideoHeightKey : @(aHeight),
            AVVideoCompressionPropertiesKey : compressionProps,
        };

        AVAssetWriterInput* input = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo
                                                                   outputSettings:videoSettings];
        if (!input)
        {
            if (aOutError) *aOutError = "配置 H.264 AVAssetWriterInput 失败。";
            [writer release];
            return nullptr;
        }
        input.expectsMediaDataInRealTime = NO;

        NSDictionary* pbAttrs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (NSString*)kCVPixelBufferWidthKey : @(aWidth),
            (NSString*)kCVPixelBufferHeightKey : @(aHeight),
            (NSString*)kCVPixelBufferCGImageCompatibilityKey : @YES,
            (NSString*)kCVPixelBufferCGBitmapContextCompatibilityKey : @YES,
        };
        AVAssetWriterInputPixelBufferAdaptor* adaptor =
            [[AVAssetWriterInputPixelBufferAdaptor alloc] initWithAssetWriterInput:input
                                                       sourcePixelBufferAttributes:pbAttrs];
        if (!adaptor || ![writer canAddInput:input])
        {
            if (aOutError) *aOutError = "添加 H.264 视频轨道至 AVAssetWriter 失败。";
            if (adaptor) [adaptor release];
            [input release];
            [writer release];
            return nullptr;
        }
        [writer addInput:input];

        if (![writer startWriting])
        {
            if (aOutError)
            {
                NSError*    werr = [writer error];
                const char* msg  = werr ? [[werr localizedDescription] UTF8String] : nullptr;
                *aOutError = msg ? ("启动 AVAssetWriter 失败：" + std::string(msg))
                                 : "启动 macOS MP4 视频写入失败。";
            }
            [adaptor release];
            [input release];
            [writer release];
            return nullptr;
        }

        [writer startSessionAtSourceTime:kCMTimeZero];

        auto* ctx    = new MacMp4WriterCtx();
        ctx->writer  = writer;
        ctx->input   = input;
        ctx->adaptor = adaptor;
        ctx->width   = aWidth;
        ctx->height  = aHeight;
        ctx->fps     = std::clamp(aFps, 5, 60);
        return ctx;
    }
}

bool MacMp4WriterWriteRgb24(void*          aCtxVoid,
                            const uint8_t* aRgbTopDown,
                            int            aSrcWidth,
                            int            aSrcHeight,
                            std::string*   aOutError)
{
    auto* ctx = static_cast<MacMp4WriterCtx*>(aCtxVoid);
    if (!ctx || !ctx->writer || !ctx->input || !ctx->adaptor || !aRgbTopDown ||
        aSrcWidth <= 0 || aSrcHeight <= 0)
    {
        if (aOutError) *aOutError = "macOS MP4 写入器未就绪或帧缓冲为空。";
        return false;
    }

    @autoreleasepool
    {
        // Back-pressure wait when encoder queue is temporarily full (up to 5s)
        int spins = 0;
        while (![ctx->input isReadyForMoreMediaData] && spins < 500)
        {
            if ([ctx->writer status] == AVAssetWriterStatusFailed ||
                [ctx->writer status] == AVAssetWriterStatusCancelled)
            {
                break;
            }
            [NSThread sleepForTimeInterval:0.01];
            ++spins;
        }
        if (![ctx->input isReadyForMoreMediaData])
        {
            if (aOutError) *aOutError = "macOS H.264 编码器输入队列超时。";
            return false;
        }

        CVPixelBufferRef pxBuf = nullptr;
        CVReturn         cvRet = kCVReturnError;
        CVPixelBufferPoolRef pool = [ctx->adaptor pixelBufferPool];
        if (pool)
        {
            cvRet = CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pxBuf);
        }
        else
        {
            cvRet = CVPixelBufferCreate(kCFAllocatorDefault,
                                        static_cast<size_t>(ctx->width),
                                        static_cast<size_t>(ctx->height),
                                        kCVPixelFormatType_32BGRA,
                                        nullptr,
                                        &pxBuf);
        }
        if (cvRet != kCVReturnSuccess || !pxBuf)
        {
            if (aOutError) *aOutError = "分配 CVPixelBuffer 视频帧内存失败。";
            return false;
        }

        CVPixelBufferLockBaseAddress(pxBuf, 0);
        auto*        dstBase   = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(pxBuf));
        const size_t dstStride = CVPixelBufferGetBytesPerRow(pxBuf);
        const int    dstW      = ctx->width;
        const int    dstH      = ctx->height;
        if (dstBase)
        {
            // CoreVideo BGRA32 is top-down (row 0 = top)
            for (int y = 0; y < dstH; ++y)
            {
                const int      srcY   = std::clamp((y * aSrcHeight) / dstH, 0, aSrcHeight - 1);
                uint8_t*       dstRow = dstBase + static_cast<size_t>(y) * dstStride;
                const uint8_t* srcRow =
                    aRgbTopDown + static_cast<size_t>(srcY) * static_cast<size_t>(aSrcWidth) * 3;
                for (int x = 0; x < dstW; ++x)
                {
                    const int      srcX = std::clamp((x * aSrcWidth) / dstW, 0, aSrcWidth - 1);
                    const uint8_t* sp   = srcRow + static_cast<size_t>(srcX) * 3;
                    dstRow[x * 4 + 0]   = sp[2];  // B
                    dstRow[x * 4 + 1]   = sp[1];  // G
                    dstRow[x * 4 + 2]   = sp[0];  // R
                    dstRow[x * 4 + 3]   = 0xFF;   // A
                }
            }
        }
        CVPixelBufferUnlockBaseAddress(pxBuf, 0);

        const CMTime pts = CMTimeMake(ctx->frameIdx, ctx->fps);
        const BOOL   ok  = [ctx->adaptor appendPixelBuffer:pxBuf withPresentationTime:pts];
        CVPixelBufferRelease(pxBuf);

        if (!ok)
        {
            if (aOutError)
            {
                NSError*    werr = [ctx->writer error];
                const char* msg  = werr ? [[werr localizedDescription] UTF8String] : nullptr;
                *aOutError = msg ? ("H.264 写入帧失败：" + std::string(msg))
                                 : "H.264 写入帧失败。";
            }
            return false;
        }
        ++ctx->frameIdx;
        return true;
    }
}

bool MacMp4WriterFinalize(void* aCtxVoid, std::string* aOutError)
{
    auto* ctx = static_cast<MacMp4WriterCtx*>(aCtxVoid);
    if (!ctx || ctx->finalized)
    {
        return true;
    }
    ctx->finalized = true;

    @autoreleasepool
    {
        if (ctx->input)
        {
            [ctx->input markAsFinished];
        }
        if (ctx->writer && [ctx->writer status] == AVAssetWriterStatusWriting)
        {
            dispatch_semaphore_t sem = dispatch_semaphore_create(0);
#if !__has_feature(objc_arc)
            dispatch_retain(sem);
#endif
            [ctx->writer finishWritingWithCompletionHandler:^{
                dispatch_semaphore_signal(sem);
#if !__has_feature(objc_arc)
                dispatch_release(sem);
#endif
            }];
            const dispatch_time_t timeout =
                dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(30) * NSEC_PER_SEC);
            (void)dispatch_semaphore_wait(sem, timeout);
#if !__has_feature(objc_arc)
            dispatch_release(sem);
#endif
        }
        const bool ok = (ctx->writer && [ctx->writer status] == AVAssetWriterStatusCompleted);
        if (!ok && aOutError)
        {
            NSError*    werr = ctx->writer ? [ctx->writer error] : nil;
            const char* msg  = werr ? [[werr localizedDescription] UTF8String] : nullptr;
            *aOutError = msg ? ("封装 MP4 视频文件失败：" + std::string(msg))
                             : "封装 macOS MP4 视频文件失败。";
        }
        return ok;
    }
}

void MacMp4WriterDestroy(void* aCtxVoid)
{
    auto* ctx = static_cast<MacMp4WriterCtx*>(aCtxVoid);
    if (!ctx)
    {
        return;
    }
    if (!ctx->finalized && ctx->writer && [ctx->writer status] == AVAssetWriterStatusWriting)
    {
        @autoreleasepool
        {
            [ctx->writer cancelWriting];
        }
    }
    ReleaseMacWriterCtx(ctx);
}

}  // namespace lixteen::pcb::detail

#endif  // __APPLE__
