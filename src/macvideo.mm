#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#import <Metal/Metal.h>
#include "macvideo.h"

// Keep input in Qt so that the same coordinates drive both rendering paths.
@interface HosVideoView : NSView
@end
@implementation HosVideoView
- (NSView *)hitTest:(NSPoint)point { return nil; }
- (CALayer *)makeBackingLayer { return [AVSampleBufferDisplayLayer layer]; }
- (BOOL)acceptsFirstResponder { return NO; }
@end

// Resample only when the desktop has fewer physical pixels than the video.
// Keep a single in-flight GPU operation and replace any older waiting frame.
struct Scaler {
    CIContext *context = nil;
    CVPixelBufferPoolRef pool = nullptr;
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    QSize poolSize;
    ~Scaler() {
        if (pool) CVPixelBufferPoolRelease(pool);
        if (colors) CGColorSpaceRelease(colors);
    }

    hos::SurfaceFrame reduce(const hos::SurfaceFrame &frame, QSize output) {
        if (!context) {
            auto gpu = MTLCreateSystemDefaultDevice();
            if (!gpu || !colors) return frame;
            context = [CIContext contextWithMTLDevice:gpu options:@{
                kCIContextCacheIntermediates: @NO,
                kCIContextWorkingColorSpace: (__bridge id)colors
            }];
            if (!context) return frame;
        }
        if (!pool || poolSize != output) {
            if (pool) CVPixelBufferPoolRelease(pool);
            pool = nullptr;
            NSDictionary *properties = @{
                (id)kCVPixelBufferWidthKey: @(output.width()),
                (id)kCVPixelBufferHeightKey: @(output.height()),
                (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
                (id)kCVPixelBufferMetalCompatibilityKey: @YES,
                (id)kCVPixelBufferIOSurfacePropertiesKey: @{}
            };
            if (CVPixelBufferPoolCreate(nullptr, nullptr, (__bridge CFDictionaryRef)properties, &pool))
                return frame;
            poolSize = output;
        }
        auto src = static_cast<CVPixelBufferRef>(frame.buffer.get());
        CIImage *input = [CIImage imageWithCVPixelBuffer:src];
        const CGFloat sx = output.width() / input.extent.size.width;
        const CGFloat sy = output.height() / input.extent.size.height;
        CIImage *small = [input imageByApplyingFilter:@"CILanczosScaleTransform"
            withInputParameters:@{kCIInputScaleKey: @(sy), kCIInputAspectRatioKey: @(sx/sy)}];
        CIImage *result = [small imageByApplyingFilter:@"CISharpenLuminance"
            withInputParameters:@{kCIInputSharpnessKey: @0.38}];
        CVPixelBufferRef out = nullptr;
        if (!result || CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &out)) return frame;
        [context render:result toCVPixelBuffer:out
            bounds:CGRectMake(0, 0, output.width(), output.height()) colorSpace:colors];
        return {std::shared_ptr<void>(out, [](void *v) {
            CVPixelBufferRelease(static_cast<CVPixelBufferRef>(v));
        }), output};
    }
};

struct VideoSurface::Impl : std::enable_shared_from_this<VideoSurface::Impl> {
    QSize backing;
    std::shared_ptr<Scaler> scaler;
    hos::SurfaceFrame current;
    bool busy = false, waiting = false;

    bool enqueue(const hos::SurfaceFrame &frame);
    bool submit() {
        if (!current.buffer || view.hidden || backing.isEmpty()) return true;
        if (backing.width() >= current.size.width() || backing.height() >= current.size.height()) {
            waiting = false;
            return enqueue(current);
        }
        if (busy) { waiting = true; return true; }
        busy = true;
        waiting = false;
        if (!scaler) scaler = std::make_shared<Scaler>();
        auto worker = scaler;
        auto frame = current;
        auto size = backing;
        auto owner = weak_from_this();
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            @autoreleasepool {
                auto output = worker->reduce(frame, size);
                dispatch_async(dispatch_get_main_queue(), ^{
                    auto surface = owner.lock();
                    if (!surface) return;
                    surface->busy = false;
                    if (!surface->view.hidden && surface->backing == size &&
                        surface->current.size == frame.size) {
                        if (!surface->enqueue(output)) surface->enqueue(frame);
                    }
                    if (surface->waiting) surface->submit();
                });
            }
        });
        return true;
    }

    HosVideoView *view = [HosVideoView new];
    AVSampleBufferDisplayLayer *layer;
    Impl() {
        view.wantsLayer = YES;
        view.hidden = YES;
        layer = (AVSampleBufferDisplayLayer *)view.layer;
        layer.videoGravity = AVLayerVideoGravityResize;
    }
    ~Impl() { [view removeFromSuperview]; }
};

VideoSurface::VideoSurface() : p(std::make_shared<Impl>()) {}
VideoSurface::~VideoSurface() = default;

void VideoSurface::place(QWindow *window, QRectF rect, bool shown) {
    if (!shown || !window || rect.isEmpty()) {
        p->view.hidden = YES;
        p->backing = {};
        p->waiting = false;
        return;
    }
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
    const auto actual = [p->view convertRectToBacking:p->view.bounds];
    const QSize backing(qRound(actual.size.width), qRound(actual.size.height));
    p->view.hidden = NO;
    [CATransaction commit];
    if (p->backing != backing) {
        p->backing = backing;
        if (qEnvironmentVariableIsSet("HOSMIRROR_DIAGNOSTICS"))
            qInfo() << "Video backing pixels" << backing;
        p->submit();
    }
}

bool VideoSurface::showFrame(const hos::SurfaceFrame &frame) {
    p->current = frame;
    return p->submit();
}

bool VideoSurface::Impl::enqueue(const hos::SurfaceFrame &frame) {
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
        auto renderer = layer.sampleBufferRenderer;
        if (renderer.status == AVQueuedSampleBufferRenderingStatusFailed) [renderer flush];
        [renderer enqueueSampleBuffer:sample];
    } else {
        if (layer.status == AVQueuedSampleBufferRenderingStatusFailed) [layer flush];
        [layer enqueueSampleBuffer:sample];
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
        result.bytesPerLine(), rgb, CGBitmapInfo(kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(rgb);
    if (canvas) {
        CGContextDrawImage(canvas, CGRectMake(0, 0, result.width(), result.height()), cg);
        CGContextRelease(canvas);
    }
    CGImageRelease(cg);
    return canvas ? result : QImage();
}
