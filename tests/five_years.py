#!/usr/bin/env python3
"""Five years of reading, invented: python3 tests/five_years.py <folder> [books]

Writes a library as the Read before 2.0 kept it (records, files, shelves.json), which the app takes in at its first start:
256 books with covers, half of them read, thousands of highlights, eight shelves. The same every time."""
import colorsys, concurrent.futures, hashlib, importlib.util, json, os, random, subprocess, sys, time, zipfile, zlib, struct

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('fixtures', os.path.join(HERE, 'make-fixtures.py'))
fixtures = importlib.util.module_from_spec(spec); sys.dont_write_bytecode = True; spec.loader.exec_module(fixtures)

A = 'Lantern Salt Quiet Winter Glass Hollow Copper Northern Paper Second Silver Borrowed Slow Drowned Amber Last'.split()
B = 'Road Harbour Orchard Letters House River Season Atlas Kingdom Hour Garden Bridge Weather Language Room Country'.split()
FIRST = 'Mira Ada Jonas Ines Tomas Leila Oskar Wren Hana Felix Noor Silas Greta Iver Maeve Ruben'.split()
LAST = 'Fenwick Okonkwo Lindqvist Moreau Halloran Castellan Varga Ashdown Brandt Ferreira Holloway Ishikawa Marchetti Novak Quill Sorensen'.split()
SHELVES = ['By the sea', 'For the train', 'Work', 'Poetry', 'Lent out', 'Again someday', 'History', 'Short ones']
YEAR = 365 * 86_400_000


def cover(path, r, title):
    """A designed-looking cover: two colours, a band, a disc and some grain."""
    w, h = 800, 1200
    hue = r.random()
    ground, ink = [tuple(int(255 * c) for c in colorsys.hsv_to_rgb((hue + d) % 1, s, v)) for d, s, v in ((0, .25 + r.random() * .5, .35 + r.random() * .6), (.45, .5, .95))]
    cx, cy, rad = r.randrange(200, 600), r.randrange(300, 900), r.randrange(90, 300)
    band, thick = r.randrange(100, 1000), r.randrange(20, 160)
    rows = bytearray()
    for y in range(h):
        shade = 1 - .25 * y / h
        g, k = (bytes(int(c * shade) for c in col) for col in (ground, ink))
        if band < y < band + thick: row = k * w
        elif abs(y - cy) < rad:
            half = int((rad * rad - (y - cy) ** 2) ** .5); a, b = max(0, cx - half), min(w, cx + half)
            row = g * a + k * (b - a) + g * (w - b)
        else: row = g * w
        rows += b'\0' + row
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    png = path + '.png'
    open(png, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(rows), 1)) + chunk(b'IEND', b''))
    subprocess.run(['sips', '-s', 'format', 'jpeg', '-s', 'formatOptions', '80', png, '--out', path], stdout=subprocess.DEVNULL, check=True)
    os.remove(png)
    return open(path, 'rb').read()


