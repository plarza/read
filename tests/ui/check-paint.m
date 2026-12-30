// A page on the screen is the page that Core Graphics draws. Part of check.m.

static id<MTLTexture> paint_on;
// A leaf alone on its paper, once all that is made for it elsewhere is there. BGRA, to be freed.
static uint8_t *sheet_seen(const ReadLeaf *l, ReadPaper paper, const ReadMark *marks, int n, Sheet at) {
  if (paint_on.width != (int)(W * K) || paint_on.height != (int)(H * K)) paint_on = target(MTLStorageModeShared);
  size_t w = paint_on.width, h = paint_on.height;
  long was = 0;
  for (int same = 0, i = 0; i < 2048 && same < 32; i++) {
    az_lock();
    now += 1 / 120.0;
    sheets_frame();
    az_begin(W, H, K, now);
    az_fill((AzRect){0, 0, W, H}, 0, RGB(paper.page));
    sheet_draw(l, &paper, marks, n, at);
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    AzOut o = az_end();
    long is = az_drawn_sum() + o.shape_count;
    az_gpu_draw(gpu, cb, o, paint_on);
    az_unlock();
    [cb commit], [cb waitUntilCompleted];
    same = is == was ? same + 1 : 0, was = is;
    usleep(2000);
  }
  uint8_t *p = malloc(w * h * 4);
  [paint_on getBytes:p bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
  return p;
}
// How far a pixel of ours is from all that theirs is within a pixel of it, of 255, where there is anything: theirs stands on whole pixels, letter by letter.
static double sheets_apart(const uint8_t *a, const uint8_t *b, uint32_t paper) {
  int w = W * K, h = H * K;
  double sum = 0;
  long at = 0;
  for (int turn = 0; turn < 2; turn++, ({ const uint8_t *c = a; a = b, b = c; }))
    for (int y = 1; y < h - 1; y++)
      for (int x = 1; x < w - 1; x++) {
        const uint8_t *p = a + ((size_t)y * w + x) * 4, *q = b + ((size_t)y * w + x) * 4;
        uint32_t is = p[0] | p[1] << 8 | p[2] << 16, its = q[0] | q[1] << 8 | q[2] << 16;
        if (is == paper && its == paper) continue;
        at++;
        for (int c = 0; c < 3; c++) {
          int lo = 255, hi = 0;
          for (int j = -1; j < 2; j++)
            for (int i = -1; i < 2; i++) { int v = q[(j * w + i) * 4 + c]; lo = MIN(lo, v), hi = MAX(hi, v); }
          sum += MAX(MAX(lo - p[c], p[c] - hi), 0) / 3.;
        }
      }
  return at ? sum / at : 0;
}
static void paint_keep(const uint8_t *p, NSString *name) {
  if (!getenv("KEEP")) return;
  CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate((void *)p, W * K, H * K, 8, W * K * 4, rgb, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  CGImageRef i = CGBitmapContextCreateImage(c);
  CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:[@(getenv("KEEP")) stringByAppendingPathComponent:name]], (__bridge CFStringRef)UTTypePNG.identifier, 1, NULL);
  CGImageDestinationAddImage(d, i, NULL), CGImageDestinationFinalize(d);
  CFRelease(d), CGImageRelease(i), CGContextRelease(c), CGColorSpaceRelease(rgb);
}

