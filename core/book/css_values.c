// What a declaration says. A value CSS wouldn't take is left out, so that what it would have replaced stands.
#include <pthread.h>
#include <stdlib.h>

#include "base/unicode.h"
#include "css_inside.h"

// ---- pieces of text -------------------------------------------------------------------------------

const uint8_t css_stops[256] = {['"'] = STOP_QUOTE, ['\''] = STOP_QUOTE, ['\\'] = STOP_QUOTE, ['{'] = STOP_BLOCK, ['}'] = STOP_BLOCK, [';'] = STOP_BLOCK, ['/'] = STOP_SLASH,
    [':'] = STOP_PAIR, ['('] = STOP_PAIR, ['!'] = STOP_PAIR};

AzaStr css_trim(AzaStr s) {
  while (s.length && css_blank(s.at[0])) s.at++, s.length--;
  while (s.length && css_blank(s.at[s.length - 1])) s.length--;
  return s;
}

bool css_is(AzaStr s, const char *word) {
  for (size_t k = 0; k < s.length; k++) if (css_small(s.at[k]) != word[k] || !word[k]) return false;
  return !word[s.length];
}

static inline bool begins(AzaStr s, const char *with) {
  size_t length = strlen(with);
  return s.length >= length && css_small(s.at[0]) == with[0] && css_is((AzaStr){s.at, length}, with);
}

static bool holds(AzaStr s, const char *word) {
  for (size_t length = strlen(word); s.length >= length; s = aza_from(s, 1)) if (begins(s, word)) return true;
  return false;
}

size_t css_step(AzaStr css, size_t at) {
  char c = css.at[at++];
  if (c == '\\') at++;
  if (c != '"' && c != '\'') return at < css.length ? at : css.length;
  // A string the sheet never ends stops at its line.
  while (at < css.length && css.at[at] != c && css.at[at] != '\n') at += css.at[at] == '\\' ? 2 : 1;
  return at + 1 < css.length ? at + 1 : css.length;
}

static int hex_of(char c) { return c >= '0' && c <= '9' ? c - '0' : css_small(c) >= 'a' && css_small(c) <= 'f' ? css_small(c) - 'a' + 10 : -1; }

void css_unescape(AzaBuf *out, AzaStr s) {
  for (size_t k = 0; k < s.length;) {
    if (s.at[k] != '\\') { aza_add_byte(out, (uint8_t)s.at[k++]); continue; }
    if (++k >= s.length) return;
    uint32_t c = 0;
    size_t from = k;
    while (k < s.length && k - from < 6 && hex_of(s.at[k]) >= 0) c = c << 4 | (uint32_t)hex_of(s.at[k++]);
    if (k > from) {
      aza_add_char(out, c == 0 || c > 0x10ffff || (c >= 0xd800 && c < 0xe000) ? 0xfffd : c);
      if (k < s.length && css_blank(s.at[k])) k++;
    } else if (s.at[k] == '\n') {
      k++;                                                      // a string that goes on in the next line
    } else {
      aza_add_byte(out, (uint8_t)s.at[k++]);
    }
  }
}

static AzaStr unquoted(AzaStr s) {
  s = css_trim(s);
  while (s.length && (s.at[0] == '"' || s.at[0] == '\'' || css_blank(s.at[0]))) s.at++, s.length--;
  while (s.length && (s.at[s.length - 1] == '"' || s.at[s.length - 1] == '\'' || css_blank(s.at[s.length - 1]))) s.length--;
  return s;
}

AzaStr css_url(AzaStr s) {
  for (; s.length >= 4; s = aza_from(s, 1)) {
    if (!begins(s, "url(")) continue;
    s = aza_from(s, 4);
    size_t end = 0;
    while (end < s.length && s.at[end] != ')') end = css_step(s, end);
    return unquoted(aza_upto(s, end));
  }
  return AZA_NONE;
}

bool css_next_pair(AzaStr *block, CssPair *out) {
  AzaStr css = *block;
  for (size_t i = 0; i < css.length;) {
    size_t start = i, colon = SIZE_MAX, bang = SIZE_MAX;
    while ((i = css_run(css, i, STOP_QUOTE | STOP_BLOCK | STOP_PAIR)) < css.length && css.at[i] != ';') {
      char c = css.at[i];
      if (c == ':' && colon == SIZE_MAX) colon = i;
      if (c == '!') bang = i;
      // An address of `data:` holds semicolons.
      if (c == '(') while (i < css.length && css.at[i] != ')') i = css_step(css, i);
      else if (c == '\\' || c == '"' || c == '\'') i = css_step(css, i);
      else i++;
    }
    size_t end = i++;
    if (colon == SIZE_MAX) continue;
    out->name = css_trim((AzaStr){css.at + start, colon - start});
    out->important = bang != SIZE_MAX && bang > colon && css_is(css_trim((AzaStr){css.at + bang + 1, end - bang - 1}), "important");
    if (out->important) end = bang;
    out->value = css_trim((AzaStr){css.at + colon + 1, end - colon - 1});
    if (!out->name.length || !out->value.length) continue;
    *block = aza_from(css, i);
    return true;
  }
  *block = (AzaStr){css.at, 0};
  return false;
}

// ---- pieces of a value ----------------------------------------------------------------------------

typedef struct { AzaStr text; char mark; } Piece;               // mark: the comma or slash it is, or `(` for a function, `"` for a string, or 0
// The next one, between white space.
static bool next_piece(AzaStr *rest, Piece *out) {
  AzaStr s = css_trim(*rest);
  if (!s.length) return false;
  size_t end = 0;
  out->mark = 0;
  if (s.at[0] == ',' || s.at[0] == '/') {
    out->mark = s.at[0];
    end = 1;
  } else if (s.at[0] == '"' || s.at[0] == '\'') {
    out->mark = '"';
    end = css_step(s, 0);
  } else {
    while (end < s.length && !css_blank(s.at[end]) && s.at[end] != ',' && s.at[end] != '/' && s.at[end] != '"' && s.at[end] != '\'') {
      if (s.at[end] != '(') { end = css_step(s, end); continue; }
      // To its own bracket, whatever is in it.
      out->mark = '(';
      int32_t deep = 0;
      while (end < s.length) {
        deep += s.at[end] == '(' ? 1 : s.at[end] == ')' ? -1 : 0;
        end = css_step(s, end);
        if (!deep) break;
      }
    }
  }
  out->text = aza_upto(s, end);
  *rest = aza_from(s, end);
  return true;
}

