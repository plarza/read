// What files say about themselves is often a filename or a library catalogue's spelling. Here it becomes what a shelf shows, and the order a shelf is in.
#include "library.h"

#include "base/unicode.h"

#include <CoreFoundation/CoreFoundation.h>
#include <unicode/uchar.h>

static bool add_words(AzaBuf *out, AzaStr s) {   // one space between them. False: there was none
  size_t start = out->length;
  bool gap = false;
  while (s.length) {
    AzaStr from = s;
    if (aza_is_space(aza_take_char(&s))) {
      gap = true;
      continue;
    }
    if (gap && out->length > start) aza_add_byte(out, ' ');
    gap = false;
    aza_add(out, aza_upto(from, from.length - s.length));
  }
  return out->length > start;
}

static bool same_word(AzaStr s, const char *word) {   // `word` in lower case and ASCII
  AzaBuf lower = {0};
  aza_add_lower(&lower, s);
  bool same = aza_same(aza_all(&lower), aza_str(word));
  aza_free(&lower);
  return same;
}
static bool one_of(AzaStr s, const char *const *words) {
  for (; *words; words++) if (same_word(s, *words)) return true;
  return false;
}

// ---- where words end, as Unicode has it: the `s` of "book's" is no word, the `and` of "R and D" is one

static bool letter(int32_t kind) {
  return kind == U_WB_ALETTER || kind == U_WB_HEBREW_LETTER;
}
static int32_t kind_before(AzaStr *s) {   // of the last character; takes it off, and the accents on it
  while (s->length) {
    size_t at = s->length - 1;
    while (at && (s->at[at] & 0xC0) == 0x80) at--;
    AzaStr last = aza_from(*s, at);
    s->length = at;
    int32_t kind = u_getIntPropertyValue((UChar32)aza_take_char(&last), UCHAR_WORD_BREAK);
    if (kind != U_WB_EXTEND && kind != U_WB_FORMAT && kind != U_WB_ZWJ) return kind;
  }
  return -1;
}
static int32_t kind_after(AzaStr *s) {
  return s->length ? u_getIntPropertyValue((UChar32)aza_take_char(s), UCHAR_WORD_BREAK) : -1;
}
static bool ends_word(int32_t next, int32_t beyond) {
  switch (next) {
    case U_WB_ALETTER: case U_WB_HEBREW_LETTER: case U_WB_NUMERIC: case U_WB_EXTENDNUMLET: case U_WB_EXTEND: case U_WB_FORMAT: case U_WB_ZWJ: return false;
    case U_WB_MIDLETTER: case U_WB_MIDNUMLET: case U_WB_SINGLE_QUOTE: return !letter(beyond);
    default: return true;
  }
}
static bool stands_alone(AzaStr s, size_t at, size_t length) {   // letters of ASCII, so many
  AzaStr before = aza_upto(s, at), after = aza_from(s, at + length);
  int32_t left = kind_before(&before), further_left = kind_before(&before);
  int32_t right = kind_after(&after), further_right = kind_after(&after);
  return ends_word(left, further_left) && ends_word(right, further_right);
}

// ---- titles

static bool says_edition(AzaStr inside) {
  static const char *const words[] = {"classics", "classic", "ebook", "e-book", "edition", "books", "series", "library", "press", "illustrated", "kindle", "retail", "annotated"};
  for (size_t at = 0; at < inside.length; at++) {
    for (size_t k = 0; k < sizeof words / sizeof *words; k++) {
      size_t length = strlen(words[k]);
      if (inside.length - at >= length && !strncasecmp(inside.at + at, words[k], length) && stands_alone(inside, at, length)) return true;
    }
  }
  return false;
}

// A bracket at the end naming the edition or the publisher's series isn't the title.
static AzaStr without_edition(AzaStr title) {
  AzaStr s = aza_trim(title);
  if (!s.length || (s.at[s.length - 1] != ')' && s.at[s.length - 1] != ']')) return title;
  size_t from = s.length - 1, open = from;
  while (from && s.at[from - 1] != ')' && s.at[from - 1] != ']') {
    from--;
    if (s.at[from] == '(' || s.at[from] == '[') open = from;
  }
  return open < s.length - 1 && says_edition((AzaStr){s.at + open + 1, s.length - open - 2}) ? aza_upto(s, open) : title;
}

void read_tidy_title(AzaBuf *out, AzaStr title, AzaStr file) {
  size_t start = out->length;
  if (add_words(out, without_edition(title)) && !one_of(aza_from(aza_all(out), start), (const char *const[]){"unknown", "untitled", NULL})) return;
  if (out->length > start) out->at[out->length = start] = 0;
  AzaBuf spaced = {0};
  aza_add(&spaced, file);
  for (size_t i = 0; i < spaced.length; i++) if (spaced.at[i] == '_') spaced.at[i] = ' ';
  add_words(out, aza_all(&spaced));
  aza_free(&spaced);
}

