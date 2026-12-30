// The markup reader against libxml2, which every place and highlight kept until now was counted with: node for node, text for
// text, attribute for attribute, on the pages in tests/trees, on the invented books, and on many thousands of broken ones made of
// them. `FUZZ=1000000 SEED=7` for more than the few it makes by itself.
#include <dirent.h>
#include <libxml/HTMLparser.h>
#include <libxml/parser.h>
#include <pthread.h>
#include <stdlib.h>

#include "base/unicode.h"
#include "book/markup_inside.h"
#include "book/zip.h"
#include "tests/test.h"

// ---- libxml2's tree as ours -----------------------------------------------------------------------

static bool letter(uint8_t b) { return (b | 0x20) >= 'a' && (b | 0x20) <= 'z'; }
static bool digit(uint8_t b) { return b >= '0' && b <= '9'; }
static bool white(uint8_t b) { return b == ' ' || (b >= 9 && b <= 13); }
static bool one_of(AzaStr is, const char *const *words) {
  for (; *words; words++) if (strlen(*words) == is.length && strncasecmp(*words, is.at, is.length) == 0) return true;
  return false;
}

static void numbered(AzaBuf *out, AzaStr in) {
  static const char *const own[] = {"amp", "lt", "gt", "quot", "apos", NULL};
  for (size_t i = 0; i < in.length;) {
    size_t end = i + 1;
    if (in.at[i] == '&') while (end < in.length && (letter((uint8_t)in.at[end]) || (end > i + 1 && digit((uint8_t)in.at[end])))) end++;
    AzaStr name = {in.at + i + 1, end - i - 1};
    bool plain = in.at[i] != '&' || end >= in.length || in.at[end] != ';' || end == i + 1;
    for (int k = 0; own[k]; k++) plain |= aza_same(name, aza_str(own[k]));
    if (plain) {
      aza_add(out, aza_bytes(in.at + i, end - i));
      i = end;
      continue;
    }
    // Any of HTML's: the ones Read knows are tried in a test of their own.
    static const struct { const char *name; int is; } some[] = {{"nbsp", 160}, {"mdash", 8212}, {"hellip", 8230}, {"shy", 173}, {"euro", 8364}, {"frac12", 189}, {"minus", 8722}, {"Dagger", 8225}, {"copy", 169},
      {"times", 215}, {"cent", 162}, {"rdquo", 8221}, {"eacute", 233}, {"Prime", 8243}, {"deg", 176}};
    int is = 0;
    for (size_t k = 0; k < sizeof some / sizeof *some; k++) if (aza_same(name, aza_str(some[k].name))) is = some[k].is;
    if (is) aza_add_format(out, "&#%d;", is);
    else aza_add_byte(out, ' ');
    i = end + 1;
  }
}

static void spelled(AzaBuf *out, AzaStr in) {
  static const char *const empty[] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr", NULL};
  const uint8_t *b = (const uint8_t *)in.at;
  for (size_t i = 0; i < in.length;) {
    if (b[i] != '<' || i + 1 >= in.length || !letter(b[i + 1])) {
      aza_add_byte(out, b[i++]);
      continue;
    }
    size_t name = i + 1;
    while (name < in.length && (letter(b[name]) || digit(b[name]) || b[name] == ':')) name++;
    size_t end = name;
    while (end < in.length && b[end] != '>' && b[end] != '<') end++;
    if (!(end < in.length && b[end] == '>' && b[end - 1] == '/' && end - 1 >= name && (name == end - 1 || white(b[name])))) {
      aza_add(out, aza_bytes(b + i, name - i));
      i = name;
      continue;
    }
    size_t stop = end - 1;
    while (stop > name && white(b[stop - 1])) stop--;
    aza_add(out, aza_bytes(b + i, stop - i));
    aza_add_byte(out, '>');
    AzaStr own = {in.at + i + 1, name - i - 1};
    if (!one_of(own, empty)) aza_add_format(out, "</%.*s>", AZA_ARG(own));
    i = end + 1;
  }
}

typedef struct { int32_t parent, step, end; AzaBuf name, text; AZA_LIST(ReadBreak) breaks; AZA_LIST(AzaBuf) attributes; int32_t last, elements; } Node;   // attributes: a name, its value, …
typedef struct { Node *items; size_t count, room; } Nodes;

static void nodes_free(Nodes *n) {
  for (size_t i = 0; i < n->count; i++) {
    aza_free(&n->items[i].name);
    aza_free(&n->items[i].text);
    free(n->items[i].breaks.items);
    for (size_t k = 0; k < n->items[i].attributes.count; k++) aza_free(&n->items[i].attributes.items[k]);
    free(n->items[i].attributes.items);
  }
  free(n->items);
  *n = (Nodes){0};
}

