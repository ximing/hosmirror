#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#include "macvideo.h"

// Keep input in Qt so that the same coordinates drive both rendering paths.
@interface HosVideoView : NSView
@end
@implementation HosVideoView
- (NSView *)hitTest:(NSPoint)point { return nil; }
- (CALayer *)makeBackingLayer { return [AVSampleBufferDisplayLayer layer]; }
- (BOOL)acceptsFirstResponder { return NO; }
@end

struct VideoSurface::Impl {
    HosVideoView *view = [HosVideoView new];
    AVSampleBufferDisplayLayer *layer;
    Impl() {
        view.wantsLayer = YES;
        view.hidden = YES;
        layer = (AVSampleBufferDisplayLayer *)view.layer;
        layer.videoGravity = AVLayerVideoGravityResizeAspect;
    }
    ~Impl() { [view removeFromSuperview]; }
};

VideoSurface::VideoSurface() : p(std::make_unique<Impl>()) {}
VideoSurface::~VideoSurface() = default;

void VideoSurface::place(QWindow *window, QRectF rect, bool shown) {
    if (!shown || !window || rect.isEmpty()) { p->view.hidden = YES; return; }
    auto parent = (__bridge NSView *)(void *)window->winId();
    if (parent != p->view.superview) {
        [p->view removeFromSuperview];
        [parent addSubview:p->view];
    }
    const double y = parent.isFlipped ? rect.y() : parent.bounds.size.height - rect.bottom();
    const auto bounds = NSMakeRect(rect.x(), y, rect.width(), rect.height());
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    p->view.frame = [parent backingAlignedRect:bounds options:NSAlignAllEdgesNearest];
    p->layer.contentsScale = window->devicePixelRatio();
    p->view.hidden = NO;
    [CATransaction commit];
}

bool VideoSurface::showFrame(const hos::SurfaceFrame &frame) {
    auto image = static_cast<CVPixelBufferRef>(frame.buffer.get());
    CMVideoFormatDescriptionRef format = nullptr;
    if (CMVideoFormatDescriptionCreateForImageBuffer(nullptr, image, &format)) return false;
    CMSampleBufferRef sample = nullptr;
    CMSampleTimingInfo timing{kCMTimeInvalid, CMClockGetTime(CMClockGetHostTimeClock()), kCMTimeInvalid};
    const auto error = CMSampleBufferCreateReadyWithImageBuffer(nullptr, image, format, &timing, &sample);
    CFRelease(format);
    if (error) return false;
    auto entries = CMSampleBufferGetSampleAttachmentsArray(sample, true);
    auto entry = (CFMutableDictionaryRef)CFArrayGetValueAtIndex(entries, 0);
    CFDictionarySetValue(entry, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
    if (@available(macOS 14.0, *)) {
        auto renderer = p->layer.sampleBufferRenderer;
        if (renderer.status == AVQueuedSampleBufferRenderingStatusFailed) [renderer flush];
        [renderer enqueueSampleBuffer:sample];
    } else {
        if (p->layer.status == AVQueuedSampleBufferRenderingStatusFailed) [p->layer flush];
        [p->layer enqueueSampleBuffer:sample];
    }
    CFRelease(sample);
    return true;
}

QImage VideoSurface::snapshot(const hos::SurfaceFrame &frame) {
    auto pixelBuffer = static_cast<CVPixelBufferRef>(frame.buffer.get());
    CIImage *input = [CIImage imageWithCVPixelBuffer:pixelBuffer];
    CGImageRef cg = [[CIContext contextWithOptions:nil] createCGImage:input fromRect:input.extent];
    if (!cg) return {};
    QImage result(frame.size, QImage::Format_RGB32);
    auto rgb = CGColorSpaceCreateDeviceRGB();
    auto canvas = CGBitmapContextCreate(result.bits(), result.width(), result.height(), 8,
        result.bytesPerLine(), rgb, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(rgb);
    if (canvas) {
        CGContextDrawImage(canvas, CGRectMake(0, 0, result.width(), result.height()), cg);
        CGContextRelease(canvas);
    }
    CGImageRelease(cg);
    return canvas ? result : QImage();
}
