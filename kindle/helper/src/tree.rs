//! A chapter's markup as Read's reader sees it (`Shared/Reader/Native/Markup.swift`): elements, and the text
//! between them as one node however many pieces (comments, CDATA) it was written in. EPUB CFIs count this tree.

pub type Id = usize;

pub struct Node {
    /// Lower case, without a namespace prefix. Empty for text.
    pub name: String,
    pub id: Option<String>,
    /// A text node's characters, exactly as written.
    pub text: String,
    /// Where in `text` (UTF-16 units) a comment or processing instruction sat: crengine starts a new run of text
    /// there, and whether it was a comment.
    pub breaks: Vec<(usize, bool)>,
    pub parent: Option<Id>,
    pub children: Vec<Id>,
}

impl Node {
    pub fn is_element(&self) -> bool {
        !self.name.is_empty()
    }
}

pub struct Tree {
    pub nodes: Vec<Node>,
}

impl Tree {
    pub const ROOT: Id = 0;

    pub fn node(&self, id: Id) -> &Node {
        &self.nodes[id]
    }

    pub fn elements(&self, id: Id) -> impl Iterator<Item = Id> + '_ {
        self.nodes[id].children.iter().copied().filter(|&c| self.nodes[c].is_element())
    }

    /// The first element below `id` with the name, in document order.
    pub fn first(&self, id: Id, name: &str) -> Option<Id> {
        for c in self.elements(id) {
            if self.nodes[c].name == name {
                return Some(c);
            }
            if let Some(found) = self.first(c, name) {
                return Some(found);
            }
        }
        None
    }

    fn push(&mut self, parent: Option<Id>, name: String, id: Option<String>, text: String) -> Id {
        let me = self.nodes.len();
        self.nodes.push(Node { name, id, text, breaks: Vec::new(), parent, children: Vec::new() });
        if let Some(p) = parent {
            self.nodes[p].children.push(me);
        }
        me
    }

    /// Reads a chapter the way Read does: as XML when it's well-formed, as HTML when it isn't.
    pub fn parse(data: &[u8]) -> Option<Tree> {
        let text = decode(data);
        let resolved = entities_resolved(&text);
        if let Some(tree) = Self::xml(&resolved) {
            return Some(tree);
        }
        Self::html(&text)
    }

    fn xml(text: &str) -> Option<Tree> {
        let options = roxmltree::ParsingOptions { allow_dtd: true, nodes_limit: u32::MAX, ..Default::default() };
        let doc = roxmltree::Document::parse_with_options(text, options).ok()?;
        let mut tree = Tree { nodes: Vec::new() };
        fn walk(tree: &mut Tree, node: roxmltree::Node, parent: Option<Id>) {
            let me = tree.push(
                parent,
                node.tag_name().name().to_lowercase(),
                node.attributes().find(|a| a.name() == "id").map(|a| a.value().to_string()),
                String::new(),
            );
            let mut pending = String::new();
            let mut breaks = Vec::new();
            for child in node.children() {
                if child.is_element() {
                    flush(tree, me, &mut pending, &mut breaks);
                    walk(tree, child, Some(me));
                } else if child.is_text() {
                    pending.push_str(child.text().unwrap_or(""));
                } else if child.is_comment() || child.is_pi() {
                    breaks.push((crate::cfi::utf16_len(&pending), child.is_comment()));
                }
            }
            flush(tree, me, &mut pending, &mut breaks);
        }
        walk(&mut tree, doc.root_element(), None);
        Some(tree)
    }

    fn html(text: &str) -> Option<Tree> {
        use html5ever::tendril::TendrilSink;
        use markup5ever_rcdom::{NodeData, RcDom};
        let dom = html5ever::parse_document(RcDom::default(), Default::default()).one(text);
        let mut tree = Tree { nodes: Vec::new() };
        fn walk(tree: &mut Tree, handle: &markup5ever_rcdom::Handle, parent: Option<Id>) {
            let NodeData::Element { name, attrs, .. } = &handle.data else { return };
            let id = attrs.borrow().iter().find(|a| &*a.name.local == "id").map(|a| a.value.to_string());
            let me = tree.push(parent, name.local.to_lowercase(), id, String::new());
            let mut pending = String::new();
            let mut breaks = Vec::new();
            for child in handle.children.borrow().iter() {
                match &child.data {
                    NodeData::Element { .. } => {
                        flush(tree, me, &mut pending, &mut breaks);
                        walk(tree, child, Some(me));
                    }
                    NodeData::Text { contents } => pending.push_str(&contents.borrow()),
                    NodeData::Comment { .. } | NodeData::ProcessingInstruction { .. } => {
                        breaks.push((crate::cfi::utf16_len(&pending), matches!(child.data, NodeData::Comment { .. })))
                    }
                    _ => {}
                }
            }
            flush(tree, me, &mut pending, &mut breaks);
        }
        let root = dom.document.children.borrow().iter().find(|c| matches!(c.data, NodeData::Element { .. }))?.clone();
        walk(&mut tree, &root, None);
        Some(tree)
    }
}