// A number at the front. How many bytes it takes, or 0.
static size_t number_of(AzaStr s, double *out) {
  static const double TENS[] = {1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
  size_t k = 0;
  bool minus = s.length && s.at[0] == '-', any = false;
  if (s.length && (s.at[0] == '-' || s.at[0] == '+')) k++;
  uint64_t digits = 0;
  int32_t tens = 0;
  for (bool after = false; k < s.length; k++) {
    char c = s.at[k];
    if (c == '.' && !after) { after = true; continue; }
    if (c < '0' || c > '9') break;
    any = true;
    if (digits < UINT64_MAX / 1000) digits = digits * 10 + (uint64_t)(c - '0'), tens -= after;
    else tens += !after;
  }
  if (!any) return 0;
  size_t e = k + 1;
  if (k < s.length && css_small(s.at[k]) == 'e' && e < s.length) {
    bool down = s.at[e] == '-';
    if (s.at[e] == '-' || s.at[e] == '+') e++;
    int32_t power = 0;
    size_t from = e;
    for (; e < s.length && s.at[e] >= '0' && s.at[e] <= '9'; e++) if (power < 1000) power = power * 10 + (s.at[e] - '0');
    if (e > from) tens += down ? -power : power, k = e;
  }
  double n = (double)digits;
  for (; tens > 0 && n < 1e300 && n != 0; tens -= tens > 22 ? 22 : tens) n *= TENS[tens > 22 ? 22 : tens];
  for (; tens < 0 && n != 0; tens += tens < -22 ? 22 : -tens) n /= TENS[tens < -22 ? 22 : -tens];
  *out = minus ? -n : n;
  return k;
}

static CssValue length_value(double number, CssUnit unit) { return (CssValue){.kind = CSS_LENGTH, .number = (float)number, .unit = unit}; }
static CssValue word_value(CssWord word) { return (CssValue){.kind = CSS_WORD, .word = word}; }

// Pixels and points go by a browser's 16 px: the reader's size is the book's.
static bool length_of(AzaStr s, CssValue *out) {
  static const struct { const char *text; CssUnit unit; float times; } UNITS[] = {
    {"em", CSS_EM, 1}, {"px", CSS_PIXEL, 1}, {"%", CSS_PERCENT, 1}, {"pt", CSS_PIXEL, 16.0f / 12}, {"rem", CSS_REM, 1}, {"ex", CSS_EM, 0.5f}, {"ch", CSS_EM, 0.5f},
    {"pc", CSS_PIXEL, 16}, {"mm", CSS_PIXEL, (float)(96 / 25.4)}, {"cm", CSS_PIXEL, (float)(96 / 2.54)}, {"in", CSS_PIXEL, 96}, {"q", CSS_PIXEL, (float)(96 / 101.6)},
    {"ic", CSS_EM, 1},
  };
  double n;
  size_t used = number_of(s, &n);
  if (!used || n > 1e9 || n < -1e9) return false;
  AzaStr unit = aza_from(s, used);
  if (!unit.length) { *out = length_value(0, CSS_EM); return n == 0; }
  for (size_t k = 0; k < sizeof UNITS / sizeof *UNITS; k++) {
    if (!css_is(unit, UNITS[k].text)) continue;
    *out = length_value((float)n * UNITS[k].times, UNITS[k].unit);
    return true;
  }
  return false;
}

typedef struct { const char *text; CssWord word; } Choice;       // the last of a list has no text
static bool choice_of(AzaStr s, const Choice *list, CssWord *out) {
  for (; list->text; list++) if (css_is(s, list->text)) { *out = list->word; return true; }
  return false;
}

// ---- colours --------------------------------------------------------------------------------------

// By their names.
static const struct { char name[21]; uint32_t rgb; } COLORS[] = {
  {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4}, {"azure", 0xf0ffff}, {"beige", 0xf5f5dc}, {"bisque", 0xffe4c4},
  {"black", 0x000000}, {"blanchedalmond", 0xffebcd}, {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a}, {"burlywood", 0xdeb887}, {"cadetblue", 0x5f9ea0},
  {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e}, {"coral", 0xff7f50}, {"cornflowerblue", 0x6495ed}, {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c}, {"cyan", 0x00ffff},
  {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b}, {"darkgray", 0xa9a9a9}, {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9}, {"darkkhaki", 0xbdb76b},
  {"darkmagenta", 0x8b008b}, {"darkolivegreen", 0x556b2f}, {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc}, {"darkred", 0x8b0000}, {"darksalmon", 0xe9967a},
  {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b}, {"darkslategray", 0x2f4f4f}, {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1}, {"darkviolet", 0x9400d3},
  {"deeppink", 0xff1493}, {"deepskyblue", 0x00bfff}, {"dimgray", 0x696969}, {"dimgrey", 0x696969}, {"dodgerblue", 0x1e90ff}, {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0},
  {"forestgreen", 0x228b22}, {"fuchsia", 0xff00ff}, {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff}, {"gold", 0xffd700}, {"goldenrod", 0xdaa520}, {"gray", 0x808080},
  {"green", 0x008000}, {"greenyellow", 0xadff2f}, {"grey", 0x808080}, {"honeydew", 0xf0fff0}, {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c}, {"indigo", 0x4b0082},
  {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"lavender", 0xe6e6fa}, {"lavenderblush", 0xfff0f5}, {"lawngreen", 0x7cfc00}, {"lemonchiffon", 0xfffacd}, {"lightblue", 0xadd8e6},
  {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrodyellow", 0xfafad2}, {"lightgray", 0xd3d3d3}, {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3},
  {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a}, {"lightseagreen", 0x20b2aa}, {"lightskyblue", 0x87cefa}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899},
  {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0}, {"lime", 0x00ff00}, {"limegreen", 0x32cd32}, {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0x800000},
  {"mediumaquamarine", 0x66cdaa}, {"mediumblue", 0x0000cd}, {"mediumorchid", 0xba55d3}, {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371}, {"mediumslateblue", 0x7b68ee},
  {"mediumspringgreen", 0x00fa9a}, {"mediumturquoise", 0x48d1cc}, {"mediumvioletred", 0xc71585}, {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa}, {"mistyrose", 0xffe4e1},
  {"moccasin", 0xffe4b5}, {"navajowhite", 0xffdead}, {"navy", 0x000080}, {"oldlace", 0xfdf5e6}, {"olive", 0x808000}, {"olivedrab", 0x6b8e23}, {"orange", 0xffa500},
  {"orangered", 0xff4500}, {"orchid", 0xda70d6}, {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98}, {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093},
  {"papayawhip", 0xffefd5}, {"peachpuff", 0xffdab9}, {"peru", 0xcd853f}, {"pink", 0xffc0cb}, {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0x800080},
  {"rebeccapurple", 0x663399}, {"red", 0xff0000}, {"rosybrown", 0xbc8f8f}, {"royalblue", 0x4169e1}, {"saddlebrown", 0x8b4513}, {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460},
  {"seagreen", 0x2e8b57}, {"seashell", 0xfff5ee}, {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb}, {"slateblue", 0x6a5acd}, {"slategray", 0x708090},
  {"slategrey", 0x708090}, {"snow", 0xfffafa}, {"springgreen", 0x00ff7f}, {"steelblue", 0x4682b4}, {"tan", 0xd2b48c}, {"teal", 0x008080}, {"thistle", 0xd8bfd8},
  {"tomato", 0xff6347}, {"turquoise", 0x40e0d0}, {"violet", 0xee82ee}, {"wheat", 0xf5deb3}, {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5}, {"yellow", 0xffff00},
  {"yellowgreen", 0x9acd32},
};

// The text's own colour, whatever it is; Word's name for it too.
static bool own_color(AzaStr s) { return css_is(s, "currentcolor") || css_is(s, "windowtext"); }

static double bound(double n, double most) { return n > 0 ? n < most ? n : most : 0; }
static uint32_t byte_of(double n) { return (uint32_t)(bound(n, 255) + 0.5); }

static bool color_of(AzaStr s, CssValue *out) {
  uint32_t rgb = 0, alpha = 255;
  if (!s.length) return false;
  if (s.at[0] == '#') {
    uint32_t n = 0;
    for (size_t k = 1; k < s.length; k++) {
      int digit = hex_of(s.at[k]);
      if (digit < 0 || k > 8) return false;
      n = n << 4 | (uint32_t)digit;
    }
    if (s.length == 4 || s.length == 5) {
      // Each digit twice.
      uint32_t each = s.length == 5 ? n : n << 4 | 15;
      rgb = (each >> 12 & 15) * 17 << 16 | (each >> 8 & 15) * 17 << 8 | (each >> 4 & 15) * 17, alpha = (each & 15) * 17;
    } else if (s.length == 7) {
      rgb = n;
    } else if (s.length == 9) {
      rgb = n >> 8, alpha = n & 255;
    } else {
      return false;
    }
  } else if (begins(s, "rgb") || begins(s, "hsl")) {
    bool hue = css_small(s.at[0]) == 'h';
    s = aza_from(s, 3);
    if (s.length && css_small(s.at[0]) == 'a') s = aza_from(s, 1);
    if (!s.length || s.at[0] != '(') return false;
    s = aza_from(s, 1);
    double part[4] = {0, 0, 0, 1};
    int32_t count = 0;
    while (s.length && s.at[0] != ')') {
      char c = s.at[0];
      if (css_blank(c) || c == ',' || c == '/') { s = aza_from(s, 1); continue; }
      double n;
      size_t used = number_of(s, &n);
      if (!used || count == 4) return false;
      s = aza_from(s, used);
      bool percent = s.length && s.at[0] == '%';
      if (percent) s = aza_from(s, 1);
      else if (s.length >= 3 && begins(s, "deg")) s = aza_from(s, 3);
      part[count] = count == 3 || (hue && count) ? percent || hue * (count < 3) ? n / 100 : n : percent && !hue ? n * 255 / 100 : n;
      count++;
    }
    if (count < 3) return false;
    if (hue) {
      double h = part[0] / 360, strength = bound(part[1], 1), light = bound(part[2], 1);
      if (h > 1e6 || h < -1e6) return false;
      h -= (double)(int64_t)h;
      if (h < 0) h += 1;
      double high = light < 0.5 ? light * (1 + strength) : light + strength - light * strength, low = 2 * light - high;
      for (int32_t k = 0; k < 3; k++) {
        double at = h + (k == 0 ? 1.0 / 3 : k == 2 ? -1.0 / 3 : 0);
        at += at < 0 ? 1 : at > 1 ? -1 : 0;
        part[k] = 255 * (at < 1.0 / 6 ? low + (high - low) * 6 * at : at < 0.5 ? high : at < 2.0 / 3 ? low + (high - low) * (2.0 / 3 - at) * 6 : low);
      }
    }
    rgb = byte_of(part[0]) << 16 | byte_of(part[1]) << 8 | byte_of(part[2]);
    alpha = byte_of(bound(part[3], 1) * 255);
  } else if (css_is(s, "transparent")) {
    alpha = 0;
  } else {
    int32_t from = 0, to = sizeof COLORS / sizeof *COLORS;
    while (from < to) {
      int32_t k = (from + to) / 2, order = 0;
      size_t i = 0;
      while (!order && i < s.length && COLORS[k].name[i]) order = css_small(s.at[i]) - COLORS[k].name[i], i++;
      if (!order) order = i < s.length ? 1 : COLORS[k].name[i] ? -1 : 0;
      if (!order) { rgb = COLORS[k].rgb; break; }
      if (order > 0) from = k + 1;
      else to = k;
    }
    if (from >= to) return false;
  }
  *out = alpha ? (CssValue){.kind = CSS_RGB, .rgb = alpha << 24 | rgb} : word_value(CSS_TRANSPARENT);
  return true;
}

// ---- properties -----------------------------------------------------------------------------------

typedef enum { ONE, SIDES, DISPLAY, WEIGHT, DECORATION, FAMILY, INDENT, TRANSFORM, LIST, BACKGROUND, EDGES, EDGE, EDGE_COLOR, EMPHASIS, FONT, CONTENT, CAPITAL, VARIANT } How;
enum { LENGTHS = 1, AUTO_NONE = 2, NUMBERS = 4, POSITIVE = 8, SCREEN = 16, NOT_ZERO = 32, COLORED = 64, STRINGS = 128 };   // what ONE takes beside its words
typedef struct {
  const char *name;
  How how;
  uint8_t first, count;                                         // the properties it speaks of
  uint8_t takes;
  const Choice *words;
  const char *initial;
} Property;

#define WORDS(name, ...) static const Choice name[] = {__VA_ARGS__, {NULL, 0}}
WORDS(DISPLAYS, {"none", CSS_NONE}, {"block", CSS_BLOCK}, {"inline", CSS_INLINE}, {"inline-block", CSS_INLINE_BLOCK}, {"list-item", CSS_LIST_ITEM}, {"table", CSS_TABLE},
      {"table-row", CSS_TABLE_ROW}, {"table-cell", CSS_TABLE_CELL}, {"table-row-group", CSS_TABLE_PART}, {"table-header-group", CSS_TABLE_PART},
      {"table-footer-group", CSS_TABLE_PART}, {"table-column", CSS_TABLE_PART}, {"table-column-group", CSS_TABLE_PART}, {"table-caption", CSS_TABLE_CAPTION}, {"ruby", CSS_RUBY},
      {"ruby-text", CSS_RUBY_TEXT}, {"ruby-base", CSS_INLINE}, {"ruby-base-container", CSS_INLINE}, {"ruby-text-container", CSS_INLINE}, {"inline-table", CSS_INLINE_BLOCK},
      {"inline-flex", CSS_INLINE_BLOCK}, {"inline-grid", CSS_INLINE_BLOCK}, {"flex", CSS_FLEX}, {"grid", CSS_FLEX}, {"flow-root", CSS_BLOCK}, {"flow", CSS_BLOCK},
      {"contents", CSS_INLINE}, {"run-in", CSS_INLINE}, {"compact", CSS_BLOCK}, {"-webkit-box", CSS_FLEX}, {"-webkit-flex", CSS_FLEX}, {"-webkit-inline-box", CSS_INLINE_BLOCK});
WORDS(SEEN, {"visible", CSS_SHOWN}, {"hidden", CSS_HIDDEN}, {"collapse", CSS_HIDDEN});
WORDS(SIZES, {"medium", CSS_MEDIUM}, {"small", CSS_SMALL}, {"smaller", CSS_SMALLER}, {"large", CSS_LARGE}, {"larger", CSS_LARGER}, {"x-small", CSS_X_SMALL},
      {"xx-small", CSS_XX_SMALL}, {"x-large", CSS_X_LARGE}, {"xx-large", CSS_XX_LARGE}, {"xxx-large", CSS_XXX_LARGE});
WORDS(WEIGHTS, {"bold", CSS_BOLD}, {"normal", CSS_NORMAL}, {"bolder", CSS_BOLD}, {"lighter", CSS_NORMAL});
WORDS(SLANTS, {"italic", CSS_ITALIC}, {"normal", CSS_NORMAL}, {"oblique", CSS_ITALIC});
WORDS(CASES, {"uppercase", CSS_UPPERCASE}, {"none", CSS_NORMAL}, {"lowercase", CSS_LOWERCASE}, {"capitalize", CSS_CAPITALIZE}, {"full-width", CSS_NORMAL},
      {"full-size-kana", CSS_NORMAL});
WORDS(HEIGHTS, {"super", CSS_RAISED}, {"sub", CSS_LOWERED}, {"baseline", CSS_BASELINE}, {"top", CSS_TOP}, {"middle", CSS_MIDDLE}, {"bottom", CSS_BOTTOM}, {"text-top", CSS_TOP},
      {"text-bottom", CSS_BOTTOM});
WORDS(ALIGNS, {"left", CSS_LEFT}, {"center", CSS_CENTER}, {"justify", CSS_JUSTIFY}, {"right", CSS_RIGHT}, {"start", CSS_START}, {"end", CSS_END}, {"-webkit-center", CSS_CENTER},
      {"-webkit-left", CSS_LEFT}, {"-webkit-right", CSS_RIGHT}, {"justify-all", CSS_JUSTIFY});
WORDS(SPACES, {"normal", CSS_NORMAL}, {"nowrap", CSS_NOWRAP}, {"pre", CSS_PRE}, {"pre-wrap", CSS_PRE}, {"pre-line", CSS_PRE_LINE}, {"break-spaces", CSS_PRE});
WORDS(WAYS, {"ltr", CSS_LTR}, {"rtl", CSS_RTL});
WORDS(MARKS, {"none", CSS_NONE}, {"disc", CSS_BULLET}, {"circle", CSS_CIRCLE}, {"square", CSS_SQUARE}, {"decimal", CSS_DECIMAL}, {"decimal-leading-zero", CSS_DECIMAL},
      {"lower-roman", CSS_ROMAN}, {"upper-roman", CSS_UPPER_ROMAN}, {"lower-alpha", CSS_ALPHA}, {"upper-alpha", CSS_UPPER_ALPHA}, {"lower-latin", CSS_ALPHA},
      {"upper-latin", CSS_UPPER_ALPHA}, {"lower-greek", CSS_DECIMAL}, {"armenian", CSS_DECIMAL}, {"georgian", CSS_DECIMAL}, {"hebrew", CSS_DECIMAL},
      {"cjk-ideographic", CSS_DECIMAL}, {"cjk-decimal", CSS_DECIMAL}, {"hiragana", CSS_DECIMAL}, {"katakana", CSS_DECIMAL}, {"hiragana-iroha", CSS_DECIMAL},
      {"katakana-iroha", CSS_DECIMAL}, {"japanese-informal", CSS_DECIMAL}, {"simp-chinese-informal", CSS_DECIMAL}, {"trad-chinese-informal", CSS_DECIMAL});
WORDS(NORMALS, {"normal", CSS_NORMAL});
WORDS(WIDTHS, {"auto", CSS_AUTO}, {"none", CSS_NONE}, {"min-content", CSS_AUTO}, {"max-content", CSS_AUTO}, {"fit-content", CSS_AUTO});
WORDS(FLOATS, {"left", CSS_LEFT}, {"right", CSS_RIGHT}, {"none", CSS_NONE}, {"both", CSS_BOTH}, {"inline-start", CSS_LEFT}, {"inline-end", CSS_RIGHT});
WORDS(WRITINGS, {"horizontal-tb", CSS_NORMAL}, {"vertical-rl", CSS_VERTICAL_RL}, {"vertical-lr", CSS_VERTICAL_LR}, {"tb-rl", CSS_VERTICAL_RL}, {"tb-lr", CSS_VERTICAL_LR},
      {"tb", CSS_VERTICAL_RL}, {"lr-tb", CSS_NORMAL}, {"rl-tb", CSS_NORMAL}, {"lr", CSS_NORMAL}, {"rl", CSS_NORMAL}, {"sideways-rl", CSS_VERTICAL_RL},
      {"sideways-lr", CSS_VERTICAL_LR});
WORDS(TURNS, {"mixed", CSS_NORMAL}, {"upright", CSS_UPRIGHT}, {"sideways", CSS_SIDEWAYS}, {"vertical-right", CSS_NORMAL}, {"sideways-right", CSS_SIDEWAYS},
      {"rotate-right", CSS_SIDEWAYS});
WORDS(COMBINES, {"none", CSS_NONE}, {"all", CSS_ALL}, {"horizontal", CSS_ALL}, {"digits", CSS_ALL});
WORDS(READINGS, {"over", CSS_OVER}, {"under", CSS_UNDER}, {"before", CSS_OVER}, {"after", CSS_UNDER}, {"alternate", CSS_OVER}, {"inter-character", CSS_OVER});
WORDS(JOINS, {"collapse", CSS_JOINED}, {"separate", CSS_NONE});
WORDS(BREAKS, {"auto", CSS_AUTO}, {"always", CSS_ALWAYS}, {"page", CSS_ALWAYS}, {"left", CSS_ALWAYS}, {"right", CSS_ALWAYS}, {"recto", CSS_ALWAYS}, {"verso", CSS_ALWAYS},
      {"all", CSS_ALWAYS}, {"avoid", CSS_AVOID}, {"avoid-page", CSS_AVOID}, {"column", CSS_AUTO}, {"avoid-column", CSS_AUTO});
WORDS(HYPHENS, {"auto", CSS_AUTO}, {"none", CSS_NONE}, {"manual", CSS_NORMAL});
WORDS(EDGE_STYLES, {"none", CSS_NONE}, {"hidden", CSS_NONE}, {"solid", CSS_SHOWN}, {"dotted", CSS_SHOWN}, {"dashed", CSS_SHOWN}, {"double", CSS_SHOWN}, {"groove", CSS_SHOWN},
      {"ridge", CSS_SHOWN}, {"inset", CSS_SHOWN}, {"outset", CSS_SHOWN});
WORDS(POSITIONS, {"static", CSS_NORMAL}, {"relative", CSS_NORMAL}, {"sticky", CSS_NORMAL}, {"absolute", CSS_AWAY}, {"fixed", CSS_AWAY});
WORDS(EMPHASES, {"none", CSS_NONE}, {"filled", CSS_DOTS}, {"open", CSS_DOTS}, {"dot", CSS_DOTS}, {"circle", CSS_DOTS}, {"double-circle", CSS_DOTS}, {"triangle", CSS_DOTS},
      {"sesame", CSS_SESAME});

#define BREAK_AT(name, property) {name, ONE, property, 1, 0, BREAKS, "auto"}
#define MARGIN(name, side) {name, ONE, CSS_MARGIN_TOP + side, 1, LENGTHS | AUTO_NONE, NULL, "0"}
#define PADDING(name, side) {name, ONE, CSS_PADDING_TOP + side, 1, LENGTHS | AUTO_NONE, NULL, "0"}
// `-webkit-` and `-epub-` are taken off first.
static const Property PROPERTIES[] = {
  {"background", BACKGROUND, CSS_BACKGROUND, 1, 0, NULL, "none"},
  {"background-color", ONE, CSS_BACKGROUND, 1, COLORED, NULL, "transparent"},
  {"border", EDGES, CSS_THICK, 4, 0, NULL, "none"},
  {"border-bottom", EDGES, CSS_THICK + 2, 1, 0, NULL, "none"},
  {"border-bottom-color", EDGE_COLOR, CSS_COLOR_BOTTOM, 1, 0, NULL, NULL},
  {"border-bottom-style", EDGE, CSS_EDGE + 2, 1, 0, EDGE_STYLES, "none"},
  {"border-bottom-width", EDGE, CSS_THICK + 2, 1, LENGTHS, NULL, "medium"},
  {"border-collapse", ONE, CSS_COLLAPSE, 1, 0, JOINS, "separate"},
  {"border-color", EDGE_COLOR, CSS_COLOR_TOP, 4, 0, NULL, NULL},
  {"border-left", EDGES, CSS_THICK + 3, 1, 0, NULL, "none"},
  {"border-left-color", EDGE_COLOR, CSS_COLOR_LEFT, 1, 0, NULL, NULL},
  {"border-left-style", EDGE, CSS_EDGE + 3, 1, 0, EDGE_STYLES, "none"},
  {"border-left-width", EDGE, CSS_THICK + 3, 1, LENGTHS, NULL, "medium"},
  {"border-right", EDGES, CSS_THICK + 1, 1, 0, NULL, "none"},
  {"border-right-color", EDGE_COLOR, CSS_COLOR_RIGHT, 1, 0, NULL, NULL},
  {"border-right-style", EDGE, CSS_EDGE + 1, 1, 0, EDGE_STYLES, "none"},
  {"border-right-width", EDGE, CSS_THICK + 1, 1, LENGTHS, NULL, "medium"},
  {"border-style", EDGE, CSS_EDGE, 4, 0, EDGE_STYLES, "none"},
  {"border-top", EDGES, CSS_THICK, 1, 0, NULL, "none"},
  {"border-top-color", EDGE_COLOR, CSS_COLOR_TOP, 1, 0, NULL, NULL},
  {"border-top-style", EDGE, CSS_EDGE, 1, 0, EDGE_STYLES, "none"},
  {"border-top-width", EDGE, CSS_THICK, 1, LENGTHS, NULL, "medium"},
  {"border-width", EDGE, CSS_THICK, 4, LENGTHS, NULL, "medium"},
  BREAK_AT("break-after", CSS_BREAK_AFTER),
  BREAK_AT("break-before", CSS_BREAK_BEFORE),
  BREAK_AT("break-inside", CSS_BREAK_INSIDE),
  {"clear", ONE, CSS_CLEAR, 1, 0, FLOATS, "none"},
  {"color", ONE, CSS_COLOR, 1, COLORED, NULL, NULL},
  {"content", CONTENT, CSS_CONTENT, 1, 0, NULL, "none"},
  {"direction", ONE, CSS_DIRECTION, 1, 0, WAYS, "ltr"},
  {"display", DISPLAY, CSS_DISPLAY, 1, 0, DISPLAYS, "inline"},
  {"float", ONE, CSS_FLOAT, 1, 0, FLOATS, "none"},
  {"font", FONT, CSS_SIZE, 1, 0, NULL, NULL},
  {"font-family", FAMILY, CSS_FAMILY, 1, 0, NULL, NULL},
  {"font-size", ONE, CSS_SIZE, 1, LENGTHS | POSITIVE | NOT_ZERO, SIZES, "medium"},
  {"font-style", ONE, CSS_STYLE, 1, 0, SLANTS, "normal"},
  {"font-variant", VARIANT, CSS_VARIANT, 1, 0, NULL, "normal"},
  {"font-variant-caps", VARIANT, CSS_VARIANT, 1, 0, NULL, "normal"},
  {"font-weight", WEIGHT, CSS_WEIGHT, 1, 0, WEIGHTS, "normal"},
  {"height", ONE, CSS_HEIGHT, 1, LENGTHS | POSITIVE | SCREEN, WIDTHS, "auto"},
  {"hyphens", ONE, CSS_HYPHENS, 1, 0, HYPHENS, "manual"},
  {"initial-letter", CAPITAL, CSS_CAPITAL, 1, 0, NORMALS, "normal"},
  {"letter-spacing", ONE, CSS_LETTERS, 1, LENGTHS | AUTO_NONE, NULL, "0"},
  {"line-height", ONE, CSS_LEADING, 1, LENGTHS | NUMBERS | POSITIVE, NORMALS, "normal"},
  {"list-style", LIST, CSS_LIST_STYLE, 1, 0, MARKS, "disc"},
  {"list-style-type", ONE, CSS_LIST_STYLE, 1, STRINGS, MARKS, "disc"},
  {"margin", SIDES, CSS_MARGIN_TOP, 4, 0, NULL, "0"},
  MARGIN("margin-after", 2), MARGIN("margin-before", 0),
  {"margin-block", SIDES, CSS_MARGIN_TOP, 2, 0, NULL, "0"},
  MARGIN("margin-block-end", 2), MARGIN("margin-block-start", 0), MARGIN("margin-bottom", 2), MARGIN("margin-end", 1),
  {"margin-inline", SIDES, CSS_MARGIN_RIGHT, 2, 0, NULL, "0"},
  MARGIN("margin-inline-end", 1), MARGIN("margin-inline-start", 3), MARGIN("margin-left", 3), MARGIN("margin-right", 1), MARGIN("margin-start", 3), MARGIN("margin-top", 0),
  {"max-height", ONE, CSS_MAX_HEIGHT, 1, LENGTHS | POSITIVE | SCREEN, WIDTHS, "none"},
  {"max-width", ONE, CSS_MAX_WIDTH, 1, LENGTHS | POSITIVE | SCREEN, WIDTHS, "none"},
  {"padding", SIDES, CSS_PADDING_TOP, 4, 0, NULL, "0"},
  PADDING("padding-after", 2), PADDING("padding-before", 0),
  {"padding-block", SIDES, CSS_PADDING_TOP, 2, 0, NULL, "0"},
  PADDING("padding-block-end", 2), PADDING("padding-block-start", 0), PADDING("padding-bottom", 2), PADDING("padding-end", 1),
  {"padding-inline", SIDES, CSS_PADDING_RIGHT, 2, 0, NULL, "0"},
  PADDING("padding-inline-end", 1), PADDING("padding-inline-start", 3), PADDING("padding-left", 3), PADDING("padding-right", 1), PADDING("padding-start", 3),
      PADDING("padding-top", 0),
  BREAK_AT("page-break-after", CSS_BREAK_AFTER),
  BREAK_AT("page-break-before", CSS_BREAK_BEFORE),
  BREAK_AT("page-break-inside", CSS_BREAK_INSIDE),
  {"position", ONE, CSS_POSITION, 1, 0, POSITIONS, "static"},
  {"ruby-position", ONE, CSS_RUBY_POSITION, 1, 0, READINGS, "over"},
  {"text-align", ONE, CSS_ALIGN, 1, 0, ALIGNS, "start"},
  {"text-combine", ONE, CSS_COMBINE, 1, 0, COMBINES, "none"},
  {"text-combine-upright", ONE, CSS_COMBINE, 1, 0, COMBINES, "none"},
  {"text-decoration", DECORATION, CSS_DECORATION, 1, 0, NULL, "none"},
  {"text-decoration-line", DECORATION, CSS_DECORATION, 1, 0, NULL, "none"},
  {"text-emphasis", EMPHASIS, CSS_EMPHASIS, 1, 0, EMPHASES, "none"},
  {"text-emphasis-style", EMPHASIS, CSS_EMPHASIS, 1, 0, EMPHASES, "none"},
  {"text-indent", INDENT, CSS_INDENT, 1, 0, NULL, "0"},
  {"text-orientation", ONE, CSS_ORIENTATION, 1, 0, TURNS, "mixed"},
  {"text-transform", TRANSFORM, CSS_TRANSFORM, 1, 0, CASES, "none"},
  {"vertical-align", ONE, CSS_VERTICAL, 1, LENGTHS, HEIGHTS, "baseline"},
  {"visibility", ONE, CSS_VISIBILITY, 1, 0, SEEN, "visible"},
  {"white-space", ONE, CSS_SPACE, 1, 0, SPACES, "normal"},
  {"width", ONE, CSS_WIDTH, 1, LENGTHS | POSITIVE | SCREEN, WIDTHS, "auto"},
  {"word-spacing", ONE, CSS_WORDS, 1, LENGTHS | AUTO_NONE, NULL, "0"},
  {"writing-mode", ONE, CSS_WRITING, 1, 0, WRITINGS, "horizontal-tb"},
};

// Which of them has such a length and such letters at its ends and in its middle: a place in a table twice as large as it need be, and the ones after it.
enum { PROPERTY_ROOM = 256 };
static uint8_t property_table[PROPERTY_ROOM];                   // its number and 1, or 0
static uint32_t property_place(AzaStr name) {
  uint32_t h = (uint32_t)name.length;
  h = h * 31 + (uint8_t)css_small(name.at[0]);
  h = h * 31 + (uint8_t)css_small(name.at[name.length / 2]);
  h = h * 31 + (uint8_t)css_small(name.at[name.length - 1]);
  h = h * 31 + (uint8_t)css_small(name.at[name.length * 3 / 4]);
  return (h ^ h >> 8) % PROPERTY_ROOM;
}
static void make_property_table(void) {
  for (size_t k = 0; k < sizeof PROPERTIES / sizeof *PROPERTIES; k++) {
    uint32_t at = property_place(aza_str(PROPERTIES[k].name));
    while (property_table[at]) at = (at + 1) % PROPERTY_ROOM;
    property_table[at] = (uint8_t)(k + 1);
  }
}

static const Property *property_of(AzaStr name) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, make_property_table);
  if (begins(name, "-webkit-")) name = aza_from(name, 8);
  else if (begins(name, "-epub-")) name = aza_from(name, 6);
  if (!name.length) return NULL;
  for (uint32_t at = property_place(name); property_table[at]; at = (at + 1) % PROPERTY_ROOM) {
    const Property *p = &PROPERTIES[property_table[at] - 1];
    if (css_is(name, p->name)) return p;
  }
  return NULL;
}

