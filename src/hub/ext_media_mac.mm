/* macOS window grab for extmedia (ScreenCaptureKit). One synchronous frame of one process's biggest on-screen window as BGRA.
 * Needs the Screen Recording permission: the preflight below never prompts; the prompt only comes from request_screen_capture_access(),
 * which the Screenshot button calls (a deliberate click), never a test. SCScreenshotManager is macOS 14+; older systems get an error. */
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "ext_media_mac.h"

#include <cmath>
#include <cstring>

namespace extmedia {

bool screen_capture_allowed() { return CGPreflightScreenCaptureAccess(); }
void request_screen_capture_access() { CGRequestScreenCaptureAccess(); }

bool mac_grab_window(unsigned long pid, std::vector<uint8_t>* bgra, int* w, int* h, std::string* err) {
    @autoreleasepool {
        auto fail = [&](const char* m) { if (err) *err = m; return false; };
        if (!CGPreflightScreenCaptureAccess()) return fail("Screen Recording permission is needed (System Settings > Privacy & Security > Screen & System Audio Recording).");
        if (@available(macOS 14.0, *)) {
            __block SCShareableContent* content = nil;
            __block NSError* cerr = nil;
            dispatch_semaphore_t sem = dispatch_semaphore_create(0);
            [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES
                completionHandler:^(SCShareableContent* c, NSError* e) { content = c; cerr = e; dispatch_semaphore_signal(sem); }];
            if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0) return fail("window list timed out");
            if (!content) return fail("could not list windows");
            SCWindow* best = nil;
            double best_area = 0;
            for (SCWindow* win in content.windows) {
                if (win.owningApplication.processID != (pid_t)pid || win.windowLayer != 0 || !win.onScreen) continue;
                double a = win.frame.size.width * win.frame.size.height;
                if (a > best_area) { best_area = a; best = win; }
            }
            if (!best || best_area < 16) return fail("The game window is gone.");
            SCContentFilter* filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:best];
            double scale = filter.pointPixelScale > 0 ? filter.pointPixelScale : 1.0;
            SCStreamConfiguration* cfg = [[SCStreamConfiguration alloc] init];
            cfg.width = (size_t)std::lround(filter.contentRect.size.width * scale);
            cfg.height = (size_t)std::lround(filter.contentRect.size.height * scale);
            cfg.showsCursor = NO;
            cfg.pixelFormat = kCVPixelFormatType_32BGRA;
            if (cfg.width == 0 || cfg.height == 0) return fail("the window has no size");
            __block CGImageRef img = nullptr;
            __block NSError* serr = nil;
            dispatch_semaphore_t sem2 = dispatch_semaphore_create(0);
            [SCScreenshotManager captureImageWithFilter:filter configuration:cfg
                completionHandler:^(CGImageRef i, NSError* e) { if (i) img = CGImageRetain(i); serr = e; dispatch_semaphore_signal(sem2); }];
            if (dispatch_semaphore_wait(sem2, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0) return fail("the game window produced no frame");
            if (!img) return fail("the game window produced no frame");
            int iw = (int)CGImageGetWidth(img), ih = (int)CGImageGetHeight(img);
            bgra->assign((size_t)iw * ih * 4, 0);
            CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
            CGContextRef cx = CGBitmapContextCreate(bgra->data(), iw, ih, 8, (size_t)iw * 4, cs, kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst);
            CGColorSpaceRelease(cs);
            bool ok = cx != nullptr;
            if (ok) { CGContextDrawImage(cx, CGRectMake(0, 0, iw, ih), img); CGContextRelease(cx); }
            CGImageRelease(img);
            if (!ok) return fail("cannot read the frame");
            *w = iw; *h = ih;
            return true;
        }
        return fail("Screenshots of other apps need macOS 14 or newer.");
    }
}

}  // namespace extmedia
