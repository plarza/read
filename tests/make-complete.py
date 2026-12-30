# Two books with all that a page can have: tables, frames, drawings, a drop cap, notes and sound; and Japanese set down the page with its readings.
import sys,zipfile,wave,struct,math,io
def x(title,body,css="",lang="en"): return f'''<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" xml:lang="{lang}"><head><title>{title}</title><style>{css}</style></head><body>{body}</body></html>'''
b=io.BytesIO(); w=wave.open(b,'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050); w.writeframes(b''.join(struct.pack('<h',int(9000*math.sin(i/8))) for i in range(22050*3))); w.close()
P="The keeper had wound the clock before anyone was awake, and so the morning began a little early. She had been warned about the wind, but not about how reasonable it would sound. "
svg='''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 300 160" width="300" height="160"><defs><linearGradient id="g" x2="0" y2="1"><stop offset="0" stop-color="#f4a261"/><stop offset="1" stop-color="#2a6f97"/></linearGradient></defs><rect width="300" height="160" rx="12" fill="url(#g)"/><circle cx="220" cy="50" r="24" fill="#ffe08a"/><path d="M0 120 Q75 70 150 115 T300 105 V160 H0Z" fill="#1d3b4f"/><text x="20" y="40" font-size="20" fill="white">The bay, looking north</text></svg>'''
css='''table{border-collapse:collapse;margin:1em 0} td,th{border:1px solid #888;padding:.3em .6em} .cap:first-letter{float:left;font-size:3.2em;line-height:.8;padding-right:.08em} .r{float:right;width:40%;margin:0 0 .5em 1em} .box{border:1px solid #888;background:#eef4fa;padding:.8em;margin:1em 0}'''
c1=x("Tables and pictures",f'''<h1>Tables and pictures</h1><p class="cap">{P*2}</p><table><thead><tr><th>Station</th><th>High water</th><th>Low</th></tr></thead><tbody><tr><td rowspan="2">North pier</td><td>04:12</td><td>10:31</td></tr><tr><td>16:40</td><td>22:58</td></tr><tr><td>Lighthouse steps</td><td colspan="2" style="text-align:center">closed in winter</td></tr></tbody></table><p>{P}</p><div class="box"><p>A framed notice: {P}</p></div>{svg}<p>{P*3}</p>''',css)
c2=x("Sound",f'''<h1>Sound</h1><p>{P}</p><audio controls="controls" src="a.wav">The harbour bell</audio><p>{P} There is a note<a epub:type="noteref" href="#n1">1</a> here.</p><aside epub:type="footnote" id="n1"><p>1. The bell was cast in 1871.</p></aside>''')
J="<p><ruby>吾輩<rt>わがはい</rt></ruby>は<ruby>港<rt>みなと</rt></ruby>の<ruby>番人<rt>ばんにん</rt></ruby>である。名前はまだ無い。朝の<span class='t'>12</span>時に<span class='e'>灯台</span>の鐘が鳴った。「もう一度、春に聞いてください」と彼女は言った。</p>"
c3=x("縦書き",'<h1>港の朝</h1>'+J*14,"html{writing-mode:vertical-rl;-epub-writing-mode:vertical-rl}.t{text-combine-upright:all}.e{text-emphasis:sesame}","ja")
def book(out,title,items,extra=(),lang="en",rtl=False):
    d=' page-progression-direction="rtl"' if rtl else ''; z=zipfile.ZipFile(out,'w'); z.writestr('mimetype','application/epub+zip')
    z.writestr('META-INF/container.xml','<container xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="p.opf"/></rootfiles></container>')
    m=''.join(f'<item id="c{i}" href="c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(len(items)))+''.join(f'<item id="e{i}" href="{n}" media-type="{t}"/>' for i,(n,t,_) in enumerate(extra))
    nav=x("Contents",'<nav epub:type="toc"><ol>'+''.join(f'<li><a href="c{i}.xhtml">{t}</a></li>' for i,(t,_) in enumerate(items))+'</ol></nav>')
    z.writestr('p.opf',f'<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="u"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="u">{title}</dc:identifier><dc:title>{title}</dc:title><dc:creator>Ada Fenwick</dc:creator><dc:language>{lang}</dc:language></metadata><manifest><item id="nav" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/>{m}</manifest><spine{d}>'+''.join(f'<itemref idref="c{i}"/>' for i in range(len(items)))+'</spine></package>')
    z.writestr('nav.xhtml',nav)
    for i,(t,c) in enumerate(items): z.writestr(f'c{i}.xhtml',c)
    for n,t,q in extra: z.writestr(n,q)
book((sys.argv[1] if len(sys.argv)>1 else '.')+'/complete.epub','Complete Pages',[('Tables and pictures',c1),('Sound',c2)],[('a.wav','audio/wav',b.getvalue())])
book((sys.argv[1] if len(sys.argv)>1 else '.')+'/vertical.epub','Harbour Morning',[('港の朝',c3)],lang="ja",rtl=True)