typedef struct { ReadSheet *sheet; CssSaids *out; bool important; } Say;
static void say(const Say *s, int32_t property, CssValue value) {
  AZA_PUSH(s->out, ((CssSaid){(uint8_t)property, s->important, value}));
}

// A length, or the words that stand for none.
static bool room_of(AzaStr s, CssValue *out, bool margin) {
  if (length_of(s, out)) return true;
  if (css_is(s, "auto")) { *out = length_value(0, margin ? CSS_NUMBER : CSS_EM); return true; }
  if (css_is(s, "none") || css_is(s, "normal")) { *out = length_value(0, CSS_EM); return true; }
  return false;
}

static bool thickness_of(AzaStr s, CssValue *out) {
  double pixels = css_is(s, "thin") ? 1 : css_is(s, "medium") ? 3 : css_is(s, "thick") ? 5 : 0;
  if (pixels > 0) { *out = length_value(pixels, CSS_PIXEL); return true; }
  return length_of(s, out) && out->number >= 0;
}

static void say_families(const Say *s, AzaStr value) {
  AzaBuf text = {0};
  AZA_LIST(size_t) ends = {0};
  for (size_t from = 0; from <= value.length;) {
    size_t end = from;
    while (end < value.length && value.at[end] != ',') end = css_step(value, end);
    AzaStr one = unquoted((AzaStr){value.at + from, end - from});
    from = end + 1;
    if (!one.length) continue;
    if (memchr(one.at, '\\', one.length)) {
      AzaBuf plain = {0};
      css_unescape(&plain, one);
      aza_add_lower(&text, aza_all(&plain));
      aza_free(&plain);
    } else {
      aza_add_lower(&text, one);
    }
    AZA_PUSH(&ends, text.length);
  }
  if (ends.count) {
    AzaStr *names = AZA_ARRAY(AzaStr, ends.count);
    for (size_t k = 0, from = 0; k < ends.count; from = ends.items[k++]) names[k] = (AzaStr){text.at + from, ends.items[k] - from};
    say(s, CSS_FAMILY, (CssValue){.kind = CSS_FAMILIES, .list = css_keep_families(s->sheet, names, (int32_t)ends.count)});
    free(names);
  }
  free(ends.items);
  aza_free(&text);
}