static void wants(xmlDocPtr doc, Nodes *n) {
  xmlNodePtr root = xmlDocGetRootElement(doc), at = root;
  int32_t in = -1;
  while (at) {
    bool deeper = false;
    if (at->type == XML_ELEMENT_NODE) {
      Node e = {.parent = in, .last = -1, .step = 2};
      if (in >= 0) e.step = ++n->items[in].elements * 2;
      aza_add_lower(&e.name, aza_str((const char *)at->name));
      for (xmlAttrPtr a = at->properties; a; a = a->next) {
        const char *local = strrchr((const char *)a->name, ':');
        AzaBuf name = {0}, value = {0};
        aza_add_text(&name, local ? local + 1 : (const char *)a->name);
        for (xmlNodePtr t = a->children; t; t = t->next) if (t->content) aza_add_text(&value, (const char *)t->content);
        AZA_PUSH(&e.attributes, name);
        AZA_PUSH(&e.attributes, value);
      }
      if (in >= 0) n->items[in].last = (int32_t)n->count;
      AZA_PUSH(n, e);
      if (at->children) in = (int32_t)n->count - 1, deeper = true;
      else n->items[n->count - 1].end = (int32_t)n->count;
    } else if ((at->type == XML_TEXT_NODE || at->type == XML_CDATA_SECTION_NODE) && at->content && at->content[0] && in >= 0) {
      int32_t last = n->items[in].last;
      if (last < 0 || n->items[last].name.length) {
        Node e = {.parent = in, .last = -1, .step = n->items[in].elements * 2 + 1};
        last = n->items[in].last = (int32_t)n->count;
        AZA_PUSH(n, e);
        n->items[last].end = last + 1;
      }
      aza_add_text(&n->items[last].text, (const char *)at->content);
    } else if ((at->type == XML_COMMENT_NODE || at->type == XML_PI_NODE) && in >= 0) {
      int32_t last = n->items[in].last;
      if (last >= 0 && !n->items[last].name.length) AZA_PUSH(&n->items[last].breaks, ((ReadBreak){last, (int32_t)read_to_utf16(aza_all(&n->items[last].text), NULL), at->type == XML_COMMENT_NODE}));
    }
    if (deeper) {
      at = at->children;
      continue;
    }
    while (at != root && !at->next && at->parent) {
      at = at->parent;
      n->items[in].end = (int32_t)n->count;
      in = n->items[in].parent;
    }
    at = at == root ? NULL : at->next;
  }
}

typedef enum { AS_XML, AS_FAR, AS_HTML } How;

static xmlDocPtr theirs(AzaStr utf8, How how) {
  AzaBuf ready = {0};
  if (how == AS_HTML) spelled(&ready, utf8);
  else numbered(&ready, utf8);
  xmlDocPtr doc = NULL;
  if (ready.length) {
    doc = how == AS_HTML ? htmlReadMemory(ready.at, (int)ready.length, "c.html", "utf-8", HTML_PARSE_RECOVER | HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING)
      : xmlReadMemory(ready.at, (int)ready.length, "c.xhtml", "utf-8", XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING | XML_PARSE_NOCDATA | XML_PARSE_HUGE | XML_PARSE_COMPACT | (how == AS_FAR ? XML_PARSE_RECOVER : 0));
  }
  aza_free(&ready);
  return doc;
}

// ---- held against each other ----------------------------------------------------------------------

static char why[512];
#define DIFFERS(...) return snprintf(why, sizeof why, __VA_ARGS__), false

static bool same_tree(const ReadMarkup *m, const Nodes *n) {
  if (!m) {
    if (n->count) DIFFERS("nothing, not %zu nodes", n->count);
    return true;
  }
  if (!n->count) DIFFERS("%d nodes, not nothing", m->count);
  int32_t breaks = 0;
  static AzaBuf own;
  for (int32_t i = 0; i < m->count && i < (int32_t)n->count; i++) {
    const ReadNode *a = &m->nodes[i];
    const Node *b = &n->items[i];
    AzaStr name = read_name_text(m->names, a->name);
    if (!aza_same(name, aza_all(&b->name))) DIFFERS("node %d is <%.*s>, not <%.*s>", i, AZA_ARG(name), AZA_ARG(aza_all(&b->name)));
    if (a->parent != b->parent || a->step != b->step || a->end != b->end) DIFFERS("node %d <%.*s>: parent %d step %d end %d, not %d %d %d", i, AZA_ARG(name), a->parent, a->step, a->end, b->parent, b->step, b->end);
    if ((a->first >= 0 && (a->first != i + 1 || m->nodes[a->first].parent != i)) || (a->first < 0 && a->end != i + 1)) DIFFERS("node %d: its first is %d", i, a->first);
    if (a->next >= 0 ? a->next != a->end || m->nodes[a->next].parent != a->parent : a->parent >= 0 && a->end != m->nodes[a->parent].end) DIFFERS("node %d: its next is %d", i, a->next);
    if (!a->name) {
      aza_clear(&own);
      read_add_utf16(&own, m->units + a->start, (size_t)a->count);
      if (!aza_same(aza_all(&own), aza_all(&b->text))) DIFFERS("text %d is \"%.*s\", not \"%.*s\"", i, (int)(own.length < 99 ? own.length : 99), own.at, (int)(b->text.length < 99 ? b->text.length : 99), b->text.at);
      for (size_t k = 0; k < b->breaks.count; k++) {
        ReadBreak want = b->breaks.items[k];
        if (want.at >= a->count) continue;
        if (breaks >= m->break_count || m->breaks[breaks].node != i || m->breaks[breaks].at != want.at || m->breaks[breaks].comment != want.comment) DIFFERS("text %d: no break at %d", i, want.at);
        breaks++;
      }
      continue;
    }
    if ((size_t)a->count * 2 != b->attributes.count) DIFFERS("node %d <%.*s> has %d attributes, not %zu", i, AZA_ARG(name), a->count, b->attributes.count / 2);
    AzaStr id = AZA_NONE;
    for (int32_t k = 0; k < a->count; k++) {
      const ReadAttribute *is = &m->attributes[a->start + k];
      AzaStr key = aza_all(&b->attributes.items[k * 2]), value = aza_all(&b->attributes.items[k * 2 + 1]);
      if (!aza_same(read_name_text(m->names, is->name), key)) DIFFERS("node %d: attribute %.*s, not %.*s", i, AZA_ARG(read_name_text(m->names, is->name)), AZA_ARG(key));
      if (!aza_same(is->value, value)) DIFFERS("node %d: %.*s is \"%.*s\", not \"%.*s\"", i, AZA_ARG(key), (int)(is->value.length < 99 ? is->value.length : 99), is->value.at, (int)(value.length < 99 ? value.length : 99), value.at);
      if (aza_same(key, AZA_STR("id"))) id = value;
    }
    if (id.at ? a->id < 0 || !aza_same(read_name_text(m->names, a->id), id) : a->id >= 0) DIFFERS("node %d: its ID", i);
  }
  if (m->count != (int32_t)n->count) DIFFERS("%d nodes, not %zu", m->count, n->count);
  if (breaks != m->break_count) DIFFERS("%d breaks, not %d", m->break_count, breaks);
  return true;
}

