#!/usr/bin/env python3
"""Invented books for timing and comparing engines: books.py <folder> [name...]. The same bytes every time.

  novel       60,000 words in 20 chapters           long        5 MB of text in 40 chapters
  onefile     the same 5 MB in one chapter          pictures    480 pictures in 20 chapters
  css         4,096 rules, 6 elements a sentence    arabic      right to left, with numbers and Latin words
  hebrew      right to left, pages too              japanese    vertical by its CSS, with readings
  german      long compounds                        broken      chapters no XML parser takes
  many        1,024 short chapters                  mixed       everything the builder knows, in one book
  damaged-*   cut short, no directory, a bad chapter, sizes that lie, not a zip, empty
  large.pdf   2,048 pages
"""
import os, random, struct, sys, zipfile, zlib

OUT = sys.argv[1]
DICT = [w.strip() for w in open('/usr/share/dict/web2') if w.strip().isalpha() and w[0].islower() and 3 <= len(w.strip()) <= 12]
SMALL = 'the of and a to in he was that it his her with as had for she not at but be on they him by which or from this all were would there their one when been so if'.split()


class Text:
    """Words as often as a language uses them: a few all the time, most once."""
    def __init__(self, seed, small=SMALL, words=None, count=9000):
        self.r = random.Random(seed)
        words = words or DICT
        self.words = self.r.sample(words, min(count, len(words)))
        self.weights = [1 / (i + 12) for i in range(len(self.words))]
        self.small = small
        self.pool = []

    def word(self):
        if not self.pool: self.pool = self.r.choices(self.words, self.weights, k=20000)
        return self.r.choice(self.small) if self.small and self.r.random() < .45 else self.pool.pop()

    def sentence(self, stop='.'):
        w = [self.word() for _ in range(self.r.randint(5, 26))]
        for k in range(len(w) - 2, 2, -8): w[k] += ','
        s = ' '.join(w)
        if self.r.random() < .12: s = '“' + s[0].upper() + s[1:] + ',” she said'
        return s[0].upper() + s[1:] + stop

    def paragraph(self, low=2, high=8): return ' '.join(self.sentence() for _ in range(self.r.randint(low, high)))


def png(width, height, seed):
    r = random.Random(seed)
    a, b = [r.randrange(256) for _ in range(3)], [r.randrange(256) for _ in range(3)]
    rows = b''.join(b'\0' + bytes((a[c] * (width - x) + b[c] * x) // width ^ ((x >> 3 ^ y >> 3) & 7) for x in range(width) for c in range(3)) for y in range(height))
    chunk = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b'')


CONTAINER = '<?xml version="1.0"?>\n<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>'
MEDIA = {'css': 'text/css', 'png': 'image/png', 'xhtml': 'application/xhtml+xml', 'html': 'text/html'}


def page(title, body, lang='en', head='', attributes=''):
    return f'<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE html>\n<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" xml:lang="{lang}"{attributes}>\n<head><title>{title}</title><link rel="stylesheet" type="text/css" href="style.css"/>{head}</head>\n<body>\n{body}\n</body>\n</html>\n'


def put(z, name, data, stored=False):
    info = zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0)); info.external_attr = 0o644 << 16
    info.compress_type = zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED
    z.writestr(info, data)


def epub(name, title, chapters, css='p { margin: 0; text-indent: 1.5em } h2 { margin: 2em 0 1em }', files={}, lang='en', spine='', entries=None, ext='xhtml'):
    path = os.path.join(OUT, name + '.epub')
    names = [f'c{i:04d}.{ext}' for i in range(len(chapters))]
    entries = entries or [(f'Chapter {i + 1}', n) for i, n in enumerate(names)]
    listed = [('style.css', '')] + [(n, '') for n in files] + [(n, '') for n in names]
    items = ''.join(f'<item id="i{k}" href="{n}" media-type="{MEDIA[n.rsplit(".", 1)[1]]}"/>' for k, (n, _) in enumerate(listed))
    first = 1 + len(files)
    opf = (f'<?xml version="1.0" encoding="utf-8"?>\n<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">urn:read:{name}</dc:identifier><dc:title>{title}</dc:title><dc:creator>Mira Fenwick</dc:creator><dc:language>{lang}</dc:language></metadata>'
           f'<manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>{items}</manifest><spine{spine}>' + ''.join(f'<itemref idref="i{first + i}"/>' for i in range(len(names))) + '</spine></package>')
    nav = page('Contents', '<nav epub:type="toc"><ol>' + ''.join(f'<li><a href="{h}">{t}</a></li>' for t, h in entries) + '</ol></nav>')
    with zipfile.ZipFile(path, 'w') as z:
        put(z, 'mimetype', 'application/epub+zip', True); put(z, 'META-INF/container.xml', CONTAINER); put(z, 'OEBPS/content.opf', opf); put(z, 'OEBPS/nav.xhtml', nav); put(z, 'OEBPS/style.css', css)
        for n, d in files.items(): put(z, 'OEBPS/' + n, d, True)
        for n, c in zip(names, chapters): put(z, 'OEBPS/' + n, c)
    return path


