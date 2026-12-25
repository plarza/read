//! KOReader's places: crengine XPointers, normalized (DOM version 20200824 and later), as
//! `/body/DocFragment[7]/body/div/p[3]/text()[2].15`. `DocFragment[k]` is chapter k of the reading order, the inner
//! `body` is the chapter's own, each step is the n-th child element of that name (left out when it's the only one),
//! `text()[j]` the j-th run of text (left out when there's one), and the offset counts characters, each run of white
//! space as one. crengine's boxing elements never appear in normalized XPointers.
//!
//! crengine's runs of text aren't Read's: a comment or processing instruction starts a new one, and a run of
//! nothing but white space is dropped unless it follows something inline. Checked against crengine itself on every
//! seventh word of a 54-book library (`readsync check`).

use crate::cfi::Position;
use crate::tree::{Id, Tree};

/// One of crengine's runs of text: a piece of one of Read's text nodes, `start..end` in UTF-16 units.
#[derive(Clone, Copy, PartialEq, Debug)]
struct Run {
    node: Id,
    start: usize,
    end: usize,
}

fn space(c: char) -> bool {
    matches!(c, ' ' | '\t' | '\n' | '\r')
}

const INLINE: &[&str] = &[
    "a", "abbr", "b", "bdi", "bdo", "big", "br", "cite", "code", "dfn", "em", "font", "i", "img", "ins", "del", "kbd",
    "mark", "q", "s", "samp", "small", "span", "strike", "strong", "sub", "sup", "tt", "u", "var", "wbr", "image",
    "svg", "ruby", "label", "time", "math",
];

/// `start..end` (UTF-16 units) of `text`.
fn slice(text: &str, start: usize, end: usize) -> &str {
    let (mut a, mut b, mut units) = (None, None, 0);
    for (i, c) in text.char_indices() {
        if a.is_none() && units >= start {
            a = Some(i);
        }
        if units >= end {
            b = Some(i);
            break;
        }
        units += c.len_utf16();
    }
    let a = a.unwrap_or(text.len());
    let b = b.unwrap_or(text.len());
    &text[a.min(b)..b]
}

/// crengine's runs of text directly in `parent`, in order.
fn runs(tree: &Tree, parent: Id) -> Vec<Run> {
    let mut out = Vec::new();
    let kids = &tree.node(parent).children;
    for (k, &c) in kids.iter().enumerate() {
        let n = tree.node(c);
        if n.is_element() {
            continue;
        }
        let len = crate::cfi::utf16_len(&n.text);
        let mut edges = vec![0];
        edges.extend(n.breaks.iter().map(|&(at, _)| at));
        edges.push(len);
        for (p, w) in edges.windows(2).enumerate() {
            if w[0] >= w[1] {
                continue;
            }
            let blank = slice(&n.text, w[0], w[1]).chars().all(space);
            // A blank run is kept after something inline, or after words in the same node.
            let after_inline = if p == 0 { k > 0 && INLINE.contains(&tree.node(kids[k - 1]).name.as_str()) } else { true };
            if !blank || after_inline {
                out.push(Run { node: c, start: w[0], end: w[1] });
            }
        }
    }
    out
}

fn preformatted(tree: &Tree, id: Id) -> bool {
    let mut node = Some(id);
    while let Some(n) = node {
        if matches!(tree.node(n).name.as_str(), "pre" | "textarea") {
            return true;
        }
        node = tree.node(n).parent;
    }
    false
}

/// crengine's offset into a run for `units` UTF-16 units into its node.
fn chars_for(tree: &Tree, run: Run, units: usize) -> usize {
    let text = slice(&tree.node(run.node).text, run.start, run.end);
    let pre = preformatted(tree, run.node);
    let target = units.saturating_sub(run.start);
    let (mut seen, mut chars, mut last_space) = (0, 0, false);
    for c in text.chars() {
        if seen >= target {
            break;
        }
        seen += c.len_utf16();
        if !pre && space(c) {
            if !last_space {
                chars += 1;
            }
            last_space = true;
        } else {
            chars += 1;
            last_space = false;
        }
    }
    chars
}

/// The UTF-16 units into the run's node for crengine's offset `chars` into the run.
fn units_for(tree: &Tree, run: Run, chars: usize) -> usize {
    let text = slice(&tree.node(run.node).text, run.start, run.end);
    let pre = preformatted(tree, run.node);
    let (mut units, mut count, mut last_space) = (0, 0, false);
    for c in text.chars() {
        if pre || !space(c) || !last_space {
            if count == chars {
                return run.start + units;
            }
            count += 1;
        }
        last_space = !pre && space(c);
        units += c.len_utf16();
    }
    run.start + units
}

fn body(tree: &Tree) -> Id {
    tree.first(Tree::ROOT, "body").unwrap_or(Tree::ROOT)
}

/// The chapter an XPointer is in, counting from 0.
pub fn chapter(xp: &str) -> Option<usize> {
    let rest = xp.strip_prefix("/body/DocFragment")?;
    if let Some(r) = rest.strip_prefix('[') {
        let n: usize = r[..r.find(']')?].parse().ok()?;
        return n.checked_sub(1);
    }
    Some(0)
}

