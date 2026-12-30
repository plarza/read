// A frame of a film, for one whose book has no picture of it. AVFoundation has no C, and is loaded with the first film: an app that shows none starts without it.
#import <AVFoundation/AVFoundation.h>
#import <dlfcn.h>

#include "picture_inside.h"

CGImageRef media_frame(const char *path, int32_t w, int32_t h) {
  @autoreleasepool {
    NSURL *url = [NSURL fileURLWithFileSystemRepresentation:path isDirectory:NO relativeToURL:nil];
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", RTLD_LAZY);
    AVAssetImageGenerator *from = [NSClassFromString(@"AVAssetImageGenerator") assetImageGeneratorWithAsset:[NSClassFromString(@"AVURLAsset") URLAssetWithURL:url options:nil]];
    if (!from) return NULL;
    from.appliesPreferredTrackTransform = YES;
    from.maximumSize = CGSizeMake(w, h);
    __block CGImageRef image = NULL;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [from generateCGImageAsynchronouslyForTime:(CMTime){1, 1, kCMTimeFlags_Valid, 0}  // the very first is so often black
                             completionHandler:^(CGImageRef made, CMTime when, NSError *error) {
                               (void)when, (void)error;
                               image = CGImageRetain(made);
                               dispatch_semaphore_signal(done);
                             }];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    return image;
  }
}