// `font: italic small-caps bold 1.2em/1.5 "One", serif`: what it doesn't say it puts back.
static void say_font(const Say *s, AzaStr value) {
  CssValue style = word_value(CSS_NORMAL), variant = style, weight = style, size = {0}, leading = style;
  Piece piece;
  AzaStr rest = value;
  CssWord word;
  double n;
  while (!size.kind) {
    if (!next_piece(&rest, &piece)) return;
    if (choice_of(piece.text, SIZES, &word)) size = word_value(word);
    else if (css_is(piece.text, "normal")) continue;
    else if (choice_of(piece.text, SLANTS, &word)) style = word_value(word);
    else if (choice_of(piece.text, WEIGHTS, &word)) weight = word_value(word);
    else if (css_is(piece.text, "small-caps")) variant = word_value(CSS_SMALL_CAPS);
    else if (number_of(piece.text, &n) == piece.text.length && n >= 1 && n <= 1000) weight = word_value(n >= 600 ? CSS_BOLD : CSS_NORMAL);
    else if (length_of(piece.text, &size)) { if (size.number <= 0) return; }
    else if (!holds(piece.text, "condensed") && !holds(piece.text, "expanded")) return;
  }
  AzaStr after = rest;
  if (next_piece(&after, &piece) && piece.mark == '/') {
    if (!next_piece(&after, &piece)) return;
    if (number_of(piece.text, &n) == piece.text.length && n >= 0) leading = length_value(n, CSS_NUMBER);
    else if (!css_is(piece.text, "normal") && !length_of(piece.text, &leading)) return;
    rest = after;
  }
  if (!css_trim(rest).length) return;
  say(s, CSS_STYLE, style), say(s, CSS_VARIANT, variant), say(s, CSS_WEIGHT, weight), say(s, CSS_SIZE, size), say(s, CSS_LEADING, leading);
  say_families(s, rest);
}

