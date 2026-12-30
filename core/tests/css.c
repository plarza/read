// Style sheets: what each property and each selector comes to.
#include <pthread.h>

#include "../book/css.h"
#include "tests/test.h"

typedef struct { ReadNames *names; ReadSheet *sheet; const ReadMarkup *m; CssMemory *memory; } Styled;

static Styled styled(const char *css, const char *body) {
  Styled s = {.names = read_names_new()};
  AzaBuf page = {0};
  aza_add_format(&page, "<html xmlns:epub=\"x\"><head/><body>%s</body></html>", body);
  s.sheet = read_sheet_new(s.names);
  read_sheet_add(s.sheet, aza_str(css), AZA_STR("css"));
  s.m = read_markup(aza_all(&page), s.names, false);
  if (!s.m) abort();
  s.memory = css_memory_new(s.sheet, s.m);
  aza_free(&page);
  return s;
}
static void styled_end(Styled *s) { css_memory_free(s->memory), aza_snap_drop(s->m), aza_snap_drop(s->sheet), aza_snap_drop(s->names); }

static const char *const WORDS[] = {
  "NONE", "BLOCK", "INLINE", "INLINE_BLOCK", "LIST_ITEM", "TABLE", "TABLE_ROW", "TABLE_CELL", "TABLE_PART", "TABLE_CAPTION", "RUBY", "RUBY_TEXT", "HIDDEN", "SHOWN", "NORMAL",
      "BOLD", "ITALIC", "SMALL_CAPS",
  "UPPERCASE", "LOWERCASE", "CAPITALIZE", "UNDERLINE", "STRIKE", "BOTH", "SMALLER", "LARGER", "RAISED", "LOWERED", "BASELINE", "TOP", "MIDDLE", "BOTTOM", "LEFT", "RIGHT",
      "CENTER", "JUSTIFY", "START", "END",
  "PRE", "PRE_LINE", "NOWRAP", "ROMAN", "UPPER_ROMAN", "ALPHA", "UPPER_ALPHA", "DECIMAL", "BULLET", "CIRCLE", "SQUARE", "RTL", "LTR", "XX_SMALL", "X_SMALL", "SMALL", "MEDIUM",
      "LARGE", "X_LARGE", "XX_LARGE",
  "XXX_LARGE", "AUTO", "ALWAYS", "AVOID", "VERTICAL_RL", "VERTICAL_LR", "UPRIGHT", "SIDEWAYS", "ALL", "DOTS", "SESAME", "OVER", "UNDER", "TRANSPARENT", "JOINED", "FLEX", "AWAY", "ALL_SMALL_CAPS",
};
static_assert(sizeof WORDS / sizeof *WORDS == CSS_ALL_SMALL_CAPS + 1);

// As these tests write it: `BOLD`, `1.5em`, `#ff102030`, `"text"`, `a, b`, or nothing.
static const char *spelled(const ReadSheet *sheet, CssValue v) {
  static char text[256];
  static const char *const UNITS[] = {"em", "rem", "px", "%", ""};
  const AzaStr *names;
  text[0] = 0;
  switch (v.kind) {
    case CSS_UNSET: break;
    case CSS_LENGTH: snprintf(text, sizeof text, "%g%s", (double)v.number, UNITS[v.unit]); break;
    case CSS_WORD: snprintf(text, sizeof text, "%s", WORDS[v.word]); break;
    case CSS_RGB: snprintf(text, sizeof text, "#%08x", v.rgb); break;
    case CSS_TEXT: snprintf(text, sizeof text, "\"%.*s\"", AZA_ARG(css_text(sheet, v.list))); break;
    case CSS_FAMILIES:
      for (int32_t k = 0, count = css_families(sheet, v.list, &names); k < count; k++) snprintf(text + strlen(text), sizeof text - strlen(text), "%s%.*s", k ? ", " : "",
          AZA_ARG(names[k]));
      break;
  }
  return text;
}

typedef struct { const char *said; CssProperty property; const char *is; } Case;