/// The position an XPointer names in its chapter's tree.
pub fn resolve(tree: &Tree, xp: &str) -> Option<Position> {
    let rest = xp.strip_prefix("/body/DocFragment")?;
    let rest = match rest.strip_prefix('[') {
        Some(r) => &r[r.find(']')? + 1..],
        None => rest,
    };
    let (path, offset) = match rest.rfind('.') {
        Some(i) if i + 1 < rest.len() && rest[i + 1..].chars().all(|c| c.is_ascii_digit()) => {
            (&rest[..i], rest[i + 1..].parse::<usize>().ok())
        }
        _ => (rest, None),
    };
    let mut steps = path.split('/').filter(|s| !s.is_empty());
    match steps.next() {
        Some(s) if s.starts_with("body") => {}
        None => return Some(Position::Before(body(tree))),
        _ => return None,
    }
    let mut node = body(tree);
    for s in steps {
        let (name, index) = match s.find('[') {
            Some(i) => (&s[..i], s[i + 1..s.len() - 1].parse::<usize>().ok()?),
            None => (s, 1),
        };
        if matches!(name, "autoBoxing" | "floatBox" | "inlineBox" | "rubyBox" | "mathBox" | "tabularBox") {
            continue;
        }
        if name == "text()" {
            let run = *runs(tree, node).get(index.checked_sub(1)?)?;
            return Some(Position::Text(run.node, units_for(tree, run, offset.unwrap_or(0))));
        }
        let lower = name.to_lowercase();
        node = tree.elements(node).filter(|&c| tree.node(c).name == lower).nth(index.checked_sub(1)?)?;
    }
    Some(Position::Before(node))
}

/// An XPointer for a position in chapter `chapter`.
pub fn write(tree: &Tree, chapter: usize, position: Position) -> String {
    let prefix = format!("/body/DocFragment[{}]", chapter + 1);
    // crengine names places in text: an element's place is the start of its first words, an end the end of its
    // last ones, and a place in a dropped run of white space the start of what follows.
    let found = match position {
        Position::Text(t, units) => {
            let parent = tree.node(t).parent.unwrap_or(Tree::ROOT);
            let all = runs(tree, parent);
            let here = all
                .iter()
                .copied()
                .find(|r| r.node == t && r.start <= units && units < r.end)
                .or_else(|| all.iter().copied().find(|r| r.node == t && r.end == units));
            match here {
                Some(run) => Some((run, chars_for(tree, run, units))),
                None => following(tree, t).map(|r| (r, 0)),
            }
        }
        Position::Before(e) => first_run(tree, e).or_else(|| following(tree, e)).map(|r| (r, 0)),
        Position::End(e) => last_run(tree, e).map(|r| (r, chars_for(tree, r, r.end))),
    };
    let Some((run, chars)) = found else {
        let e = match position {
            Position::Text(t, _) => tree.node(t).parent.unwrap_or(Tree::ROOT),
            Position::Before(e) | Position::End(e) => e,
        };
        return format!("{prefix}{}.0", element_path(tree, e));
    };
    let parent = tree.node(run.node).parent.unwrap_or(Tree::ROOT);
    let all = runs(tree, parent);
    let j = all.iter().position(|&r| r == run).unwrap_or(0) + 1;
    let step = if all.len() > 1 { format!("text()[{j}]") } else { "text()".to_string() };
    format!("{prefix}{}/{step}.{chars}", element_path(tree, parent))
}

/// `/body/div/p[3]`: from the chapter's body down to `e`.
fn element_path(tree: &Tree, e: Id) -> String {
    let body = body(tree);
    let mut parts = Vec::new();
    let mut node = e;
    while node != body {
        let Some(parent) = tree.node(node).parent else { break };
        let name = &tree.node(node).name;
        let same: Vec<Id> = tree.elements(parent).filter(|&c| &tree.node(c).name == name).collect();
        if same.len() > 1 {
            let i = same.iter().position(|&c| c == node).unwrap_or(0) + 1;
            parts.push(format!("{name}[{i}]"));
        } else {
            parts.push(name.clone());
        }
        node = parent;
    }
    parts.push("body".into());
    parts.reverse();
    format!("/{}", parts.join("/"))
}

fn first_run(tree: &Tree, e: Id) -> Option<Run> {
    let all = runs(tree, e);
    for &c in &tree.node(e).children {
        if tree.node(c).is_element() {
            if let Some(r) = first_run(tree, c) {
                return Some(r);
            }
        } else if let Some(r) = all.iter().find(|r| r.node == c) {
            return Some(*r);
        }
    }
    None
}

fn last_run(tree: &Tree, e: Id) -> Option<Run> {
    let all = runs(tree, e);
    for &c in tree.node(e).children.iter().rev() {
        if tree.node(c).is_element() {
            if let Some(r) = last_run(tree, c) {
                return Some(r);
            }
        } else if let Some(r) = all.iter().rev().find(|r| r.node == c) {
            return Some(*r);
        }
    }
    None
}

/// The first run of text after node `n` in document order.
fn following(tree: &Tree, n: Id) -> Option<Run> {
    let mut node = n;
    loop {
        let parent = tree.node(node).parent?;
        let all = runs(tree, parent);
        let kids = &tree.node(parent).children;
        let at = kids.iter().position(|&c| c == node)?;
        for &c in &kids[at + 1..] {
            if tree.node(c).is_element() {
                if let Some(r) = first_run(tree, c) {
                    return Some(r);
                }
            } else if let Some(r) = all.iter().find(|r| r.node == c) {
                return Some(*r);
            }
        }
        node = parent;
    }
}

/// The text at a position, for checking a converted place lands on the same words.
pub fn text_at(tree: &Tree, position: Position, len: usize) -> String {
    match position {
        Position::Text(t, units) => {
            let s = &tree.node(t).text;
            slice(s, units, crate::cfi::utf16_len(s)).chars().take(len).collect()
        }
        Position::Before(e) => first_run(tree, e)
            .map(|r| slice(&tree.node(r.node).text, r.start, r.end).chars().take(len).collect())
            .unwrap_or_default(),
        Position::End(_) => String::new(),
    }
}
