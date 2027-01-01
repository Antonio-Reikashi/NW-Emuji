// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#ifdef __cplusplus
namespace renderer { class FrameHost; }
namespace nwvita { class MetalFrameHost; }
#endif

@interface NWVitaMetalView : UIView
#ifdef __cplusplus
- (renderer::FrameHost *)frameHost;
- (nwvita::MetalFrameHost *)metalFrameHost;
#endif
@end
