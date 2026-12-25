//! EPUB CFIs, counted exactly as Read counts them (`Shared/Reader/Native/CFI.swift`), so a place, highlight or
//! bookmark made on the Kindle lands on the same words in Read, and the other way round.

use crate::tree::{Id, Tree};

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Position {
    /// UTF-16 units into a text node.
    Text(Id, usize),
    /// Just before an element.
    Before(Id),
    /// Just after an element's last child.
    End(Id),
}

pub fn utf16_len(s: &str) -> usize {
    s.chars().map(char::len_utf16).sum()
}

pub fn point(tree: &Tree, chapter: usize, position: Position) -> String {
    format!("epubcfi({}{})", spine(chapter), path(tree, position))
}

pub fn range(tree: &Tree, chapter: usize, start: Position, end: Position) -> String {
    let a = steps(&path(tree, start));
    let b = steps(&path(tree, end));
    let mut i = 0;
    while i < a.len() && i < b.len() && a[i] == b[i] && a[i].starts_with('/') {
        i += 1;
    }
    format!("epubcfi({}{},{},{})", spine(chapter), a[..i].concat(), a[i..].concat(), b[i..].concat())
}

fn spine(chapter: usize) -> String {
    format!("/6/{}!", (chapter + 1) * 2)
}

/// A position as the steps from the chapter's root element.
pub fn path(tree: &Tree, position: Position) -> String {
    let (mut node, tail) = match position {
        Position::Text(n, offset) => (n, format!(":{offset}")),
        Position::Before(n) => (n, String::new()),
        Position::End(n) => {
            if let Some(&last) = tree.node(n).children.last() {
                if !tree.node(last).is_element() {
                    return path(tree, Position::Text(last, utf16_len(&tree.node(last).text)));
                }
            }
            (n, String::new())
        }
    };
    let mut parts = Vec::new();
    while let Some(parent) = tree.node(node).parent {
        let n = tree.node(node);
        let id = if n.is_element() { n.id.as_ref().map(|i| format!("[{}]", escape(i))).unwrap_or_default() } else { String::new() };
        parts.push(format!("/{}{}", step(tree, node, parent), id));
        node = parent;
    }
    parts.reverse();
    parts.concat() + &tail
}

fn step(tree: &Tree, node: Id, parent: Id) -> usize {
    let mut index = 0;
    for &child in &tree.node(parent).children {
        if tree.node(child).is_element() {
            index += 2;
            if child == node {
                return index;
            }
        } else if child == node {
            return index + 1;
        }
    }
    index + 1
}

fn escape(id: &str) -> String {
    let mut out = String::new();
    for ch in id.chars() {
        if "[]^,();".contains(ch) {
            out.push('^');
        }
        out.push(ch);
    }
    out
}

/// `/4/2[id]/1:12` as its steps, each with any offset after it: ["/4", "/2[id]", "/1", ":12"].
fn steps(path: &str) -> Vec<String> {
    let b: Vec<char> = path.chars().collect();
    let mut out = Vec::new();
    let mut i = 0;
    while i < b.len() {
        if (b[i] == '/' || b[i] == ':') && i + 1 < b.len() && b[i + 1].is_ascii_digit() {
            let start = i;
            i += 1;
            while i < b.len() && b[i].is_ascii_digit() {
                i += 1;
            }
            if b[start] == '/' && i < b.len() && b[i] == '[' {
                while i < b.len() && b[i] != ']' {
                    if b[i] == '^' {
                        i += 1;
                    }
                    i += 1;
                }
                i += 1;
            }
            out.push(b[start..i.min(b.len())].iter().collect());
        } else {
            i += 1;
        }
    }
    out
}

/// A CFI's chapter and local paths: one for a point, a start and an end for a range.
pub fn parse(cfi: &str) -> Option<(Option<usize>, String, Option<String>)> {
    let t = cfi.trim();
    let inner = t.strip_prefix("epubcfi(")?.strip_suffix(')')?;
    let mut parts = Vec::new();
    let mut current = String::new();
    let mut depth = 0;
    let mut escaped = false;
    for ch in inner.chars() {
        if escaped {
            current.push(ch);
            escaped = false;
            continue;
        }
        if ch == '^' {
            current.push(ch);
            escaped = true;
            continue;
        }
        if ch == '[' {
            depth += 1;
        }
        if ch == ']' {
            depth -= 1;
        }
        if ch == ',' && depth == 0 {
            parts.push(std::mem::take(&mut current));
            continue;
        }
        current.push(ch);
    }
    parts.push(current);
    let first = &parts[0];
    let (spine, local) = match first.rfind('!') {
        Some(i) => (&first[..i], &first[i + 1..]),
        None => ("", first.as_str()),
    };
    let spine_steps = numbers(spine);
    let chapter = if spine_steps.len() >= 2 && spine_steps[1].0 >= 2 { Some(spine_steps[1].0 / 2 - 1) } else { None };
    if parts.len() == 3 {
        return Some((chapter, format!("{local}{}", parts[1]), Some(format!("{local}{}", parts[2]))));
    }
    Some((chapter, local.to_string(), None))
}

fn numbers(path: &str) -> Vec<(usize, Option<usize>)> {
    let mut out: Vec<(usize, Option<usize>)> = Vec::new();
    for s in steps(path) {
        let digits: String = s[1..].chars().take_while(char::is_ascii_digit).collect();
        let Ok(n) = digits.parse() else { continue };
        if s.starts_with('/') {
            out.push((n, None));
        } else if let Some(last) = out.last_mut() {
            last.1 = Some(n);
        }
    }
    out
}

/// A local path as a position in a chapter's markup, as near as the markup allows.
pub fn resolve(tree: &Tree, path: &str) -> Position {
    let mut node = Tree::ROOT;
    let steps = numbers(path);
    for (s, &(index, offset)) in steps.iter().enumerate() {
        if index % 2 == 0 {
            let elements: Vec<Id> = tree.elements(node).collect();
            let k = index / 2;
            if k == 0 || k > elements.len() {
                return Position::Before(node);
            }
            node = elements[k - 1];
            if s == steps.len() - 1 {
                return Position::Before(node);
            }
        } else {
            let after = (index - 1) / 2;
            let kids = &tree.node(node).children;
            let (mut seen, mut i) = (0, 0);
            while i < kids.len() && seen < after {
                if tree.node(kids[i]).is_element() {
                    seen += 1;
                }
                i += 1;
            }
            if i < kids.len() && !tree.node(kids[i]).is_element() {
                let len = utf16_len(&tree.node(kids[i]).text);
                return Position::Text(kids[i], offset.unwrap_or(0).min(len));
            }
            return if i < kids.len() { Position::Before(kids[i]) } else { Position::End(node) };
        }
    }
    Position::Before(node)
}
