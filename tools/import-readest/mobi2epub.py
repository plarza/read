#!/usr/bin/env python3
"""One-off: an unprotected MOBI 6 file (PalmDOC compression) as an EPUB 3. The same input always gives the same bytes."""
import html, re, struct, sys, zipfile

def palmdoc(data):
    out = bytearray(); i = 0; n = len(data)
    while i < n:
        c = data[i]; i += 1
        if c == 0 or 9 <= c <= 0x7F: out.append(c)
        elif c <= 8: out += data[i:i + c]; i += c
        elif c >= 0xC0: out.append(32); out.append(c ^ 0x80)
        else:
            if i >= n: break
            pair = (c << 8) | data[i]; i += 1
            dist = (pair >> 3) & 0x7FF; length = (pair & 7) + 3
            for _ in range(length): out.append(out[-dist] if dist and dist <= len(out) else 32)
    return bytes(out)

def trailing(rec, flags):
    # Extra entries at the end of a text record: each ends with its own size, backwards.
    size = 0
    for bit in range(15, 0, -1):
        if flags & (1 << bit):
            pos = len(rec) - size
            v = 0
            for b in rec[max(0, pos - 4):pos]:
                if b & 0x80: v = 0
                v = (v << 7) | (b & 0x7F)
            size += v
    if flags & 1: size += (rec[len(rec) - size - 1] & 3) + 1
    return rec[:len(rec) - size] if size else rec