// Strings, and `attr(title)` as its name between 1 and 2, which only an element can fill in.
static void say_content(const Say *s, AzaStr value) {
  if (css_is(value, "none") || css_is(value, "normal")) { say(s, CSS_CONTENT, word_value(CSS_NONE)); return; }
  AzaBuf text = {0};
  Piece piece;
  bool all = true;
  while (all && next_piece(&value, &piece) && piece.mark != '/') {
    if (piece.mark == '"') {
      AzaStr inside = aza_from(piece.text, 1);
      if (inside.length && inside.at[inside.length - 1] == piece.text.at[0]) inside.length--;
      css_unescape(&text, inside);
    } else if (css_is(piece.text, "open-quote") || css_is(piece.text, "close-quote")) {
      aza_add_text(&text, css_small(piece.text.at[0]) == 'o' ? "“" : "”");
    } else if (piece.mark == '(' && begins(piece.text, "attr(") && piece.text.at[piece.text.length - 1] == ')') {
      aza_add_byte(&text, 1);
      aza_add(&text, css_trim((AzaStr){piece.text.at + 5, piece.text.length - 6}));
      aza_add_byte(&text, 2);
    } else {
      all = css_is(piece.text, "no-open-quote") || css_is(piece.text, "no-close-quote");
    }
  }
  if (all) say(s, CSS_CONTENT, (CssValue){.kind = CSS_TEXT, .list = css_keep_text(s->sheet, aza_all(&text))});
  aza_free(&text);
}

