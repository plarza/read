// Drawings: each a small one with the colours that must stand at some of its points, in the folders a conformance suite has (structure, shapes, painting,
// paint servers, masking, text, filters), then hostile ones. SHEET=folder writes each as a PNG, to be looked at.
#include "page/svg_inside.h"
#include "tests/test.h"

#include <ImageIO/ImageIO.h>
#include <pthread.h>

typedef struct { int x, y; uint32_t color; } Dot;
typedef struct { const char *name, *svg; Dot at[8]; } Case;   // on white, 100 by 100; a point whose color is ANY ends them
#define END {-1, -1, 0}
#define R 0xff0000
#define G 0x00ff00
#define B 0x0000ff
#define K 0x000000
#define W 0xffffff

static int64_t work;                                            // so much is left of what a drawing may take, or 0: all of it
static uint8_t *paint(AzaStr svg, int w, int h, uint32_t ink) {
  Svg outer = {.left = work, .depth = -16};
  ReadNames *names = read_names_new();
  const ReadMarkup *m = read_markup(svg, names, false);
  int32_t node = m ? svg_root(m) : -1;
  uint8_t *pixels = malloc((size_t)w * (size_t)h * 4);
  memset(pixels, 255, (size_t)w * (size_t)h * 4);
  if (node >= 0) svg_draw(NULL, AZA_NONE, m, node, pixels, w, h, (size_t)w * 4, ink, work ? &outer : NULL);
  if (m) aza_snap_drop(m);
  aza_snap_drop(names);
  return pixels;
}
static uint32_t color_at(const uint8_t *pixels, int w, int x, int y) {
  const uint8_t *p = pixels + ((size_t)y * (size_t)w + (size_t)x) * 4;
  return (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
static int apart(uint32_t a, uint32_t b) {
  int most = 0;
  for (int i = 0; i < 24; i += 8) {
    int d = abs((int)(a >> i & 255) - (int)(b >> i & 255));
    if (d > most) most = d;
  }
  return most;
}
static void keep(const char *name, const uint8_t *pixels, int w, int h) {
  const char *folder = getenv("SHEET");
  if (!folder) return;
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.png", folder, name);
  CGContextRef on = picture_context((uint8_t *)(uintptr_t)pixels, w, h, (size_t)w * 4);
  CGImageRef image = CGBitmapContextCreateImage(on);
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
  CGImageDestinationRef to = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
  CGImageDestinationAddImage(to, image, NULL);
  CGImageDestinationFinalize(to);
  CFRelease(to), CFRelease(url), CGImageRelease(image), CGContextRelease(on);
}

static void all_of(const Case *cases, size_t count) {
  for (size_t i = 0; i < count; i++) {
    AzaBuf svg = {0};
    aza_add_format(&svg, "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' viewBox='0 0 100 100'>%s</svg>", cases[i].svg);
    uint8_t *pixels = paint(aza_all(&svg), 100, 100, 0x123456);
    for (const Dot *p = cases[i].at; p->x >= 0; p++) {
      uint32_t is = color_at(pixels, 100, p->x, p->y);
      if (apart(is, p->color) > 6) fprintf(stderr, "%s: at %d, %d is %06x, not %06x\n", cases[i].name, p->x, p->y, is, p->color);
      CHECK(apart(is, p->color) <= 6);
    }
    keep(cases[i].name, pixels, 100, 100);
    free(pixels);
    aza_free(&svg);
  }
}
#define ALL(cases) all_of(cases, sizeof cases / sizeof *cases)
#define FULL "<rect width='100' height='100' "

static void structure(void) {
  static const Case cases[] = {
    {"group-inherits", "<g fill='#f00'>" FULL "/></g>", {{50, 50, R}, END}},
    {"style-over-attribute", FULL "fill='#f00' style='fill:#0f0'/>", {{50, 50, G}, END}},
    {"sheet", "<style>/* a */ rect{fill:#f00} .a{fill:#00f} #b{fill:#0f0 !important}</style>" FULL "id='b' class='a' style='fill:red'/>", {{50, 50, G}, END}},
    {"sheet-cdata", "<style><![CDATA[ rect { fill : #0f0 } ]]></style>" FULL "/>", {{50, 50, G}, END}},
    {"sheet-child", "<style>g>rect{fill:#0f0} svg>rect{fill:#f00}</style><g>" FULL "/></g>", {{50, 50, G}, END}},
    {"sheet-descendant", "<style>.o .i rect{fill:#0f0}</style><g class='o'><g><g class='x i'>" FULL "/></g></g></g>", {{50, 50, G}, END}},
    {"sheet-back", "<style>.a>g rect{fill:#0f0}</style><g class='a'><g><g><g>" FULL "/></g></g></g></g>", {{50, 50, G}, END}},
    {"sheet-siblings", "<style>circle+rect{fill:#0f0} circle~path{fill:#00f}</style><circle r='1'/>" FULL "/><path d='M0 0h50v50h-50z'/>", {{20, 20, B}, {80, 80, G}, END}},
    {"sheet-attribute", "<style>rect[x='0']{fill:#0f0} rect[y]{stroke:none}</style>" FULL "x='0'/>", {{50, 50, G}, END}},
    {"sheet-unknown", "<style>rect:hover{fill:#f00} rect::before{fill:#f00} @media print{rect{fill:#f00}} @media screen{rect{fill:#0f0}}</style>" FULL "/>", {{50, 50, G}, END}},
    {"sheet-weight", "<style>rect.a{fill:#0f0} .a{fill:#f00}</style>" FULL "class='a'/>", {{50, 50, G}, END}},
    {"use", "<defs><rect id='r' width='50' height='50'/></defs><use xlink:href='#r' x='50' fill='#0f0'/>", {{75, 25, G}, {25, 25, W}, {75, 75, W}, END}},
    {"use-symbol", "<symbol id='s' viewBox='0 0 1 1'><rect width='1' height='1' fill='#0f0'/><rect x='1' width='9' height='1' fill='red'/></symbol><use href='#s' width='50' height='50'/>",
      {{25, 25, G}, {75, 25, W}, END}},
    {"use-itself", "<g id='g'>" FULL "fill='#0f0'/><use href='#g'/></g>", {{50, 50, G}, END}},
    {"use-each-other", "<g id='a'><use href='#b'/></g><g id='b'><use href='#a'/>" FULL "fill='#0f0'/></g>", {{50, 50, G}, END}},
    {"use-after", "<use href='#r' fill='#0f0'/><defs><rect id='r' width='100' height='100'/></defs>", {{50, 50, G}, END}},
    {"symbol-alone", "<symbol>" FULL "/></symbol>", {{50, 50, W}, END}},
    {"svg-inside", "<svg x='50' y='50' width='50' height='50' viewBox='0 0 2 1'><rect width='2' height='1' fill='#0f0'/></svg>", {{75, 75, G}, {75, 55, W}, {25, 25, W}, END}},
    {"svg-clips", "<svg width='50' height='50'>" FULL "fill='#0f0'/></svg>", {{25, 25, G}, {75, 75, W}, END}},
    {"svg-overflow", "<svg width='50' height='50' overflow='visible'>" FULL "fill='#0f0'/></svg>", {{75, 75, G}, END}},
    {"svg-slice", "<svg width='100' height='50' viewBox='0 0 1 1' preserveAspectRatio='xMidYMin slice'><rect width='1' height='.5' fill='#0f0'/><rect y='.5' width='1' height='1' fill='red'/></svg>",
      {{50, 45, G}, {5, 5, G}, {50, 60, W}, END}},
    {"svg-none", "<svg viewBox='0 0 1 2' preserveAspectRatio='none'><rect width='1' height='1' fill='#0f0'/></svg>", {{5, 25, G}, {95, 45, G}, {50, 55, W}, END}},
    {"switch", "<switch><g systemLanguage='xx'>" FULL "fill='red'/></g>" FULL "fill='#0f0'/>" FULL "fill='red'/></switch>", {{50, 50, G}, END}},
    {"display-none", "<g display='none'>" FULL "/></g>", {{50, 50, W}, END}},
    {"visibility", "<g visibility='hidden'>" FULL "fill='red'/><rect width='50' height='50' visibility='visible' fill='#0f0'/></g>", {{25, 25, G}, {75, 75, W}, END}},
    {"transforms", "<g transform='translate(50 50) rotate(90) scale(2,1)'><rect width='20' height='20' fill='#0f0'/></g>", {{40, 60, G}, {40, 85, G}, {60, 60, W}, {40, 95, W}, END}},
    {"transform-wrong", "<g transform='rotate(90) nonsense(1)'>" FULL "fill='#0f0'/></g>", {{50, 50, G}, END}},
    {"transform-origin", "<rect x='40' y='40' width='20' height='20' fill='#0f0' transform='scale(3)' transform-origin='50 50'/>", {{25, 25, G}, {75, 75, G}, {15, 15, W}, END}},
    {"transform-flat", "<rect width='99' height='99' transform='scale(0 1)'/>", {{0, 50, W}, END}},
    {"current-color", FULL "fill='currentColor'/><g color='#0f0'><rect width='50' height='50' fill='currentColor'/></g>", {{25, 25, G}, {75, 75, 0x123456}, END}},
    {"link", "<a xlink:href='x'>" FULL "fill='#0f0'/></a>", {{50, 50, G}, END}},
    {"image", "<image width='100' height='100' xlink:href=\"data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='2' height='1'%3E%3Crect width='2' height='1' fill='%230f0'/%3E%3C/svg%3E\"/>",
      {{50, 50, G}, {50, 10, W}, END}},
    {"image-pixels", "<image width='100' height='100' style='image-rendering:pixelated' href='data:image/gif;base64,R0lGODlhAQABAPAAAAD/AP///yH5BAAAAAAALAAAAAABAAEAAAICRAEAOw=='/>", {{50, 50, G}, {2, 97, G}, END}},
    {"foreign", "<foreignObject width='100' height='100'><div>" FULL "/></div></foreignObject>", {{50, 50, W}, END}},
  };
  ALL(cases);
}

static void shapes(void) {
  static const Case cases[] = {
    {"rect-round", "<rect width='100' height='100' rx='50' fill='#0f0'/>", {{50, 2, G}, {5, 5, W}, {95, 95, W}, END}},
    {"rect-ry-only", "<rect width='100' height='100' ry='200' fill='#0f0'/>", {{50, 2, G}, {5, 5, W}, END}},
    {"rect-nothing", "<rect width='-5' height='100'/><rect width='0' height='9'/>", {{0, 50, W}, END}},
    {"rect-percent", "<rect x='50%' y='50%' width='50%' height='50%' fill='#0f0'/>", {{75, 75, G}, {25, 75, W}, END}},
    {"circle", "<circle cx='50' cy='50' r='30' fill='#0f0'/>", {{50, 50, G}, {25, 50, G}, {15, 50, W}, {25, 25, W}, END}},
    {"ellipse-one", "<ellipse cx='50' cy='50' rx='30' fill='#0f0'/>", {{50, 25, G}, {50, 15, W}, END}},
    {"line", "<line x1='0' y1='50' x2='100' y2='50' stroke='#0f0' stroke-width='10'/>", {{50, 50, G}, {50, 60, W}, END}},
    {"polygon-odd", "<polygon points='10,10 90,10,90,90 10 90 5' fill='#0f0'/>", {{50, 50, G}, END}},
    {"star-evenodd", "<path fill='#0f0' fill-rule='evenodd' d='M50 0L80 95L2 36H98L20 95z'/>", {{50, 50, W}, {50, 20, G}, END}},
    {"star-nonzero", "<path fill='#0f0' d='M50 0L80 95L2 36H98L20 95z'/>", {{50, 50, G}, END}},
    {"path-close-goes-on", "<path fill='#0f0' d='M0 0h50v50h-50zm50 50h50v50h-50zl-50 0v50h50z'/>", {{25, 25, G}, {75, 75, G}, {25, 75, G}, {75, 25, W}, END}},
    {"path-packed", "<path fill='#0f0' d='M.5.5L99.5.5 99.5 99.5-.5+99.5e0z'/>", {{50, 50, G}, END}},
    {"path-until-wrong", "<path fill='#0f0' d='M0 0H100V100H0V0 L 5 foo'/>", {{50, 50, G}, END}},
    {"path-no-start", "<path d='L100 0V100H0z'/>", {{50, 50, W}, END}},
    {"path-arc-flags", "<path fill='#0f0' d='M0 50a50 50 0 01100 0 50 50 0 01-100 0z'/>", {{50, 50, G}, {50, 5, G}, {5, 5, W}, END}},
    {"path-arc-small", "<path fill='#0f0' d='M0 50A1 1 0 0 1 100 50z'/>", {{50, 20, G}, {50, 70, W}, END}},
    {"path-arc-large", "<path fill='#0f0' d='M50 100A40 40 0 1 1 51 100z'/>", {{50, 60, G}, {15, 60, G}, {50, 10, W}, END}},
    {"path-smooth", "<path fill='none' stroke='#0f0' stroke-width='8' d='M0 50Q25 0 50 50T100 50'/>", {{25, 25, G}, {75, 75, G}, {75, 25, W}, END}},
    {"path-relative", "<path fill='#0f0' d='m10 10 80 0 0 80-80 0z'/>", {{50, 50, G}, {5, 50, W}, END}},
    {"units", "<rect width='1in' height='1pc' fill='#0f0'/><rect y='20' width='15pt' height='10mm' fill='#00f'/><rect y='60' width='2em' height='2ex' fill='#0f0' font-size='20'/>",
      {{94, 8, G}, {98, 8, W}, {18, 40, B}, {23, 40, W}, {38, 78, G}, {42, 78, W}, END}},
    {"geometry-in-css", "<rect style='x:50px;width:50px;height:100px;fill:#0f0'/>", {{75, 50, G}, {25, 50, W}, END}},
  };
  ALL(cases);
}

static void painting(void) {
  static const Case cases[] = {
    {"black-by-itself", FULL "/>", {{50, 50, K}, END}},
    {"colors", "<rect width='50' height='50' fill='rgb(0 255 0 / 1)'/><rect x='50' width='50' height='50' fill='hsl(240,100%,50%)'/><rect y='50' width='50' height='50' fill='#f00f'/>"
      "<rect x='50' y='50' width='50' height='50' fill='RebeccaPurple'/>", {{25, 25, G}, {75, 25, B}, {25, 75, R}, {75, 75, 0x663399}, END}},
    {"color-wrong", "<g fill='#0f0'>" FULL "fill='nonsense'/></g>", {{50, 50, G}, END}},
    {"color-half", FULL "fill='rgba(0,0,255,50%)'/>", {{50, 50, 0x8080ff}, END}},
    {"icc", FULL "fill='#0f0 icc-color(a, 0.1)'/>", {{50, 50, G}, END}},
    {"fill-opacity", FULL "fill='#00f' fill-opacity='.5'/>", {{50, 50, 0x8080ff}, END}},
    {"opacity-group", "<g opacity='.5'><rect width='60' height='60' fill='#f00'/><rect x='40' y='40' width='60' height='60' fill='#00f'/></g>", {{50, 50, 0x8080ff}, {10, 10, 0xff8080}, END}},
    {"opacity-both", "<rect x='20' y='20' width='60' height='60' fill='#00f' stroke='#f00' stroke-width='20' opacity='.5'/>", {{25, 50, 0xff8080}, {50, 50, 0x8080ff}, END}},
    {"caps", "<g stroke='#0f0' stroke-width='20'><path d='M50 15h20'/><path d='M50 50h20' stroke-linecap='round'/><path d='M50 85h20' stroke-linecap='square'/></g>",
      {{45, 15, W}, {43, 50, G}, {42, 42, W}, {42, 77, G}, END}},
    {"cap-dot", "<path d='M25 50h0' stroke='#0f0' stroke-width='40' stroke-linecap='round'/><path d='M75 50z' stroke='#00f' stroke-width='40' stroke-linecap='square'/>", {{25, 50, G}, {8, 33, W}, {75, 50, B}, {58, 33, B}, {92, 67, B}, {50, 50, W}, END}},
    {"miter-limit", "<path d='M20 90L30 30L40 90' fill='none' stroke='#0f0' stroke-width='10'/><path d='M60 90L70 30L80 90' fill='none' stroke='#0f0' stroke-width='10' stroke-miterlimit='20'/>",
      {{30, 20, W}, {70, 15, G}, END}},
    {"dashes", "<path d='M0 50h100' stroke='#0f0' stroke-width='20' stroke-dasharray='20'/><path d='M0 90h100' stroke='#0f0' stroke-width='10' stroke-dasharray='20' stroke-dashoffset='20'/>",
      {{10, 50, G}, {30, 50, W}, {50, 50, G}, {10, 90, W}, {30, 90, G}, END}},
    {"dashes-odd", "<path d='M0 50h100' stroke='#0f0' stroke-width='20' stroke-dasharray='30 10 10'/>", {{15, 50, G}, {35, 50, W}, {45, 50, G}, {65, 50, W}, {85, 50, G}, {95, 50, W}, END}},
    {"dashes-wrong", "<path d='M0 50h100' stroke='#0f0' stroke-width='20' stroke-dasharray='20 -5'/><path d='M0 90h100' stroke='#0f0' stroke-width='10' stroke-dasharray='0 0'/>", {{25, 50, G}, {50, 90, G}, END}},
    {"dashes-of-its-length", "<path d='M0 50h100' stroke='#0f0' stroke-width='20' pathLength='4' stroke-dasharray='1'/>", {{12, 50, G}, {37, 50, W}, {62, 50, G}, {87, 50, W}, END}},
    {"non-scaling", "<g transform='scale(10)'><path d='M0 5h10' stroke='#0f0' stroke-width='10' vector-effect='non-scaling-stroke'/></g>", {{50, 50, G}, {50, 53, G}, {50, 57, W}, END}},
    {"order", "<rect x='20' y='20' width='60' height='60' fill='#0f0' stroke='#f00' stroke-width='20' paint-order='stroke'/>", {{25, 50, G}, {15, 50, R}, END}},
    {"markers", "<marker id='a' markerWidth='2' markerHeight='2' refX='1' refY='1'><rect width='2' height='2' fill='#0f0'/></marker><marker id='b' markerWidth='20' markerHeight='20' refX='10' refY='10'"
      " markerUnits='userSpaceOnUse'><rect width='99' height='99' fill='#00f'/></marker><path d='M10 50H50H90' stroke='#f00' stroke-width='10' marker-start='url(#a)' marker-mid='url(#b)' marker-end='url(#a)'/>",
      {{10, 42, G}, {50, 42, B}, {90, 42, G}, {30, 50, R}, {50, 38, W}, {62, 42, W}, END}},
    {"marker-turned", "<marker id='a' markerWidth='20' markerHeight='20' markerUnits='userSpaceOnUse' orient='auto' overflow='visible'><rect width='30' height='10' fill='#0f0'/></marker>"
      "<path d='M50 10V50' stroke='#f00' marker-end='url(#a)'/>", {{45, 70, G}, {55, 70, W}, END}},
    {"marker-in-itself", "<marker id='a' markerWidth='20' markerHeight='20'><path d='M0 0h20v20h-20z' fill='#0f0' marker-end='url(#a)'/></marker><path d='M0 0h1' stroke='red' marker-end='url(#a)'/>", {{10, 10, G}, END}},
    {"marker-context", "<marker id='a' markerWidth='4' markerHeight='4' refX='2' refY='2'><rect width='4' height='4' fill='context-stroke'/></marker><path d='M0 50H50' stroke='#0f0' stroke-width='10' marker-end='url(#a)'/>",
      {{60, 60, G}, END}},
    {"blend", FULL "fill='#ff0'/>" FULL "fill='#0ff' style='mix-blend-mode:multiply'/>", {{50, 50, G}, END}},
    {"isolate", FULL "fill='#ff0'/><g style='isolation:isolate'>" FULL "fill='#0ff' style='mix-blend-mode:multiply'/></g>", {{50, 50, 0x00ffff}, END}},
  };
  ALL(cases);
}

static void paint_servers(void) {
  static const Case cases[] = {
    {"linear", "<linearGradient id='g'><stop stop-color='#f00'/><stop offset='1' stop-color='#00f'/></linearGradient>" FULL "fill='url(#g)'/>", {{1, 50, 0xfc0003}, {50, 50, 0x7f0080}, {98, 50, 0x0300fc}, END}},
    {"linear-hard", "<linearGradient id='g' x2='0' y2='1'><stop offset='.5' stop-color='#0f0'/><stop offset='50%' stop-color='#00f'/></linearGradient>" FULL "fill='url(#g)'/>", {{50, 45, G}, {50, 55, B}, END}},
    {"linear-inherits", "<linearGradient id='a' x1='100' x2='0' gradientUnits='userSpaceOnUse'><stop stop-color='#f00'/><stop offset='1' stop-color='#00f'/></linearGradient><linearGradient id='g' xlink:href='#a'/>"
      FULL "fill='url(#g)'/>", {{98, 50, 0xfc0003}, {1, 50, 0x0300fc}, END}},
    {"linear-itself", "<linearGradient id='g' href='#g'><stop stop-color='#0f0'/></linearGradient>" FULL "fill='url(#g)'/>", {{50, 50, G}, END}},
    {"linear-repeat", "<linearGradient id='g' x2='.2' spreadMethod='repeat'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></linearGradient>" FULL "fill='url(#g)'/>",
      {{5, 50, G}, {15, 50, B}, {45, 50, G}, {95, 50, B}, END}},
    {"linear-reflect", "<linearGradient id='g' x1='.4' x2='.6' spreadMethod='reflect'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></linearGradient>" FULL "fill='url(#g)'/>",
      {{45, 50, G}, {55, 50, B}, {65, 50, B}, {75, 50, G}, {35, 50, G}, {25, 50, B}, END}},
    {"no-stops", "<g fill='red'><linearGradient id='g'/>" FULL "fill='url(#g)'/></g>", {{50, 50, W}, END}},
    {"stop-current", "<linearGradient id='g' color='#0f0'><stop stop-color='currentColor'/></linearGradient>" FULL "fill='url(#g)'/>", {{50, 50, G}, END}},
    {"radial", "<radialGradient id='g'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></radialGradient>" FULL "fill='url(#g)'/>", {{50, 50, G}, {70, 50, G}, {80, 50, B}, {2, 2, B}, END}},
    {"radial-focus", "<radialGradient id='g' fx='0'><stop stop-color='#0f0'/><stop offset='1' stop-color='#00f'/></radialGradient>" FULL "fill='url(#g)'/>", {{3, 50, 0x00f708}, {97, 50, 0x0300fc}, END}},
    {"radial-repeat", "<radialGradient id='g' r='.1' spreadMethod='repeat'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></radialGradient>" FULL "fill='url(#g)'/>",
      {{52, 50, G}, {57, 50, B}, {92, 50, G}, {97, 50, B}, END}},
    {"radial-nothing", "<radialGradient id='g' r='0'><stop stop-color='#f00'/><stop offset='1' stop-color='#0f0'/></radialGradient>" FULL "fill='url(#g)'/>", {{50, 50, G}, END}},
    {"on-a-line", "<linearGradient id='g'><stop stop-color='#f00'/></linearGradient><path d='M0 50H100' stroke='url(#g) #0f0' stroke-width='10'/>", {{50, 50, R}, END}},
    {"missing", "<rect width='50' height='100' fill='url(#no) #0f0'/><rect x='50' width='50' height='100' fill='url(#no)'/>", {{25, 50, G}, {75, 50, W}, END}},
    {"stroke-server", "<linearGradient id='g' x2='0' y2='100' gradientUnits='userSpaceOnUse'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></linearGradient>"
      "<path d='M50 0V100' stroke='url(#g)' stroke-width='40' stroke-dasharray='20'/>", {{50, 10, G}, {50, 30, W}, {50, 95, B}, {20, 10, W}, END}},
    {"pattern", "<pattern id='p' width='20' height='20' patternUnits='userSpaceOnUse'><rect width='10' height='10' fill='#0f0'/></pattern>" FULL "fill='url(#p)'/>", {{5, 5, G}, {15, 5, W}, {85, 85, G}, {95, 85, W}, END}},
    {"pattern-box", "<pattern id='p' width='.5' height='.5' patternContentUnits='objectBoundingBox'><rect width='.25' height='.5' fill='#0f0'/></pattern><rect x='20' y='20' width='80' height='80' fill='url(#p)'/>",
      {{30, 50, G}, {50, 50, W}, {70, 50, G}, {10, 50, W}, END}},
    {"pattern-view", "<pattern id='p' width='.5' height='.5' viewBox='0 0 2 2'><rect width='1' height='2' fill='#0f0'/></pattern>" FULL "fill='url(#p)'/>", {{12, 50, G}, {37, 50, W}, {62, 50, G}, END}},
    {"pattern-turned", "<pattern id='p' width='20' height='20' patternUnits='userSpaceOnUse' patternTransform='rotate(90)'><rect width='10' height='20' fill='#0f0'/></pattern>" FULL "fill='url(#p)'/>", {{50, 5, G}, {50, 15, W}, {50, 45, G}, END}},
    {"pattern-seams", "<pattern id='p' width='7.3' height='7.3' patternUnits='userSpaceOnUse'><rect width='7.3' height='7.3' fill='#0f0'/></pattern>" FULL "fill='url(#p)'/>", {{7, 7, G}, {14, 50, G}, {21, 22, G}, {51, 51, G}, END}},
    {"pattern-itself", "<pattern id='p' width='1' height='1'>" FULL "fill='url(#p) #0f0'/><rect width='50' height='50' fill='#0f0'/></pattern>" FULL "fill='url(#p)'/>", {{25, 25, G}, END}},
    {"pattern-one", "<pattern id='p' width='1' height='1'>" FULL "fill='#00f'/></pattern>" FULL "fill='url(#p)' fill-opacity='.5'/>", {{50, 50, 0x8080ff}, END}},
  };
  ALL(cases);
}

static void masking(void) {
  static const Case cases[] = {
    {"clip", "<clipPath id='c'><rect width='50' height='100'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{25, 50, G}, {75, 50, W}, END}},
    {"clip-two", "<clipPath id='c'><rect width='30' height='100'/><rect x='20' width='30' height='100'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{25, 50, G}, {45, 50, G}, {75, 50, W}, END}},
    {"clip-box", "<clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.5' height='1'/></clipPath><rect x='50' width='50' height='100' fill='#0f0' clip-path='url(#c)'/>", {{60, 50, G}, {90, 50, W}, END}},
    {"clip-rule", "<clipPath id='c'><path clip-rule='evenodd' d='M0 0H100V100H0zM25 25H75V75H25z'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{10, 10, G}, {50, 50, W}, END}},
    {"clip-of-clip", "<clipPath id='a'><rect width='50' height='100'/></clipPath><clipPath id='c' clip-path='url(#a)'><rect width='100' height='50'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>",
      {{25, 25, G}, {75, 25, W}, {25, 75, W}, END}},
    {"clip-child-clipped", "<clipPath id='a'><rect width='50' height='100'/></clipPath><clipPath id='c'><rect width='100' height='50' clip-path='url(#a)'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>",
      {{25, 25, G}, {75, 25, W}, {25, 75, W}, END}},
    {"clip-empty", "<clipPath id='c'/>" FULL "clip-path='url(#c)'/>", {{50, 50, W}, END}},
    {"clip-missing", FULL "fill='#0f0' clip-path='url(#no)'/>", {{50, 50, G}, END}},
    {"clip-use", "<defs><rect id='r' width='50' height='100'/></defs><clipPath id='c'><use href='#r'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{25, 50, G}, {75, 50, W}, END}},
    {"clip-itself", "<clipPath id='c'><rect width='50' height='100' clip-path='url(#c)'/></clipPath>" FULL "clip-path='url(#c)' fill='red'/>", {{75, 50, W}, END}},
    {"clip-moved", "<clipPath id='c' transform='translate(50)'><rect width='50' height='100'/></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{25, 50, W}, {75, 50, G}, END}},
    {"mask", "<mask id='m'><rect width='50' height='100' fill='#fff'/><rect x='50' width='50' height='100' fill='#808080'/></mask>" FULL "fill='#00f' mask='url(#m)'/>", {{25, 50, B}, {75, 50, 0x7f7fff}, END}},
    {"mask-green", "<mask id='m'>" FULL "fill='#0f0'/></mask>" FULL "fill='#000' mask='url(#m)'/>", {{50, 50, 0x494949}, END}},
    {"mask-alpha", "<mask id='m' style='mask-type:alpha'>" FULL "fill='#000' fill-opacity='.5'/></mask>" FULL "fill='#00f' mask='url(#m)'/>", {{50, 50, 0x8080ff}, END}},
    {"mask-region", "<mask id='m' x='0' y='0' width='.5' height='1'>" FULL "fill='#fff'/></mask>" FULL "fill='#0f0' mask='url(#m)'/>", {{25, 50, G}, {75, 50, W}, END}},
    {"mask-box", "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='.5' height='1' fill='#fff'/></mask><rect x='50' width='50' height='100' fill='#0f0' mask='url(#m)'/>", {{60, 50, G}, {90, 50, W}, END}},
    {"mask-itself", "<mask id='m'><rect width='100' height='100' fill='#fff' mask='url(#m)'/></mask>" FULL "fill='red' mask='url(#m)'/>", {{50, 50, R}, END}},
    {"mask-and-clip", "<mask id='m'><rect width='50' height='100' fill='#fff'/></mask><clipPath id='c'><rect width='100' height='50'/></clipPath><g mask='url(#m)' clip-path='url(#c)' opacity='.5'>" FULL "fill='#00f'/></g>",
      {{25, 25, 0x8080ff}, {75, 25, W}, {25, 75, W}, END}},
  };
  ALL(cases);
}

static void text(void) {   // a black square of Helvetica's, `■`, stands where a letter does
  static const Case cases[] = {
    {"text", "<text x='10' y='80' font-size='80' font-family='Helvetica' fill='#0f0'>I</text>", {{21, 50, G}, {60, 50, W}, END}},
    {"text-end", "<text x='90' y='80' font-size='80' font-family='Helvetica' text-anchor='end' fill='#0f0'>I</text>", {{79, 50, G}, {30, 50, W}, END}},
    {"text-middle", "<text x='50' y='80' font-size='80' font-family='Helvetica' text-anchor='middle' fill='#0f0'>I</text>", {{50, 50, G}, {30, 50, W}, {70, 50, W}, END}},
    {"text-chunks", "<text y='80' x='0 40 80' font-size='80' font-family='Helvetica' fill='#0f0'>III</text>", {{11, 50, G}, {51, 50, G}, {91, 50, G}, {30, 50, W}, END}},
    {"text-dx", "<text x='0' y='80' dx='0 40' font-size='60' font-family='Helvetica' fill='#0f0'><tspan>II</tspan></text>", {{8, 60, G}, {25, 60, W}, {65, 60, G}, END}},
    {"text-tspan", "<text x='0' y='80' font-size='80' font-family='Helvetica'><tspan fill='#0f0'>I</tspan><tspan fill='#00f' dx='30'>I</tspan></text>", {{11, 50, G}, {63, 50, B}, END}},
    {"text-stroke", "<text x='10' y='80' font-size='80' font-family='Helvetica' font-weight='bold' fill='none' stroke='#0f0' stroke-width='30'>I</text>", {{21, 50, G}, END}},
    {"text-gradient", "<linearGradient id='g' x2='0' y2='1'><stop offset='.5' stop-color='#0f0'/><stop offset='.5' stop-color='#00f'/></linearGradient>"
      "<text x='10' y='80' font-size='80' font-family='Helvetica' font-weight='bold' fill='url(#g)'>I</text>", {{21, 28, G}, {21, 75, B}, END}},
    {"text-rotate", "<text x='20' y='50' rotate='90' font-size='80' font-family='Helvetica' fill='#0f0'>I</text>", {{50, 61, G}, {50, 30, W}, END}},
    {"text-clip", "<clipPath id='c'><text x='10' y='80' font-size='80' font-family='Helvetica' font-weight='bold'>I</text></clipPath>" FULL "fill='#0f0' clip-path='url(#c)'/>", {{21, 50, G}, {60, 50, W}, END}},
    {"text-path", "<path id='p' d='M50 0V100' fill='none'/><text font-size='60' font-family='Helvetica' fill='#0f0'><textPath href='#p' startOffset='50%'>I</textPath></text>", {{70, 58, G}, {30, 58, W}, END}},
    {"text-path-over", "<path id='p' d='M0 50H10' fill='none'/><text font-size='60'><textPath href='#p' startOffset='200%'>I</textPath></text>", {{8, 30, W}, {30, 30, W}, END}},
    {"text-length", "<text x='0' y='80' textLength='90' font-size='60' font-family='Helvetica' fill='#0f0'>II</text>", {{8, 60, G}, {82, 60, G}, {45, 60, W}, END}},
    {"text-spaces", "<text x='0' y='80' font-size='60' font-family='Helvetica' fill='#0f0'>\n   I\n </text>", {{8, 60, G}, {30, 60, W}, END}},
    {"text-hidden", "<text x='0' y='80' font-size='60' visibility='hidden'>III</text><text x='0' y='80' font-size='0'>III</text>", {{8, 60, W}, END}},
    {"text-underline", "<text x='0' y='50' font-size='80' font-family='Helvetica' text-decoration='underline' fill='#0f0'>I I</text>", {{33, 59, G}, END}},
    {"text-font", "<text x='10' y='80' style='font:bold 80px/1 Helvetica' fill='#0f0'>I</text>", {{21, 50, G}, {16, 50, G}, END}},
    {"text-column", "<text x='50' y='0' writing-mode='vertical-rl' font-size='50' font-family='Hiragino Sans' fill='#0f0'>一一</text>", {{50, 25, G}, {50, 75, G}, {50, 50, W}, END}},
  };
  ALL(cases);
}

static void filters(void) {
  static const Case cases[] = {
    {"flood", "<filter id='f' x='0' y='0' width='1' height='1'><feFlood flood-color='#0f0'/></filter><rect x='25' y='25' width='50' height='50' filter='url(#f)'/>", {{50, 50, G}, {10, 10, W}, END}},
    {"flood-half", "<filter id='f' x='0' y='0' width='1' height='1'><feFlood flood-color='#00f' flood-opacity='.5'/></filter>" FULL "filter='url(#f)'/>", {{50, 50, 0x8080ff}, END}},
    {"offset", "<filter id='f' x='0' y='0' width='1' height='1'><feOffset dx='50'/></filter><g filter='url(#f)'><rect width='50' height='100' fill='#0f0'/><rect width='100' height='1' fill='#00f'/></g>", {{25, 50, W}, {75, 50, G}, END}},
    {"offset-box", "<filter id='f' primitiveUnits='objectBoundingBox' x='0' y='0' width='3' height='1'><feOffset dx='1'/></filter><rect width='25' height='100' fill='#0f0' filter='url(#f)'/>", {{12, 50, W}, {37, 50, G}, END}},
    {"blur", "<filter id='f' color-interpolation-filters='sRGB'><feGaussianBlur stdDeviation='5'/></filter><rect x='50' y='-50' width='100' height='200' fill='#000' filter='url(#f)'/>",
      {{49, 50, 0x848484}, {30, 50, W}, {70, 50, K}, END}},
    {"blur-small", "<filter id='f' color-interpolation-filters='sRGB'><feGaussianBlur stdDeviation='1 0'/></filter><rect x='50' y='10' width='100' height='50' fill='#000' filter='url(#f)'/>", {{49, 50, 0xb0b0b0}, {80, 9, W}, {80, 11, K}, END}},
    {"blur-none", "<filter id='f'><feGaussianBlur stdDeviation='0'/></filter>" FULL "fill='#0f0' filter='url(#f)'/>", {{50, 50, G}, {1, 1, G}, END}},
    {"merge", "<filter id='f'><feFlood flood-color='#00f' x='0' y='0' width='100' height='100' result='a'/><feMerge><feMergeNode in='a'/><feMergeNode in='SourceGraphic'/></feMerge></filter>"
      "<rect x='25' y='25' width='50' height='50' fill='#0f0' filter='url(#f)'/>", {{50, 50, G}, {22, 22, B}, {5, 5, W}, END}},
    {"shadow", "<filter id='f' x='0' y='0' width='3' height='3'><feDropShadow dx='30' dy='30' stdDeviation='0' flood-color='#00f'/></filter><rect x='10' y='10' width='40' height='40' fill='#0f0' filter='url(#f)'/>",
      {{45, 45, G}, {70, 70, B}, {20, 70, W}, END}},
    {"shadow-by-hand", "<filter id='f' x='0' y='0' width='3' height='3'><feGaussianBlur in='SourceAlpha' stdDeviation='0'/><feOffset dx='30' dy='30'/><feComponentTransfer><feFuncA type='linear' slope='.5'/></feComponentTransfer>"
      "<feMerge><feMergeNode/><feMergeNode in='SourceGraphic'/></feMerge></filter><rect x='10' y='10' width='40' height='40' fill='#0f0' filter='url(#f)'/>", {{45, 45, G}, {70, 70, 0x808080}, END}},
    {"matrix", "<filter id='f' color-interpolation-filters='sRGB'><feColorMatrix values='0 0 1 0 0  1 0 0 0 0  0 1 0 0 0  0 0 0 1 0'/></filter>" FULL "fill='#f00' filter='url(#f)'/>", {{50, 50, G}, END}},
    {"composite-in", "<filter id='f' x='0' y='0' width='1' height='1'><feFlood flood-color='#0f0'/><feComposite operator='in' in2='SourceGraphic'/></filter><g filter='url(#f)'><rect width='50' height='100'/><rect width='100' height='1'/></g>",
      {{25, 50, G}, {75, 50, W}, END}},
    {"blend-filter", "<filter id='f' color-interpolation-filters='sRGB'><feFlood flood-color='#0ff'/><feBlend mode='multiply' in2='SourceGraphic'/></filter>" FULL "fill='#ff0' filter='url(#f)'/>", {{50, 50, G}, END}},
    {"unknown-left-out", "<filter id='f'><feTurbulence/><feFlood flood-color='red'/></filter>" FULL "fill='#0f0' filter='url(#f)'/>", {{50, 50, G}, END}},
    {"nothing-in-it", "<filter id='f'/>" FULL "filter='url(#f)'/>", {{50, 50, W}, END}},
    {"function", "<rect x='10' y='10' width='40' height='40' fill='#0f0' style='filter:drop-shadow(30px 30px 0 #00f)'/>", {{45, 45, G}, {70, 70, B}, END}},
  };
  ALL(cases);
}

static void sizes(void) {
  static const struct { const char *head; float w, h; bool own; } cases[] = {
    {"width='200' height='100'", 200, 100, true}, {"viewBox='0 0 30 60'", 30, 60, false}, {"width='100%' height='100%' viewBox='0 0 600 800'", 600, 800, false},
    {"width='2in' viewBox='0 0 1 2'", 192, 384, true}, {"height='4em' viewBox='0 0 2 1'", 128, 64, true}, {"", 300, 150, false}, {"style='width:50px;height:20px'", 50, 20, true},
    {"viewBox='0 0 0 5'", 300, 150, false}, {"width='-5' height='1e99'", 300, 150, false},
  };
  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    AzaBuf svg = {0};
    aza_add_format(&svg, "<svg xmlns='http://www.w3.org/2000/svg' %s><g/></svg>", cases[i].head);
    ReadNames *names = read_names_new();
    const ReadMarkup *m = read_markup(aza_all(&svg), names, false);
    float w = 0, h = 0;
    bool own = false;
    CHECK(svg_size(m, svg_root(m), &w, &h, &own));
    if (w != cases[i].w || h != cases[i].h || own != cases[i].own) fprintf(stderr, "%s: %g by %g\n", cases[i].head, (double)w, (double)h);
    CHECK(w == cases[i].w && h == cases[i].h && own == cases[i].own);
    aza_snap_drop(m);
    aza_snap_drop(names);
    aza_free(&svg);
  }
}

// ---- hostile

static void within(const char *name, AzaBuf *svg, uint64_t ms) {
  uint64_t since = aza_ticks_ms();
  free(paint(aza_all(svg), 512, 512, 0));
  uint64_t took = aza_ticks_ms() - since;
  if (took > ms) fprintf(stderr, "%s took %llu ms\n", name, took);
  CHECK(took <= ms);
  aza_free(svg);
}
#define HEAD "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"

#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define STACK (4 << 20)                                         // whose frames are many times as large
#else
#define STACK (512 << 10)
#endif
static void *on_a_thread(void *svg) {
  within("deep on a small stack", svg, 65536);
  return NULL;
}

static void hostile(void) {
  const uint64_t most = 65536;                                  // a sixteenth of the budget is a fifth of a second of an idle core; the machine is seldom idle
  work = SVG_WORK / 16;
  AzaBuf s = {0};
  aza_add_text(&s, HEAD "<g id='u0'><rect width='9' height='9'/></g>");
  for (int i = 1; i < 64; i++) {                                // ten times as many with each line
    aza_add_format(&s, "<g id='u%d'>", i);
    for (int k = 0; k < 10; k++) aza_add_format(&s, "<use href='#u%d' x='%d'/>", i - 1, k);
    aza_add_text(&s, "</g>");
  }
  aza_add_text(&s, "<use href='#u63'/></svg>");
  within("uses of uses", &s, most);

  aza_add_text(&s, HEAD);
  for (int i = 0; i < 100000; i++) aza_add_text(&s, "<g opacity='.5'>");
  aza_add_text(&s, "<rect width='9' height='9'/>");
  for (int i = 0; i < 100000; i++) aza_add_text(&s, "</g>");
  aza_add_text(&s, "</svg>");
  within("a hundred thousand groups deep", &s, most);

  // As deep as it goes, on a stack as small as any thread's.
  aza_add_text(&s, HEAD "<clipPath id='c'><circle cx='50' cy='50' r='40'/><path d='M0 0h9'/></clipPath><mask id='m'><rect width='100' height='100' fill='#fff'/></mask>");
  for (int i = 0; i < 126; i++) aza_add_text(&s, "<g opacity='.99' clip-path='url(#c)' mask='url(#m)'>");
  aza_add_text(&s, "<rect width='100' height='100' fill='red'/><text>a</text>");
  for (int i = 0; i < 126; i++) aza_add_text(&s, "</g>");
  aza_add_text(&s, "</svg>");
  pthread_attr_t small;
  pthread_t thread;
  pthread_attr_init(&small);
  pthread_attr_setstacksize(&small, STACK);
  CHECK(!pthread_create(&thread, &small, on_a_thread, &s) && !pthread_join(thread, NULL));
  pthread_attr_destroy(&small);

  aza_add_text(&s, HEAD);
  for (int i = 0; i < 1000000; i++) aza_add_text(&s, "<rect width='100' height='100' opacity='.5'/>");
  aza_add_text(&s, "</svg>");
  within("a million elements", &s, most);

  aza_add_text(&s, HEAD "<path stroke='red' stroke-width='.1' stroke-dasharray='1e-9' d='M0 0L1e9 1e9'/><path stroke='red' stroke-width='1e30' d='M0 0L1e300 1e300 nan inf'/>"
    "<linearGradient id='g' x2='1e-9' spreadMethod='repeat'><stop/><stop offset='1' stop-color='red'/></linearGradient><rect width='1e9' height='1e9' fill='url(#g)'/>"
    "<pattern id='p' width='1e-9' height='1e-9' patternUnits='userSpaceOnUse'><rect width='1' height='1'/></pattern><rect width='100' height='100' fill='url(#p)'/>"
    "<filter id='f' x='-1e9' y='-1e9' width='1e10' height='1e10'><feGaussianBlur stdDeviation='1e9'/><feOffset dx='1e30' dy='-1e30'/></filter><rect width='9' height='9' filter='url(#f)'/>"
    "<text font-size='1e30'>a</text><text font-size='1e-30'>a</text><text x='1e300' letter-spacing='1e300'>abc</text><g transform='scale(1e200)'><g transform='scale(1e200)'><circle r='1'/></g></g></svg>");
  within("numbers too large and too small", &s, most);

  aza_add_text(&s, HEAD "<style>");
  for (int i = 0; i < 20000; i++) aza_add_format(&s, "g g g g g g > .c%d, .a .a .a .a rect{fill:red}", i);
  aza_add_text(&s, "</style>");
  for (int i = 0; i < 64; i++) aza_add_text(&s, "<g class='a'>");
  for (int i = 0; i < 2000; i++) aza_add_text(&s, "<rect width='1' height='1'/>");
  for (int i = 0; i < 64; i++) aza_add_text(&s, "</g>");
  aza_add_text(&s, "</svg>");
  within("a sheet that asks much", &s, most);

  aza_add_text(&s, HEAD "<filter id='f'>");
  for (int i = 0; i < 64; i++) aza_add_text(&s, "<feGaussianBlur stdDeviation='30'/>");
  aza_add_text(&s, "</filter>");
  for (int i = 0; i < 10000; i++) aza_add_text(&s, "<rect width='100' height='100' filter='url(#f)'/>");
  aza_add_text(&s, "</svg>");
  within("filters without end", &s, most);

  aza_add_text(&s, HEAD "<text>");
  for (int i = 0; i < 200000; i++) aza_add_text(&s, "<tspan x='1'>ab</tspan>");
  aza_add_text(&s, "</text></svg>");
  within("a text in pieces", &s, most);
  work = 0;
}

static uint32_t seed = 1;
static uint32_t next(void) { return seed = seed * 1664525 + 1013904223; }
static void broken(void) {                                      // what works, with bytes changed, cut and put twice
  static const char *const whole[] = {
    HEAD "<defs><linearGradient id='g' x1='0' y1='.1' x2='1' spreadMethod='reflect'><stop offset='0' stop-color='red'/><stop offset='1' stop-color='#00f8'/></linearGradient><pattern id='p' width='9' height='7' "
      "patternUnits='userSpaceOnUse' patternTransform='rotate(9)'><circle r='4'/></pattern><mask id='m'><rect width='50' height='90' fill='#aaa'/></mask><clipPath id='c'><circle cx='40' cy='40' r='30'/><text>x</text></clipPath>"
      "<marker id='k' viewBox='0 0 9 9' refX='3' orient='auto' markerWidth='4' markerHeight='4'><path d='M0 0L9 4L0 9'/></marker></defs><g mask='url(#m)' clip-path='url(#c)' opacity='.6'>"
      "<rect width='80' height='60' rx='7' fill='url(#g)' stroke='url(#p)' stroke-width='9' stroke-dasharray='4 2 9'/></g><path d='M5 5c9-9 20 30 40 5s5 40 30 20q9 9 9 40t-30 9a9 12 30 0 1 9 9z' fill='url(#p)' stroke='red' marker='url(#k)'/></svg>",
    HEAD "<style>@import 'x'; .a>b,.c .d+e~f[x=y]{fill:url(#a) red;font:italic 9px/1 'a b',serif} @media screen{rect{fill:hsl(9 50% 50% / .5)}} @font-face{font-family:q;src:url(q.ttf)}</style>"
      "<filter id='f' x='-20%' width='140%'><feGaussianBlur stdDeviation='3 1' in='SourceAlpha' result='a'/><feColorMatrix type='hueRotate' values='40'/><feComponentTransfer><feFuncR type='table' tableValues='0 .5 1'/>"
      "<feFuncA type='gamma' exponent='2'/></feComponentTransfer><feOffset dx='4' dy='-3'/><feComposite operator='arithmetic' k1='1' k2='.5' in2='a'/><feBlend mode='soft-light' in2='SourceGraphic'/><feMerge><feMergeNode/></feMerge></filter>"
      "<rect class='a' width='50' height='40' filter='url(#f)' transform='translate(9,9)skewX(20)matrix(1 0 0 1 2 3)'/><path id='w' d='M0 60C30 30 60 90 99 50'/><text x='4 20,40' dy='3' rotate='4 9' textLength='60' "
      "text-decoration='underline'>ab<tspan font-size='20' baseline-shift='super'>c\xE6\x97\xA5</tspan><textPath href='#w' startOffset='20%'>along \xD7\xA9\xD7\x9C</textPath></text>"
      "<svg x='9' viewBox='0 0 9 9' width='30'><use href='#w' transform='scale(.1)'/></svg><switch><g systemLanguage='x'/><circle r='9'/></switch></svg>"};
  const int rounds = getenv("ROUNDS") ? atoi(getenv("ROUNDS")) : 256;
  static const char odd[] = "0123456789.-+e%#()<>\"' /=;:,{}urlzMAa\xff";
  for (int i = 0; i < rounds; i++) {
    AzaBuf s = {0};
    aza_add_text(&s, whole[i % 2]);
    for (uint32_t k = next() >> 8 & 15; k; k--) {
      size_t at = 80 + (next() >> 4) % (s.length - 80), length = 1 + (next() >> 8) % 16;
      if (at + length > s.length) length = s.length - at;
      switch (next() >> 9 & 3) {
        case 0: s.at[at] = odd[(next() >> 8) % (sizeof odd - 1)]; break;
        case 1: memmove(s.at + at, s.at + at + length, s.length - at - length), s.length -= length; break;
        case 2: { size_t from = 80 + (next() >> 4) % (s.length - 80); s.at[at] = s.at[from]; break; }
        default: { AzaBuf copy = {0}; aza_add(&copy, (AzaStr){s.at + at, length}); aza_add(&copy, aza_from(aza_all(&s), at)); s.length = at; aza_add(&s, aza_all(&copy)); aza_free(&copy); }
      }
    }
    if (getenv("LAST")) aza_write_file(getenv("LAST"), aza_all(&s), NULL);
    free(paint(aza_all(&s), 64, 64, 0));
    aza_free(&s);
  }
  CHECK(true);
}

int main(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  RUN(structure);
  RUN(shapes);
  RUN(painting);
  RUN(paint_servers);
  RUN(masking);
  RUN(text);
  RUN(filters);
  RUN(sizes);
  RUN(broken);
  RUN(hostile);
  return DONE();
}
