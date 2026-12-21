// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWVitaMetalView.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "MetalFrameHost.h"
#include <cmath>

@implementation NWVitaMetalView {
    std::unique_ptr<nwvita::MetalFrameHost> _host;
    BOOL _background;
}
+ (Class)layerClass { return CAMetalLayer.class; }
- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) [self initializeMetal];
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)coder {
    self = [super initWithCoder:coder];
    if (self) [self initializeMetal];
    return self;
}
- (void)initializeMetal {
    self.opaque = YES;
    CAMetalLayer *layer = (CAMetalLayer *)self.layer;
    layer.device = MTLCreateSystemDefaultDevice();
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.maximumDrawableCount = 3;
    layer.allowsNextDrawableTimeout = YES;
    _host = std::make_unique<nwvita::MetalFrameHost>((__bridge void *)layer);
    _background = UIApplication.sharedApplication.applicationState == UIApplicationStateBackground;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(suspendSurface:) name:UIApplicationDidEnterBackgroundNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(resumeSurface:) name:UIApplicationWillEnterForegroundNotification object:nil];
}
- (void)dealloc { [NSNotificationCenter.defaultCenter removeObserver:self]; }
- (renderer::FrameHost *)frameHost { return _host.get(); }
- (nwvita::MetalFrameHost *)metalFrameHost { return _host.get(); }
- (void)suspendSurface:(NSNotification *)notification {
    _background = YES;
    _host->set_active(false);
}
- (void)resumeSurface:(NSNotification *)notification {
    _background = NO;
    [self setNeedsLayout];
}
- (void)didMoveToWindow {
    [super didMoveToWindow];
    if (!self.window && _host) _host->set_active(false);
    [self setNeedsLayout];
}
- (void)setHidden:(BOOL)hidden {
    [super setHidden:hidden];
    if (!_host) return;
    if (hidden) _host->set_active(false);
    else [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat scale = self.window.screen.scale ?: UIScreen.mainScreen.scale;
    self.contentScaleFactor = scale;
    self.layer.contentsScale = scale;
    const double width = std::round(self.bounds.size.width * scale);
    const double height = std::round(self.bounds.size.height * scale);
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX) {
        _host->set_drawable_size(0, 0);
        _host->set_active(false);
        return;
    }
    _host->set_drawable_size(int(width), int(height));
    _host->set_active(self.window && !self.hidden && !_background);
}
@end
