// SPDX-License-Identifier: MPL-2.0
#include "Cafe/HW/Latte/Renderer/Metal/MetalLayer.h"
#import <QuartzCore/CAMetalLayer.h>

void* CreateMetalLayer(void* handle, float& scaleX, float& scaleY)
{
	scaleX = scaleY = 1.0f;
	CAMetalLayer* layer = (__bridge CAMetalLayer*)handle;
	if (![layer isKindOfClass:[CAMetalLayer class]])
		return nullptr;
	return (void*)CFRetain((__bridge CFTypeRef)layer);
}
