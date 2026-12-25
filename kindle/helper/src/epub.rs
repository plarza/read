//! An EPUB's reading order, read the way Read reads it (`Shared/Core/EPUB.swift`): every spine item whose file is
//! in the zip, in order. A CFI's `/6/N` counts these.

use std::collections::HashMap;
use std::fs::File;
use std::io::Read;
use std::path::Path;

use anyhow::{Context, Result, anyhow};

use crate::tree::Tree;

pub struct Epub {
    zip: zip::ZipArchive<File>,
    /// The chapters' paths in the zip, in reading order.
    pub chapters: Vec<String>,
    trees: HashMap<usize, Option<Tree>>,
}

impl Epub {
    pub fn open(path: &Path) -> Result<Epub> {
        let mut zip = zip::ZipArchive::new(File::open(path)?).context("not a zip")?;
        let container = read(&mut zip, "META-INF/container.xml")?;
        let container = crate::tree::decode(&container);
        let doc = roxmltree::Document::parse_with_options(&container, options()).context("container.xml")?;
        let opf_path = doc
            .descendants()
            .find(|n| n.tag_name().name() == "rootfile")
            .and_then(|n| n.attribute("full-path"))
            .ok_or_else(|| anyhow!("no package"))?
            .to_string();
        let opf = crate::tree::decode(&read(&mut zip, &opf_path)?);
        let opf = crate::tree::entities_resolved(&opf);
        let doc = roxmltree::Document::parse_with_options(&opf, options()).context("package")?;
        let base = match opf_path.rfind('/') {
            Some(i) => &opf_path[..=i],
            None => "",
        };
        let mut items = HashMap::new();
        for item in doc.descendants().filter(|n| n.tag_name().name() == "item") {
            if let (Some(id), Some(href)) = (item.attribute("id"), item.attribute("href")) {
                items.insert(id.to_string(), resolve(base, href));
            }
        }
        let names: std::collections::HashSet<String> = zip.file_names().filter_map(|n| n.ok().map(|n| n.into_owned())).collect();
        let mut chapters = Vec::new();
        if let Some(spine) = doc.descendants().find(|n| n.tag_name().name() == "spine") {
            for r in spine.children().filter(|n| n.tag_name().name() == "itemref") {
                let Some(path) = r.attribute("idref").and_then(|id| items.get(id)) else { continue };
                if names.contains(path) {
                    chapters.push(path.clone());
                }
            }
        }
        Ok(Epub { zip, chapters, trees: HashMap::new() })
    }

    /// Chapter `index`'s markup as a tree.
    pub fn tree(&mut self, index: usize) -> Option<&Tree> {
        if !self.trees.contains_key(&index) {
            let tree = self.chapters.get(index).cloned().and_then(|p| read(&mut self.zip, &p).ok()).and_then(|d| Tree::parse(&d));
            self.trees.insert(index, tree);
        }
        self.trees.get(&index).and_then(|t| t.as_ref())
    }
}

fn options<'a>() -> roxmltree::ParsingOptions<'a> {
    roxmltree::ParsingOptions { allow_dtd: true, nodes_limit: u32::MAX, ..Default::default() }
}

fn read(zip: &mut zip::ZipArchive<File>, name: &str) -> Result<Vec<u8>> {
    let mut file = zip.by_name(name).with_context(|| format!("{name} isn't in the book"))?;
    let mut out = Vec::new();
    file.read_to_end(&mut out)?;
    Ok(out)
}

/// `href` (percent-encoded, relative) against the package's folder, as a path in the zip.
fn resolve(base: &str, href: &str) -> String {
    let href = href.split('#').next().unwrap_or("");
    let decoded = percent_decode(href);
    let mut parts: Vec<&str> = base.split('/').filter(|p| !p.is_empty()).collect();
    for part in decoded.split('/') {
        match part {
            "" | "." => {}
            ".." => {
                parts.pop();
            }
            p => parts.push(p),
        }
    }
    parts.join("/")
}

fn percent_decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let Ok(v) = u8::from_str_radix(&s[i + 1..i + 3], 16) {
                out.push(v);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}