static const ReadMarkup *ours(AzaStr utf8, ReadNames *names, How how) {
  ReadTree *t = read_tree_of(names);
  ReadSource source = how == AS_HTML ? read_for_html(utf8, &t->source) : read_for_xml(utf8, &t->source);
  read_tree_start(t, source.length);
  bool kept = true;
  if (how == AS_HTML) read_html(t, source);
  else kept = read_xml(t, source, how == AS_FAR);
  const ReadMarkup *m = kept ? read_tree_finish(t) : NULL;
  read_tree_back(t);
  return m;
}

static int deepest(const Nodes *n) {
  int most = 0, depth = 0;
  for (size_t i = 0; i < n->count; i++) {
    depth = 0;
    for (int32_t k = (int32_t)i; k >= 0 && depth < 300; k = n->items[k].parent) depth++;
    if (depth > most) most = depth;
  }
  return most;
}

static ReadNames *all_names;
static size_t trees[3], nodes_seen[3];  // what there was to compare, so that a test of nothing shows

static bool same(AzaStr utf8, How how) {
  if (!utf8.length) return true;
  const ReadMarkup *m = ours(utf8, all_names, how);
  xmlDocPtr doc = theirs(utf8, how);
  Nodes n = {0};
  if (doc) wants(doc, &n);
  trees[how] += n.count > 0;
  nodes_seen[how] += n.count;
  bool is = same_tree(m, &n);
  // Its own limit: 256 elements deep it stops reading HTML.
  if (!is && how == AS_HTML && deepest(&n) > 250) is = true;
  // A description that names an encoding nobody knows is still one for us.
  if (!is && how == AS_FAR && !n.count && aza_find(utf8, AZA_STR("encoding")) >= 0) is = true;
  nodes_free(&n);
  if (doc) xmlFreeDoc(doc);
  aza_snap_drop(m);
  return is;
}

// ---- the pages ------------------------------------------------------------------------------------

typedef AZA_LIST(AzaStr) Pages;
static Pages pages;
static AzaArena kept;

static void add_page(AzaStr bytes) { AZA_PUSH(&pages, aza_put_str(&kept, (AzaStr){bytes.at ? bytes.at : "", bytes.length})); }

static void add_folder(const char *folder, const char *end) {
  DIR *d = opendir(folder);
  if (!d) return;
  struct dirent **all;
  closedir(d);
  int count = scandir(folder, &all, NULL, alphasort);
  for (int i = 0; i < count; i++) {
    char path[1024];
    AzaBuf buf = {0};
    snprintf(path, sizeof path, "%s/%s", folder, all[i]->d_name);
    if (aza_ends(aza_str(path), aza_str(end)) && aza_read_file(&buf, path, NULL)) add_page(aza_all(&buf));
    aza_free(&buf);
    free(all[i]);
  }
  free(all);
}

// What a book has of markup.
static void add_book(const char *path) {
  const ReadZip *zip = read_zip_open(path, NULL);
  if (!zip) return;
  const ReadZipEntry *entries;
  int32_t count = read_zip_entries(zip, &entries);
  for (int32_t i = 0; i < count; i++) {
    static const char *const kinds[] = {"html", ".htm", ".opf", ".ncx", ".xml"};
    bool wanted = false;
    for (int k = 0; k < 5; k++) wanted |= aza_ends(entries[i].path, aza_str(kinds[k]));
    AzaBuf file = {0};
    if (wanted && read_zip_file(zip, entries[i].path, 1 << 26, &file, NULL)) add_page(aza_all(&file));
    aza_free(&file);
  }
  aza_snap_drop(zip);
}

static int found;
// Cuts out all that makes no difference, and says what is left.
static void tell(AzaStr is, How how) {
  char *text = malloc(is.length + 1);
  size_t length = is.length;
  memcpy(text, is.at, length);
  for (size_t piece = length / 2; piece; piece /= 2) {
    bool again = true;
    while (again) {
      again = false;
      for (size_t at = 0; at + piece <= length;) {
        AzaBuf less = {0};
        aza_add(&less, aza_bytes(text, at));
        aza_add(&less, aza_bytes(text + at + piece, length - at - piece));
        if (aza_is_utf8(aza_all(&less)) && !same(aza_all(&less), how)) {
          memcpy(text, less.at, length -= piece);
          again = true;
        } else at += piece;
        aza_free(&less);
      }
    }
  }
  same(aza_bytes(text, length), how);
  fprintf(stderr, "%s: %s\n  «", (const char *[]){"XML", "description", "HTML"}[how], why);
  for (size_t i = 0; i < length && i < 400; i++) (uint8_t)text[i] < 32 || text[i] == '\\' ? fprintf(stderr, "\\x%02x", (uint8_t)text[i]) : fputc(text[i], stderr);
  fprintf(stderr, "»\n");
  free(text);
  found++;
}

static void check(AzaStr bytes) {
  static AzaBuf room;
  AzaBuf own = {0};
  bool and;
  AzaStr utf8 = read_in_utf8(bytes, &own, &room, &and);
  for (How how = AS_XML; how <= AS_HTML; how++) {
    bool fine = same(utf8, how);
    aza_checks++;
    if (fine) continue;
    aza_failures++;
    if (found < 12) tell(utf8, how);
  }
  aza_free(&own);
}

static void pages_as_they_are(void) {
  add_folder("../tests/trees", ".html");
  CHECK_INT(pages.count, 21);
  static const char *const books[] = {"arabic", "broken", "css", "damaged-chapter", "german", "hebrew", "japanese", "long", "many", "mixed", "novel", "onefile", "pictures"};
  for (size_t i = 0; i < sizeof books / sizeof *books; i++) {
    char path[256];
    snprintf(path, sizeof path, "../.build/books/%s.epub", books[i]);
    add_book(path);
  }
  for (size_t i = 0; i < pages.count; i++) check(pages.items[i]);
  printf("%zu pages\n", pages.count);
}

