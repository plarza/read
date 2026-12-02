// The page side of Read's EPUB reader. Swift puts this at the start of every chapter it loads, with the config token below
// replaced by what the chapter should look like and where to land. It lays the chapter out as pages (CSS columns,
// one screen each, scrolled sideways with snapping) or as one scroll, and tells Swift where the reader is, what's
// selected and what was tapped. Nothing here changes the book's own elements: highlights are drawn with the CSS
// Custom Highlight API, and everything added carries `data-read`, which the CFI code skips.
(() => {
  if (window.reader) return;
  const config = __READ_CONFIG__;
  const XHTML = 'http://www.w3.org/1999/xhtml';
  const post = (name, body) => window.webkit.messageHandlers.read.postMessage(Object.assign({ name }, body || {}));
  const make = (tag) => {
    const el = document.createElementNS(XHTML, tag);
    el.setAttribute('data-read', '');
    return el;
  };
  const mine = (n) => n.nodeType === 1 && n.hasAttribute('data-read');
  const isText = (n) => n.nodeType === 3 || n.nodeType === 4;
  const root = () => document.documentElement;
  const scroller = () => document.scrollingElement || document.documentElement;

  window.addEventListener('error', (e) => post('error', { message: String(e.message), line: e.lineno }));
  window.addEventListener('unhandledrejection', (e) => post('error', { message: String(e.reason) }));

  let settings = config.settings;
  let pages = 1;
  let ready = false;
  let rail = null;

  // ---- Looks --------------------------------------------------------------------------------------------------

  const style = make('style');
  const viewport = make('meta');
  viewport.setAttribute('name', 'viewport');
  viewport.setAttribute('content', 'width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no');

  // A page is the window's width, split into one or two columns. A column is never wider than a comfortable line
  // (about 70 characters); what's left over goes to the margins, so a wide window centres the text.
  function geometry() {
    const W = window.innerWidth, H = window.innerHeight;
    const m = Math.round(Math.min(settings.margin, W * 0.2));
    const measure = Math.round(settings.size * 34);
    const columns = settings.mode === 'pages' && W >= Math.max(880, measure * 1.6) ? 2 : 1;
    const column = Math.min(Math.floor((W - columns * m * 2) / columns), measure);
    // Each page is exactly W: its columns, and one gap per column split either side.
    const gap = Math.floor(W / columns - column);
    return { W, H, m, gap, columns, column };
  }

  function css() {
    const g = geometry();
    const t = settings.theme;
    const family = settings.font
      ? `body, body *:not(pre):not(code):not(kbd):not(samp):not(tt):not(pre *):not(code *) { font-family: ${settings.font} !important; }`
      : '';
    const shared = `
      :root { color-scheme: ${t.dark ? 'dark' : 'light'}; }
      html { background: ${t.page} !important; color: ${t.ink} !important; font-size: ${settings.size}px !important;
        -webkit-text-size-adjust: 100% !important; text-size-adjust: 100% !important; }
      body { background: transparent !important; font-size: 100% !important; line-height: ${settings.leading} !important;
        ${settings.justify ? 'text-align: justify !important;' : ''}
        -webkit-hyphens: ${settings.hyphens ? 'auto' : 'manual'} !important; hyphens: ${settings.hyphens ? 'auto' : 'manual'} !important;
        text-wrap: ${settings.justify ? 'wrap' : 'pretty'}; overflow-wrap: break-word; widows: 2; orphans: 2; margin: 0 !important;
        hyphenate-limit-chars: 6 3 2; -webkit-hyphenate-limit-before: 3; -webkit-hyphenate-limit-after: 2;
        -webkit-touch-callout: none; text-rendering: optimizeLegibility; font-optical-sizing: auto;
        hanging-punctuation: first allow-end last; }
      body *:not(a):not(a *) { color: inherit !important; }
      /* A book's own "hyphens: none" on its paragraphs would leave justified lines full of holes. */
      body *:not(h1):not(h2):not(h3):not(h4):not(h5):not(h6):not(pre):not(code) {
        -webkit-hyphens: inherit !important; hyphens: inherit !important; }
      body * { background-color: transparent !important; border-color: currentColor !important; }
      p, li, blockquote, dd { line-height: inherit !important; ${settings.justify ? 'text-align: inherit;' : ''} }
      h1, h2, h3, h4, h5, h6 { text-wrap: balance; -webkit-hyphens: manual !important; hyphens: manual !important;
        text-align: start; break-after: avoid; }
      a, a * { color: ${t.link} !important; text-decoration: none !important; }
      img, svg, video, canvas { max-width: 100% !important; break-inside: avoid; }
      ${t.dark ? 'img, svg image { filter: brightness(0.86); }' : ''}
      pre { white-space: pre-wrap !important; }
      table { max-width: 100% !important; }
      ::selection { background: ${t.selection}; }
      ::highlight(read-yellow) { background-color: ${t.dark ? 'rgba(255, 204, 0, 0.46)' : 'rgba(255, 214, 10, 0.42)'}; }
      ::highlight(read-green) { background-color: ${t.dark ? 'rgba(48, 209, 88, 0.44)' : 'rgba(52, 199, 89, 0.36)'}; }
      ::highlight(read-blue) { background-color: ${t.dark ? 'rgba(10, 132, 255, 0.48)' : 'rgba(0, 122, 255, 0.28)'}; }
      ::highlight(read-pink) { background-color: ${t.dark ? 'rgba(255, 55, 95, 0.46)' : 'rgba(255, 45, 85, 0.28)'}; }
      ::highlight(read-purple) { background-color: ${t.dark ? 'rgba(191, 90, 242, 0.5)' : 'rgba(175, 82, 222, 0.30)'}; }
      ::highlight(read-found) { background-color: ${t.found}; color: ${t.dark ? '#000' : 'inherit'}; }
      [data-read-rail] { position: absolute; left: 0; top: 0; height: 1px; display: flex; pointer-events: none; visibility: hidden; }
      [data-read-rail] > i { flex: 0 0 auto; height: 1px; scroll-snap-align: start; scroll-snap-stop: always; }
      [data-read-turn] { display: block; margin: 2.4em 0 1em; padding: 0.9em 1em; text-align: center !important;
        font: 600 15px -apple-system, system-ui !important; color: ${t.link} !important; border-radius: 14px;
        background-color: ${t.wash} !important; cursor: pointer; -webkit-user-select: none; user-select: none; }
      html.read-loading body { visibility: hidden; }
    `;
    if (settings.mode === 'pages') {
      const top = settings.top, bottom = settings.bottom;
      return shared + family + `
        html { width: ${g.W}px; height: ${g.H}px; overflow-x: scroll !important; overflow-y: hidden !important;
          scroll-snap-type: x mandatory; overscroll-behavior-y: none; position: relative; }
        html::-webkit-scrollbar { display: none; }
        body { box-sizing: border-box !important; width: ${g.W}px !important; min-width: 0 !important; max-width: none !important;
          height: ${g.H}px !important; min-height: 0 !important; max-height: none !important;
          padding: ${top}px ${g.gap / 2}px ${bottom}px !important;
          column-width: ${g.column}px !important; column-gap: ${g.gap}px !important; column-fill: auto !important;
          overflow: visible !important; position: static !important; }
        img, svg, video, canvas { max-height: ${g.H - top - bottom}px !important; object-fit: contain; }
        [data-read-turn] { display: none; }
      `;
    }
    return shared + family + `
      html { overflow-x: hidden !important; overflow-y: auto !important; }
      body { box-sizing: border-box !important; max-width: ${Math.round(settings.size * 38)}px !important;
        margin: 0 auto !important; padding: ${settings.top + 12}px ${g.m}px ${settings.bottom + 24}px !important; }
      img, svg, video, canvas { height: auto; }
    `;
  }

  // Only the paper's colour for now: until the viewport line above takes hold, the window's size isn't the real one,
  // so the real styles wait for `start`.
  root().classList.add('read-loading');
  style.textContent = `html { background: ${settings.theme.page} !important; } html.read-loading body { visibility: hidden; }`;
  root().appendChild(viewport);
  root().appendChild(style);

  // ---- EPUB CFIs ----------------------------------------------------------------------------------------------
  // A CFI names a place by counting children: elements are even steps, the text between them odd ones. Only the
  // part after the last `!` is about this document.

  function cfiStep(node) {
    let index = 0;
    for (let c = node.parentNode.firstChild; c; c = c.nextSibling) {
      if (c.nodeType === 1) {
        if (mine(c)) continue;
        index += 2;
        if (c === node) return index;
      } else if (isText(c) && c === node) {
        return index + 1;
      }
    }
    return index + 1;
  }

  // Characters before `node` in its run of adjacent text nodes.
  function textBefore(node) {
    let n = 0;
    for (let c = node.previousSibling; c && c.nodeType !== 1; c = c.previousSibling) if (isText(c)) n += c.data.length;
    return n;
  }

  function cfiPath(node, offset) {
    const steps = [];
    let tail = '';
    if (isText(node)) {
      tail = ':' + (textBefore(node) + offset);
    } else if (node.nodeType === 1) {
      // An offset into an element means "before its nth child".
      const child = node.childNodes[offset];
      if (child && child !== node) return cfiPath(child, 0);
      const last = node.lastChild;
      if (last && isText(last)) return cfiPath(last, last.data.length);
    }
    for (let n = node; n && n !== root(); n = n.parentNode) {
      if (n.nodeType !== 1 && !isText(n)) continue;
      const id = n.nodeType === 1 && n.id ? `[${n.id.replace(/[\[\]\^,();]/g, '^$&')}]` : '';
      steps.unshift('/' + cfiStep(n) + id);
    }
    return steps.join('') + tail;
  }

  const spinePart = () => `/6/${(config.chapter + 1) * 2}!`;

  function cfiFromRange(range) {
    if (range.collapsed) return `epubcfi(${spinePart()}${cfiPath(range.startContainer, range.startOffset)})`;
    const start = cfiPath(range.startContainer, range.startOffset);
    const end = cfiPath(range.endContainer, range.endOffset);
    // The shared parent is the steps both paths begin with.
    const a = start.match(/\/\d+(\[(?:\^.|[^\]])*\])?|:\d+/g) || [];
    const b = end.match(/\/\d+(\[(?:\^.|[^\]])*\])?|:\d+/g) || [];
    let i = 0;
    while (i < a.length && i < b.length && a[i] === b[i] && a[i][0] === '/') i++;
    return `epubcfi(${spinePart()}${a.slice(0, i).join('')},${a.slice(i).join('')},${b.slice(i).join('')})`;
  }

  // "/4/2[id]/1:12" as [{index, offset}].
  function cfiSteps(path) {
    const steps = [];
    const re = /\/(\d+)(?:\[(?:\^.|[^\]])*\])?|:(\d+)(?:\[(?:\^.|[^\]])*\])?/g;
    let m;
    while ((m = re.exec(path))) {
      if (m[1] !== undefined) steps.push({ index: +m[1], offset: null });
      else if (steps.length) steps[steps.length - 1].offset = +m[2];
    }
    return steps;
  }

  function cfiResolve(path) {
    let node = root();
    const steps = cfiSteps(path);
    for (let s = 0; s < steps.length; s++) {
      const { index, offset } = steps[s];
      const kids = Array.from(node.childNodes).filter((c) => !mine(c));
      if (index % 2 === 0) {
        const el = kids.filter((c) => c.nodeType === 1)[index / 2 - 1];
        if (!el) return clampTo(node);
        node = el;
        if (s === steps.length - 1) return { node, offset: 0 };
      } else {
        // The text after element number (index - 1) / 2.
        let seen = 0, i = 0;
        const after = (index - 1) / 2;
        while (i < kids.length && seen < after) { if (kids[i].nodeType === 1) seen++; i++; }
        let left = offset || 0, lastText = null;
        for (; i < kids.length && kids[i].nodeType !== 1; i++) {
          if (!isText(kids[i])) continue;
          lastText = kids[i];
          if (left <= kids[i].data.length) return { node: kids[i], offset: left };
          left -= kids[i].data.length;
        }
        if (lastText) return { node: lastText, offset: lastText.data.length };
        // No text there (the book changed, or never had any): the place between the elements.
        return { node, offset: Math.min(i, node.childNodes.length) };
      }
    }
    return { node, offset: 0 };
  }

  const clampTo = (node) => ({ node, offset: 0 });

  // A CFI string as a Range in this document, or null if it's for another chapter.
  function rangeFromCFI(cfi) {
    const m = /^epubcfi\((.*)\)$/.exec((cfi || '').trim());
    if (!m) return null;
    // Commas split a range, but not inside [brackets].
    const parts = [];
    let depth = 0, current = '';
    for (let i = 0; i < m[1].length; i++) {
      const ch = m[1][i];
      if (ch === '^') { current += ch + (m[1][i + 1] || ''); i++; continue; }
      if (ch === '[') depth++;
      if (ch === ']') depth--;
      if (ch === ',' && depth === 0) { parts.push(current); current = ''; } else current += ch;
    }
    parts.push(current);
    const bang = parts[0].lastIndexOf('!');
    const spine = bang >= 0 ? parts[0].slice(0, bang) : '';
    const local = bang >= 0 ? parts[0].slice(bang + 1) : parts[0];
    const spineSteps = cfiSteps(spine);
    if (spineSteps.length >= 2 && spineSteps[1].index / 2 - 1 !== config.chapter) return null;
    try {
      const range = document.createRange();
      if (parts.length === 3) {
        const a = cfiResolve(local + parts[1]), b = cfiResolve(local + parts[2]);
        range.setStart(a.node, a.offset);
        range.setEnd(b.node, b.offset);
      } else {
        const a = cfiResolve(local);
        range.setStart(a.node, a.offset);
        range.collapse(true);
      }
      return range;
    } catch (e) {
      return null;
    }
  }

  // ---- Where things are ---------------------------------------------------------------------------------------

  const paged = () => settings.mode === 'pages';
  const pageWidth = () => window.innerWidth;
  const currentPage = () => Math.max(0, Math.min(pages - 1, Math.round(scroller().scrollLeft / pageWidth())));

  // A range's first box, in page coordinates.
  function boxOf(range) {
    let rects = range.getClientRects();
    if (!rects.length && range.collapsed) {
      // A caret has no box in some places; widen it by a character, or fall back to its element.
      const probe = range.cloneRange();
      const node = range.startContainer;
      try {
        if (isText(node) && range.startOffset < node.data.length) probe.setEnd(node, range.startOffset + 1);
        else if (isText(node) && range.startOffset > 0) probe.setStart(node, range.startOffset - 1);
        else probe.selectNode(node.nodeType === 1 ? node : node.parentNode);
        rects = probe.getClientRects();
      } catch (e) {}
      if (!rects.length) {
        const el = node.nodeType === 1 ? node : node.parentElement;
        if (el) rects = [el.getBoundingClientRect()];
      }
    }
    const r = rects[0];
    if (!r) return null;
    return { x: r.left + scroller().scrollLeft, y: r.top + scroller().scrollTop, w: r.width, h: r.height };
  }

  function show(box) {
    if (!box) return;
    if (paged()) toPage(Math.floor((box.x + 1) / pageWidth()));
    // Exactly at the top, so the place read back is the place asked for.
    else scroller().scrollTo({ top: Math.max(0, box.y - settings.top - 6), behavior: 'instant' });
  }

  function toPage(page) {
    const p = Math.max(0, Math.min(pages - 1, page));
    scroller().scrollTo({ left: p * pageWidth(), behavior: 'instant' });
  }

  // The first words on screen: the reader's place.
  function topRange() {
    const g = geometry();
    const x0 = paged() ? g.gap / 2 + 4 : Math.max(g.m, (window.innerWidth - Math.min(window.innerWidth, settings.size * 38)) / 2 + g.m) + 4;
    const y0 = settings.top + 4, y1 = window.innerHeight - settings.bottom - 4;
    for (let y = y0; y < y1; y += 14) {
      for (const x of [x0, x0 + 30, x0 + 90]) {
        const range = document.caretRangeFromPoint(x, y);
        if (!range || !document.body || !document.body.contains(range.startContainer)) continue;
        if (!isText(range.startContainer)) continue;
        const el = range.startContainer.parentElement;
        if (el && el.closest('[data-read]')) continue;
        // Past the white space a line begins with.
        const text = range.startContainer.data;
        let o = range.startOffset;
        while (o < text.length && /\s/.test(text[o])) o++;
        if (o >= text.length) continue;
        range.setStart(range.startContainer, o);
        range.collapse(true);
        return range;
      }
    }
    return null;
  }

  function wordsFrom(range, count) {
    if (!range) return '';
    const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    walker.currentNode = range.startContainer;
    let text = range.startContainer.data.slice(range.startOffset);
    while (text.length < count && walker.nextNode()) text += ' ' + walker.currentNode.data;
    return text.replace(/\s+/g, ' ').trim().slice(0, count);
  }

  function fraction() {
    if (paged()) return pages > 1 ? currentPage() / pages : 0;
    const max = scroller().scrollHeight - window.innerHeight;
    return max > 0 ? Math.min(1, scroller().scrollTop / scroller().scrollHeight) : 0;
  }

  function atEnd() {
    if (paged()) return currentPage() >= pages - 1;
    return scroller().scrollTop + window.innerHeight >= scroller().scrollHeight - 4;
  }

  let lastReport = '';
  // The reader's place: the words they're reading. Only moving changes it (a page turn, a swipe or scroll, a jump).
  // Laying the chapter out again (other type, another window size, a font or picture arriving) goes back to it and
  // never reads it back from the screen, so no number of restyles can walk it anywhere.
  let place = { anchor: null, fraction: 0 };
  // Where the last placement left the scroll, so the scroll events it causes aren't taken for the reader moving.
  let rest = null;
  let relaying = false;
  function pin() { rest = paged() ? { page: currentPage() } : { top: scroller().scrollTop }; }
  function moved() {
    if (!rest) return true;
    return paged() ? currentPage() !== rest.page : Math.abs(scroller().scrollTop - rest.top) > 2;
  }
  // Takes the place from the screen: only after the reader moved.
  function take() {
    const range = topRange();
    place = { anchor: range ? cfiFromRange(range) : null, fraction: fraction() };
    pin();
  }
  function report(force) {
    if (!ready || relaying) return;
    if (!place.anchor && !rest) take();
    const range = topRange();
    const page = currentPage();
    const visible = [];
    for (const mark of marks.values()) {
      const box = boxOf(mark.range);
      if (!box) continue;
      if (paged() ? Math.floor((box.x + 1) / pageWidth()) === page
        : box.y >= scroller().scrollTop && box.y < scroller().scrollTop + window.innerHeight) visible.push(mark.id);
    }
    const body = {
      page, pages, fraction: fraction(), end: atEnd(), start: paged() ? page === 0 : scroller().scrollTop <= 2,
      // How much of the chapter one screen is, so Swift can say how many pages are left.
      span: paged() ? 1 / pages : Math.min(1, window.innerHeight / Math.max(1, scroller().scrollHeight)),
      anchor: place.anchor || `epubcfi(${spinePart()}/4)`,
      text: wordsFrom(range, 120), bookmarks: visible,
    };
    const key = JSON.stringify(body);
    if (!force && key === lastReport) return;
    lastReport = key;
    post('place', body);
  }

  // ---- Layout -------------------------------------------------------------------------------------------------

  function layout() {
    if (!document.body) return;
    if (rail) rail.remove();
    rail = null;
    if (!paged()) { pages = 1; return; }
    const W = pageWidth();
    pages = Math.max(1, Math.ceil((document.body.scrollWidth - 2) / W));
    rail = make('div');
    rail.setAttribute('data-read-rail', '');
    rail.style.width = pages * W + 'px';
    for (let i = 0; i < pages; i++) {
      const stop = document.createElementNS(XHTML, 'i');
      stop.style.width = W + 'px';
      rail.appendChild(stop);
    }
    root().appendChild(rail);
  }

  function go(target) {
    if (!target) return;
    if (target.anchor) {
      const range = rangeFromCFI(target.anchor);
      if (range) { show(boxOf(range)); return; }
    }
    if (target.fragment) {
      const el = document.getElementById(target.fragment) || document.getElementsByName(target.fragment)[0];
      if (el) { const r = document.createRange(); r.selectNode(el); show(boxOf(r)); return; }
    }
    if (target.search) { found(target.search.pattern, target.search.ordinal); return; }
    if (target.end) {
      if (paged()) toPage(pages - 1);
      else scroller().scrollTo({ top: scroller().scrollHeight, behavior: 'instant' });
      return;
    }
    if (typeof target.fraction === 'number') {
      if (paged()) toPage(Math.min(pages - 1, Math.floor(target.fraction * pages + 0.0001)));
      else scroller().scrollTo({ top: target.fraction * scroller().scrollHeight, behavior: 'instant' });
    }
  }

  // ---- Highlights and bookmarks -------------------------------------------------------------------------------

  const highlights = new Map(); // id → { range, tint }
  const marks = new Map(); // bookmark id → { id, range }
  const supported = typeof Highlight !== 'undefined' && window.CSS && CSS.highlights;

  function paint() {
    if (!supported) return;
    const groups = {};
    for (const h of highlights.values()) (groups[h.tint] = groups[h.tint] || []).push(h.range);
    for (const tint of ['yellow', 'green', 'blue', 'pink', 'purple']) {
      if (groups[tint]) CSS.highlights.set('read-' + tint, new Highlight(...groups[tint]));
      else CSS.highlights.delete('read-' + tint);
    }
  }

  function setHighlights(list) {
    highlights.clear();
    for (const h of list || []) {
      const range = rangeFromCFI(h.anchor);
      if (range && !range.collapsed) highlights.set(h.id, { range, tint: h.tint });
    }
    paint();
  }

  function setBookmarks(list) {
    marks.clear();
    for (const b of list || []) {
      const range = rangeFromCFI(b.anchor);
      if (range) marks.set(b.id, { id: b.id, range });
    }
  }

  function highlightAt(x, y) {
    for (const [id, h] of highlights) {
      for (const r of h.range.getClientRects()) {
        // A little above and below counts: the space between lines belongs to the nearest one.
        if (x >= r.left - 3 && x <= r.right + 3 && y >= r.top - 5 && y <= r.bottom + 5) {
          const b = h.range.getBoundingClientRect();
          return { id, rect: { x: b.left, y: b.top, w: b.width, h: b.height } };
        }
      }
    }
    return null;
  }

  function chapterFraction(range) {
    const box = boxOf(range);
    if (!box) return fraction();
    if (paged()) return Math.min(1, Math.max(0, box.x / (pages * pageWidth())));
    return Math.min(1, Math.max(0, box.y / Math.max(1, scroller().scrollHeight)));
  }

  function selectionInfo() {
    const sel = window.getSelection();
    if (!sel || sel.rangeCount === 0 || sel.isCollapsed) return null;
    const range = sel.getRangeAt(0);
    const text = sel.toString().replace(/\s+/g, ' ').trim();
    if (!text) return null;
    const b = range.getBoundingClientRect();
    return { text, anchor: cfiFromRange(range), fraction: chapterFraction(range), rect: { x: b.left, y: b.top, w: b.width, h: b.height } };
  }

  let selectionTimer = 0;
  document.addEventListener('selectionchange', () => {
    clearTimeout(selectionTimer);
    selectionTimer = setTimeout(() => post('selection', { selection: selectionInfo() }), 180);
  });

  // ---- Search -------------------------------------------------------------------------------------------------
  // The chapter as Swift's index read it: text in order, a space wherever a tag that isn't inline starts or ends.

  const INLINE = new Set(['a', 'abbr', 'b', 'bdi', 'bdo', 'big', 'cite', 'code', 'dfn', 'em', 'font', 'i', 'ins', 'del', 'kbd',
    'mark', 'q', 's', 'samp', 'small', 'span', 'strike', 'strong', 'sub', 'sup', 'tt', 'u', 'var', 'wbr']);

  function chapterText() {
    let text = '';
    const spans = []; // { node, at } for every text node, by where it starts in `text`
    const walk = (el) => {
      for (let c = el.firstChild; c; c = c.nextSibling) {
        if (isText(c)) {
          spans.push({ node: c, at: text.length });
          text += c.data;
        } else if (c.nodeType === 1 && !mine(c)) {
          const tag = c.localName.toLowerCase();
          if (tag === 'script' || tag === 'style') { text += ' '; continue; }
          const block = !INLINE.has(tag);
          if (block) text += ' ';
          walk(c);
          if (block) text += ' ';
        }
      }
    };
    if (document.body) walk(document.body);
    return { text, spans };
  }

  function locate(spans, index) {
    let lo = 0, hi = spans.length - 1;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (spans[mid].at <= index) lo = mid; else hi = mid - 1;
    }
    const s = spans[lo];
    return s ? { node: s.node, offset: Math.max(0, Math.min(s.node.data.length, index - s.at)) } : null;
  }

  function found(pattern, ordinal) {
    if (supported) CSS.highlights.delete('read-found');
    if (!pattern) return false;
    const { text, spans } = chapterText();
    let re;
    try { re = new RegExp(pattern, 'giu'); } catch (e) { return false; }
    const all = [];
    let m;
    while ((m = re.exec(text))) {
      if (!m[0].length) { re.lastIndex++; continue; }
      const a = locate(spans, m.index), b = locate(spans, m.index + m[0].length);
      if (!a || !b) continue;
      const range = document.createRange();
      try { range.setStart(a.node, a.offset); range.setEnd(b.node, b.offset); } catch (e) { continue; }
      all.push(range);
    }
    if (!all.length) return false;
    const pick = all[Math.max(0, Math.min(all.length - 1, ordinal || 0))];
    if (supported) CSS.highlights.set('read-found', new Highlight(pick));
    show(boxOf(pick));
    return true;
  }

  // ---- Touches, clicks and keys -------------------------------------------------------------------------------

  function turn(direction) {
    if (paged()) {
      const next = currentPage() + direction;
      if (next < 0 || next >= pages) { post('edge', { direction }); return; }
      // A page turns at once, as a printed one appears when you turn it.
      toPage(next);
    } else {
      const s = scroller();
      const step = (window.innerHeight - settings.top - settings.bottom) * 0.9;
      if (direction > 0 && atEnd()) { post('edge', { direction }); return; }
      if (direction < 0 && s.scrollTop <= 2) { post('edge', { direction }); return; }
      s.scrollBy({ top: direction * step, behavior: 'instant' });
    }
    // Said at once, not when the scroll has settled: the page has already moved.
    clearTimeout(scrollTimer);
    take();
    report(false);
  }

  document.addEventListener('click', (e) => {
    if (e.target.closest && e.target.closest('[data-read-turn]')) {
      e.preventDefault();
      post('edge', { direction: +e.target.closest('[data-read-turn]').getAttribute('data-read-turn') });
      return;
    }
    const link = e.target.closest && e.target.closest('a[href], a[*|href]');
    if (link) {
      e.preventDefault();
      e.stopPropagation();
      const href = link.getAttribute('href') || link.getAttributeNS('http://www.w3.org/1999/xlink', 'href');
      if (!href) return;
      let url;
      try { url = new URL(href, document.baseURI); } catch (err) { return; }
      // A link within this page goes there without Swift loading anything.
      if (url.href.split('#')[0] === document.baseURI.split('#')[0] && url.hash) {
        const id = decodeURIComponent(url.hash.slice(1));
        post('link', { url: url.href, here: true, from: (topRange() && cfiFromRange(topRange())) || null });
        go({ fragment: id });
        return;
      }
      post('link', { url: url.href, here: false });
      return;
    }
    const sel = window.getSelection();
    if (sel && !sel.isCollapsed) return;
    const hit = highlightAt(e.clientX, e.clientY);
    if (hit) { post('highlight', hit); return; }
    post('tap', { x: e.clientX / window.innerWidth, y: e.clientY / window.innerHeight });
  }, true);

  // Past the first or last page, a swipe asks for the next chapter.
  let touch = null;
  document.addEventListener('touchstart', (e) => {
    if (e.touches.length !== 1) { touch = null; return; }
    touch = { x: e.touches[0].clientX, y: e.touches[0].clientY, page: currentPage(), top: scroller().scrollTop, end: atEnd() };
  }, { passive: true });
  document.addEventListener('touchend', (e) => {
    if (!touch || !e.changedTouches.length) return;
    const dx = e.changedTouches[0].clientX - touch.x, dy = e.changedTouches[0].clientY - touch.y;
    const sel = window.getSelection();
    if (sel && !sel.isCollapsed) { touch = null; return; }
    if (paged() && Math.abs(dx) > 56 && Math.abs(dx) > Math.abs(dy) * 1.4) {
      if (dx > 0 && touch.page === 0) post('edge', { direction: -1 });
      else if (dx < 0 && touch.page >= pages - 1) post('edge', { direction: 1 });
    }
    touch = null;
  }, { passive: true });

  // A mouse wheel turns pages; a trackpad's sideways scroll is the page's own, and at either end asks for the next chapter.
  let wheelAt = 0, push = 0;
  document.addEventListener('wheel', (e) => {
    if (!paged()) return;
    const now = Date.now();
    if (Math.abs(e.deltaY) > Math.abs(e.deltaX)) {
      e.preventDefault();
      if (now - wheelAt < 260 || Math.abs(e.deltaY) < 4) return;
      wheelAt = now;
      turn(e.deltaY > 0 ? 1 : -1);
      return;
    }
    const page = currentPage();
    const outward = (e.deltaX > 0 && page >= pages - 1) || (e.deltaX < 0 && page === 0);
    if (!outward) { push = 0; return; }
    push += e.deltaX;
    if (Math.abs(push) > 120 && now - wheelAt > 900) {
      wheelAt = now;
      post('edge', { direction: push > 0 ? 1 : -1 });
      push = 0;
    }
  }, { passive: false });

  document.addEventListener('keydown', (e) => {
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    const keys = { ArrowRight: 1, ArrowLeft: -1, PageDown: 1, PageUp: -1, ' ': e.shiftKey ? -1 : 1 };
    if (paged() ? keys[e.key] : (e.key === 'ArrowRight' || e.key === 'ArrowLeft') && keys[e.key]) {
      e.preventDefault();
      turn(keys[e.key] * (config.rtl && e.key.startsWith('Arrow') ? -1 : 1));
    } else if (e.key === 'Escape') {
      post('key', { key: 'Escape' });
    }
  });

  // A swipe or a scroll has come to rest: the end of the scroll says so, and where that isn't told, a pause does.
  let scrollTimer = 0;
  function rested() { clearTimeout(scrollTimer); if (relaying) return; if (moved()) take(); report(false); }
  const scrollEnds = 'onscrollend' in window;
  document.addEventListener('scroll', () => {
    clearTimeout(scrollTimer);
    scrollTimer = setTimeout(rested, scrollEnds ? 400 : 140);
  }, { passive: true, capture: true });
  if (scrollEnds) document.addEventListener('scrollend', rested, { passive: true, capture: true });

  let size = [window.innerWidth, window.innerHeight];
  window.addEventListener('resize', () => {
    if (!ready || (size[0] === window.innerWidth && size[1] === window.innerHeight)) return;
    size = [window.innerWidth, window.innerHeight];
    // The scroll the resize itself causes mustn't be taken for the reader moving.
    clearTimeout(scrollTimer);
    relayout();
  });

  // Lays the chapter out again (the window changed size, the type did, a font or picture arrived) and goes back to
  // the reader's place. The place stays as it was: only moving changes it.
  function relayout() {
    if (!ready) return;
    if (config.trace) post('error', { message: `relayout ${window.innerWidth}x${window.innerHeight} page ${currentPage()} of ${pages} at ${place.anchor} fonts ${document.fonts && document.fonts.status}` });
    clearTimeout(scrollTimer);
    relaying = true;
    style.textContent = css();
    layout();
    go(place.anchor ? { anchor: place.anchor } : { fraction: place.fraction });
    pin();
    relaying = false;
    report(true);
  }

  // A font or picture that arrives late changes the layout as surely as a restyle does.
  let lateTimer = 0;
  function late(why) {
    if (!ready) return;
    if (config.trace) post('error', { message: `late ${why} fonts ${document.fonts && document.fonts.status}` });
    clearTimeout(lateTimer); lateTimer = setTimeout(relayout, 60);
  }
  if (document.fonts && document.fonts.addEventListener) document.fonts.addEventListener('loadingdone', (e) => late('fonts ' + e.fontfaces.map((f) => f.family).join(',')));
  document.addEventListener('load', (e) => { if (e.target && e.target.tagName && /^(img|image)$/i.test(e.target.tagName)) late('picture'); }, true);

  // Goes where Swift asked. A place given as words is the place; any other jump is a move, read from the screen.
  function jump(target) {
    go(target);
    const range = target && target.anchor && rangeFromCFI(target.anchor);
    if (range) { place = { anchor: target.anchor, fraction: fraction() }; pin(); } else take();
  }

  // ---- Starting -----------------------------------------------------------------------------------------------

  function turns() {
    for (const [direction, label] of [[-1, config.previous], [1, config.next]]) {
      if (!label) continue;
      const el = make('div');
      el.setAttribute('data-read-turn', direction);
      el.textContent = label;
      if (direction < 0) document.body.insertBefore(el, document.body.firstChild);
      else document.body.appendChild(el);
    }
  }

  async function start() {
    if (document.getElementsByTagName('parsererror').length && !config.lenient) { post('malformed'); return; }
    if (!document.body) { post('ready', { pages: 1 }); return; }
    // Pictures change how many pages there are; wait for them (not forever) before counting.
    const pictures = Array.from(document.images || []).filter((i) => !i.complete);
    await Promise.race([
      Promise.all(pictures.map((i) => new Promise((done) => { i.addEventListener('load', done); i.addEventListener('error', done); }))),
      new Promise((done) => setTimeout(done, 1500)),
    ]);
    if (document.fonts && document.fonts.ready) await Promise.race([document.fonts.ready, new Promise((done) => setTimeout(done, 800))]);
    // Hyphenation needs to know the language; plenty of books don't say.
    if (!root().getAttribute('lang') && !root().getAttribute('xml:lang')) root().setAttribute('lang', config.language || 'en');
    style.textContent = css();
    size = [window.innerWidth, window.innerHeight];
    if (!paged()) turns();
    layout();
    setHighlights(config.highlights);
    setBookmarks(config.bookmarks);
    if (config.trace) {
      const p = document.querySelector('p');
      const cs = p && getComputedStyle(p);
      post('error', { message: `type lang=${root().getAttribute('lang')}/${root().getAttribute('xml:lang')}/${p && p.closest('[lang]') && p.closest('[lang]').getAttribute('lang')} hyphens=${cs && cs.webkitHyphens}/${cs && cs.hyphens} align=${cs && cs.textAlign} wrap=${cs && cs.textWrap} locale=${cs && cs.webkitLocale}` });
    }
    if (config.trace) post('error', { message: `start ${window.innerWidth}x${window.innerHeight} target ${JSON.stringify(config.target)} pages ${pages}` });
    root().classList.remove('read-loading');
    ready = true;
    // Back where the reader was, or wherever Swift sent them.
    jump(config.target);
    report(true);
    // Not an animation frame: those don't come while the web view is covered.
    setTimeout(() => post('ready', { pages }), 0);
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start);
  else start();

  window.reader = {
    turn,
    go: (target) => { jump(target); report(true); },
    restyle: (next) => {
      // Swift's dictionaries come in any order, so compare with the keys sorted.
      const same = (v) => JSON.stringify(v, (k, x) => (x && typeof x === 'object' && !Array.isArray(x) ? Object.fromEntries(Object.entries(x).sort()) : x));
      if (same(next) === same(settings)) return;
      settings = next;
      relayout();
    },
    setHighlights: (list) => { setHighlights(list); },
    setBookmarks: (list) => { setBookmarks(list); report(true); },
    highlightSelection: (id, tint) => {
      const info = selectionInfo();
      if (!info) return null;
      highlights.set(id, { range: window.getSelection().getRangeAt(0).cloneRange(), tint });
      window.getSelection().removeAllRanges();
      paint();
      return info;
    },
    clearSelection: () => window.getSelection().removeAllRanges(),
    clearFound: () => { if (supported) CSS.highlights.delete('read-found'); },
    place: () => { const r = topRange(); return { anchor: r ? cfiFromRange(r) : `epubcfi(${spinePart()}/4)`, text: wordsFrom(r, 120), fraction: fraction() }; },
    fractionOf: (anchor) => { const r = rangeFromCFI(anchor); return r ? chapterFraction(r) : null; },
  };
})();