static bool one_of(const Property *p, const Say *s, AzaStr text, bool string, CssValue *out) {
  CssWord word;
  double n;
  if (p->words && choice_of(text, p->words, &word)) { *out = word_value(word); return true; }
  if (p->takes & COLORED) return color_of(text, out);
  if (p->takes & STRINGS && string) {
    AzaBuf plain = {0};
    css_unescape(&plain, (AzaStr){text.at + 1, text.length - 1 - (text.length > 1 && text.at[text.length - 1] == text.at[0])});
    *out = (CssValue){.kind = CSS_TEXT, .list = css_keep_text(s->sheet, aza_all(&plain))};
    aza_free(&plain);
    return true;
  }
  if (!(p->takes & LENGTHS)) return false;
  if (p->takes & AUTO_NONE) return room_of(text, out, p->first >= CSS_MARGIN_TOP && p->first <= CSS_MARGIN_LEFT);
  size_t used = number_of(text, &n);
  if (used && used == text.length && p->takes & NUMBERS) *out = length_value(n, CSS_NUMBER);
  else if (used && p->takes & SCREEN && (css_is(aza_from(text, used), "vw") || css_is(aza_from(text, used), "vh"))) *out = length_value(n, CSS_PERCENT);
  else if (!length_of(text, out)) return false;
  return !(p->takes & POSITIVE) || out->number > 0 || (out->number == 0 && !(p->takes & NOT_ZERO));
}