def prose(seed, chapters, length, lang='en', **kw):
    t = Text(seed, **kw); out = []
    for i in range(chapters):
        body, n = [f'<h2 id="h{i}">Chapter {i + 1}</h2>'], 0
        while n < length // chapters:
            p = t.paragraph(); n += p.count(' ') + 1
            if t.r.random() < .15:
                w = p.split(' '); k = t.r.randrange(len(w)); w[k] = f'<i>{w[k]}</i>'; p = ' '.join(w)
            body.append(f'<p>{p}</p>')
        out.append(page(f'Chapter {i + 1}', '\n'.join(body), lang))
    return out


def css_book():
    r, t, rules = random.Random(5), Text(5), []
    for k in range(4096):
        kind = k % 5
        body = f'margin-top: {k % 3}em; color: #{k % 4096:03x}; letter-spacing: 0; font-size: {90 + k % 21}%; /* {k} */ line-height: 1.{k % 9}'
        rules.append((f'div.s{k % 97} p.c{k}', f'p.c{k} > span.k{k % 31}', f'.c{k}, .d{k}, #x{k}', f'body section div p span.k{k % 31} em', f'h2 + p.c{k}')[kind] + ' { ' + body + ' }')
    out = []
    for i in range(12):
        ps = []
        for p in range(90):
            words = ' '.join(f'<span class="k{r.randrange(31)} j{r.randrange(9)}">{t.sentence()}</span> <em>{t.word()}</em> <b class="c{r.randrange(4096)}">{t.word()}</b>' for _ in range(5))
            ps.append(f'<div class="s{r.randrange(97)}"><p class="c{r.randrange(4096)} d{r.randrange(4096)}" id="x{i}-{p}" style="margin-left: {p % 3}em">{words}</p></div>')
        out.append(page(f'Chapter {i + 1}', '<section>' + '\n'.join(ps) + '</section>'))
    epub('css', 'Heavy Sheets', out, css='\n'.join(rules))


def script(seed, letters, small, chapters, words, lang, title, name, extra=None, **kw):
    r = random.Random(seed)
    made = [''.join(r.choice(letters) for _ in range(r.randint(2, 8))) for _ in range(4000)]
    t = Text(seed, small=small, words=made, count=4000); out = []
    for i in range(chapters):
        body, n = [f'<h2 dir="rtl">{t.word()} {i + 1}</h2>'], 0
        while n < words // chapters:
            p = t.paragraph(); n += p.count(' ') + 1
            if extra and r.random() < .3: p += extra(r)
            body.append(f'<p dir="rtl">{p}</p>')
        out.append(page(f'{i + 1}', '\n'.join(body), lang, attributes=' dir="rtl"'))
    epub(name, title, out, lang=lang, spine=' page-progression-direction="rtl"', **kw)


def japanese():
    r = random.Random(8); kanji = [chr(c) for c in range(0x4E00, 0x4E00 + 2400)]; kana = [chr(c) for c in range(0x3042, 0x3093)]; kata = [chr(c) for c in range(0x30A2, 0x30F3)]
    def sentence():
        s = ''
        for _ in range(r.randint(4, 14)):
            k = r.random()
            if k < .08: s += f'<ruby>{r.choice(kanji)}{r.choice(kanji)}<rt>{"".join(r.choice(kana) for _ in range(3))}</rt></ruby>'
            elif k < .5: s += r.choice(kanji) + (r.choice(kanji) if r.random() < .5 else '')
            elif k < .58: s += ''.join(r.choice(kata) for _ in range(4))
            s += ''.join(r.choice(kana) for _ in range(r.randint(1, 4)))
            if r.random() < .15: s += '、'
        return ('「' + s + '」' if r.random() < .15 else s) + '。'
    out = [page(f'第{i + 1}章', f'<h2>第{i + 1}章</h2>\n' + '\n'.join('<p>　' + ''.join(sentence() for _ in range(r.randint(1, 7))) + '</p>' for _ in range(160)), 'ja') for i in range(12)]
    epub('japanese', '架空の灯台', out, css='html { writing-mode: vertical-rl; -epub-writing-mode: vertical-rl } p { margin: 0 }', lang='ja', spine=' page-progression-direction="rtl"')