// ---- broken ones ----------------------------------------------------------------------------------

static uint64_t seed = 1;
static uint64_t any(void) {
  seed += 0x9e3779b97f4a7c15;
  uint64_t z = seed;
  z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
  z = (z ^ z >> 27) * 0x94d049bb133111eb;
  return z ^ z >> 31;
}
static size_t below(size_t end) { return end ? (size_t)(any() % end) : 0; }

static const char *const pieces[] = {
  "<", ">", "/>", "</", "&", ";", "\"", "'", "=", " ", "\n", "\r\n", "\r", "\t", "]]>", "<![CDATA[", "<!--", "-->", "--", "-", "--!>", "<?", "?>", "<?xml version=\"1.0\"?>", "<!", "<!DOCTYPE html>", "<!DOCTYPE",
  "<html>", "</html>", "<head>", "</head>", "<body>", "</body>", "<body class=\"x y\">", "<p>", "</p>", "<p", "<p/>", "<br>", "<br/>", "</br>", "<hr>", "<div>", "</div>", "<span>", "</span>", "<b>", "</b>", "<i>", "</i>",
  "<table>", "</table>", "<tr>", "</tr>", "<td>", "</td>", "<th>", "<tbody>", "</tbody>", "<thead>", "<tfoot>", "<caption>", "<col>", "<colgroup>", "<ul>", "</ul>", "<ol>", "</ol>", "<li>", "</li>", "<dl>", "<dt>", "<dd>", "</dl>",
  "<h1>", "</h1>", "<h2>", "</h3>", "<a href=\"x\">", "</a>", "<a id=\"n\"/>", "<img src=x>", "<script>", "</script>", "<style>", "</style>", "<title>", "</title>", "<link>", "<meta charset=\"latin1\">", "<base>",
  "<form>", "</form>", "<input checked>", "<select><option>", "</select>", "<font>", "<center>", "<pre>", "</pre>", "<address>", "<fieldset>", "<legend>", "<frameset>", "<frame>", "<noframes>", "<iframe>", "<object>",
  "<menu>", "<dir>", "<xmp>", "<listing>", "<noscript>", "</noscript>", "<svg:g>", "</svg:g>", "<x:y xmlns:x=\"u\">", "<_>", "<:a>", "<a.b>", "<section>", "</section>", "<ruby>", "<rt>",
  "&amp;", "&lt;", "&gt", "&nbsp;", "&eacute;", "&unknown;", "&#65;", "&#x1F600;", "&#0;", "&#xD800;", "&#1114112;", "&#x;", "&#", "&#38;", "&#10;", "&my_own;", "&a-b;", "&thetasym;", "&hearts;", "&é;",
  " id=\"q\"", " class='a b'", " class=\"\"", " x:id=\"z\"", " id=u", " disabled", " a=\"1\" a=\"2\"", " A=1", " xmlns=\"http://www.w3.org/1999/xhtml\"", " xmlns:epub=\"e\"", " epub:type=\"t\"", " =\"\"", " a=", " a='<'", " a=\"&lt;&#38;\n\t\"",
  "\x01", "\x7f", "\x0b", "\xc2\xa0", "\xef\xbf\xbe", "\xef\xbb\xbf", "é", "漢字", "😀", "\xcc\x81", "·", "x", "1", "word words", "  ",
  "<!ENTITY my_own \"text\">", "<!ENTITY my_own \"<b>&a-b;</b>\">", "<!ENTITY a-b '&#60;p>'>", "<!ENTITY % p_e \"<!ENTITY a-b 'c'>\">", "%p_e;", "<!ENTITY a-b SYSTEM \"file\">", "<!ELEMENT p (#PCDATA|b)*>", "<!ELEMENT p (a,(b|c)+)?>",
  "<!ATTLIST p id ID #IMPLIED>", "<!ATTLIST p class NMTOKENS 'a  b'>", "<!ATTLIST x:y xmlns:x CDATA #FIXED \"u\">", "<!NOTATION n SYSTEM \"n\">", "<!DOCTYPE p [", "]>", "[", "]", "(", ")", "|", "SYSTEM \"u\"", "PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"u\"",
  " encoding=\"windows-1252\"", " standalone='yes'", " standalone=\"no\"", " encoding='UTF-8'", "version='1.1'",
};
enum { PIECES = sizeof pieces / sizeof *pieces };

static void one_piece(AzaBuf *to) {
  if (below(16) == 0) {
    static const char tags[][12] = {"p", "div", "b", "em", "span", "li", "td", "table", "body", "head", "h4", "a", "html", "q", "style", "option", "area", "param", "embed", "wbr", "nav", "math"};
    aza_add_format(to, below(3) ? "<%s>" : "</%s>", tags[below(22)]);
  } else aza_add_text(to, pieces[below(PIECES)]);
}