def make(args):
    k, out, now = args
    r = random.Random(k)
    title = f'The {A[k % 16]} {B[(k // 16 + k) % 16]}' if k % 3 else f'{A[k % 16]} {B[(k // 16 + k) % 16]}'
    author = f'{FIRST[r.randrange(16)]} {LAST[r.randrange(16)]}'
    pool = [fixtures.prose(k * 64 + i, 3 + i % 6) for i in range(64)]
    count = r.choice([8, 12, 16, 24, 40])
    names = [f'{r.choice(A)} {r.choice(B)}' for _ in range(count)]
    tmp = os.path.join(out, f'{k}.tmp')
    art = cover(os.path.join(out, f'{k}.jpg'), r, title)
    os.remove(os.path.join(out, f'{k}.jpg'))
    with zipfile.ZipFile(tmp, 'w') as z:
        put = fixtures.put
        put(z, 'mimetype', 'application/epub+zip', True)
        put(z, 'META-INF/container.xml', fixtures.CONTAINER)
        put(z, 'OEBPS/style.css', 'p { margin: 0; text-indent: 1.5em } h2 { margin: 2em 0 1em; text-align: center }')
        put(z, 'OEBPS/cover.jpg', art, True)
        for i, name in enumerate(names):
            body = ''.join(f'<p>{pool[r.randrange(64)]}</p>\n' for _ in range(r.randrange(40, 90)))
            put(z, f'OEBPS/c{i}.xhtml', fixtures.page(name, f'<h2>{i + 1}. {name}</h2>\n{body}'))
        items = ''.join(f'<item id="c{i}" href="c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(count))
        put(z, 'OEBPS/nav.xhtml', fixtures.page('Contents', '<nav epub:type="toc" xmlns:epub="http://www.idpf.org/2007/ops"><ol>' + ''.join(f'<li><a href="c{i}.xhtml">{n}</a></li>' for i, n in enumerate(names)) + '</ol></nav>'))
        put(z, 'OEBPS/content.opf', '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
            f'<dc:identifier id="id">five-{k}</dc:identifier><dc:title>{title}</dc:title><dc:creator>{author}</dc:creator><dc:language>en</dc:language></metadata><manifest>'
            '<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/><item id="css" href="style.css" media-type="text/css"/><item id="cover" href="cover.jpg" media-type="image/jpeg" properties="cover-image"/>'
            + items + '</manifest><spine>' + ''.join(f'<itemref idref="c{i}"/>' for i in range(count)) + '</spine></package>')
    data = open(tmp, 'rb').read(); id = hashlib.sha256(data).hexdigest(); art_id = hashlib.sha256(art).hexdigest()
    os.rename(tmp, os.path.join(out, 'files', id)); open(os.path.join(out, 'files', art_id), 'wb').write(art)
    added = now - int(5 * YEAR * (1 - k / 256)) - r.randrange(86_400_000)
    read = min(now - 60_000 * (260 - k), added + r.randrange(40 * 86_400_000))
    state = 'done' if k % 2 and k < 250 else 'reading' if k % 8 == 0 or k >= 250 else 'new'
    at = (count - 1 if state == 'done' else r.randrange(1, count - 1), r.randrange(4, 60))
    st = lambda v, t=read: {'value': v, 'time': t}
    place = {'anchor': f'epubcfi(/6/{2 * at[0] + 2}!/4/{2 * at[1]}/1:0)', 'progress': .999 if state == 'done' else round((at[0] + at[1] / 90) / count, 4), 'chapter': names[at[0]]}
    marks = []
    if state != 'new':
        for h in range(r.randrange(8, 48)):
            c, p = r.randrange(at[0] + 1), r.randrange(2, 40)
            when = added + (read - added) * h // 48
            marks.append({'id': f'h{k}-{h}', 'anchor': f'epubcfi(/6/{2 * c + 2}!/4/{2 * p},/1:0,/1:{r.randrange(24, 160)})', 'text': fixtures.prose(k * 100 + h, 1), 'tint': r.choice(['yellow', 'green', 'blue', 'pink', 'purple']),
                          'progress': round(c / count, 4), 'made': when, 'changed': when, 'removed': False})
    book = {'id': id, 'format': 'epub', 'size': len(data), 'added': added, 'title': st(title, added), 'author': st(author, added), 'cover': st(art_id, added), 'place': st(None if state == 'new' else place),
            'finished': st(state == 'done'), 'removed': st(False, added), 'highlights': marks, 'bookmarks': [], 'shelves': {f's{k % 8}': st(True, added)} if k % 3 == 0 else {}, 'language': 'en'}
    json.dump(book, open(os.path.join(out, 'records', id + '.json'), 'w'))
    return len(data), len(marks)


if __name__ == '__main__':
    out, n = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 256
    now = int(time.time() * 1000)
    for d in ('records', 'files'): os.makedirs(os.path.join(out, d), exist_ok=True)
    json.dump([{'id': f's{i}', 'name': {'value': s, 'time': now - 5 * YEAR}, 'made': now - 5 * YEAR + i, 'removed': {'value': False, 'time': now - 5 * YEAR}} for i, s in enumerate(SHELVES)], open(os.path.join(out, 'shelves.json'), 'w'))
    with concurrent.futures.ProcessPoolExecutor(4) as pool: made = list(pool.map(make, [(k, out, now) for k in range(256 - n, 256)]))
    print(f'{len(made)} books, {sum(m[0] for m in made) >> 20} MB, {sum(m[1] for m in made)} highlights')