static void read_property(const Property *p, const Say *s, AzaStr value) {
  AzaStr rest = value;
  Piece piece;
  CssValue is[4] = {0};
  CssWord word;
  double n;
  switch (p->how) {
    case ONE:
    case DISPLAY:
      next_piece(&rest, &piece);
      // `inline flow-root` and `block ruby`: what it is inside says more.
      if (p->how == DISPLAY && css_trim(rest).length) {
        bool in_line = css_is(piece.text, "inline");
        if (!next_piece(&rest, &piece)) return;
        if (in_line && (css_is(piece.text, "flow-root") || css_is(piece.text, "table") || css_is(piece.text, "flex") || css_is(piece.text, "grid"))) {
          say(s, CSS_DISPLAY, word_value(CSS_INLINE_BLOCK));
          return;
        }
      }
      if (one_of(p, s, piece.text, piece.mark == '"', is)) say(s, p->first, *is);
      return;
    case SIDES: {
      int32_t count = 0;
      bool good[4] = {false}, margin = p->first < CSS_PADDING_TOP;
      while (next_piece(&rest, &piece)) {
        if (count == 4) return;
        good[count] = room_of(piece.text, &is[count], margin);
        count++;
      }
      if (p->count == 2) {
        // Before and after a block, or at the two ends of a line: the right one stands first here.
        int32_t start = p->first == CSS_MARGIN_TOP || p->first == CSS_PADDING_TOP ? 0 : 2, last = count > 1 ? 1 : 0;
        if (count > 2) return;
        if (good[0]) say(s, p->first + start, is[0]);
        if (good[last]) say(s, p->first + 2 - start, is[last]);
        return;
      }
      for (int32_t side = 0; side < 4 && count; side++) {
        int32_t k = count == 1 ? 0 : count == 2 ? side % 2 : count == 3 && side == 3 ? 1 : side;
        if (good[k]) say(s, p->first + side, is[k]);
      }
      return;
    }
    case WEIGHT:
      if (choice_of(value, p->words, &word)) say(s, p->first, word_value(word));
      else if (number_of(value, &n) == value.length) say(s, p->first, word_value(n >= 600 ? CSS_BOLD : CSS_NORMAL));
      return;
    case VARIANT: say(s, p->first, word_value(holds(value, "all-small-caps") ? CSS_ALL_SMALL_CAPS : holds(value, "small-caps") ? CSS_SMALL_CAPS : CSS_NORMAL)); return;
    case DECORATION: {
      bool under = holds(value, "underline"), strike = holds(value, "line-through");
      say(s, p->first, word_value(under && strike ? CSS_BOTH : under ? CSS_UNDERLINE : strike ? CSS_STRIKE : holds(value, "overline") ? CSS_OVER : CSS_NONE));
      return;
    }
    case FAMILY: say_families(s, value); return;
    case INDENT:
      while (next_piece(&rest, &piece)) if (room_of(piece.text, is, false)) { say(s, p->first, *is); return; }
      return;
    case TRANSFORM:
      while (next_piece(&rest, &piece)) if (choice_of(piece.text, p->words, &word)) { say(s, p->first, word_value(word)); return; }
      return;
    case LIST: {
      static const Property TYPE = {"", ONE, CSS_LIST_STYLE, 1, STRINGS, MARKS, NULL};
      *is = word_value(CSS_BULLET);
      bool none = false, any = false;
      while (next_piece(&rest, &piece)) {
        if (css_is(piece.text, "none")) none = true;
        else if (one_of(&TYPE, s, piece.text, piece.mark == '"', is)) any = true;
        else if (piece.mark != '(' && !css_is(piece.text, "inside") && !css_is(piece.text, "outside")) return;
      }
      say(s, p->first, none && !any ? word_value(CSS_NONE) : *is);
      return;
    }
    case BACKGROUND:
      *is = word_value(CSS_TRANSPARENT);
      while (next_piece(&rest, &piece)) color_of(piece.text, is);
      say(s, p->first, *is);
      return;
    case EDGE_COLOR:
    case EDGE: {
      // One to four, as for a margin.
      int32_t count = 0;
      while (next_piece(&rest, &piece)) {
        if (count == p->count) return;
        if (p->how == EDGE_COLOR ? !color_of(piece.text, &is[count]) && !own_color(piece.text) : p->words ? !choice_of(piece.text, p->words, &word) : !thickness_of(piece.text, &is[count])) return;
        if (p->words) is[count] = word_value(word);
        count++;
      }
      for (int32_t side = 0; side < p->count && count; side++) say(s, p->first + side, is[count == 1 ? 0 : count == 2 ? side % 2 : count == 3 && side == 3 ? 1 : side]);
      return;
    }
    case EDGES: {
      CssValue thick = length_value(3, CSS_PIXEL), style = word_value(CSS_NONE), color = {0};
      while (next_piece(&rest, &piece)) {
        if (choice_of(piece.text, EDGE_STYLES, &word)) style = word_value(word);
        else if (!thickness_of(piece.text, &thick) && !color_of(piece.text, &color) && !own_color(piece.text) && piece.mark != '(') return;
      }
      for (int32_t side = 0; side < p->count; side++) {
        say(s, p->first + side, thick), say(s, p->first + side + CSS_EDGE - CSS_THICK, style);
        if (style.word == CSS_SHOWN) say(s, p->first + side + CSS_COLOR_TOP - CSS_THICK, color);
      }
      return;
    }
    case EMPHASIS: {
      CssWord most = CSS_NONE;
      while (next_piece(&rest, &piece)) {
        if (piece.mark == '"') most = aza_find(piece.text, AZA_STR("﹅")) >= 0 || aza_find(piece.text, AZA_STR("﹆")) >= 0 ? CSS_SESAME : CSS_DOTS;
        else if (choice_of(piece.text, p->words, &word) && most != CSS_SESAME) most = word;
      }
      say(s, p->first, word_value(most));
      return;
    }
    case FONT: say_font(s, value); return;
    case CONTENT: say_content(s, value); return;
    case CAPITAL:
      next_piece(&rest, &piece);
      if (choice_of(piece.text, p->words, &word)) say(s, p->first, word_value(CSS_NONE));
      else if (number_of(piece.text, &n) == piece.text.length && n >= 1) say(s, p->first, length_value(n, CSS_NUMBER));
      return;
  }
}