// One that is well-formed, unless its mistakes are the kind only a parser sees.
static void whole_page(AzaBuf *to) {
  static const char *const starts[] = {"", "", "<?xml version=\"1.0\"?>", "<?xml version='1.0' encoding='UTF-8'?>\r\n", "<?xml version='1.1' encoding=\"iso-8859-1\" standalone='yes' ?>", "\xef\xbb\xbf",
    "<?xml version='1.0' standalone=\"no\"?>", "<?xml version='1.0' encoding='x-sjis'?>", "<?xml version='1.0' encoding='utf-8n'?>", "<!-- a -->", "<?p i?>\n", "<?xml version='1.0' encoding='windows-1252'?>"};
  static const char *const types[] = {"", "", "", "<!DOCTYPE html>", "<!DOCTYPE a PUBLIC '-//W3C//DTD XHTML 1.1//EN' \"http://u\">", "<!DOCTYPE html SYSTEM 'x'>", "<!DOCTYPE a ["};
  static const char *const declared[] = {"<!ENTITY my_own \"text\">", "<!ENTITY my_own \"<b>&a-b;</b>&#38;\">", "<!ENTITY a-b '&#60;p/>'>", "<!ENTITY a-b '&#38;#60;'>", "<!ENTITY a-b '&a-b;'>", "<!ENTITY a-b 'x' >", "<!ENTITY % p_e \"<!ENTITY a-b 'c'>\">",
    "%p_e;", "<!ENTITY a-b SYSTEM \"file\">", "<!ENTITY a-b PUBLIC 'p' 'file#x'>", "<!ENTITY a-b SYSTEM 'f' NDATA n>", "<!ELEMENT p (#PCDATA|b)*>", "<!ELEMENT p ( a ,(b|c)+ , d*)?>", "<!ELEMENT p EMPTY>", "<!ELEMENT p (#PCDATA)>",
    "<!ATTLIST p id ID #IMPLIED>", "<!ATTLIST p class NMTOKENS 'a  b' x CDATA #REQUIRED>", "<!ATTLIST x:y xmlns:x CDATA #FIXED \"u\">", "<!ATTLIST p class (a|b) 'a' t NOTATION (n) #IMPLIED>", "<!NOTATION n SYSTEM \"n\">", "<!NOTATION n PUBLIC 'n'>",
    "<!-- c -->", "<?p i?>", " \n", "<!ENTITY % p_f '&#37;p_e;'>", "%p_f;", "<!ENTITY % p_g SYSTEM 'x'>", "%p_g;", "<!ATTLIST p class CDATA #IMPLIED class NMTOKEN #IMPLIED>"};
  static const char *const tags[] = {"p", "p", "b", "div", "x:y", "I", "a", "span", "e.x-1", "é", ":a", "a:", "a:1", "script", "svg", "br"};
  static const char *const attributes[] = {" id='q'", " class=\"  a \n b\"", " x:id=\"z\"", " a = \"&lt;&#38;\r\n\t &amp;é’漢😀\"", " b='&my_own;'", " c='&a-b;'", " xmlns='http://www.w3.org/1999/xhtml'", " xmlns:x='u'", " xmlns:x=''", " xml:lang='en'",
    " xml:space='preserve'", "\n\td=\"\"", " long=\"a value that is longer than sixteen bytes, and than thirty-two\"", " x:a='1' y:a='2'", " g='&#x20; x &#10;'"};
  static const char *const texts[] = {"word", " ", "\n", "\r\n", "\r", "\t", "some words, more than sixteen bytes of them", "é", "“Quoted”—so ‘it’ is…", "漢字とかな、カタカナ。", "شيء من النص العربي", "😀😀", "x😀y漢z", "&amp;", "&lt;b&gt;", "&quot;&apos;", "&#65;&#x1F600;", "&nbsp;",
    "&my_own;", "&a-b;", "]", "]]", "] ]>", ">", "<!-- a - b -->", "<!--é-->", "<?x y?>", "<![CDATA[<a>&amp;\r\n]]>", "<![CDATA[]]>", "<![CDATA[]]]]>", "\x7f", "\xc2\x85", "&eacute;", "\xef\xbf\xbd", "\xef\xbc\x81", "\xee\x80\x80"};
#define ONE_OF(of) of[below(sizeof of / sizeof *of)]
  aza_add_text(to, ONE_OF(starts));
  const char *type = ONE_OF(types);
  aza_add_text(to, type);
  if (*type && type[strlen(type) - 1] == '[') {
    for (size_t n = below(7); n--;) aza_add_text(to, ONE_OF(declared));
    aza_add_text(to, "]>");
  }
  const char *open[64];
  int depth = 0;
  for (size_t n = 1 + below(60); n--;) {
    size_t what = depth ? below(8) : 0;
    if (what < 2 && depth < 64) {
      const char *tag = ONE_OF(tags);
      aza_add_format(to, "<%s", tag);
      for (size_t k = below(4); k--;) aza_add_text(to, ONE_OF(attributes));
      bool closed = depth && below(4) == 0;
      aza_add_text(to, closed ? below(2) ? " />" : "/>" : below(8) ? ">" : " >");
      if (!closed) open[depth++] = tag;
    } else if (what == 2 && depth > 1) aza_add_format(to, below(8) ? "</%s>" : "</%s\n>", open[--depth]);
    else aza_add_text(to, ONE_OF(texts));
  }
  while (depth) aza_add_format(to, "</%s>", open[--depth]);
  if (below(4) == 0) aza_add_text(to, below(2) ? "\n<!-- e -->" : " <?x?>");
}

static void broken_page(AzaBuf *to) {
  static AzaBuf from;
  aza_clear(&from);
  if (below(4) == 0) {
    aza_clear(to);
    whole_page(to);
    for (size_t n = below(3) ? 0 : 1 + below(2); n--;) {
      size_t cut = below(to->length), take = below(3) ? 0 : below(8);
      if (cut + take > to->length) take = 0;
      aza_add(&from, aza_upto(aza_all(to), cut));
      if (below(2)) one_piece(&from);
      aza_add(&from, aza_from(aza_all(to), cut + take));
      AzaBuf other = from;
      from = *to;
      *to = other;
      aza_clear(&from);
    }
    return;
  }
  if (below(4) == 0) {
    // Out of nothing but pieces.
    if (below(2)) aza_add_text(&from, below(2) ? "<!DOCTYPE p [" : "<html><body>");
    for (size_t n = 1 + below(24); n--;) one_piece(&from);
  } else {
    AzaStr page = pages.items[below(3) ? below(21) : below(pages.count)];
    size_t length = 16 + below(below(8) ? 700 : 6000), at = below(3) && page.length > length ? below(page.length - length) : 0;
    if (below(2) && at) aza_add(&from, aza_upto(page, below(400)));
    aza_add(&from, aza_upto(aza_from(page, at), length));
    for (size_t n = below(4); n; n--) {
      aza_clear(to);
      size_t cut = below(from.length + 1), take = below(4) ? 0 : below(from.length - cut + 1);
      if (take > 64) take = below(64);
      aza_add(to, aza_bytes(from.at, cut));
      for (size_t k = below(4); k--;) one_piece(to);
      aza_add(to, aza_bytes(from.at + cut + take, from.length - cut - take));
      AzaBuf other = from;
      from = *to;
      *to = other;
    }
    if (from.length && below(16) == 0) from.at[below(from.length)] = (char)any();
  }
  aza_clear(to);
  aza_add(to, aza_all(&from));
}