static void values(void) {
  static const Case CASES[] = {
    {"display: none", CSS_DISPLAY, "NONE"}, {"display: table-header-group", CSS_DISPLAY, "TABLE_PART"}, {"DISPLAY : Inline-Block", CSS_DISPLAY, "INLINE_BLOCK"},
    {"display: flex", CSS_DISPLAY, "FLEX"}, {"display: ruby-text", CSS_DISPLAY, "RUBY_TEXT"}, {"display: inline flow-root", CSS_DISPLAY, "INLINE_BLOCK"},
    {"display: block; display: nonsense", CSS_DISPLAY, "BLOCK"}, {"visibility: collapse", CSS_VISIBILITY, "HIDDEN"}, {"font-size: 1.5em", CSS_SIZE, "1.5em"},
    {"font-size: 12pt", CSS_SIZE, "16px"}, {"font-size: 0", CSS_SIZE, ""}, {"font-size: -1em", CSS_SIZE, ""}, {"font-size: x-large", CSS_SIZE, "X_LARGE"},
    {"font-size: 1.25REM", CSS_SIZE, "1.25rem"}, {"font-size: 12", CSS_SIZE, ""}, {"font-size: 1e1px", CSS_SIZE, "10px"}, {"font-size: 120%", CSS_SIZE, "120%"},
    {"font-weight: 600", CSS_WEIGHT, "BOLD"}, {"font-weight: 500", CSS_WEIGHT, "NORMAL"}, {"font-weight: lighter", CSS_WEIGHT, "NORMAL"}, {"font-weight: heavy", CSS_WEIGHT, ""},
    {"font-style: oblique 14deg", CSS_STYLE, "ITALIC"}, {"font-variant: small-caps", CSS_VARIANT, "SMALL_CAPS"}, {"text-transform: capitalize", CSS_TRANSFORM, "CAPITALIZE"},
    {"text-transform: none", CSS_TRANSFORM, "NORMAL"}, {"text-decoration: underline line-through", CSS_DECORATION, "BOTH"}, {"text-decoration: none", CSS_DECORATION, "NONE"},
    {"text-decoration: underline dotted red", CSS_DECORATION, "UNDERLINE"}, {"-epub-text-decoration-line: line-through", CSS_DECORATION, "STRIKE"},
    {"vertical-align: super", CSS_VERTICAL, "RAISED"}, {"vertical-align: text-top", CSS_VERTICAL, "TOP"}, {"vertical-align: -3px", CSS_VERTICAL, "-3px"},
    {"font-family: \"Times New Roman\", Serif", CSS_FAMILY, "times new roman, serif"}, {"font-family: 'A, b' , \\43 af\\E9 ,", CSS_FAMILY, "a, b, café"},
    {"text-align: -webkit-center", CSS_ALIGN, "CENTER"}, {"text-align: left", CSS_ALIGN, "LEFT"}, {"text-align: end", CSS_ALIGN, "END"},
    {"white-space: pre-wrap", CSS_SPACE, "PRE"}, {"white-space: pre-line", CSS_SPACE, "PRE_LINE"}, {"white-space: nowrap", CSS_SPACE, "NOWRAP"},
    {"text-indent: 2em hanging", CSS_INDENT, "2em"}, {"text-indent: -5%", CSS_INDENT, "-5%"}, {"list-style: square inside url(a.png)", CSS_LIST_STYLE, "SQUARE"},
    {"list-style: url(none.png) none", CSS_LIST_STYLE, "NONE"}, {"list-style: outside", CSS_LIST_STYLE, "BULLET"}, {"list-style-type: upper-latin", CSS_LIST_STYLE, "UPPER_ALPHA"},
    {"list-style-type: '– '", CSS_LIST_STYLE, "\"– \""}, {"direction: rtl", CSS_DIRECTION, "RTL"}, {"margin: 1em", CSS_MARGIN_LEFT, "1em"},
    {"margin: 1em 2em", CSS_MARGIN_BOTTOM, "1em"}, {"margin: 1em 2em 3em", CSS_MARGIN_LEFT, "2em"}, {"margin: 1em 2em 3em 4em", CSS_MARGIN_RIGHT, "2em"},
    {"margin: 1em 2em 3em 4em 5em", CSS_MARGIN_TOP, ""}, {"margin: 0 auto", CSS_MARGIN_LEFT, "0"}, {"margin: 0 auto", CSS_MARGIN_TOP, "0em"},
    {"margin: 1px bogus", CSS_MARGIN_RIGHT, ""}, {"margin: 1px bogus", CSS_MARGIN_TOP, "1px"}, {"margin-inline: 1em 2em", CSS_MARGIN_RIGHT, "2em"},
    {"margin-inline: 1em 2em", CSS_MARGIN_LEFT, "1em"}, {"margin-block: 3px", CSS_MARGIN_BOTTOM, "3px"}, {"-webkit-margin-start: 3em", CSS_MARGIN_LEFT, "3em"},
    {"padding-inline-end: 1em", CSS_PADDING_RIGHT, "1em"}, {"padding: 1pc", CSS_PADDING_TOP, "16px"}, {"margin-top: 5", CSS_MARGIN_TOP, ""},
    {"margin-left: calc(1em + 2px)", CSS_MARGIN_LEFT, ""}, {"margin-top: 1in", CSS_MARGIN_TOP, "96px"}, {"margin-top: 1ch", CSS_MARGIN_TOP, "0.5em"},
    {"color: #abc", CSS_COLOR, "#ffaabbcc"}, {"color: #10203080", CSS_COLOR, "#80102030"}, {"color: #1238", CSS_COLOR, "#88112233"},
    {"color: DarkSlateBlue", CSS_COLOR, "#ff483d8b"}, {"color: rgb(255, 0, 51)", CSS_COLOR, "#ffff0033"}, {"color: rgba(100%, 0%, 50%, .5)", CSS_COLOR, "#80ff0080"},
    {"color: rgb(1 2 3 / 25%)", CSS_COLOR, "#40010203"}, {"color: hsl(120, 100%, 25%)", CSS_COLOR, "#ff008000"}, {"color: hsl(-120deg 100% 50%)", CSS_COLOR, "#ff0000ff"},
    {"color: rgb(300, -5, 0)", CSS_COLOR, "#ffff0000"}, {"color: #12345", CSS_COLOR, ""}, {"color: #ggg", CSS_COLOR, ""}, {"color: redd", CSS_COLOR, ""},
    {"color: rgb(1, 2)", CSS_COLOR, ""}, {"color: red; color: currentcolor", CSS_COLOR, ""}, {"background: url(a.png) no-repeat #fff", CSS_BACKGROUND, "#ffffffff"},
    {"background: none", CSS_BACKGROUND, "TRANSPARENT"}, {"background-color: transparent", CSS_BACKGROUND, "TRANSPARENT"},
    {"background: url(\"a;b.png\")", CSS_BACKGROUND, "TRANSPARENT"}, {"line-height: 1.4", CSS_LEADING, "1.4"}, {"line-height: 150%", CSS_LEADING, "150%"},
    {"line-height: normal", CSS_LEADING, "NORMAL"}, {"line-height: -1", CSS_LEADING, ""}, {"letter-spacing: .1em", CSS_LETTERS, "0.1em"},
    {"letter-spacing: normal", CSS_LETTERS, "0em"}, {"word-spacing: 2px", CSS_WORDS, "2px"}, {"width: 50%", CSS_WIDTH, "50%"}, {"width: 80vw", CSS_WIDTH, "80%"},
    {"height: auto", CSS_HEIGHT, "AUTO"}, {"max-width: none", CSS_MAX_WIDTH, "NONE"}, {"max-height: 100vh", CSS_MAX_HEIGHT, "100%"}, {"width: -3em", CSS_WIDTH, ""},
    {"float: left", CSS_FLOAT, "LEFT"}, {"clear: both", CSS_CLEAR, "BOTH"}, {"-epub-writing-mode: vertical-rl", CSS_WRITING, "VERTICAL_RL"},
    {"-webkit-writing-mode: tb-rl", CSS_WRITING, "VERTICAL_RL"}, {"writing-mode: horizontal-tb", CSS_WRITING, "NORMAL"}, {"text-orientation: upright", CSS_ORIENTATION, "UPRIGHT"},
    {"-webkit-text-combine: horizontal", CSS_COMBINE, "ALL"}, {"text-combine-upright: digits 2", CSS_COMBINE, "ALL"},
    {"-epub-text-emphasis-style: filled sesame", CSS_EMPHASIS, "SESAME"}, {"text-emphasis: open dot red", CSS_EMPHASIS, "DOTS"}, {"text-emphasis: none", CSS_EMPHASIS, "NONE"},
    {"text-emphasis-style: '﹅'", CSS_EMPHASIS, "SESAME"}, {"ruby-position: under", CSS_RUBY_POSITION, "UNDER"}, {"border: 1px solid #000", CSS_BORDER_LEFT, "1px"},
    {"border: 1px solid #000", CSS_COLOR_LEFT, "#ff000000"}, {"border: 1px solid red; border-left: 6px solid blue", CSS_COLOR_LEFT, "#ff0000ff"},
    {"border: 1px solid red; border-left: 6px solid blue", CSS_COLOR_TOP, "#ffff0000"}, {"border: solid windowtext 1.0pt", CSS_BORDER_TOP, "1.33333px"}, {"position: absolute", CSS_POSITION, "AWAY"},
    {"font-variant: all-small-caps", CSS_VARIANT, "ALL_SMALL_CAPS"}, {"text-decoration: overline", CSS_DECORATION, "OVER"}, {"color: red !important; float: left !important; color: blue; float: right", CSS_FLOAT, "LEFT"}, {"border: solid", CSS_BORDER_TOP, "3px"}, {"border: 1px", CSS_BORDER_TOP, "0px"},
    {"border: none", CSS_BORDER_BOTTOM, "0px"}, {"border-style: solid; border-width: 1px 2px", CSS_BORDER_RIGHT, "2px"}, {"border-width: 2px", CSS_BORDER_TOP, "0px"},
    {"border-bottom: thick double red", CSS_BORDER_BOTTOM, "5px"}, {"border-bottom: thin dashed", CSS_BORDER_TOP, ""}, {"border: 2px solid; border-top: 0", CSS_BORDER_TOP, "0px"},
    {"border-color: red blue", CSS_COLOR_BOTTOM, "#ffff0000"}, {"border-color: red blue", CSS_COLOR_LEFT, "#ff0000ff"}, {"border-collapse: collapse", CSS_COLLAPSE, "JOINED"}, {"page-break-before: always", CSS_BREAK_BEFORE, "ALWAYS"},
    {"-webkit-page-break-after: right", CSS_BREAK_AFTER, "ALWAYS"}, {"break-inside: avoid-page", CSS_BREAK_INSIDE, "AVOID"}, {"break-before: column", CSS_BREAK_BEFORE, "AUTO"},
    {"-webkit-hyphens: none", CSS_HYPHENS, "NONE"}, {"hyphens: manual", CSS_HYPHENS, "NORMAL"}, {"font: italic small-caps 700 1.2em/1.5 'One', serif", CSS_FAMILY, "one, serif"},
    {"font: italic small-caps 700 1.2em/1.5 'One', serif", CSS_SIZE, "1.2em"}, {"font: italic small-caps 700 1.2em / 1.5 One", CSS_LEADING, "1.5"},
    {"font: italic small-caps 700 1.2em One", CSS_WEIGHT, "BOLD"}, {"font-weight: bold; font: 12pt x", CSS_WEIGHT, "NORMAL"}, {"font: small x", CSS_SIZE, "SMALL"},
    {"font: caption", CSS_SIZE, ""}, {"font: bold x", CSS_WEIGHT, ""}, {"font-weight: normal !important; font-weight: bold", CSS_WEIGHT, "NORMAL"},
    {"font-weight: bold ! IMPORTANT ;", CSS_WEIGHT, "BOLD"}, {"font-weight: bold; font-weight: inherit", CSS_WEIGHT, ""},
    {"font-weight: bold; font-weight: initial", CSS_WEIGHT, "NORMAL"}, {"margin: 1em; margin: inherit", CSS_MARGIN_LEFT, ""},
    {"margin: 1em; margin: initial", CSS_MARGIN_LEFT, "0em"}, {"font: bold 1em x; font: inherit", CSS_SIZE, ""}, {"border: 1px solid; border: unset", CSS_BORDER_LEFT, ""},
    {"unknown: url(data:a;b,c); font-weight: bold", CSS_WEIGHT, "BOLD"}, {"x: \"};\"; font-weight: bold", CSS_WEIGHT, "BOLD"},
    {"font-weight bold; font-style: italic", CSS_STYLE, "ITALIC"},
  };
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) {
    // The same from a sheet and from the element itself.
    AzaBuf css = {0}, body = {0};
    aza_add_format(&css, "p { %s }", CASES[k].said);
    aza_add_text(&body, "<p style=\"");
    for (const char *c = CASES[k].said; *c; c++) aza_add_text(&body, *c == '"' ? "&quot;" : (char[]){*c, 0});
    aza_add_text(&body, "\">x</p>");
    Styled a = styled(css.at, "<p>x</p>"), b = styled("", body.at);
    for (int turn = 0; turn < 2; turn++) {
      const Styled *s = turn ? &b : &a;
      const char *is = spelled(s->sheet, css_declared(s->memory, read_first(s->m, 0, "p"))->is[CASES[k].property]);
      if (strcmp(is, CASES[k].is)) fprintf(stderr, "%s %s: is %s, not %s\n", turn ? "itself:" : "sheet:", CASES[k].said, is, CASES[k].is);
      CHECK(!strcmp(is, CASES[k].is));
    }
    styled_end(&a), styled_end(&b), aza_free(&css), aza_free(&body);
  }
}