static void a_page_is_what_core_graphics_draws(void) {
  static const char *const names[] = {"novel", "pictures", "css", "japanese", "arabic", "mixed", "large"};
  static const ReadPaper papers[] = {{0xffffff, 0x1d1d1f, 0x0a66c2, false}, {0x000000, 0xc9c9ce, 0x6cb0ff, true}, {0xf6eedc, 0x4a3b2a, 0x8a5a1f, false}};
  for (int b = 0; b < 7; b++) {
    NSString *path = [NSString stringWithFormat:@"%s/%s.%s", getenv("BOOKS"), names[b], b == 6 ? "pdf" : "epub"];
    AzaError error = {};
    const ReadPdf *pdf = b == 6 ? read_pdf(path.UTF8String, &error) : NULL;
    const ReadEpub *epub = b < 6 ? read_epub(path.UTF8String, &error) : NULL;
    SO(pdf || epub);
    if (!pdf && !epub) continue;
    ReadLook look = {.face = FACE_ORIGINAL, .size = 18, .leading = 1.5f, .justify = true, .hyphens = true, .language = "en"};
    ReadGeometry g = read_geometry(W, H, 26, 18, true, true, READ_MEASURE);
    const ReadSource *source = epub ? read_source(epub, 77 + b) : NULL;
    const ReadEdition *edition = source ? read_edition(source, &look, &g, false, NULL) : NULL;
    for (int k = 0; k < 3; k++) {
      const ReadLeaf *l = NULL;
      if (pdf) l = read_pdf_leaf(pdf, k, W, H);
      else {
        const ReadSetting *s = read_edition_part(edition, 1 + k);
        if (s) l = read_setting_leaf(s, 0), aza_snap_drop(s);
      }
      if (!l) continue;
      ReadPaper paper = papers[pdf ? 0 : k];
      ReadMark mark = {{l->span.from + 20, l->span.from + 180}, 0xffd60a, .35f, 0};
      size_t w = W * K, h = H * K;
      uint8_t *ours = sheet_seen(l, paper, &mark, 1, (Sheet){0, 0, 1, {0, 0, W, H}, 1}), *core = malloc(w * h * 4);
      SO(read_leaf_pixels(l, &paper, &mark, 1, K, core, w, h, w * 4));
      double apart = sheets_apart(ours, core, paper.page);
      if (!(apart < 3)) printf("  %s, %d: %.1f of 255 apart\n", names[b], k, apart);
      SO(apart < 3);
      paint_keep(ours, [NSString stringWithFormat:@"%s-%d-%.0f-ours.png", names[b], k, W]), paint_keep(core, [NSString stringWithFormat:@"%s-%d-%.0f-core.png", names[b], k, W]);
      free(ours);
      // Half as large it is that page, two by two pixels in one.
      ours = sheet_seen(l, paper, &mark, 1, (Sheet){0, 0, .5f, {0, 0, W, H}, 1});
      for (size_t y = 0; y < h; y++)
        for (size_t x = 0; x < w; x++)
          for (int c = 0; c < 4; c++) {
            const uint8_t *q = core + (y * 2 * w + x * 2) * 4 + c;
            uint8_t v = c < 3 ? paper.page >> (c * 8) : 255;
            if (y < h / 2 && x < w / 2) v = (q[0] + q[4] + q[w * 4] + q[w * 4 + 4] + 2) / 4;
            core[(y * w + x) * 4 + c] = v;
          }
      apart = sheets_apart(ours, core, paper.page);
      if (!(apart < 3)) printf("  %s, %d, half as large: %.1f of 255 apart\n", names[b], k, apart);
      SO(apart < 3);
      paint_keep(ours, [NSString stringWithFormat:@"%s-%d-%.0f-half.png", names[b], k, W]);
      free(ours);
      if (pdf) {                                              // looked at closely, it is drawn anew for that
        ours = sheet_seen(l, paper, NULL, 0, (Sheet){-W, -H, 3, {W / 3, H / 3, W / 3, H / 3}, 1});
        ReadBox place = read_pdf_place(l);
        memset(core, 0, w * h * 4);
        SO(read_pdf_draw(l, (ReadBox){(W / 3 - place.x) / place.w, (H / 3 - place.y) / place.h, W / 3 / place.w, H / 3 / place.h}, core, w, h, w * 4, NULL));
        for (size_t i = 0; i < w * h; i++)
          for (int c = 0; c < 3; c++) core[i * 4 + c] += 255 - core[i * 4 + 3];
        apart = sheets_apart(ours, core, 0xffffff);
        if (!(apart < 3)) printf("  %s, %d, close: %.1f of 255 apart\n", names[b], k, apart);
        SO(apart < 3);
        paint_keep(ours, [NSString stringWithFormat:@"pdf-%d-%.0f-close.png", k, W]);
        free(ours);
      }
      free(core);
      aza_snap_drop(l);
    }
    if (edition) read_edition_stop(edition), aza_snap_drop(edition);
    if (source) aza_snap_drop(source);
    if (epub) aza_snap_drop(epub);
    if (pdf) aza_snap_drop(pdf);
  }
}
static void labels_last_until_the_next_frame(void) {
  az_lock();
  sheets_frame();
  const char *a = kept_format("%d of %s", 12, "forty"), *b = kept("words");
  sheets_frame();
  for (int i = 0; i < 4096; i++) kept_format("%d another", i);
  bool good = !strcmp(a, "12 of forty") && !strcmp(b, "words");
  az_unlock();
  SO(good);
}
