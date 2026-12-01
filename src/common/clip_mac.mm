/* macOS instant-replay MP4 encode / verify (AVFoundation; VideoToolbox does the H.264 in hardware). The Windows build uses
 * Media Foundation in clip.cpp. Same shape as the Windows writer: H.264 in an MP4, no audio track, frame rate = round(snap.fps),
 * one sample per ring frame at i/fps, bitrate = clamp(w*h*20, 0.6, 6 Mbit/s). The ring frames are already NV12 video range, so they
 * go straight into NV12 CVPixelBuffers (no colour conversion on our side). Needs no window and no permission. */
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include "clip_mac.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace clip {

bool mac_encode_mp4(const Snapshot& snap, const std::string& part_path, std::string* err) {
    @autoreleasepool {
        auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:part_path.c_str()]];
        NSError* ne = nil;
        AVAssetWriter* w = [AVAssetWriter assetWriterWithURL:url fileType:AVFileTypeMPEG4 error:&ne];
        if (!w) return fail(std::string("AVAssetWriter: ") + (ne ? ne.localizedDescription.UTF8String : "failed"));

        const int fps = (int)std::max(1.0, std::round(snap.fps));
        const long long bitrate = std::clamp<long long>((long long)snap.w * snap.h * 20, 600000, 6000000);
        NSDictionary* comp = @{
            AVVideoAverageBitRateKey : @(bitrate),
            AVVideoExpectedSourceFrameRateKey : @(fps),
            AVVideoMaxKeyFrameIntervalKey : @(fps * 2),
            AVVideoAllowFrameReorderingKey : @NO,
            AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel,
        };
        NSDictionary* settings = @{
            AVVideoCodecKey : AVVideoCodecTypeH264,
            AVVideoWidthKey : @(snap.w),
            AVVideoHeightKey : @(snap.h),
            AVVideoCompressionPropertiesKey : comp,
        };
        AVAssetWriterInput* in = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
        in.expectsMediaDataInRealTime = NO;
        NSDictionary* src = @{
            (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
            (id)kCVPixelBufferWidthKey : @(snap.w),
            (id)kCVPixelBufferHeightKey : @(snap.h),
        };
        AVAssetWriterInputPixelBufferAdaptor* ad = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:in sourcePixelBufferAttributes:src];
        if (![w canAddInput:in]) return fail("cannot add the video input");
        [w addInput:in];
        if (![w startWriting]) return fail(std::string("startWriting: ") + (w.error ? w.error.localizedDescription.UTF8String : "failed"));
        [w startSessionAtSourceTime:kCMTimeZero];

        const size_t fb = (size_t)snap.w * snap.h * 3 / 2;
        int64_t n = 0;
        bool bad = false;
        std::string msg;
        for (auto& f : snap.frames) {
            if (!f || f->size() < fb) continue;
            while (!in.readyForMoreMediaData) {
                if (w.status == AVAssetWriterStatusFailed) { bad = true; break; }
                [NSThread sleepForTimeInterval:0.002];
            }
            if (bad) break;
            CVPixelBufferRef pb = nullptr;
            if (!ad.pixelBufferPool || CVPixelBufferPoolCreatePixelBuffer(nullptr, ad.pixelBufferPool, &pb) != kCVReturnSuccess || !pb) {
                msg = "no pixel buffer"; bad = true; break;
            }
            CVPixelBufferLockBaseAddress(pb, 0);
            const uint8_t* Y = f->data();
            const uint8_t* UV = Y + (size_t)snap.w * snap.h;
            uint8_t* dy = (uint8_t*)CVPixelBufferGetBaseAddressOfPlane(pb, 0);
            uint8_t* duv = (uint8_t*)CVPixelBufferGetBaseAddressOfPlane(pb, 1);
            size_t sy = CVPixelBufferGetBytesPerRowOfPlane(pb, 0), suv = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
            for (int y = 0; y < snap.h; y++) std::memcpy(dy + y * sy, Y + (size_t)y * snap.w, (size_t)snap.w);
            for (int y = 0; y < snap.h / 2; y++) std::memcpy(duv + y * suv, UV + (size_t)y * snap.w, (size_t)snap.w);
            CVPixelBufferUnlockBaseAddress(pb, 0);
            BOOL ok = [ad appendPixelBuffer:pb withPresentationTime:CMTimeMake(n, fps)];
            CVPixelBufferRelease(pb);
            if (!ok) { msg = std::string("append: ") + (w.error ? w.error.localizedDescription.UTF8String : "failed"); bad = true; break; }
            n++;
        }
        if (bad) {
            [in markAsFinished];
            [w cancelWriting];
            return fail(msg.empty() ? "encoder failed" : msg);
        }
        [in markAsFinished];
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        [w finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(sem); }];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        if (w.status != AVAssetWriterStatusCompleted)
            return fail(std::string("finish: ") + (w.error ? w.error.localizedDescription.UTF8String : "failed"));
        return true;
    }
}

