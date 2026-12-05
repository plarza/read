#!/usr/bin/env python3
"""Writes the books the tests read into tests/fixtures: two EPUBs and a PDF, made from nothing, the same bytes
every time. Each has words the tests look for in known places.

  The Lantern Road   an EPUB 3 with a contents page, a cover, six chapters, a link between two of them,
                     "quillon" exactly four times, all in chapter three: its heading and three sentences, and
                     a margin on the right of its body only, as some publishers set
  Tide Tables        an EPUB 2 with no contents page, no cover, its author filed as "Okonkwo, Ada", and one
                     chapter that isn't well-formed XML
  Harbour Notes      a four-page PDF
  The Spare Room     a one-chapter EPUB for the tests that rename and remove a book
"""
import os, struct, zipfile, zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fixtures')

WORDS = ('lantern road harbour keeper window morning weather letter garden river station copper winter orchard '
         'market bridge ferry candle ledger signal mirror cedar amber thistle granite willow salt ember hollow').split()


def prose(seed, sentences):
    """Plain sentences from a fixed word list: different for every seed, the same for the same seed."""
    out, state = [], seed * 2654435761 % 2**32
    for _ in range(sentences):
        words = []
        for _ in range(9 + state % 7):
            state = (state * 1103515245 + 12345) % 2**31
            words.append(WORDS[state % len(WORDS)])
        out.append(' '.join(words).capitalize() + '.')
    return ' '.join(out)


def png(width, height, colour):
    """A plain rectangle with a lighter band, as a PNG."""
    rows = b''
    for y in range(height):
        band = height // 3 < y < height // 3 + height // 10
        rows += b'\x00' + bytes(min(255, c + 70) if band else c for c in colour) * width
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def put(z, name, data, stored=False):
    info = zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    z.writestr(info, data)


CONTAINER = ('<?xml version="1.0"?>\n<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
             '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>\n')


def page(title, body):
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n<html xmlns="http://www.w3.org/1999/xhtml" lang="en">'
            '<head><title>%s</title><link rel="stylesheet" type="text/css" href="style.css"/></head><body>\n%s\n</body></html>\n' % (title, body))


def lantern_road():
    names = ['The Keeper', 'A Letter in Winter', 'The Quillon', 'Salt and Ember', 'The Ferry', 'Morning']
    chapters = []
    for i, name in enumerate(names):
        paragraphs = ['<p>%s</p>' % prose(i * 100 + p, 5) for p in range(34)]
        if i == 0:
            paragraphs[1] = '<p>The keeper kept one promise: <a href="chapter5.xhtml#crossing" id="promise">the crossing</a> would wait for the tide.</p>'
        if i == 2:
            paragraphs[0] = '<p id="first">The quillon of the old sword had been polished by three generations of hands.</p>'
            paragraphs[12] = '<p>Nobody in the market could say what a quillon was for, which pleased her.</p>'
            paragraphs[27] = '<p>She set it down, quillon first, on the granite sill.</p>'
        if i == 4:
            paragraphs[20] = '<p id="crossing">The crossing took eleven minutes when the ferry ran against the tide.</p>'
        chapters.append(page(name, '<h2>%s</h2>\n%s' % (name, '\n'.join(paragraphs))))
    manifest = ''.join('<item id="c%d" href="chapter%d.xhtml" media-type="application/xhtml+xml"/>' % (i, i + 1) for i in range(len(names)))
    opf = ('<?xml version="1.0" encoding="utf-8"?>\n<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">'
           '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">urn:uuid:5a3c1f0e-0000-4000-8000-00000000a001</dc:identifier>'
           '<dc:title>The Lantern Road</dc:title><dc:creator>Mira Fenwick</dc:creator><dc:language>en</dc:language>'
           '<meta property="dcterms:modified">2000-01-01T00:00:00Z</meta></metadata>'
           '<manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>'
           '<item id="css" href="style.css" media-type="text/css"/><item id="cover" href="cover.png" media-type="image/png" properties="cover-image"/>'
           '%s</manifest><spine>%s</spine></package>\n') % (manifest, ''.join('<itemref idref="c%d"/>' % i for i in range(len(names))))
    nav = page('Contents', '<nav xmlns:epub="http://www.idpf.org/2007/ops" epub:type="toc"><ol>%s</ol></nav>'
               % ''.join('<li><a href="chapter%d.xhtml">%s</a></li>' % (i + 1, n) for i, n in enumerate(names)))
    with zipfile.ZipFile(os.path.join(OUT, 'The Lantern Road.epub'), 'w') as z:
        put(z, 'mimetype', 'application/epub+zip', stored=True)
        put(z, 'META-INF/container.xml', CONTAINER)
        put(z, 'OEBPS/content.opf', opf)
        put(z, 'OEBPS/nav.xhtml', nav)
        put(z, 'OEBPS/style.css', 'body { margin-right: 2.2em; } p { margin: 0; text-indent: 1.2em; } h2 { margin: 2em 0 1em; }\n')
        put(z, 'OEBPS/cover.png', png(300, 450, (36, 74, 110)), stored=True)
        for i, chapter in enumerate(chapters): put(z, 'OEBPS/chapter%d.xhtml' % (i + 1), chapter)


