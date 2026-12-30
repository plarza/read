#!/usr/bin/env python3
"""A book of everything that is wrong with books, for check.sh: `odd.py <epub>`. What only crengine does its own way (helper/tests/odd), and the chapters
of tests/trees. With `--words <what crengine said> <tsv>` it writes from that what helper/tests/xp.c goes by."""
import glob, os, sys, zipfile

here = os.path.dirname(os.path.abspath(__file__))
chapters = {}
for file in sorted(glob.glob(os.path.join(here, '../helper/tests/odd/*.html')) + glob.glob(os.path.join(here, '../../tests/trees/*.html'))):
    if os.path.basename(file) in ('nohtml.html', 'twobodies.html'): continue   # crengine shows no such part, or makes two of it
    chapters[os.path.basename(file)[:-5]] = open(file, 'rb').read()

with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as book:
    book.writestr('mimetype', 'application/epub+zip', zipfile.ZIP_STORED)
    book.writestr('META-INF/container.xml', '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="b.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
    book.writestr('b.opf', '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="i"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>Odd</dc:title><dc:identifier id="i">odd</dc:identifier><dc:language>en</dc:language></metadata><manifest>'
                  + ''.join(f'<item id="{name}" href="{name}.xhtml" media-type="application/xhtml+xml"/>' for name in chapters) + '</manifest><spine>' + ''.join(f'<itemref idref="{name}"/>' for name in chapters) + '</spine></package>')
    for name, text in chapters.items():
        book.writestr(name + '.xhtml', text)

if len(sys.argv) > 2:
    names, seen = list(chapters), {}
    with open(sys.argv[3]) as said, open(sys.argv[4], 'w') as out:
        for line in said:
            if not line.startswith('/body'): continue
            name = names[int(line.split('DocFragment[')[1].split(']')[0]) - 1]
            seen[name] = seen.get(name, 0) + 1
            if name in ('long', 'book0') and seen[name] % 64 > 1 or name[:4] == 'book' and name != 'book0': continue
            out.write(f'{name}\t{line}')