// Which of the elements with an ID a selector is of, as their IDs one after another.
static void picks(const char *selector, const char *body, const char *want) {
  AzaBuf css = {0}, got = {0};
  aza_add_format(&css, "%s { color: red }", selector);
  Styled s = styled(css.at, body);
  for (int32_t n = 0; n < s.m->count; n++) {
    AzaStr id = read_attribute(s.m, n, "id");
    if (id.at && css_declared(s.memory, n)->is[CSS_COLOR].kind == CSS_RGB) aza_add(&got, id);
  }
  if (!aza_same(aza_all(&got), aza_str(want))) fprintf(stderr, "%s: %.*s, not %s\n", selector, AZA_ARG(aza_all(&got)), want);
  CHECK(aza_same(aza_all(&got), aza_str(want)));
  styled_end(&s), aza_free(&css), aza_free(&got);
}

static void selectors(void) {
  const char *page = "<div id='a' class='one two'><p id='b' class='x'>t<em id='c'>u</em></p><p id='d' lang='en-GB'/><p id='e' class='x y' epub:type='footnote aside'>v</p><h2 id='f'/><p id='g'><em id='h' title='A Long one'/><em id='i'/></p></div><a id='j' href='#a'/><a id='k'/>";
  static const char *const CASES[][2] = {
    {"p", "bdeg"}, {"*", "abcdefghijk"}, {"P", "bdeg"}, {".x", "be"}, {".X", ""}, {".x.y", "e"}, {".y.x", "e"}, {"p.x.x", "be"}, {"#d", "d"}, {"p#d", "d"}, {"em#d", ""},
    {"#d#e", ""}, {"div em", "chi"}, {"div > em", ""}, {"div>p>em", "chi"}, {"body div p em", "chi"}, {"html > body em", "chi"}, {"p + p", "de"}, {"p + p + p", "e"},
    {"p ~ p", "deg"}, {"h2 ~ p", "g"}, {".x + p ~ p em", "hi"}, {".x ~ .x", "e"}, {"p~h2+p", "g"}, {"h2 + p > em + em", "i"}, {"div p em ~ em", "i"}, {"p em, h2", "cfhi"},
    {"p em,, h2", "cfhi"}, {"[title]", "h"}, {"[title='A Long one']", "h"}, {"[title=a]", ""}, {"[title~=Long]", "h"}, {"[title^='A L']", "h"}, {"[title$=one]", "h"},
    {"[title*='ong o']", "h"}, {"[title*='ONG O' i]", "h"}, {"[title*='ONG O']", ""}, {"[title*='']", ""}, {"[lang|=en]", "d"}, {"[lang|=e]", ""}, {"[epub|type~='footnote']", "e"},
    {"[epub\\:type~='footnote']", "e"}, {"[class]", "abe"}, {"p[class~=y]", "e"}, {"[ class = \"one two\" ]", "a"}, {"[title", ""}, {"[title=]x", ""}, {"p:first-child", "b"},
    {"em:first-child", "ch"}, {"em:last-child", "ci"}, {"p:last-child", "g"}, {"p:first-of-type", "b"}, {"h2:first-of-type", "f"}, {"p:last-of-type", "g"}, {"em:only-child", "c"},
    {"h2:only-of-type", "f"}, {"div > :nth-child(2)", "d"}, {"p:nth-child(odd)", "beg"}, {"p:nth-child(even)", "d"}, {"div > *:nth-child(3n + 1)", "bf"},
    {"div > *:nth-child(-n+2)", "bd"}, {"div > *:nth-child(n+4)", "fg"}, {"div > *:nth-last-child(1)", "g"}, {"p:nth-of-type(4)", "g"}, {"p:nth-last-of-type(2n)", "be"},
    {"div > *:nth-child( 2N )", "df"}, {"p:nth-child(0)", ""}, {"p:nth-child(x)", ""}, {"p:nth-child(2 n)", ""}, {"p:nth-child", ""}, {"p:nth-child()", ""}, {"p:not(.x)", "dg"},
    {"p:not(.x, #d)", "g"}, {"p:not(:first-child)", "deg"}, {"p:not(.x):not(:last-child)", "d"}, {":not(p):not(em)", "afjk"}, {"p:not(div p)", ""}, {"p:not()", ""},
    {":is(h2, em)", "cfhi"}, {":is(h2, .x) em", "c"}, {"p:is(.x, :bogus)", "be"}, {":where(h2)", "f"}, {":-webkit-any(h2, a)", "fjk"}, {":not(:not(.x))", "be"},
    {":not(:is(p, em, a))", "af"}, {":link", "j"}, {"a:visited", ""}, {"a:hover", ""}, {"a:not(:hover)", "jk"}, {":empty", "dfhijk"}, {":root", ""}, {":root #d", "d"},
    {":lang(en)", "d"}, {":lang(EN-gb)", "d"}, {":lang(de)", ""}, {"p::before", ""}, {"p:first-line", ""}, {"p::bogus", ""}, {"p:bogus", ""}, {"p !", ""}, {"> p", ""}, {"p >", ""},
    {"p > > em", "chi"}, {"\\70", "bdeg"}, {".\\78", "be"}, {"#\\000064 ", "d"}, {"div /* c */ p", "bdeg"}, {"p/**/.x", ""}, {"*|p", "bdeg"}, {"html|p", "bdeg"}, {"*.x", "be"},
    {"2p", ""}, {".", ""}, {"#", ""}, {"", ""}, {"p\n\t.y", ""}, {"div\n\t.y", "e"},
  };
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) picks(CASES[k][0], page, CASES[k][1]);
}

