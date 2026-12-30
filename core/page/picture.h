// Everything on a page that isn't letters: pictures, drawings in SVG, and the places sound and video play in. Sizes are known without
// decoding; pixels are made only when they are drawn, at the size they are drawn at.
#pragma once
#include "../book/epub.h"

typedef enum { READ_IMAGE, READ_DRAWING, READ_RULE, READ_SOUND, READ_VIDEO } ReadPictureKind;
typedef struct {
  ReadPictureKind kind;
  uint64_t key;                  // the same for the same thing in the same book: what its pixels are remembered by
  const ReadEpub *book;          // held
  AzaStr path;                   // IMAGE, SOUND, VIDEO: in the archive, or a `data:` address. A video's poster is `poster`
  AzaStr poster, words;          // words: what stands for it (alt)
  const ReadMarkup *markup;      // DRAWING: held; and which node is its <svg>
  int32_t node;
  AzaStr folder;                 // DRAWING: what the addresses in it start from
  float w, h;                    // its own size, in points of a page whose text is 16 of them; 0: it has none (an SVG with only a viewBox has that)
  bool alone;                    // the only thing in its block: it stands on a line of its own
} ReadPicture;                   // counted

const ReadPicture *read_picture_image(const ReadEpub *book, AzaStr path, AzaStr words, bool alone);        // NULL: it can't be read
const ReadPicture *read_picture_drawing(const ReadEpub *book, AzaStr folder, const ReadMarkup *m, int32_t node, bool alone);   // folder: of the file `m` is
const ReadPicture *read_picture_media(const ReadEpub *book, AzaStr path, AzaStr poster, bool video, bool alone);
const ReadPicture *read_picture_rule(void);
// As large as it will be drawn, on a line so wide in a column so high. A large one alone in its block (a cover, a map) takes all the page allows.
void read_picture_fit(const ReadPicture *p, float wide, float high, float *w, float *h);
// Drawn into BGRA, premultiplied, sRGB, `stride` bytes a row; `ink` is what `currentColor` is. Any thread. False: it can't be.
bool read_picture_draw(const ReadPicture *p, uint8_t *pixels, int32_t w, int32_t h, size_t stride, uint32_t ink);
// A sound or a film as a file the system can play, in the caches; the reader's own path for it.
bool read_picture_media_file(const ReadPicture *p, char path[1024], AzaError *error);

// What adding a book needs of pictures: a cover, at most 1200 on its longer side, as JPEG. From any picture's bytes.
bool read_cover_jpeg(AzaStr picture, AzaBuf *out);
bool read_cover(const ReadEpub *book, AzaBuf *out);            // a book's: the picture it names, or else the first drawing on its first page, which may be made of other files in it
bool read_picture_size(AzaStr head, float *w, float *h);        // from its first bytes, turned as its orientation says
