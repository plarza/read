#import "gpu.h"
#define Rect AzRect
#include "covers.h"
#undef Rect
void az_tell(const char *what);

id<MTLDevice> the_device;
AzGpu *the_gpu;

static bool kept_as(int layer, uint64_t key, const char *file) {
  return az_gpu_kept(the_gpu, layer, @(file), ^(Color edge) { covers_here(layer, key, edge.a < 0 ? NULL : &edge); });
}
static void given(int layer, uint64_t key, const char *file, CGImageRef square) {
  az_gpu_picture(the_gpu, layer, square, @(file), ^(Color edge) { covers_here(layer, key, edge.a < 0 ? NULL : &edge); });
}
static void waited(double seconds) { az_gpu_wait(the_gpu, seconds); }

void gpu_open(NSString *resources, NSString *font, NSString *caches, bool phone) {
  the_device = MTLCreateSystemDefaultDevice();
  NSData *letters = [NSData dataWithContentsOfFile:font options:NSDataReadingMappedIfSafe error:nil];
  az_init(letters.bytes, letters.length);
  CFBridgingRetain(letters); // read for as long as the app runs
  az_system_letters();
  the_gpu = az_gpu(the_device, resources, phone ? (AzRoom){2, 16, 128} : (AzRoom){4, 48, 256});
  az_gpu_ready(the_gpu, MTLPixelFormatBGRA8Unorm);
  NSString *covers = [caches stringByAppendingPathComponent:@"covers"];
  [NSFileManager.defaultManager createDirectoryAtPath:covers withIntermediateDirectories:YES attributes:nil error:nil];
  covers_open(covers.UTF8String, (CoverHost){kept_as, given, waited});
  az_tell("gpu");
}