/// Ends a run of text: Read's one node, however many pieces it came in.
fn flush(tree: &mut Tree, parent: Id, pending: &mut String, breaks: &mut Vec<(usize, bool)>) {
    if !pending.is_empty() {
        let len = crate::cfi::utf16_len(pending);
        let id = tree.push(Some(parent), String::new(), None, std::mem::take(pending));
        tree.nodes[id].breaks = breaks.drain(..).filter(|&(at, _)| at > 0 && at < len).collect();
    }
    breaks.clear();
}

/// A file's text: UTF-16 with a byte order mark, UTF-8, or Windows-1252 when it says so and isn't UTF-8.
pub fn decode(data: &[u8]) -> String {
    if data.starts_with(&[0xFF, 0xFE]) || data.starts_with(&[0xFE, 0xFF]) {
        let le = data[0] == 0xFF;
        let units: Vec<u16> = data[2..]
            .chunks_exact(2)
            .map(|c| if le { u16::from_le_bytes([c[0], c[1]]) } else { u16::from_be_bytes([c[0], c[1]]) })
            .collect();
        return String::from_utf16_lossy(&units);
    }
    let data = data.strip_prefix(&[0xEF, 0xBB, 0xBF]).unwrap_or(data);
    if let Ok(text) = std::str::from_utf8(data) {
        return text.to_string();
    }
    let head = String::from_utf8_lossy(&data[..data.len().min(200)]).to_lowercase();
    if head.contains("iso-8859-1") || head.contains("windows-1252") {
        return data.iter().map(|&b| cp1252(b)).collect();
    }
    String::from_utf8_lossy(data).into_owned()
}

fn cp1252(b: u8) -> char {
    const HIGH: [u16; 32] = [
        0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D,
        0x017D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A,
        0x0153, 0x9D, 0x017E, 0x0178,
    ];
    if (0x80..0xA0).contains(&b) { char::from_u32(HIGH[(b - 0x80) as usize] as u32).unwrap_or(' ') } else { b as char }
}

/// HTML's named characters, as Read knows them (`HTMLText.named`). Anything else reads as a space.
const NAMED: &[(&str, &str)] = &[
    ("nbsp", "\u{A0}"), ("mdash", "—"), ("ndash", "–"), ("hellip", "…"), ("lsquo", "‘"), ("rsquo", "’"),
    ("ldquo", "“"), ("rdquo", "”"), ("laquo", "«"), ("raquo", "»"), ("copy", "©"), ("reg", "®"), ("trade", "™"),
    ("deg", "°"), ("middot", "·"), ("bull", "•"), ("sect", "§"), ("para", "¶"), ("dagger", "†"), ("Dagger", "‡"),
    ("times", "×"), ("divide", "÷"), ("frac12", "½"), ("frac14", "¼"), ("frac34", "¾"), ("eacute", "é"),
    ("egrave", "è"), ("ecirc", "ê"), ("euml", "ë"), ("aacute", "á"), ("agrave", "à"), ("acirc", "â"),
    ("auml", "ä"), ("aring", "å"), ("atilde", "ã"), ("ccedil", "ç"), ("iacute", "í"), ("igrave", "ì"),
    ("icirc", "î"), ("iuml", "ï"), ("ntilde", "ñ"), ("oacute", "ó"), ("ograve", "ò"), ("ocirc", "ô"),
    ("ouml", "ö"), ("otilde", "õ"), ("oslash", "ø"), ("uacute", "ú"), ("ugrave", "ù"), ("ucirc", "û"),
    ("uuml", "ü"), ("szlig", "ß"), ("Eacute", "É"), ("Ouml", "Ö"), ("Uuml", "Ü"), ("Auml", "Ä"), ("aelig", "æ"),
    ("oelig", "œ"), ("euro", "€"), ("pound", "£"), ("yen", "¥"), ("cent", "¢"), ("shy", "\u{AD}"),
    ("ensp", "\u{2002}"), ("emsp", "\u{2003}"), ("thinsp", "\u{2009}"), ("zwnj", "\u{200C}"), ("zwj", "\u{200D}"),
    ("prime", "′"), ("Prime", "″"), ("minus", "−"),
];

/// `&nbsp;` and its kind as numeric references, so an XML parser takes the page (`XML.entitiesResolved`).
pub fn entities_resolved(text: &str) -> String {
    if !text.contains('&') {
        return text.to_string();
    }
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(at) = rest.find('&') {
        out.push_str(&rest[..at]);
        let after = &rest[at + 1..];
        let name_len = after
            .char_indices()
            .take_while(|&(i, c)| if i == 0 { c.is_ascii_alphabetic() } else { c.is_ascii_alphanumeric() })
            .count();
        if name_len > 0 && after[name_len..].starts_with(';') {
            let name = &after[..name_len];
            if ["amp", "lt", "gt", "quot", "apos"].contains(&name) {
                out.push('&');
                out.push_str(name);
                out.push(';');
            } else if let Some((_, value)) = NAMED.iter().find(|(n, _)| *n == name) {
                out.push_str(&format!("&#{};", value.chars().next().unwrap() as u32));
            } else {
                out.push(' ');
            }
            rest = &after[name_len + 1..];
        } else {
            out.push('&');
            rest = after;
        }
    }
    out.push_str(rest);
    out
}