def convert(src, dst, title_override=None, author_override=None):
    d = open(src, 'rb').read()
    n = struct.unpack('>H', d[76:78])[0]
    offs = [struct.unpack('>I', d[78 + 8 * i:82 + 8 * i])[0] for i in range(n)] + [len(d)]
    rec = lambda i: d[offs[i]:offs[i + 1]]
    r0 = rec(0)
    comp, _, _, count, _, enc = struct.unpack('>HHIHHH', r0[:14])
    assert comp in (1, 2) and enc == 0, 'only unprotected PalmDOC MOBI'
    mobi = r0[16:]
    hlen = struct.unpack('>I', mobi[4:8])[0]
    codec = struct.unpack('>I', mobi[12:16])[0]
    name_off, name_len = struct.unpack('>II', mobi[0x44:0x4C])
    first_image = struct.unpack('>I', mobi[0x5C:0x60])[0]
    flags = struct.unpack('>H', mobi[0xE2:0xE4])[0] if hlen >= 0xE4 else 0
    enc_name = 'utf-8' if codec == 65001 else 'cp1252'
    title = r0[name_off:name_off + name_len].decode(enc_name, 'replace')
    author, language = '', 'en'
    if struct.unpack('>I', mobi[0x70:0x74])[0] & 0x40:
        exth = mobi[hlen:]
        if exth[:4] == b'EXTH':
            cnt = struct.unpack('>I', exth[8:12])[0]; p = 12
            for _ in range(cnt):
                t, l = struct.unpack('>II', exth[p:p + 8]); v = exth[p + 8:p + l]; p += l
                if t == 100 and not author: author = v.decode(enc_name, 'replace')
                if t == 503: title = v.decode(enc_name, 'replace')
    title = title_override or title; author = author_override or author
    raw = b''.join((palmdoc(trailing(rec(i), flags)) if comp == 2 else trailing(rec(i), flags)) for i in range(1, count + 1))

    # Links say where they go as a byte offset. Give each target an anchor at the nearest tag boundary.
    targets = sorted({int(m) for m in re.findall(rb'filepos=["\']?(\d+)', raw)})
    def boundary(pos):
        pos = min(pos, len(raw))
        lt = raw.rfind(b'<', 0, pos); gt = raw.rfind(b'>', 0, pos)
        return lt if lt > gt else pos
    marks = {}
    for t in targets: marks.setdefault(boundary(t), []).append(t)
    out = bytearray(); last = 0
    for pos in sorted(marks):
        out += raw[last:pos]
        for t in marks[pos]: out += b'<a id="filepos%d"></a>' % t
        last = pos
    out += raw[last:]
    text = bytes(out).decode(enc_name, 'replace')
    text = re.sub(r'filepos=["\']?0*(\d+)["\']?', lambda m: 'href="#filepos%s"' % m.group(1), text)

    images = {}
    def image(m):
        idx = int(m.group(1))
        data = rec(first_image + idx - 1) if first_image + idx - 1 < n else b''
        ext = 'jpg' if data[:2] == b'\xff\xd8' else 'png' if data[:4] == b'\x89PNG' else 'gif' if data[:3] == b'GIF' else None
        if not ext: return ''
        images[idx] = (ext, data)
        return 'src="images/%05d.%s"' % (idx, ext)
    text = re.sub(r'(?:hi|lo)?recindex=["\']?(\d+)["\']?', image, text)

    body = re.search(r'<body[^>]*>(.*)</body>', text, re.S | re.I)
    text = body.group(1) if body else text
    text = re.sub(r'<guide>.*?</guide>', '', text, flags=re.S | re.I)
    parts = [p for p in re.split(r'<mbp:pagebreak\s*/?>(?:</mbp:pagebreak>)?', text, flags=re.I) if re.sub(r'<[^>]+>|\s+', '', p)]

    def xhtml(fragment):
        f = re.sub(r'</?mbp:[^>]*>', '', fragment)
        f = re.sub(r'<font\b[^>]*>|</font>', '', f, flags=re.I)
        # A part opens with its title as a bold centred paragraph: that's its heading.
        f = re.sub(r'^((?:\s|<a id="[^"]*"></a>)*)<p\b[^>]*align="center"[^>]*>\s*<b>(.*?)</b>\s*</p>', r'\1<h2>\2</h2>', f, count=1, flags=re.S | re.I)
        f = re.sub(r'\salign="(center|right)"', r' class="\1"', f, flags=re.I)
        f = re.sub(r'\salign="[^"]*"', '', f, flags=re.I)
        f = re.sub(r'\sheight="[^"]*"', '', f, flags=re.I)
        f = re.sub(r'</(?:br|hr|img)\s*>', '', f, flags=re.I)
        f = re.sub(r'<(br|hr|img)\b([^>]*?)/?>', r'<\1\2/>', f, flags=re.I)
        f = re.sub(r'&(?!(?:#\d+|#x[0-9a-fA-F]+|amp|lt|gt|quot|apos);)(\w+);', lambda m: html.unescape(m.group(0)) if html.unescape(m.group(0)) != m.group(0) else '', f)
        f = re.sub(r'&(?!(?:#\d+|#x[0-9a-fA-F]+|amp|lt|gt|quot|apos);)', '&amp;', f)
        f = re.sub(r'<p\b([^>]*?)\swidth="[^"]*"', r'<p\1', f, flags=re.I)
        return f
    where = {}
    for i, p in enumerate(parts):
        for t in re.findall(r'id="filepos(\d+)"', p): where[t] = 'part%04d.xhtml' % i
    def relink(p, i):
        return re.sub(r'href="#filepos(\d+)"', lambda m: 'href="%s#filepos%s"' % (where.get(m.group(1), 'part%04d.xhtml' % i), m.group(1)), p)
    def heading(p):
        m = re.search(r'<h[1-6][^>]*>(.*?)</h[1-6]>', p, re.S | re.I)
        t = re.sub(r'<[^>]+>', '', m.group(1)) if m else ''
        return html.unescape(re.sub(r'\s+', ' ', t)).strip()
    files = []; nav = []
    parts = [xhtml(relink(p, i)) for i, p in enumerate(parts)]
    for i, p in enumerate(parts):
        name = 'part%04d.xhtml' % i
        h = heading(p)
        if h: nav.append((name, h))
        files.append((name, '<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n<html xmlns="http://www.w3.org/1999/xhtml" lang="%s"><head><meta charset="utf-8"/><title>%s</title><link rel="stylesheet" type="text/css" href="style.css"/></head><body>\n%s\n</body></html>\n'
                      % (language, html.escape(h or title), p)))
    if not nav: nav = [(files[0][0], title)]
    esc = html.escape
    manifest = ''.join('<item id="p%d" href="%s" media-type="application/xhtml+xml"/>' % (i, f[0]) for i, f in enumerate(files))
    manifest += ''.join('<item id="i%d" href="images/%05d.%s" media-type="image/%s"/>' % (k, k, v[0], 'jpeg' if v[0] == 'jpg' else v[0]) for k, v in sorted(images.items()))
    opf = ('<?xml version="1.0" encoding="utf-8"?>\n<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">'
           '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">urn:read:mobi:%s</dc:identifier><dc:title>%s</dc:title>'
           '<dc:creator>%s</dc:creator><dc:language>%s</dc:language><meta property="dcterms:modified">2000-01-01T00:00:00Z</meta></metadata>'
           '<manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/><item id="css" href="style.css" media-type="text/css"/>%s</manifest>'
           '<spine>%s</spine></package>\n') % (esc(re.sub(r'\W+', '-', title.lower())), esc(title), esc(author), language, manifest,
                                               ''.join('<itemref idref="p%d"/>' % i for i in range(len(files))))
    navdoc = ('<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><meta charset="utf-8"/><title>Contents</title></head>'
              '<body><nav epub:type="toc"><ol>%s</ol></nav></body></html>\n') % ''.join('<li><a href="%s">%s</a></li>' % (f, esc(t)) for f, t in nav)
    css = 'body { font-family: serif; } p { margin: 0 0 0.9em; } h1, h2, h3 { margin: 1.5em 0 1em; text-align: center; } .center { text-align: center; } .right { text-align: right; } blockquote { margin: 1em 1.5em; } img { max-width: 100%; }\n'
    def put(z, name, data, stored=False):
        info = zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0))
        info.compress_type = zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        z.writestr(info, data)
    with zipfile.ZipFile(dst, 'w') as z:
        put(z, 'mimetype', 'application/epub+zip', stored=True)
        put(z, 'META-INF/container.xml', '<?xml version="1.0"?>\n<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>\n')
        put(z, 'OEBPS/content.opf', opf); put(z, 'OEBPS/nav.xhtml', navdoc); put(z, 'OEBPS/style.css', css)
        for name, data in files: put(z, 'OEBPS/' + name, data)
        for k, (ext, data) in sorted(images.items()): put(z, 'OEBPS/images/%05d.%s' % (k, ext), data, stored=True)
    return title, author, len(files), len(nav), len(images)

if __name__ == '__main__':
    print(convert(sys.argv[1], sys.argv[2], *(sys.argv[3:5])))