def mixed():
    t = Text(11); chapters = []
    for i in range(8):
        b = [f'<h1>Part {i + 1}</h1>', f'<p class="first">{t.paragraph()}</p>', '<!-- a note to nobody -->']
        for k in range(14):
            b.append([f'<blockquote><p>{t.paragraph()}</p><p>{t.sentence()}</p></blockquote>', f'<ul><li>{t.sentence()}</li><li>{t.sentence()}<ol><li>{t.word()}</li><li>{t.word()}</li></ol></li></ul>',
                      f'<ol start="3" class="roman"><li>{t.sentence()}</li><li><p>{t.sentence()}</p></li></ol>', f'<table><tr><th>{t.word()}</th><th>{t.word()}</th></tr><tr><td>{t.word()}</td><td>{t.word()}</td></tr></table>',
                      f'<pre>{t.word()}  {t.word()}\n    {t.word()}\t{t.word()}</pre>', '<hr/>', f'<p>{t.sentence()}<br/>{t.sentence()} H<sub>2</sub>O, x<sup>2</sup> &amp; <s>{t.word()}</s> <u>{t.word()}</u></p>',
                      f'<p>  {t.word()} <!-- in the middle --> {t.word()} <![CDATA[ a < b ]]> {t.sentence()}  </p>', f'<p class="caps">{t.sentence()}</p><p style="text-align: right">{t.sentence()}</p>',
                      f'<div>{t.sentence()} loose <span class="up">{t.sentence()}</span> <p id="p{i}-{k}">{t.paragraph()}</p> after it</div>', '<figure><img src="p0.png" alt="a picture"/><figcaption>Under it</figcaption></figure>',
                      f'<p>{t.sentence()} <img src="p1.png" alt=""/> {t.sentence()} <img src="nowhere.png" alt="a lost picture"/></p>', f'<p>{t.sentence()} <a href="c{(i + 1) % 8:04d}.xhtml#p{(i + 1) % 8}-9">there</a>, <a id="a{i}{k}"/>and <a href="https://example.com/">out</a>.</p>',
                      f'<h3>{t.word()} <em>{t.word()}</em></h3><dl><dt>{t.word()}</dt><dd>{t.sentence()}</dd></dl>'][k])
        for _ in range(10): b.append(f'<p>{t.paragraph()} 😀 é e\u0301 ﬁ {t.sentence()}</p>')
        chapters.append(page(f'Part {i + 1}', '\n'.join(b)))
    epub('mixed', 'A Bit of Everything', chapters, css='.caps { font-variant: small-caps } .up { text-transform: uppercase } .roman { list-style-type: lower-roman } p { text-indent: 1em } .first { text-indent: 0; font-size: 1.2em } h1 { text-align: center } p:first-child, h1 + p { font-weight: bold }',
         files={'p0.png': png(400, 260, 1), 'p1.png': png(24, 24, 2)})