static void says(const char *css, const char *body, const char *tag, CssProperty property, const char *want) {
  Styled s = styled(css, body);
  const char *is = spelled(s.sheet, css_declared(s.memory, read_first(s.m, 0, tag))->is[property]);
  if (strcmp(is, want)) fprintf(stderr, "%s: is %s, not %s\n", css, is, want);
  CHECK(!strcmp(is, want));
  styled_end(&s);
}

static void strongest(void) {
  const char *p = "<div><p id='i' class='c d'>x</p></div>";
  says("p { color: red } p { color: blue }", p, "p", CSS_COLOR, "#ff0000ff");
  says(".c { color: red } p { color: blue }", p, "p", CSS_COLOR, "#ffff0000");
  says("#i { color: red } .c.d { color: blue } div p.c.d { color: lime }", p, "p", CSS_COLOR, "#ffff0000");
  says("p { color: red !important } #i { color: blue }", p, "p", CSS_COLOR, "#ffff0000");
  says("p { color: red !important } #i { color: blue !important }", p, "p", CSS_COLOR, "#ff0000ff");
  says("p { color: red !important }", "<p style='color: blue'>x</p>", "p", CSS_COLOR, "#ffff0000");
  says("p { color: red !important }", "<p style='color: blue !important'>x</p>", "p", CSS_COLOR, "#ff0000ff");
  says("p:is(#i, .z) { color: red } .c.d { color: blue }", p, "p", CSS_COLOR, "#ffff0000");
  says("p:where(#i) { color: red } p { color: blue }", p, "p", CSS_COLOR, "#ff0000ff");
  says("p:not(.z) { color: red } p { color: blue }", p, "p", CSS_COLOR, "#ffff0000");
  says("p:first-child { color: red } p { color: blue }", p, "p", CSS_COLOR, "#ffff0000");
  says("p { border-width: 2px } .c { border-style: solid }", p, "p", CSS_BORDER_TOP, "2px");
}

