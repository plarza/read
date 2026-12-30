#!/usr/bin/env python3
"""More invented books, for the reading of books itself: more_books.py <folder>. The same bytes every time, but for the archive's dates.

  selectors0-3   random selectors and declarations over random elements
  headings       no contents page: from its chapters' headings, its cover from a page
  samehead       every chapter with one title
  old            EPUB 2: an NCX, a guide, refinements, fonts scrambled in both ways
  locked         a chapter encrypted; nopackage: no package
"""
import os, random, sys, zipfile
OUT = os.path.join(sys.argv[1], '')
C = '<?xml version="1.0"?>\n<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="%s" media-type="application/oebps-package+xml"/></rootfiles></container>'
def book(name, files, opf='OEBPS/content.opf'):
    with zipfile.ZipFile(OUT + name + '.epub', 'w') as z:
        z.writestr('mimetype', 'application/epub+zip'); z.writestr('META-INF/container.xml', C % opf)
        for n, d in files.items(): z.writestr(n, d, zipfile.ZIP_DEFLATED)
def page(body, head='', title='T'): return f'<?xml version="1.0" encoding="utf-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>{title}</title>{head}</head><body>{body}</body></html>'
def opf(items, spine, meta='<dc:title>T</dc:title>', spineattr='', guide='', attr='unique-identifier="id"'):
    return (f'<package xmlns="http://www.idpf.org/2007/opf" version="3.0" {attr}><metadata xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:opf="http://www.idpf.org/2007/opf">{meta}</metadata><manifest>'
            + ''.join(f'<item id="{i}" href="{h}" media-type="{t}" {x}/>' for i, h, t, x in items) + f'</manifest><spine {spineattr}>' + ''.join(f'<itemref idref="{s}"/>' if isinstance(s, str) else f'<itemref idref="{s[0]}" linear="no"/>' for s in spine) + f'</spine>{guide}</package>')
X = 'application/xhtml+xml'
r = random.Random(77)
TAGS = 'div p span em h1 h2 b i li ul a section blockquote td x-own'.split(); CL = [f'k{n}' for n in range(12)] + ['Up', 'é', 'a-b_c']
def tree(depth, n=[0]):
    out = ''
    for _ in range(r.randint(1, 5)):
        t = r.choice(TAGS); a = ''
        if r.random() < .6: a += ' class="' + ' '.join(r.choice(CL) for _ in range(r.randint(1, 3))) + '"'
        if r.random() < .15: n[0] += 1; a += f' id="i{n[0] % 40}"'
        if r.random() < .15: a += r.choice([' lang="en"', ' lang="en-GB"', ' title="one two"', ' epub:type="toc list"', ' href="x"', ' title=""', ' title="two-x"'])
        if r.random() < .12: a += ' style="' + body().replace('"', "'") + '"'
        out += f'<{t}{a}>' + (r.choice(['', 'word ', ' ', '<!-- c -->']) if r.random() < .5 else '') + (tree(depth - 1) if depth and r.random() < .7 else 'x') + f'</{t}>' + r.choice(['', ' ', 'tail'])
    return out
LEN = ['0', '1em', '-2.5em', '.5em', '12px', '9pt', '1.25rem', '50%', '2ex', '3ch', '1pc', '10mm', '2cm', '.3in', '1.1e1px', 'auto', '+4px', '0px', '0.0', '33.333%', '1.7em']
VAL = {'display': 'none block inline list-item inline-block ruby table table-cell flex'.split(), 'visibility': ['hidden', 'visible'], 'font-size': [l for l in LEN if l not in ('auto', '0.0')] + 'small medium large x-large xx-small smaller larger xxx-large'.split(),
 'font-weight': 'bold normal bolder lighter 400 600 700 100 900'.split(), 'font-style': ['italic', 'normal', 'oblique', 'oblique 10deg'], 'font-variant': ['small-caps', 'normal', 'all-small-caps'], 'text-transform': ['uppercase', 'none', 'lowercase', 'capitalize'],
 'text-decoration': ['underline', 'none', 'line-through', 'underline line-through red', 'overline'], 'vertical-align': 'super sub baseline'.split(), 'font-family': ['"Times New Roman", serif', 'A , \'B c\'', 'Courier', 'ÉA, x', '"x"'],
 'text-align': 'left right center justify start end -webkit-center bogus'.split(), 'white-space': 'pre pre-wrap normal nowrap pre-line'.split(), 'text-indent': LEN, 'direction': ['rtl', 'ltr', 'up'], 'list-style-type': 'none lower-roman upper-roman decimal disc circle square lower-alpha upper-latin'.split(),
 'list-style': ['none', 'square inside', 'decimal outside', 'lower-roman'], 'margin': None, 'padding': None, 'unknown-thing': ['1', 'url(a;b.png)', '"};"'], 'color': ['red']}