static void broken_pages(void) {
  size_t count = getenv("FUZZ") ? strtoull(getenv("FUZZ"), NULL, 10) : 1 << 14;
  if (getenv("SEED")) seed = strtoull(getenv("SEED"), NULL, 10);
  AzaBuf page = {0};
  for (size_t i = 0; i < count && found < 12; i++) {
    broken_page(&page);
    check(aza_all(&page));
  }
  aza_free(&page);
  printf("trees: %zu XML, %zu descriptions, %zu HTML; nodes: %zu, %zu, %zu\n", trees[0], trees[1], trees[2], nodes_seen[0], nodes_seen[1], nodes_seen[2]);
}

// ---- names ----------------------------------------------------------------------------------------

enum { THREADS = 4, NAMES = 20000 };
static ReadNames *shared;
static int32_t said_by[THREADS][NAMES];

static void *says_names(void *which) {
  int me = (int)(intptr_t)which;
  for (int i = 0; i < NAMES; i++) {
    char text[64];
    int k = me & 1 ? NAMES - 1 - i : i;
    int n = snprintf(text, sizeof text, k % 3 ? "name-%d" : "a-longer-name-than-most-%d", k);
    said_by[me][k] = read_name(shared, aza_bytes(text, (size_t)n));
    if (!aza_same(read_name_text(shared, said_by[me][k]), aza_bytes(text, (size_t)n))) said_by[me][k] = -1;
    if (k % 64) continue;
    // Pages of one book, by several at once.
    const ReadMarkup *m = read_markup(AZA_STR("<html><body><p class='a b'>One<b id='c'>two</b></p><p>"), shared, k % 128 == 0);
    if (!m || m->count != 7 || m->nodes[2].class_count != 2) said_by[me][k] = -1;
    aza_snap_drop(m);
  }
  return NULL;
}

static void names(void) {
  shared = read_names_new();
#define SAME_NUMBER(name, text) CHECK_INT(read_name(shared, AZA_STR(text)), TAG_##name);
  READ_TAGS(SAME_NUMBER)
#undef SAME_NUMBER
  CHECK_INT(read_name_known(shared, AZA_STR("nobody")), -1);
  CHECK_INT(read_name(shared, AZA_STR("nobody")), READ_TAG_COUNT);
  CHECK_INT(read_name_known(shared, AZA_STR("nobody")), READ_TAG_COUNT);
  CHECK_INT(read_name(shared, AZA_NONE), 0);
  AzaStr first = read_name_text(shared, READ_TAG_COUNT);
  pthread_t threads[THREADS];
  for (int i = 0; i < THREADS; i++) pthread_create(&threads[i], NULL, says_names, (void *)(intptr_t)i);
  for (int i = 0; i < THREADS; i++) pthread_join(threads[i], NULL);
  int wrong = 0;
  for (int k = 0; k < NAMES; k++) for (int i = 0; i < THREADS; i++) wrong += said_by[i][k] < 0 || said_by[i][k] != said_by[0][k];
  CHECK_INT(wrong, 0);
  CHECK(read_name_text(shared, READ_TAG_COUNT).at == first.at);
  aza_snap_drop(shared);
}

// ---- bytes in -------------------------------------------------------------------------------------

static void encodings(void) {
#define IN(bytes, text)                              \
  do {                                               \
    AzaBuf out_ = {0};                               \
    read_utf8(&out_, AZA_STR(bytes));                \
    CHECK_STR(aza_all(&out_), text);                 \
    aza_free(&out_);                                 \
  } while (0)
  IN("plain", "plain");
  IN("\xff\xfe" "A\0\xe9\0\x3d\xd8\x00\xde" "B", "A\u00e9\U0001f600");
  IN("\xfe\xff" "\0A\0\xe9\xd8\x3d\xde\x00", "A\u00e9\U0001f600");
  IN("\xff\xfe" "A\0\x3d\xd8" "B\0", "A\ufffdB");
  IN("<?xml encoding='ISO-8859-1'?>\x93\xe9\x94\x80", "<?xml encoding='ISO-8859-1'?>\u201c\u00e9\u201d\u20ac");
  // Each broken beginning of a character is one sign that something is missing, as the apps have always had it.
  IN("A\xe2\x82" "A", "A\ufffdA");
  IN("\xf0\x9f\x98", "\ufffd");
  IN("\xf0\x80\x80\x80", "\ufffd\ufffd\ufffd\ufffd");
  IN("\xed\xa0\x80", "\ufffd\ufffd\ufffd");
  IN("\xf4\x90\x80\x80", "\ufffd\ufffd\ufffd\ufffd");
  IN("\xf5\x80", "\ufffd\ufffd");
  // Whether bytes are UTF-8, by the block and one by one.
  int differ = 0;
  for (int i = 0; i < 1 << 15; i++) {
    static const char *const parts[] = {"abcdefgh", "\xc3\xa9", "\xe2\x80\x99", "\xf0\x9f\x98\x80", "\xef\xbf\xbf", "\xed\x9f\xbf", "\xf4\x8f\xbf\xbf", "                "};
    uint8_t bytes[256];
    size_t n = 0, most = below(200);
    while (n < most) {
      AzaStr part = aza_str(parts[below(8)]);
      memcpy(bytes + n, part.at, part.length);
      n += part.length;
    }
    if (n && below(2)) bytes[below(n)] = (uint8_t)any();
    static AzaBuf room;
    AzaBuf own = {0};
    bool and = false;
    AzaStr is = read_in_utf8(aza_bytes(bytes, n), &own, &room, &and);
    if (is.at == (char *)bytes) differ += !aza_same(is, aza_all(&room)) || and != (memchr(bytes, '&', n) != NULL);
    bool mark = n >= 2 && ((bytes[0] == 0xff && bytes[1] == 0xfe) || (bytes[0] == 0xfe && bytes[1] == 0xff));
    differ += !mark && (is.at == (char *)bytes) != aza_is_utf8(aza_bytes(bytes, n));
    differ += !aza_is_utf8(is);
    // And back: as many units as there should be.
    uint16_t units[1024];
    AzaBuf back = {0};
    size_t count = read_to_utf16(is, NULL);
    differ += read_to_utf16(is, units) != count;
    read_add_utf16(&back, units, count);
    differ += !aza_same(aza_all(&back), is);
    aza_free(&back);
    aza_free(&own);
  }
  CHECK_INT(differ, 0);
}

