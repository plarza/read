"""The prototype's library: seven novels as EPUBs, out of plain text. books.py FROM TO"""
import html, os, re, sys, zipfile
BOOKS = [('pride', 'Pride and Prejudice', 'Jane Austen', r'CHAPTER [IVXL]+\.|Chapter I\.\]', 'It is a truth'), ('frankenstein', 'Frankenstein', 'Mary Shelley', r'(?:Letter|Chapter) \d+', '_To Mrs. Saville'),
         ('alice', 'Alice’s Adventures in Wonderland', 'Lewis Carroll', r'CHAPTER [IVXL]+\.', 'Alice was beginning'), ('time', 'The Time Machine', 'H. G. Wells', r' ?[IVXL]+\.|Epilogue', 'The Time Traveller (for'),
         ('metamorphosis', 'Metamorphosis', 'Franz Kafka', r'I{1,3}', 'One morning, when'), ('dorian', 'The Picture of Dorian Gray', 'Oscar Wilde', r'CHAPTER [IVXL]+\.', 'The studio was filled'),
         ('sherlock', 'The Adventures of Sherlock Holmes', 'Arthur Conan Doyle', r'[IVXL]+\. [A-Z][A-Z’\- ]{6,}', 'To Sherlock Holmes she')]
def said(s): return re.sub(r'_(.+?)_', r'<i>\1</i>', html.escape(re.sub(r'\s+', ' ', s).strip(), False), flags=re.S)
source, to = sys.argv[1:3]
for name, title, author, heads, begins in BOOKS:
    text = open(f'{source}/{name}.txt', encoding='utf-8-sig').read()
    text = text[re.search(r'\*\*\* START OF.*?\*\*\*', text).end():re.search(r'\*\*\* END OF', text).start()]
    text = re.sub(r'\[Illustration(?:[^\[\]]|\[[^\]]*\])*\]', '', text)
    first = text.find(begins)
    lines = [m for m in re.finditer(rf'^(?:{heads})[ ]*$', text, re.M)]
    before = [m for m in lines if m.start() < first]
    starts = ([before[-1]] if before else []) + [m for m in lines if m.start() > first]
    cuts = [(m.end(), m.group().strip().strip('].')) for m in starts]
    if not before: cuts.insert(0, (first, 'Chapter I' if name == 'pride' else 'I'))
    chapters = []
    for i, (at, head) in enumerate(cuts):
        end = starts[i + 1 - (not before)].start() if i + 1 < len(cuts) else len(text)
        parts = [p for p in re.split(r'\n\s*\n', text[at:end]) if p.strip()]
        head = re.sub(r'^(CHAPTER|Chapter)', 'Chapter', head)
        if name == 'sherlock': head = head.split('. ', 1)[1].title().replace('’S', '’s').replace(' Of ', ' of ').replace(' In ', ' in ').replace(' The ', ' the ').replace(' And ', ' and ')
        if name in ('alice',) and parts: head += ' · ' + re.sub(r'\s+', ' ', parts.pop(0)).strip()
        if name == 'time' and parts and len(parts[0]) < 60: head = re.sub(r'\s+', ' ', parts.pop(0)).strip()
        chapters.append((head, parts))
    items = ''.join(f'<item id="c{i}" href="c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(len(chapters)))
    with zipfile.ZipFile(f'{to}/{name}.epub', 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('mimetype', 'application/epub+zip', zipfile.ZIP_STORED)
        z.writestr('META-INF/container.xml', '<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="b.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        z.writestr('b.opf', f'<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="i"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="i">next-{name}</dc:identifier><dc:title>{title}</dc:title><dc:creator>{author}</dc:creator><dc:language>en-GB</dc:language></metadata><manifest><item id="nav" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/>{items}</manifest><spine>{"".join(f"<itemref idref=%sc{i}%s/>" % (chr(34), chr(34)) for i in range(len(chapters)))}</spine></package>')
        z.writestr('nav.xhtml', '<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body><nav epub:type="toc"><ol>' + ''.join(f'<li><a href="c{i}.xhtml">{html.escape(h)}</a></li>' for i, (h, _) in enumerate(chapters)) + '</ol></nav></body></html>')
        for i, (head, parts) in enumerate(chapters):
            body = ''.join(f'<p>{said(p)}</p>' for p in parts)
            z.writestr(f'c{i}.xhtml', f'<html xmlns="http://www.w3.org/1999/xhtml"><head><title>{html.escape(head)}</title><style>p{{margin:0;text-indent:1.4em}} h2+p{{text-indent:0}}</style></head><body><h2>{html.escape(head)}</h2>{body}</body></html>')
    print(title, len(chapters), 'chapters:', chapters[0][0], '|', chapters[-1][0], '|', re.sub(r'\s+', ' ', chapters[0][1][0])[:50])