// ---- authors

typedef AZA_LIST(AzaStr) People;

static int32_t words_in(AzaStr s) {
  int32_t count = 0;
  for (AzaStr word; (word = aza_split(&s, AZA_STR(" "))).at;) count += word.length > 0;
  return count;
}
static bool family_name(AzaStr s) {
  static const char *const starts[] = {"van", "von", "de", "del", "della", "di", "da", "du", "la", "le", "ten", "ter", NULL};
  int32_t count = words_in(s);
  return count == 1 || (count <= 3 && one_of(aza_split(&s, AZA_STR(" ")), starts));
}
static void add_name(AzaArena *arena, People *people, AzaStr first, AzaStr last) {
  AZA_PUSH(people, aza_put_format(arena, "%.*s %.*s", AZA_ARG(first), AZA_ARG(last)));
}

// The people between commas: "Family, Given" turned round, or a list of full names.
static void add_people(AzaArena *arena, People *people, AzaStr text) {
  static const char *const suffixes[] = {"jr", "jr.", "sr", "sr.", "phd", "ph.d.", "md", "m.d.", "ii", "iii", NULL};
  People pieces = {0};
  for (AzaStr piece; (piece = aza_split(&text, AZA_STR(","))).at;) if ((piece = aza_trim(piece)).length) AZA_PUSH(&pieces, piece);
  size_t count = pieces.count;
  bool turned = count >= 4 && count % 2 == 0;
  for (size_t i = 0; turned && i < count; i++) turned = words_in(pieces.items[i]) <= 2 && (i % 2 || family_name(pieces.items[i]));
  if (count == 2 && one_of(pieces.items[1], suffixes)) add_name(arena, people, pieces.items[0], pieces.items[1]);
  else if (turned || (count == 2 && family_name(pieces.items[0]) && words_in(pieces.items[1]) <= 3)) {
    for (size_t i = 0; i < count; i += 2) add_name(arena, people, pieces.items[i + 1], pieces.items[i]);
  } else {
    for (size_t i = 0; i < count; i++) AZA_PUSH(people, pieces.items[i]);
  }
  free(pieces.items);
}

// A note in brackets ("Emperor of Rome") isn't part of the name.
static void add_without_notes(AzaBuf *out, AzaStr s) {
  size_t closed = 0, *close = s.length ? AZA_ARRAY(size_t, s.length) : NULL;   // for each byte, where the next closing bracket is
  for (size_t i = s.length; i-- > 0;) close[i] = closed = s.at[i] == ')' || s.at[i] == ']' ? i : i + 1 < s.length ? closed : s.length;
  for (size_t i = 0; i < s.length; i++) {
    if ((s.at[i] == '(' || s.at[i] == '[') && close[i] < s.length) {
      while (out->length && aza_is_space((uint8_t)out->at[out->length - 1])) out->length--;
      i = close[i];
    } else aza_add_byte(out, (uint8_t)s.at[i]);
  }
  free(close);
}

static size_t separator(AzaStr s, size_t at) {   // how long the one at `at` is, or 0
  if (s.at[at] == ';' || s.at[at] == '&') return 1;
  return s.length - at >= 3 && !memcmp(s.at + at, "and", 3) && stands_alone(s, at, 3) ? 3 : 0;
}

static AzaStr spelled(AzaArena *arena, AzaStr name) {   // the same for two that read the same, whatever their case and however their accents are written
  AzaBuf lower = {0}, out = {0};
  aza_add_lower(&lower, name);
  for (AzaStr rest = aza_all(&lower); rest.length;) {
    uint32_t of[18];
    size_t count = aza_decompose(aza_take_char(&rest), of);
    for (size_t i = 0; i < count; i++) aza_add_char(&out, of[i]);
  }
  AzaStr all = aza_put_str(arena, aza_all(&out));
  aza_free(&lower);
  aza_free(&out);
  return all;
}