static void characters_by_name(void) {
  static const char *const known = "nbsp=\u00a0 mdash=— ndash=– hellip=… lsquo=‘ rsquo=’ ldquo=“ rdquo=” laquo=« raquo=» copy=© reg=® trade=™ deg=° middot=· bull=• sect=§ para=¶ dagger=† Dagger=‡ times=× "
    "divide=÷ frac12=½ frac14=¼ frac34=¾ eacute=é egrave=è ecirc=ê euml=ë aacute=á agrave=à acirc=â auml=ä aring=å atilde=ã ccedil=ç iacute=í igrave=ì icirc=î iuml=ï ntilde=ñ oacute=ó ograve=ò ocirc=ô ouml=ö "
    "otilde=õ oslash=ø uacute=ú ugrave=ù ucirc=û uuml=ü szlig=ß Eacute=É Ouml=Ö Uuml=Ü Auml=Ä aelig=æ oelig=œ euro=€ pound=£ yen=¥ cent=¢ shy=\u00ad ensp=\u2002 emsp=\u2003 thinsp=\u2009 zwnj=\u200c zwj=\u200d prime=′ "
    "Prime=″ minus=− amp=& lt=< gt=> quot=\" apos=' Omega=\x20 whatever=\x20";
  int count = 0;
  for (AzaStr rest = aza_str(known), one; (one = aza_split(&rest, AZA_STR(" "))).at; count++) {
    if (!one.length) break;
    AzaStr name = aza_split(&one, AZA_STR("="));
    char page[64];
    int n = snprintf(page, sizeof page, "<p>&%.*s;</p>", AZA_ARG(name));
    ReadNames *own = read_names_new();
    const ReadMarkup *m = read_markup(aza_bytes(page, (size_t)n), own, false);
    AzaBuf text = {0};
    read_add_utf16(&text, m->units, (size_t)m->length);
    if (!aza_same(aza_all(&text), one.length ? one : AZA_STR(" "))) fprintf(stderr, "&%.*s; is %.*s\n", AZA_ARG(name), AZA_ARG(aza_all(&text))), aza_failures++;
    aza_free(&text);
    aza_snap_drop(m);
    aza_snap_drop(own);
  }
  CHECK(count > 72);
}

// ---- asking ---------------------------------------------------------------------------------------

static void asking(void) {
  ReadNames *own = read_names_new();
  const ReadMarkup *m = read_markup(AZA_STR("<html xmlns:epub='e'><body id='top'><P class=' a  b\u3000c '>One<!-- x -->two<?y?> <b epub:type='x' type='y'> three\u00a0</b></P><ul><li>1</li><li>2</li></ul></body></html>"), own, true);
  int32_t body = read_first(m, 0, "body"), p = read_first(m, 0, "p"), b = read_child(m, p, "b"), li = read_first(m, body, "li");
  CHECK_STR(read_attribute(m, body, "id"), "top");
  CHECK_STR(read_attribute(m, b, "type"), "x");
  CHECK(!read_attribute(m, b, "class").at);
  CHECK(!read_attribute(m, p + 1, "class").at);
  CHECK_INT(m->nodes[p].class_count, 3);
  CHECK_STR(read_name_text(own, m->classes[m->nodes[p].classes + 2]), "c");
  CHECK(read_is_element(m, b) && !read_is_element(m, p + 1));
  CHECK_INT(read_child(m, body, "b"), -1);
  CHECK_INT(read_first(m, 0, "nowhere"), -1);
  CHECK_INT(read_after(m, body, li, "li"), li + 2);
  CHECK_INT(read_after(m, body, li + 2, "li"), -1);
  CHECK_INT(read_after(m, p, p, "li"), -1);
  CHECK_INT(read_inside_end(m, 0), m->count);
  CHECK_INT(read_inside_end(m, li), li + 2);
  AzaBuf text = {0};
  read_content(m, body, &text);
  CHECK_STR(aza_all(&text), "Onetwo three 12");
  aza_free(&text);
  CHECK_INT(m->break_count, 2);
  CHECK(m->breaks[0].at == 3 && m->breaks[0].comment && m->breaks[1].at == 6 && !m->breaks[1].comment && m->breaks[1].node == p + 1);
  aza_snap_drop(m);
  CHECK(!read_markup(AZA_NONE, own, false) && !read_markup(AZA_STR(" \n"), own, false) && !read_markup_description(AZA_STR("no"), own));
  m = read_markup_description(AZA_STR("<?xml version='1.0' encoding='made-up'?><package><spine><itemref idref='a&amp;b'/><itemref idref='c'/></spine><guide><reference"), own);
  CHECK(m && read_after(m, 0, read_first(m, 0, "itemref"), "itemref") > 0);
  CHECK_STR(read_attribute(m, read_first(m, 0, "itemref"), "idref"), "a&b");
  aza_snap_drop(m);
  aza_snap_drop(own);
}

