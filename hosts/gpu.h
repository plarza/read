// What the iPhone's app, the Mac's and the tests have in common: the GPU with its letters and shaders, and room for covers.
#pragma once
#import "metal.h"

extern id<MTLDevice> the_device;
extern AzGpu *the_gpu;
// `resources`: where the shaders and SF.ttf are. From any thread, once; before ui_open.
void gpu_open(NSString *resources, NSString *font, NSString *caches, bool phone);
