// A frame of a film, for one whose book has no picture of it. AVFoundation has no C.
#import <AVFoundation/AVFoundation.h>

#include "picture_inside.h"

// So that whoever links this needn't know.
__asm__(".linker_option \"-framework\", \"AVFoundation\"");
__asm__(".linker_option \"-framework\", \"CoreMedia\"");

CGImageRef media_frame(const char *path, int32_t w, int32_t h) {
  @autoreleasepool {
    NSURL *url = [NSURL fileURLWithFileSystemRepresentation:path isDirectory:NO relativeToURL:nil];
    AVAssetImageGenerator *from = [AVAssetImageGenerator assetImageGeneratorWithAsset:[AVURLAsset URLAssetWithURL:url options:nil]];
    from.appliesPreferredTrackTransform = YES;
    from.maximumSize = CGSizeMake(w, h);
    __block CGImageRef image = NULL;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [from generateCGImageAsynchronouslyForTime:CMTimeMake(1, 1)  // the very first is so often black
                             completionHandler:^(CGImageRef made, CMTime when, NSError *error) {
                               (void)when, (void)error;
                               image = CGImageRetain(made);
                               dispatch_semaphore_signal(done);
                             }];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    return image;
  }
}