// As one line. "Rahula, Walpola" is Walpola Rahula; "Pearl, Judea; Mackenzie, Dana" is two people.
void read_tidy_authors(AzaBuf *out, const AzaStr *names, int32_t count) {
  AzaArena arena = {0};
  People people = {0}, seen = {0};
  for (int32_t k = 0; k < count; k++) {
    AzaBuf bare = {0}, clean = {0};
    add_without_notes(&bare, names[k]);
    add_words(&clean, aza_all(&bare));
    AzaStr text = aza_put_str(&arena, aza_all(&clean));
    aza_free(&bare);
    aza_free(&clean);
    if (!text.length || one_of(text, (const char *const[]){"unknown", "unknown author", "anonymous", NULL})) continue;
    size_t from = 0;
    for (size_t i = 0; i < text.length;) {
      size_t length = separator(text, i);
      if (!length) i++;
      else {
        add_people(&arena, &people, (AzaStr){text.at + from, i - from});
        from = i += length;
      }
    }
    add_people(&arena, &people, aza_from(text, from));
  }
  size_t kept = 0;
  uint32_t mask = 15;
  while (mask < people.count * 2) mask = mask * 2 + 1;
  uint32_t *table = AZA_ARRAY(uint32_t, mask + 1);   // which of `seen`, from 1
  for (size_t i = 0; i < people.count; i++) {
    AzaStr key = spelled(&arena, people.items[i]);
    uint32_t slot = (uint32_t)aza_hash(key) & mask;
    while (table[slot] && !aza_same(seen.items[table[slot] - 1], key)) slot = (slot + 1) & mask;
    if (table[slot]) continue;
    AZA_PUSH(&seen, key);
    table[slot] = (uint32_t)seen.count;
    people.items[kept++] = people.items[i];
  }
  for (size_t i = 0; i < kept; i++) {
    if (i) aza_add(out, i + 1 == kept ? AZA_STR(" and ") : AZA_STR(", "));
    aza_add(out, people.items[i]);
  }
  free(table);
  free(people.items);
  free(seen.items);
  aza_arena_free(&arena);
}

// `en`, `en-US`. A book that doesn't know says `und`, which is no answer.
bool read_tidy_language(AzaBuf *out, AzaStr language) {
  AzaStr s = aza_trim(language);
  if (!s.length || one_of(s, (const char *const[]){"und", "unknown", NULL})) return false;
  if (same_word(s, "eng")) {
    aza_add(out, AZA_STR("en"));
    return true;
  }
  int32_t parts = 0;
  for (size_t i = 0; i < s.length && parts < 2;) {
    size_t from = i;
    while (i < s.length && s.at[i] != '-' && s.at[i] != '_') i++;
    if (i > from && parts++ == 0) aza_add_lower(out, (AzaStr){s.at + from, i - from});
    else if (i > from) {
      aza_add_byte(out, '-');
      for (; from < i; from++) aza_add_byte(out, (uint8_t)(s.at[from] >= 'a' && s.at[from] <= 'z' ? s.at[from] - 32 : s.at[from]));
    }
    i++;
  }
  return parts > 0;
}

// ---- the order on a shelf

static int compare(AzaStr a, AzaStr b) {
  if (aza_same(a, b)) return 0;
  CFStringRef x = CFStringCreateWithBytesNoCopy(NULL, (const UInt8 *)a.at, (CFIndex)a.length, kCFStringEncodingUTF8, false, kCFAllocatorNull);
  CFStringRef y = CFStringCreateWithBytesNoCopy(NULL, (const UInt8 *)b.at, (CFIndex)b.length, kCFStringEncodingUTF8, false, kCFAllocatorNull);
  int order;
  if (x && y) {
    // Those of NSString's localizedStandardCompare: what the Finder sorts by.
    order = (int)CFStringCompareWithOptionsAndLocale(x, y, CFRangeMake(0, CFStringGetLength(x)),
      kCFCompareCaseInsensitive | kCFCompareNumerically | kCFCompareWidthInsensitive | kCFCompareForcedOrdering | kCFCompareLocalized, NULL);
  } else order = aza_compare(a, b);
  if (x) CFRelease(x);
  if (y) CFRelease(y);
  return order;
}

static AzaStr filed(const char *title) {   // "The Republic" files under R
  AzaStr s = aza_str(title ? title : "");
  static const AzaStr articles[] = {AZA_STR("The "), AZA_STR("A "), AZA_STR("An ")};
  for (size_t i = 0; i < 3; i++) if (aza_starts(s, articles[i])) return aza_from(s, articles[i].length);
  return s;
}
static AzaStr family(const char *author) {   // the first one's
  AzaStr s = aza_str(author ? author : ""), first = s;
  for (AzaStr rest = s; rest.at;) {
    ptrdiff_t comma = aza_find(rest, AZA_STR(",")), and = aza_find(rest, AZA_STR(" and "));
    bool by_comma = comma >= 0 && (and < 0 || comma < and);
    if (!by_comma && and < 0) {
      if (rest.length) first = rest;
      break;
    }
    size_t at = (size_t)(by_comma ? comma : and);
    if (at) {
      first = aza_upto(rest, at);
      break;
    }
    rest = aza_from(rest, by_comma ? 1 : 5);
  }
  size_t end = first.length;
  while (end && first.at[end - 1] == ' ') end--;
  size_t from = end;
  while (from && first.at[from - 1] != ' ') from--;
  return end ? (AzaStr){first.at + from, end - from} : first;
}

int read_compare_titles(const char *a, const char *b) {
  return compare(filed(a), filed(b));
}
int read_compare_authors(const char *a, const char *b) {
  return compare(family(a), family(b));
}