static void pseudo_elements(void) {
  const char *p = "<p title='T' id='i'>x</p><q>y</q>";
  says("p::before { content: '\\201C a' }", p, "p", CSS_CONTENT_BEFORE, "\"“a\"");
  says("p:after { content: \"a\" 'b'; color: red }", p, "p", CSS_CONTENT_AFTER, "\"ab\"");
  says("p:after { content: \"a\"; color: red }", p, "p", CSS_COLOR, "");
  says("p::before { content: 'n ' attr(title) '.' }", p, "p", CSS_CONTENT_BEFORE, "\"n T.\"");
  says("p::before { content: attr(none) }", p, "p", CSS_CONTENT_BEFORE, "\"\"");
  says("q::before, q::after { content: '' }", p, "q", CSS_CONTENT_AFTER, "\"\"");
  says("q::before { content: none }", p, "q", CSS_CONTENT_BEFORE, "NONE");
  says("q::before { content: 'x' } q::before { display: none }", p, "q", CSS_CONTENT_BEFORE, "NONE");
  says("q::before { content: open-quote }", p, "q", CSS_CONTENT_BEFORE, "\"“\"");
  says("q::before { content: 'a' } q::before { content: counter(x) }", p, "q", CSS_CONTENT_BEFORE, "\"a\"");
  says("q::before { content: 'a' / 'alt' }", p, "q", CSS_CONTENT_BEFORE, "\"a\"");
  says("p { content: 'x' }", p, "p", CSS_CONTENT_BEFORE, "");
  says("p::first-letter { font-size: 3em; float: left }", p, "p", CSS_FIRST_LETTER, "3em");
  says("p::first-letter { font-size: 3em }", p, "p", CSS_FIRST_LETTER, "");
  says("p::first-letter { font-size: 3em; float: left }", p, "p", CSS_SIZE, "");
  says("p:first-letter { -webkit-initial-letter: 3 2 }", p, "p", CSS_FIRST_LETTER, "3");
  says("p::before span { content: 'x' }", "<p><span/></p>", "span", CSS_CONTENT_BEFORE, "");
}