for s in 'top right bottom left'.split(): VAL['margin-' + s] = LEN + ['bogus']; VAL['padding-' + s] = LEN
def body():
    out = []
    for _ in range(r.randint(1, 4)):
        p = r.choice(list(VAL)); v = r.choice(VAL[p]) if VAL[p] else ' '.join(r.choice(LEN) for _ in range(r.randint(1, 4)))
        if r.random() < .1: p = p.upper()
        out.append(p + r.choice([':', ': ', ' : ']) + v + (r.choice([' !important', '!important', ' ! IMPORTANT']) if r.random() < .15 else ''))
    return r.choice([';', '; ', ' ;\n ']).join(out) + r.choice(['', ';', ';;'])
def compound():
    s = r.choice(TAGS + ['*', '', '', ''])
    if r.random() < .1 and s: s = s.upper()
    for _ in range(r.choice([0, 1, 1, 1, 2])): s += '.' + r.choice(CL)
    if r.random() < .1: s += f'#i{r.randrange(40)}'
    if r.random() < .12: s += r.choice(['[lang]', '[lang=en]', '[lang|="en"]', '[title~=two]', '[title^="on"]', "[title$='x']", '[title*="e t"]', '[epub|type~="toc"]', '[class~="k1"]', '[ href ]', '[title="one two"]'])
    if r.random() < .12: s += r.choice([':first-child', ':last-child', ':first-of-type', ':hover', '::before', ':first-line'])
    return s or r.choice(TAGS)
def selector():
    s = compound()
    for _ in range(r.choice([0, 0, 1, 1, 2, 3])): s += r.choice([' ', ' ', ' ', ' > ', '>', ' + ', '~', '\n']) + compound()
    return s
def css(n):
    out = ['@charset "utf-8";', '<!--']
    for _ in range(n):
        k = r.random(); rule = ', '.join(selector() for _ in range(r.choice([1, 1, 2, 3]))) + r.choice([' {', '{']) + body() + '}'
        if k < .04: rule = '@media ' + r.choice(['screen', 'print', 'all', 'print, screen', '(min-width: 3px)', 'screen and (color)']) + '{' + rule + rule.replace('k1', 'k2') + '}'
        elif k < .06: rule = '@page { margin: 1em } ' + rule
        elif k < .08: rule = '/* a ' + r.choice(['{', '}', "'", '"']) + ' */' + rule
        elif k < .09: rule = '} ' + rule
        elif k < .1: rule = f'@font-face {{ font-family: "F{k}"; src: url("../f/a b.ttf"); font-weight: {r.choice(["bold", "400", "700"])}; font-style: italic }}' + rule
        out.append(rule)
    return '\n'.join(out) + '-->'
for q in range(4):
    files = {f'OEBPS/t/c{i}.xhtml': page(tree(6), f'<link rel="stylesheet" href="../s/a{i % 3}.css"/><link rel="Stylesheet" href="../s/b.css"/>' + (f'<style>{css(20).replace("<!--","").replace("-->","").replace("&","").replace("<","")}</style>' if i % 2 else '')) for i in range(8)}
    for n in 'a0 a1 a2 b'.split(): files[f'OEBPS/s/{n}.css'] = css(300)
    files['OEBPS/content.opf'] = opf([(f'c{i}', f't/c{i}.xhtml', X, '') for i in range(8)], [f'c{i}' for i in range(8)])
    book(f'selectors{q}', files)