def tide_tables():
    names = ['High Water', 'Low Water', 'Slack']
    chapters = [page('Tide Tables', '<h1>%s</h1>\n%s' % (n, '\n'.join('<p>%s</p>' % prose(900 + i * 50 + p, 4) for p in range(18)))) for i, n in enumerate(names)]
    # The second chapter's markup is broken the way old conversions break it: an unclosed line break and a bare ampersand.
    chapters[1] = chapters[1].replace('</h1>', '</h1>\n<p>Salt &amp; ember & a broken line<br>and the rest of it.</p>', 1)
    manifest = ''.join('<item id="c%d" href="part%d.html" media-type="application/xhtml+xml"/>' % (i, i) for i in range(len(names)))
    opf = ('<?xml version="1.0" encoding="utf-8"?>\n<package xmlns="http://www.idpf.org/2007/opf" version="2.0" unique-identifier="id">'
           '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:opf="http://www.idpf.org/2007/opf"><dc:identifier id="id">tide-tables</dc:identifier>'
           '<dc:title>Tide Tables (Harbour Classics eBook)</dc:title><dc:creator opf:role="aut">Okonkwo, Ada</dc:creator><dc:language>UND</dc:language></metadata>'
           '<manifest>%s</manifest><spine>%s</spine></package>\n') % (manifest, ''.join('<itemref idref="c%d"/>' % i for i in range(len(names))))
    with zipfile.ZipFile(os.path.join(OUT, 'Tide Tables.epub'), 'w') as z:
        put(z, 'mimetype', 'application/epub+zip', stored=True)
        put(z, 'META-INF/container.xml', CONTAINER)
        put(z, 'OEBPS/content.opf', opf)
        for i, chapter in enumerate(chapters): put(z, 'OEBPS/part%d.html' % i, chapter)


def spare_room():
    opf = ('<?xml version="1.0" encoding="utf-8"?>\n<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">'
           '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">spare-room</dc:identifier>'
           '<dc:title>The Spare Room</dc:title><dc:creator>Lin Okafor</dc:creator><dc:language>en</dc:language></metadata>'
           '<manifest><item id="c0" href="room.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="c0"/></spine></package>\n')
    with zipfile.ZipFile(os.path.join(OUT, 'The Spare Room.epub'), 'w') as z:
        put(z, 'mimetype', 'application/epub+zip', stored=True)
        put(z, 'META-INF/container.xml', CONTAINER)
        put(z, 'OEBPS/content.opf', opf)
        put(z, 'OEBPS/room.xhtml', page('The Spare Room', '<h1>The Spare Room</h1>\n' + '\n'.join('<p>%s</p>' % prose(7000 + p, 4) for p in range(12))))


def harbour_notes():
    """A PDF by hand: four pages of Helvetica."""
    pages = []
    for n in range(4):
        lines = ['Harbour Notes, page %d' % (n + 1)] + [prose(5000 + n * 10 + i, 1) for i in range(14)]
        if n == 2: lines[5] = 'The mooring ring is called a cringle.'
        stream = 'BT /F1 13 Tf 60 740 Td 18 TL ' + ' '.join('(%s) Tj T*' % l.replace('(', '').replace(')', '') for l in lines) + ' ET'
        pages.append(stream.encode('latin-1'))
    objects = [b'<< /Type /Catalog /Pages 2 0 R >>',
               ('<< /Type /Pages /Kids [%s] /Count 4 >>' % ' '.join('%d 0 R' % (4 + i * 2) for i in range(4))).encode(),
               b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>']
    for i, stream in enumerate(pages):
        objects.append(('<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >>' % (5 + i * 2)).encode())
        objects.append(b'<< /Length %d >>\nstream\n' % len(stream) + stream + b'\nendstream')
    objects.append(b'<< /Title (Harbour Notes) /Author (Ines Calloway) >>')
    out, offsets = bytearray(b'%PDF-1.4\n'), []
    for i, obj in enumerate(objects):
        offsets.append(len(out))
        out += b'%d 0 obj\n' % (i + 1) + obj + b'\nendobj\n'
    xref = len(out)
    out += b'xref\n0 %d\n0000000000 65535 f \n' % (len(objects) + 1) + b''.join(b'%010d 00000 n \n' % o for o in offsets)
    out += b'trailer\n<< /Size %d /Root 1 0 R /Info %d 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(objects) + 1, len(objects), xref)
    open(os.path.join(OUT, 'Harbour Notes.pdf'), 'wb').write(out)


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    lantern_road()
    tide_tables()
    spare_room()
    harbour_notes()
    print('fixtures in', OUT)
