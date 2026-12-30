// How fast a book's markup is read, beside libxml2 with its tree brought into arrays as Read did it before. `make bench-markup`; with ONLY=css
// one book, and ours alone for as many TIMES, to look at with a profiler.
#include <libproc.h>
#include <libxml/HTMLparser.h>
#include <libxml/parser.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "book/markup_inside.h"
#include "book/zip.h"

typedef struct { AzaStr *items; size_t count, room; } Files;

static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1e6; }   // milliseconds of this thread: others are at work too

// How many cycles the processor was at it: that tells more than time does while others are at work too.
static double cycles(void) {
  struct rusage_info_v4 is = {0};
  proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&is);
  return (double)is.ri_cycles;
}

static void unpack(const char *path, Files *files, AzaArena *arena) {
  const ReadZip *zip = read_zip_open(path, NULL);
  const ReadZipEntry *entries;
  int32_t count = zip ? read_zip_entries(zip, &entries) : 0;
  for (int32_t i = 0; i < count; i++) {
    AzaBuf file = {0};
    if (aza_ends(entries[i].path, AZA_STR("html")) && read_zip_file(zip, entries[i].path, 1 << 26, &file, NULL)) AZA_PUSH(files, aza_put_str(arena, aza_all(&file)));
    aza_free(&file);
  }
  aza_snap_drop(zip);
}

static void put_text(ReadTree *t, const xmlChar *text) {
  size_t n = read_to_utf16(aza_str((const char *)text), t->units + t->length);
  read_tree_said(t, (int32_t)n);
}

static const ReadMarkup *theirs(AzaStr bytes, ReadNames *names) {
  AzaBuf own = {0};
  ReadTree *t = read_tree_of(names);
  bool and;
  AzaStr utf8 = read_in_utf8(bytes, &own, &t->source, &and);
  ReadSource source = read_for_xml(utf8, &t->source);
  xmlDocPtr doc = xmlReadMemory((char *)source.at, (int)source.length, "c.xhtml", "utf-8", XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING | XML_PARSE_NOCDATA | XML_PARSE_HUGE | XML_PARSE_COMPACT);
  if (!doc) {
    source = read_for_html(utf8, &t->source);
    doc = htmlReadMemory((char *)source.at, (int)source.length, "c.html", "utf-8", HTML_PARSE_RECOVER | HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING);
  }
  read_tree_start(t, source.length);
  xmlNodePtr root = doc ? xmlDocGetRootElement(doc) : NULL, at = root;
  while (at) {
    if (at->type == XML_ELEMENT_NODE) {
      read_tree_begin(t, read_tag_name(names, aza_str((const char *)at->name)));
      for (xmlAttrPtr a = at->properties; a; a = a->next) {
        size_t length = a->children && a->children->content ? strlen((const char *)a->children->content) : 0;
        if (length) memcpy(t->chars + t->char_count, a->children->content, length);
        t->char_count += (int32_t)length;
        const char *local = strrchr((const char *)a->name, ':');
        read_tree_attribute(t, read_name(names, aza_str(local ? local + 1 : (const char *)a->name)), (int32_t)length);
      }
      if (at->children) {
        at = at->children;
        continue;
      }
      read_tree_end(t);
    } else if (at->type == XML_TEXT_NODE || at->type == XML_CDATA_SECTION_NODE) put_text(t, at->content);
    while (at != root && !at->next && at->parent) at = at->parent, read_tree_end(t);
    at = at == root ? NULL : at->next;
  }
  if (doc) xmlFreeDoc(doc);
  const ReadMarkup *m = read_tree_finish(t);
  read_tree_back(t);
  aza_free(&own);
  return m;
}

static const ReadMarkup *ours(AzaStr bytes, ReadNames *names) { return read_markup(bytes, names, false); }

static double fastest(const ReadMarkup *(*how)(AzaStr, ReadNames *), const Files *files, int times, int64_t *nodes, double *worked) {
  double best = 1e9;
  *worked = 1e18;
  while (times--) {
    ReadNames *names = read_names_new();
    double from = now(), since = cycles();
    *nodes = 0;
    for (size_t i = 0; i < files->count; i++) {
      const ReadMarkup *m = how(files->items[i], names);
      if (m) *nodes += m->count;
      aza_snap_drop(m);
    }
    double took = now() - from;
    if (took < best) best = took;
    double work = cycles() - since;
    if (work < *worked) *worked = work;
    aza_snap_drop(names);
  }
  return best;
}

int main(void) {
  static const char *const books[] = {"novel", "long", "onefile", "many", "css", "german", "arabic", "hebrew", "japanese", "mixed", "pictures", "broken"};
  printf("%-10s %6s %9s %9s %9s %9s %7s %7s %14s %6s\n", "book", "files", "KB", "nodes", "before ms", "now ms", "times", "GB/s", "cycles a byte", "times");
  for (size_t b = 0; b < sizeof books / sizeof *books; b++) {
    char path[256];
    snprintf(path, sizeof path, "../.build/books/%s.epub", books[b]);
    Files files = {0};
    AzaArena arena = {0};
    unpack(path, &files, &arena);
    size_t bytes = 0;
    for (size_t i = 0; i < files.count; i++) bytes += files.items[i].length;
    int64_t nodes, same;
    double did, does;
    if (getenv("ONLY")) {
      if (strcmp(getenv("ONLY"), books[b]) == 0) printf("%.3f ms\n", fastest(ours, &files, getenv("TIMES") ? atoi(getenv("TIMES")) : 64, &nodes, &does));
      continue;
    }
    double before = fastest(theirs, &files, 8, &same, &did), after = fastest(ours, &files, 32, &nodes, &does);
    printf("%-10s %6zu %9.0f %9lld %9.3f %9.3f %7.1f %7.2f %7.2f %6.2f %6.1f%s\n", books[b], files.count, (double)bytes / 1e3, nodes, before, after, before / after, (double)bytes / after / 1e6, did / (double)bytes, does / (double)bytes, did / does, nodes == same ? "" : " NOT THE SAME");
    aza_arena_free(&arena);
    free(files.items);
  }
}