// ---- hostile ones ---------------------------------------------------------------------------------

static void many_of(const char *before, const char *piece, size_t count, const char *between, const char *after, size_t count_after) {
  AzaBuf page = {0};
  aza_add_text(&page, before);
  for (size_t i = 0; i < count; i++) aza_add_text(&page, piece);
  aza_add_text(&page, between);
  for (size_t i = 0; i < count_after; i++) aza_add_text(&page, after);
  ReadNames *own = read_names_new();
  const ReadMarkup *all[] = {read_markup(aza_all(&page), own, false), read_markup(aza_all(&page), own, true), read_markup_description(aza_all(&page), own)};
  for (int i = 0; i < 3; i++) {
    if (!all[i]) continue;
    const ReadMarkup *m = all[i];
    int wrong = 0;
    for (int32_t k = 0; k < m->count; k++) wrong += m->nodes[k].parent >= k || m->nodes[k].end <= k || m->nodes[k].end > m->count;
    CHECK_INT(wrong, 0);
    aza_snap_drop(m);
  }
  aza_snap_drop(own);
  aza_free(&page);
}

static void hostile(void) {
  enum { MANY = 1 << 16 };
  many_of("<html><body>", "<b>", 1 << 20, "deep", "</b>", 1 << 20);
  many_of("<html><body>", "<b>", MANY, "", "</i>", MANY);
  many_of("<i>", "<table><tr><td>", MANY, "", "</i>", MANY);
  many_of("<p>", "<", MANY, "", ">", MANY);
  many_of("<p>", "&", MANY, "", "]]", MANY);
  many_of("<p a='", "x", MANY * 16, "'>", "&lt;", MANY);
  many_of("<p", " a", MANY, "=''>", "</p", MANY);
  many_of("<x:p", " xmlns:x='u'", MANY, ">", "<x:p>", MANY);
  many_of("<p><!--", "--", MANY, "", "->", MANY);
  many_of("<p>", "<?", MANY, "", "<![CDATA[", MANY);
  many_of("<script>", "</", MANY, "", "</s", MANY);
  many_of("<!DOCTYPE p [<!ELEMENT p ", "(", MANY, "a", ")", MANY);
  many_of("<!DOCTYPE p [", "<!ATTLIST p xmlns:a CDATA 'u'>", 1 << 12, "]>", "<p>", 1 << 12);
  many_of("<!DOCTYPE p [<!ENTITY a-b '", "x", MANY, "'>]><r>", "<p a='&a-b;&a-b;'>&a-b;</p>", 1 << 16);
  many_of("<!DOCTYPE p [<!ENTITY a-b '", "&#38;", MANY, "'>]><r>", "<p a='&a-b;&a-b;'>&a-b;</p>", 1 << 16);
  many_of("<!DOCTYPE p [<!ATTLIST p", " xmlns:a CDATA ''", MANY, ">]><r>", "<p/>", 1 << 16);
  many_of("</html>", "x</html>", MANY, "", "<!DOCTYPE>", MANY);
  many_of("<frameset>", "<frameset>", MANY, "", "<noframes>", MANY);
  // As many attributes as there are names, each once, and one twice.
  AzaBuf page = {0};
  aza_add_text(&page, "<p");
  for (int i = 0; i < MANY; i++) aza_add_format(&page, " a%d='%d'", i, i);
  aza_add_text(&page, "/>");
  ReadNames *own = read_names_new();
  const ReadMarkup *m = read_markup(aza_all(&page), own, false);
  CHECK_INT(m->nodes[0].count, MANY);
  aza_snap_drop(m);
  page.length -= 2;
  aza_add_text(&page, " a7=''/>");
  m = read_markup(aza_all(&page), own, false);
  CHECK_INT(m->nodes[2].count, MANY);  // HTML by now: in html and body, and the second is left out
  aza_snap_drop(m);
  // Entities of entities: said once each, and never written out.
  aza_clear(&page);
  aza_add_text(&page, "<!DOCTYPE p [<!ENTITY e-0 'x'>");
  for (int i = 1; i < 64; i++) aza_add_format(&page, "<!ENTITY e-%d '&e-%d;&e-%d;&e-%d;'>", i, i - 1, i - 1, i - 1);
  aza_add_text(&page, "]><p a='&e-63;'>&e-63;</p>");
  m = read_markup(aza_all(&page), own, false);
  CHECK(m && m->count == 1);
  aza_snap_drop(m);
  aza_clear(&page);
  aza_add_text(&page, "<!DOCTYPE p [<!ENTITY % p-0 '<!-- x -->'>");
  for (int i = 1; i < 64; i++) aza_add_format(&page, "<!ENTITY %% p-%d '&#37;p-%d;&#37;p-%d;'>", i, i - 1, i - 1);
  aza_add_text(&page, "%p-63;]><p>y</p>");
  aza_snap_drop(read_markup(aza_all(&page), own, false));
  aza_snap_drop(own);
  aza_free(&page);
}

static void quiet(void *context, const char *format, ...) { (void)context, (void)format; }

int main(void) {
  xmlSetGenericErrorFunc(NULL, quiet);
  setlinebuf(stdout);
  all_names = read_names_new();
  RUN(names);
  if (__has_feature(thread_sanitizer)) return DONE();  // only the names have to do with threads
  RUN(encodings);
  RUN(characters_by_name);
  RUN(asking);
  RUN(hostile);
  RUN(pages_as_they_are);
  RUN(broken_pages);
  aza_snap_drop(all_names);
  aza_arena_free(&kept);
  free(pages.items);
  return DONE();
}