void css_read_block(ReadSheet *sheet, AzaStr block, CssSaids *out) {
  CssPair pair;
  while (css_next_pair(&block, &pair)) {
    const Property *p = property_of(pair.name);
    if (!p) continue;
    Say s = {sheet, out, pair.important};
    // `inherit` and its kind, which any property takes. What isn't said is what the element would be by itself, or what it is in says.
    bool initial = css_is(pair.value, "initial") && p->initial;
    if (initial) {
      read_property(p, &s, aza_str(p->initial));
    } else if (css_is(pair.value, "inherit") || css_is(pair.value, "unset") || css_is(pair.value, "revert") || css_is(pair.value, "revert-layer") ||
               css_is(pair.value, "initial") || css_is(pair.value, "currentcolor")) {
      static const uint8_t OF_FONT[] = {CSS_STYLE, CSS_VARIANT, CSS_WEIGHT, CSS_LEADING, CSS_FAMILY};
      bool ends = p->count == 2 && p->first != CSS_MARGIN_TOP && p->first != CSS_PADDING_TOP, blocks = p->count == 2 && !ends;
      for (int32_t k = 0; k < p->count; k++) say(&s, p->first + (ends || blocks ? k * 2 : k), (CssValue){0});
      if (p->how == EDGES) for (int32_t k = 0; k < p->count; k++) say(&s, p->first + k + CSS_EDGE - CSS_THICK, (CssValue){0});
      if (p->how == FONT) for (size_t k = 0; k < sizeof OF_FONT; k++) say(&s, OF_FONT[k], (CssValue){0});
    } else {
      read_property(p, &s, pair.value);
    }
  }
}