bool mac_probe_mp4(const std::string& path, Info* out, std::string* err) {
    @autoreleasepool {
        auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
        Info info;
        std::error_code ec;
        info.bytes = std::filesystem::exists(path, ec) ? (uint64_t)std::filesystem::file_size(path, ec) : 0;
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
        NSArray<AVAssetTrack*>* tracks = [asset tracksWithMediaType:AVMediaTypeVideo];
        if (tracks.count == 0) return fail("no video track");
        AVAssetTrack* tr = tracks[0];
        CGSize sz = tr.naturalSize;
        info.w = (int)std::lround(sz.width); info.h = (int)std::lround(sz.height);
        NSError* ne = nil;
        AVAssetReader* rd = [AVAssetReader assetReaderWithAsset:asset error:&ne];
        if (!rd) return fail(std::string("AVAssetReader: ") + (ne ? ne.localizedDescription.UTF8String : "failed"));
        AVAssetReaderTrackOutput* o = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:tr
            outputSettings:@{ (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA) }];
        if (![rd canAddOutput:o]) return fail("cannot decode the video track");
        [rd addOutput:o];
        if (![rd startReading]) return fail(std::string("startReading: ") + (rd.error ? rd.error.localizedDescription.UTF8String : "failed"));
        double last_end = 0;
        for (;;) {
            @autoreleasepool {
                CMSampleBufferRef sb = [o copyNextSampleBuffer];
                if (!sb) break;
                CVImageBufferRef ib = CMSampleBufferGetImageBuffer(sb);
                if (ib) {
                    info.frames++;
                    double ts = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb));
                    CMTime d = CMSampleBufferGetDuration(sb);
                    last_end = ts + (CMTIME_IS_VALID(d) ? CMTimeGetSeconds(d) : 0);
                    CVPixelBufferLockBaseAddress(ib, kCVPixelBufferLock_ReadOnly);
                    const uint8_t* p = (const uint8_t*)CVPixelBufferGetBaseAddress(ib);
                    size_t bpr = CVPixelBufferGetBytesPerRow(ib), pw = CVPixelBufferGetWidth(ib), ph = CVPixelBufferGetHeight(ib);
                    double acc = 0; size_t cnt = 0;
                    for (size_t y = 0; y < ph; y++)
                        for (size_t x = 0; x < pw; x += 7) {
                            const uint8_t* px = p + y * bpr + x * 4;
                            acc += 0.114 * px[0] + 0.587 * px[1] + 0.299 * px[2]; cnt++;
                        }
                    info.mean_luma = cnt ? acc / cnt : 0;
                    CVPixelBufferUnlockBaseAddress(ib, kCVPixelBufferLock_ReadOnly);
                }
                CFRelease(sb);
            }
        }
        if (rd.status == AVAssetReaderStatusFailed)
            return fail(std::string("decode: ") + (rd.error ? rd.error.localizedDescription.UTF8String : "failed"));
        info.seconds = last_end;
        if (out) *out = info;
        if (info.frames == 0) return fail("no frames decoded");
        return true;
    }
}

}  // namespace clip