static void at_rules(void) {
  static const struct { const char *media; bool holds; } MEDIA[] = {
    {"screen", true}, {"print", false}, {"all", true}, {"", true}, {"print, screen", true}, {"not print", true}, {"not screen", false}, {"amzn-kf8", false}, {"amzn-mobi", false},
    {"not amzn-mobi", true}, {"only screen and (max-width: 600px)", true}, {"(min-width: 10em) and (orientation: portrait)", true},
    {"screen and (prefers-color-scheme: dark)", false}, {"(prefers-color-scheme: light)", true}, {"amzn-kf8, (color)", true}, {"speech", false}, {"SCREEN", true},
  };
  for (size_t k = 0; k < sizeof MEDIA / sizeof *MEDIA; k++) {
    AzaBuf css = {0};
    aza_add_format(&css, "@media %s { p { color: red } i { color: red } } p { text-indent: 1em }", MEDIA[k].media);
    says(css.at, "<p><i/></p>", "p", CSS_COLOR, MEDIA[k].holds ? "#ffff0000" : "");
    says(css.at, "<p><i/></p>", "i", CSS_COLOR, MEDIA[k].holds ? "#ffff0000" : "");
    says(css.at, "<p><i/></p>", "p", CSS_INDENT, "1em");
    aza_free(&css);
  }
  says("@media screen { @media print { p { color: blue } } @supports (display: grid) { p { color: red } } } p { text-indent: 1em }", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("@page { margin: 1em; @top-left { content: 'x' } } p { color: red }", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("@charset \"utf-8\"; @import url(a;b.css) print; @namespace x \"y\"; p { color: red }", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("<!-- p { color: red } --> i { color: blue }", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("} p { color: red }", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("p { color: red", "<p/>", "p", CSS_COLOR, "#ffff0000");
  says("i { color: blue; /* } */ } p { background: 'url(/*' ; color: red } /* open", "<p/>", "p", CSS_COLOR, "#ffff0000");

  Styled s = styled("@font-face { font-family: 'My Font'; src: url(old.eot); src: url('../f/a%20b.eot?#iefix') format('embedded-opentype'), url( \"../f/a%20b.woff\" ) format('woff'); font-weight: 700; font-style: Italic }"
                    "@font-face { font-family: X; src: local(x) } @font-face { font-family: Y; src: url(y.ttf) }", "");
  const CssFace *faces;
  CHECK_INT(css_faces(s.sheet, &faces), 2);
  CHECK_STR(faces[0].family, "my font");
  CHECK_STR(faces[0].path, "f/a b.woff");
  CHECK(faces[0].bold && faces[0].italic && !faces[1].bold && !faces[1].italic);
  CHECK_STR(faces[1].path, "css/y.ttf");
  styled_end(&s);

  AzaArena arena = {0};
  const AzaStr *imports;
  CHECK_INT(css_imports(&arena,
      AZA_STR("@charset 'x'; /* a */ @import 'a.css'; @import url(../b%20c.css) screen; @import url(\"d.css\") print; @IMPORT url(e.css) layer(x) ; p {} @import 'f.css';"),
      AZA_STR("css"), &imports), 3);
  CHECK_STR(imports[0], "css/a.css");
  CHECK_STR(imports[1], "b c.css");
  CHECK_STR(imports[2], "css/e.css");
  CHECK_INT(css_imports(&arena, AZA_STR(""), AZA_STR(""), &imports), 0);
  aza_arena_free(&arena);
}

static void copies(void) {
  ReadNames *names = read_names_new();
  ReadSheet *first = read_sheet_new(names);
  read_sheet_add(first, AZA_STR("p { color: red; font-family: A } p::before { content: 'x' }"), AZA_STR(""));
  ReadSheet *second = read_sheet_copy(first);
  read_sheet_add(second, AZA_STR("p { color: blue; font-family: B, C } @font-face { font-family: q; src: url(q) }"), AZA_STR(""));
  const ReadMarkup *m = read_markup(AZA_STR("<p>x</p>"), names, false);
  CssMemory *a = css_memory_new(first, m), *b = css_memory_new(second, m);
  aza_snap_drop(first);
  CHECK(css_declared(a, 0)->is[CSS_COLOR].rgb == 0xffff0000 && css_declared(b, 0)->is[CSS_COLOR].rgb == 0xff0000ff);
  CHECK(!strcmp(spelled(second, css_declared(b, 0)->is[CSS_FAMILY]), "b, c"));
  CHECK(!strcmp(spelled(second, css_declared(b, 0)->is[CSS_CONTENT_BEFORE]), "\"x\""));
  const CssFace *faces;
  CHECK_INT(css_faces(second, &faces), 1);
  css_memory_free(a), css_memory_free(b);
  aza_snap_drop(second), aza_snap_drop(m), aza_snap_drop(names);
}

// So much of it that whatever grew with the square of it, or needed a stack for its depth, would be seen at once.
static void large_and_deep(void) {
  enum { MANY = 1 << 14 };
  AzaBuf css = {0}, body = {0};
  for (int k = 0; k < MANY; k++) aza_add_text(&body, "<div class='a'>");
  aza_add_text(&body, "<p id='i'/>");
  for (int k = 0; k < MANY; k++) aza_add_text(&body, "</div>");
  for (int k = 0; k < MANY; k++) aza_add_text(&body, "<h1/><p/>");
  for (int k = 0; k < 64; k++) aza_add_text(&css, ".a .a .b ~ ");
  aza_add_text(&css, "p { color: blue } h1 ~ p { color: red } .a > .a .a p { color: lime } h1 ~ p ~ h1 + p { text-indent: 1em } p:last-of-type, p:nth-last-child(2) { font-weight: bold }");
  for (int k = 0; k < 1 << 10; k++) aza_add_text(&css, ":not(");
  aza_add_text(&css, " { color: red } ");
  for (int k = 0; k < MANY; k++) aza_add_text(&css, "@media screen {");
  aza_add_text(&css, "p { text-align: center }");
  Styled s = styled(css.at, body.at);
  int32_t inner = read_first(s.m, 0, "p"), last = s.m->count - 1;
  CHECK(css_declared(s.memory, inner)->is[CSS_COLOR].rgb == 0xff00ff00);
  CHECK(css_declared(s.memory, last)->is[CSS_COLOR].rgb == 0xffff0000 && css_declared(s.memory, last)->is[CSS_WEIGHT].word == CSS_BOLD && css_declared(s.memory,
      last)->is[CSS_INDENT].kind == CSS_LENGTH);
  CHECK(css_declared(s.memory, last)->is[CSS_ALIGN].word == CSS_CENTER && css_declared(s.memory, last - 2)->is[CSS_WEIGHT].kind == CSS_UNSET);
  styled_end(&s);
  aza_free(&css), aza_free(&body);
}

static uint64_t seed = 0x2545f4914f6cdd1d;
static uint64_t chance(uint64_t end) { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17, seed % end; }

// Pieces of sheets put together anyhow.
static void survives_noise(void) {
  static const char *const PIECES[] = {
    "p", ".x", "#i", " ", ">", "+", "~", ",", "{", "}", "(", ")", "[", "]", ":", "::", ";", "\"", "'", "\\", "/*", "*/", "@media", "@import", "@font-face", "@supports", "url(",
        "src", "content", "attr(", "margin", "font", "border", "list-style",
    "background", "color", "rgb(", "hsl(", "#", "1", "-", ".", "em", "%", "e9", "!", "important", ":not(", ":is(", ":nth-child(", "2n", "+1", "font-family", "text-emphasis",
        "\n", "\xc3", "\xc3\xa9", "\\201C", "=", "~=", "*=", "i", "display", "none",
    "inherit", "initial", "before", "first-letter", "initial-letter", "/", "*", "<!--", "-->", ":lang(", "en", "99999999999999999999", "1e999", "\\", "\x01", "\x02",
  };
  ReadNames *names = read_names_new();
  const ReadMarkup *m = read_markup(AZA_STR("<div class='x' id='i'><p class='x' lang='en'>a<i/>b</p><p/><p style='margin: 1em; font-family: x\\'>c</p></div>"), names, false);
  for (uint64_t n = getenv("FUZZ") ? strtoull(getenv("FUZZ"), NULL, 10) : 4096; n--;) {
    AzaBuf css = {0};
    for (uint64_t k = chance(60); k--;) aza_add_text(&css, PIECES[chance(sizeof PIECES / sizeof *PIECES)]);
    // Where nothing stands after its end.
    char *exact = memcpy(aza_grow(NULL, css.length), css.at ? css.at : "", css.length);
    ReadSheet *sheet = read_sheet_new(names);
    read_sheet_add(sheet, AZA_STR("p { font-family: a } p::before { content: 'x' attr(lang) }"), AZA_STR(""));
    read_sheet_add(sheet, aza_bytes(exact, css.length), AZA_STR("a/b"));
    AzaArena arena = {0};
    const AzaStr *imports;
    css_imports(&arena, aza_bytes(exact, css.length), AZA_STR("a"), &imports);
    aza_arena_free(&arena);
    CssMemory *memory = css_memory_new(sheet, m);
    for (int32_t k = 0; k < m->count; k++) css_declared(memory, k);
    css_memory_free(memory);
    aza_snap_drop(sheet);
    free(exact);
    aza_free(&css);
    aza_checks++;
  }
  aza_snap_drop(m), aza_snap_drop(names);
}

// One sheet, asked by several at once, whose elements name families and texts of their own.
typedef struct { const ReadSheet *sheet; const ReadMarkup *m; int32_t families[64]; } Asking;
static void *ask(void *of) {
  Asking *a = of;
  CssMemory *memory = css_memory_new(a->sheet, a->m);
  int32_t k = 0;
  for (int32_t n = read_first(a->m, 0, "p"); n >= 0; n = read_after(a->m, 0, n, "p")) a->families[k++] = css_declared(memory, n)->is[CSS_FAMILY].list;
  css_memory_free(memory);
  return NULL;
}
static void by_several(void) {
  AzaBuf body = {0};
  for (int k = 0; k < 64; k++) aza_add_format(&body, "<p title='t%d' style='font-family: f%d, x'>a</p>", k, k);
  Styled s = styled("p::before { content: attr(title) }", body.at);
  Asking asking[4];
  pthread_t threads[4];
  for (int k = 0; k < 4; k++) {
    asking[k] = (Asking){.sheet = s.sheet, .m = s.m};
    pthread_create(&threads[k], NULL, ask, &asking[k]);
  }
  for (int k = 0; k < 4; k++) pthread_join(threads[k], NULL);
  for (int k = 0; k < 4; k++) CHECK(!memcmp(asking[k].families, asking[0].families, sizeof asking[0].families));
  const AzaStr *names;
  CHECK(css_families(s.sheet, asking[0].families[63], &names) == 2 && aza_same(names[0], AZA_STR("f63")));
  styled_end(&s), aza_free(&body);
}

int main(void) {
  RUN(by_several);
  RUN(values);
  RUN(selectors);
  RUN(strongest);
  RUN(pseudo_elements);
  RUN(at_rules);
  RUN(copies);
  RUN(large_and_deep);
  RUN(survives_noise);
  return DONE();
}