def damaged(novel):
    data = open(novel, 'rb').read()
    def write(name, d): open(os.path.join(OUT, f'damaged-{name}.epub'), 'wb').write(d)
    write('cut', data[:len(data) * 2 // 3]); write('nodirectory', data[:data.rindex(b'PK\x05\x06')]); write('notzip', b'This is a letter, not a book. ' * 64); write('empty', b'')
    bad = bytearray(data); at = data.index(b'c0003.xhtml') + 4000; bad[at:at + 600] = bytes(random.Random(1).randrange(256) for _ in range(600)); write('chapter', bytes(bad))
    lies = bytearray(data); directory = struct.unpack('<I', data[-6:-2])[0]; at = data.index(b'OEBPS/c0002.xhtml', directory) - 46; lies[at + 24:at + 28] = struct.pack('<I', 0x7FFFFFF0); write('sizes', bytes(lies))


def broken():
    t = Text(12); out = []
    for i in range(12):
        b = [f'<h2>Chapter {i + 1}</h2>']
        for k in range(60):
            p = t.paragraph()
            b.append([f'<p>{p}<br>{t.sentence()}', f'<P>{p} salt & ember</P>', f'<p><i>{p}<b>{t.word()}</i> {t.word()}</b></p>', f'<p>{p}&nbsp;&mdash;&unknown; {t.word()}</p>', f'<div><p>{p}<div>{t.sentence()}</div></p></div>', f'<p>{p}</p></span>', f'<a id="q{k}"/><p>{p}<hr>', f'<li>{p}<li>{t.sentence()}'][k % 8])
        out.append(page(f'Chapter {i + 1}', '\n'.join(b)))
    epub('broken', 'Loose Ends', out)


def pdf(pages=2048):
    t = Text(13); objects = [b'<< /Type /Catalog /Pages 2 0 R /Outlines 4 0 R >>', None, b'<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>', None]
    kids, lines = [], pages // 32
    base = 5 + lines
    objects += [None] * lines
    for n in range(pages):
        text = [f'Page {n + 1}'] + [' '.join(t.word() for _ in range(11)) for _ in range(40)]
        s = zlib.compress(('BT /F1 12 Tf 60 740 Td 16 TL ' + ' '.join(f'({l}) Tj T*' for l in text) + ' ET').encode('latin-1'))
        kids.append(base + n * 2)
        objects.append(f'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents {base + n * 2 + 1} 0 R >>'.encode())
        objects.append(f'<< /Length {len(s)} /Filter /FlateDecode >>\nstream\n'.encode() + s + b'\nendstream')
    objects[1] = f'<< /Type /Pages /Kids [{" ".join(f"{k} 0 R" for k in kids)}] /Count {pages} >>'.encode()
    objects[3] = f'<< /Type /Outlines /First 5 0 R /Last {4 + lines} 0 R /Count {lines} >>'.encode()
    for k in range(lines):
        objects[4 + k] = (f'<< /Title (Section {k + 1}) /Parent 4 0 R /Dest [{kids[k * 32]} 0 R /Fit]' + (f' /Next {6 + k} 0 R' if k + 1 < lines else '') + (f' /Prev {4 + k} 0 R' if k else '') + ' >>').encode()
    out, offsets = bytearray(b'%PDF-1.4\n'), []
    for i, o in enumerate(objects): offsets.append(len(out)); out += b'%d 0 obj\n' % (i + 1) + o + b'\nendobj\n'
    at = len(out)
    out += b'xref\n0 %d\n0000000000 65535 f \n' % (len(objects) + 1) + b''.join(b'%010d 00000 n \n' % o for o in offsets) + b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(objects) + 1, at)
    open(os.path.join(OUT, 'large.pdf'), 'wb').write(out)


def make_novel(): damaged(epub('novel', 'The Lantern Road', prose(1, 20, 60_000)))


def make_long():
    long = prose(2, 40, 860_000)
    epub('long', 'Every Tide There Was', long)
    bodies = [c[c.index('<body>') + 6:c.index('</body>')] for c in long]
    epub('onefile', 'One Long Night', [page('One Long Night', ''.join(bodies))], entries=[(f'Chapter {i + 1}', f'c0000.xhtml#h{i}') for i in range(40)])


def make_pictures():
    pictures, t = [png(480 + n % 5 * 160, 360 + n % 7 * 80, n) for n in range(32)], Text(4)
    epub('pictures', 'Harbour Album', [page(f'{i}', '\n'.join(f'<p>{t.paragraph(1, 3)}</p><div><img src="p{(i * 24 + k) % 480}.png" alt=""/></div>' for k in range(24))) for i in range(20)], files={f'p{n}.png': pictures[n % 32] for n in range(480)})


def make_small(): css_book(); japanese(); mixed(); broken()


def make_rtl():
    arabic = [chr(c) for c in list(range(0x0627, 0x063B)) + list(range(0x0641, 0x064B))]
    script(6, arabic, ['في', 'من', 'على', 'إلى', 'أن', 'ما', 'هو'], 12, 40_000, 'ar', 'طريق الفانوس', 'arabic', extra=lambda r: f' {r.randrange(2000)} (Lantern Road {r.randrange(99)})')
    script(7, [chr(c) for c in range(0x05D0, 0x05EB)], ['של', 'את', 'על', 'לא', 'הוא'], 12, 40_000, 'he', 'דרך הפנס', 'hebrew')


def make_german():
    r = random.Random(9); parts = 'hafen laternen wächter schiff fahrts gesellschaft kapitän winter garten straßen bahnhof brücken markt fähr boot kerzen spiegel granit weiden glut'.split()
    epub('german', 'Die Laternenstraße', prose(9, 12, 60_000, 'de', small='der die und in den von zu das mit sich des auf für ist im dem nicht ein eine als'.split(), words=[''.join(r.choice(parts) for _ in range(r.randint(1, 4))) for _ in range(6000)]), lang='de')


def make_many():
    t = Text(10)
    epub('many', 'A Thousand Letters', [page(f'Letter {i + 1}', f'<h2>Letter {i + 1}</h2>' + ''.join(f'<p>{t.paragraph(1, 3)}</p>' for _ in range(4))) for i in range(1024)])


def make_pdf(): pdf()


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    make = {name[5:]: f for name, f in list(globals().items()) if name.startswith('make_')}
    for name in sys.argv[2:] or make: make[name]()
