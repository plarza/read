// A chapter's markup as a tree: elements, and the text between them. Text between the same two elements is one node, however
// many pieces (comments, CDATA) it was written in, which is how an EPUB CFI counts it. The nodes stand in the document's order
// in one array, and all text is one run of UTF-16.
//
// Our own parser: XML, and HTML as libxml2 2.9.13 repairs it (HTML_PARSE_RECOVER), since that is the tree every place and
// highlight kept until now was counted in. The same on the iPhone, the Mac and the Kindle. libxml2 is only the tests' oracle.
#pragma once
#include "../read.h"

// Tags, classes, IDs and attribute names as numbers. One table for each book. Any thread.
typedef struct ReadNames ReadNames;                            // counted, but it grows: read_names_new is its first hold
ReadNames *read_names_new(void);
int32_t read_name(ReadNames *names, AzaStr text);
int32_t read_name_known(ReadNames *names, AzaStr text);        // -1: nobody ever said it
AzaStr read_name_text(ReadNames *names, int32_t number);       // good as long as the table is

// The tags that mean something to a page: their numbers are the first ones in every table, in this order. Any other is an element all the same.
#define READ_TAGS(T) \
  T(TEXT, "") T(HTML, "html") T(BODY, "body") \
  /* never shown */ \
  T(HEAD, "head") T(TITLE, "title") T(SCRIPT, "script") T(STYLE, "style") T(RP, "rp") T(TEMPLATE, "template") T(NOSCRIPT, "noscript") T(LINK, "link") T(META, "meta") \
  /* blocks */ \
  T(ADDRESS, "address") T(ARTICLE, "article") T(ASIDE, "aside") T(BLOCKQUOTE, "blockquote") T(CENTER, "center") T(DD, "dd") T(DETAILS, "details") T(DIALOG, "dialog") \
  T(DIV, "div") T(DL, "dl") T(DT, "dt") T(FIELDSET, "fieldset") T(FIGCAPTION, "figcaption") T(FIGURE, "figure") T(FOOTER, "footer") T(FORM, "form") T(H1, "h1") T(H2, "h2") \
  T(H3, "h3") T(H4, "h4") T(H5, "h5") T(H6, "h6") T(HEADER, "header") T(HGROUP, "hgroup") T(HR, "hr") T(LI, "li") T(MAIN, "main") T(NAV, "nav") T(OL, "ol") T(P, "p") \
  T(PRE, "pre") T(SECTION, "section") T(SUMMARY, "summary") T(TABLE, "table") T(TBODY, "tbody") T(THEAD, "thead") T(TFOOT, "tfoot") T(TR, "tr") T(UL, "ul") \
  T(CAPTION, "caption") T(MATH, "math") \
  /* in a line */ \
  T(A, "a") T(ABBR, "abbr") T(AUDIO, "audio") T(B, "b") T(BIG, "big") T(BR, "br") T(CITE, "cite") T(CODE, "code") T(COL, "col") T(COLGROUP, "colgroup") T(DEL, "del") \
  T(DFN, "dfn") T(EM, "em") T(I, "i") T(IMAGE, "image") T(IMG, "img") T(INS, "ins") T(KBD, "kbd") T(MARK, "mark") T(OBJECT, "object") T(PICTURE, "picture") T(Q, "q") \
  T(RB, "rb") T(RT, "rt") T(RTC, "rtc") T(RUBY, "ruby") T(S, "s") T(SAMP, "samp") T(SMALL, "small") T(SOURCE, "source") T(SPAN, "span") T(STRIKE, "strike") \
  T(STRONG, "strong") T(SUB, "sub") T(SUP, "sup") T(SVG, "svg") T(TD, "td") T(TH, "th") T(TT, "tt") T(U, "u") T(VAR, "var") T(VIDEO, "video") T(WBR, "wbr")
#define READ_TAG(name, text) TAG_##name,
typedef enum { READ_TAGS(READ_TAG) READ_TAG_COUNT } ReadTag;
#undef READ_TAG
static inline bool read_tag_hidden(int32_t t) { return t >= TAG_HEAD && t <= TAG_META; }
static inline bool read_tag_block(int32_t t) { return t == TAG_BODY || (t >= TAG_ADDRESS && t <= TAG_MATH); }

typedef struct {
  int32_t name;            // 0 for text; in lower case and without its prefix
  int32_t parent;          // -1: none; so are the next two
  int32_t first, next;
  int32_t step;            // its step in a CFI: even for an element, odd for text
  int32_t start, count;    // text: where in `units`. An element: its attributes
  int32_t id;              // its ID's number, or -1
  int32_t classes, class_count;
  int32_t end;             // past the last node inside it
} ReadNode;
typedef struct { int32_t name; AzaStr value; } ReadAttribute;  // by local name: `epub:type` is `type`. The document's case
typedef struct { int32_t node, at; bool comment; } ReadBreak;  // in a text node, units in: a comment stood there, or a processing instruction. crengine starts a new run of text at one

typedef struct {
  ReadNames *names;
  const ReadNode *nodes;         int32_t count;
  const uint16_t *units;         int32_t length;
  const ReadAttribute *attributes;
  const int32_t *classes;
  const ReadBreak *breaks;       int32_t break_count;
} ReadMarkup;

// As a browser would have it: as XML when it is well-formed (every node a CFI counts is where it was), and as HTML when it isn't,
// or when `html` says so from the start. In UTF-8, in UTF-16 by its mark, or in what its declaration names. NULL: nothing in it.
const ReadMarkup *read_markup(AzaStr bytes, ReadNames *names, bool html);
// One of the small files that describe a book: a damaged tail still leaves the part before it.
const ReadMarkup *read_markup_description(AzaStr bytes, ReadNames *names);
void read_utf8(AzaBuf *out, AzaStr bytes);                     // a text file, whatever it is in, as UTF-8

static inline bool read_is_element(const ReadMarkup *m, int32_t n) { return m->nodes[n].name != 0; }
AzaStr read_attribute(const ReadMarkup *m, int32_t n, const char *name);   // none: it hasn't that
int32_t read_inside_end(const ReadMarkup *m, int32_t n);       // past the last node inside n
int32_t read_first(const ReadMarkup *m, int32_t in, const char *tag);      // the first inside `in`, in the document's order, or -1
int32_t read_after(const ReadMarkup *m, int32_t in, int32_t last, const char *tag);   // the next one after `last` inside `in`, or -1
int32_t read_child(const ReadMarkup *m, int32_t n, const char *tag);       // the first child, or -1
void read_content(const ReadMarkup *m, int32_t n, AzaBuf *out);            // the text inside it, runs of white space as one space, UTF-8

void read_add_utf16(AzaBuf *out, const uint16_t *units, size_t count);     // as UTF-8
size_t read_to_utf16(AzaStr text, uint16_t *out);              // out NULL: only how many