# without a contents page: headings, titles, a picture page as a cover
long = '<p>' + 'word ' * 3000 + '</p>'
chap = [page('<h1>One <i>and</i> only</h1>' + long, title='x'), page('<!-- <h1>not</h1> -->' + long + '<h2>Late</h2>', title='y'), page('<p>none</p>', title='Own title'), page(long * 6 + '<h1>Too late</h1>', title='Z'), page('<H1>Upper</H1><p>a', title='q'), page('<h3></h3><p>x</p>', title='Empty heading'), page('<h1>' + 'long ' * 40 + '</h1>')]
items = [('cov', 'cover.xhtml', X, '')] + [(f'c{i}', f'c{i}.xhtml', X, '') for i in range(len(chap))] + [('im', 'img/a%20b.JPG', 'image/jpeg', '')]
files = {'cover.xhtml': page('<div><svg><image xlink:href="img/a%20b.JPG" xmlns:xlink="http://www.w3.org/1999/xlink"/></svg></div>'), 'img/a b.JPG': b'jpg'}
files.update({f'c{i}.xhtml': c for i, c in enumerate(chap)})
files['b.opf'] = opf(items, [('cov',)] + [f'c{i}' for i in range(len(chap))], '<dc:title> A\n  B </dc:title><dc:creator opf:role="edt">Ed</dc:creator><dc:creator opf:role="aut">Au</dc:creator><dc:identifier>first</dc:identifier><dc:identifier id="id">second</dc:identifier><meta name="cover" content="cover.xhtml"/>')
book('headings', files, 'b.opf')
same = dict(files); same.update({f'c{i}.xhtml': page('<h1>Same</h1>') for i in range(len(chap))}); book('samehead', same, 'b.opf')
# EPUB 2 with an NCX, refinements, a guide, both scramblings
point = lambda t, s, inner='': f'<navPoint><navLabel><text>{t}</text></navLabel><content src="{s}"/>{inner}</navPoint>'
ncx = '<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/"><navMap>' + point('One', 'c0.xhtml', point('One b', 'c0.xhtml#a%20b', point('Two', 'c1.xhtml'))) + point('', 'c1.xhtml') + point('Gone', 'zz.xhtml') + point('Three', './../b/c2.xhtml?x=1#') + '</navMap></ncx>'
ident = 'urn:uuid:12345678-90AB-cdef-1234-567890abcdef'
font = bytes(r.randrange(256) for _ in range(3000))
enc = lambda path, alg: f'<enc:EncryptedData xmlns:enc="http://www.w3.org/2001/04/xmlenc#"><enc:EncryptionMethod Algorithm="{alg}"/><enc:CipherData><enc:CipherReference URI="{path}"/></enc:CipherData></enc:EncryptedData>'
files = {'b/x.opf': opf([(f'c{i}', f'c{i}.xhtml', X, '') for i in range(3)] + [('n', 'toc.ncx', 'application/x-dtbncx+xml', ''), ('f1', 'f/1.ttf', 'font/ttf', ''), ('f2', 'f/2.otf', 'font/otf', ''), ('c', 'cover.png', 'image/png', '')], ['c0', 'c1', 'nope', 'c2'],
   f'<dc:title id="t1">Sub</dc:title><dc:title id="t2">Main</dc:title><meta refines="#t2" property="title-type">main</meta><meta refines="#t1" property="title-type">subtitle</meta><dc:creator id="a">Ann</dc:creator><dc:creator id="b">Ill</dc:creator><meta refines="#b" property="role">ill</meta><dc:identifier id="id">{ident}</dc:identifier><dc:language>pt-BR</dc:language>', 'toc="n" page-progression-direction="rtl"', '<guide><reference type="Cover" href="c0.xhtml"/></guide>'),
 'b/toc.ncx': ncx, 'b/f/1.ttf': font, 'b/f/2.otf': font, 'b/cover.png': b'png', 'META-INF/encryption.xml': '<encryption>' + enc('b/f/1.ttf', 'http://www.idpf.org/2008/embedding') + enc('b/f/2.otf', 'http://ns.adobe.com/pdf/enc#RC') + '</encryption>'}
files.update({f'b/c{i}.xhtml': page(f'<p id="a b">{i}</p><img src="cover.png"/>') for i in range(3)})
book('old', files, 'b/x.opf')
files['META-INF/encryption.xml'] = '<encryption>' + enc('b/c0.html', 'http://www.w3.org/2001/04/xmlenc#aes128-cbc') + '</encryption>'; book('locked', files, 'b/x.opf')
files.pop('META-INF/encryption.xml'); files.pop('b/x.opf'); book('nopackage', files, 'b/x.opf')
