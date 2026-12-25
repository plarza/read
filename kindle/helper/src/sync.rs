//! Moves the library between the aza account and the Kindle, as Read's own sync does (`Shared/Sync/Sync.swift`):
//! every record merged field by field, every book's file fetched from the Read node.
//!
//! KOReader's side speaks XPointers and pages. The plugin writes what changed on the Kindle to `outbox.json`; this
//! turns it into CFIs, merges it in and writes it to the account. Then it writes `library.json`, every book with its
//! place, highlights and bookmarks as XPointers, for the plugin to apply as each book opens.

use std::collections::{BTreeMap, HashMap, HashSet};
use std::path::{Path, PathBuf};

use anyhow::{Result, anyhow};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};

use crate::account::{Dirs, ReadNode};
use crate::book::{Book, Bookmark, Highlight, Millis, Place, Shelf, Stamped};
use crate::cfi::{self, Position};
use crate::epub::Epub;
use crate::xp;

#[derive(Default, Serialize, Deserialize)]
struct State {
    identity: Option<String>,
    /// Each item's version on the node.
    versions: BTreeMap<String, u64>,
    /// Each book's file on the Kindle, by name in the books folder.
    paths: BTreeMap<String, String>,
}

/// What the plugin saw change on the Kindle, per book ID.
#[derive(Default, Deserialize)]
struct Outbox {
    #[serde(default)]
    books: BTreeMap<String, Kindle>,
}

#[derive(Default, Deserialize)]
struct Kindle {
    place: Option<KPlace>,
    finished: Option<Stamped<bool>>,
    #[serde(default)]
    highlights: Vec<KHighlight>,
    #[serde(default)]
    bookmarks: Vec<KBookmark>,
    /// Shelf name → on it or not, and when that was set.
    #[serde(default)]
    shelves: BTreeMap<String, Stamped<bool>>,
}

#[derive(Deserialize, Serialize, Clone)]
struct KPlace {
    xp: Option<String>,
    /// A PDF's page, from 1.
    page: Option<i64>,
    progress: f64,
    time: Millis,
}

#[derive(Deserialize, Serialize, Clone)]
struct KHighlight {
    id: String,
    pos0: Option<String>,
    pos1: Option<String>,
    text: String,
    color: String,
    progress: f64,
    made: Millis,
    changed: Millis,
    removed: bool,
}

#[derive(Deserialize, Serialize, Clone)]
struct KBookmark {
    id: String,
    xp: Option<String>,
    page: Option<i64>,
    text: String,
    progress: f64,
    made: Millis,
    changed: Millis,
    removed: bool,
}

pub struct Sync {
    dirs: Dirs,
    books: PathBuf,
    state: State,
    records: BTreeMap<String, Book>,
    shelves: Vec<Shelf>,
}

#[derive(Default, Serialize)]
pub struct Outcome {
    /// Something another device wrote came in.
    took: bool,
    sent: usize,
    downloaded: usize,
    /// Books whose files aren't on the Read node yet.
    waiting: usize,
    removed: usize,
}

impl Sync {
    pub fn open(dirs: Dirs, books: PathBuf) -> Sync {
        let read = |p: PathBuf| std::fs::read(p).ok();
        let state: State = read(dirs.state.join("state.json")).and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default();
        let mut records = BTreeMap::new();
        if let Ok(dir) = std::fs::read_dir(dirs.state.join("records")) {
            for entry in dir.flatten() {
                if let Some(book) = read(entry.path()).and_then(|b| serde_json::from_slice::<Book>(&b).ok()) {
                    records.insert(book.id.clone(), book);
                }
            }
        }
        let shelves = read(dirs.state.join("shelves.json")).and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default();
        Sync { dirs, books, state, records, shelves }
    }

    pub async fn run(&mut self) -> Result<Outcome> {
        let mut client = self.dirs.load("client")?.ok_or_else(|| anyhow!("signed out"))?;
        let identity = hex::encode(client.identity().map_err(|e| anyhow!("{e}"))?);
        if self.state.identity.as_deref() != Some(&identity) {
            self.state = State { identity: Some(identity.clone()), ..State::default() };
            self.records.clear();
            self.shelves.clear();
        }
        let node = ReadNode::open(&self.dirs, &client, &identity).await?;
        let outbox = self.take_outbox();
        let mut outcome = Outcome::default();
        let mut last = None;
        for _ in 0..4 {
            // What every other device wrote, merged in.
            let items = client.read_all().await.map_err(|e| anyhow!("{e}"))?;
            let mut remote: HashMap<String, Value> = HashMap::new();
            for item in items {
                self.state.versions.insert(item.name.clone(), item.version);
                if item.name == "shelves" {
                    if let Ok(theirs) = serde_json::from_slice::<Vec<Shelf>>(&item.data) {
                        let merged = Shelf::merge_all(&self.shelves, &theirs);
                        outcome.took |= merged != self.shelves;
                        self.shelves = merged;
                        remote.insert(item.name, serde_json::to_value(&theirs)?);
                    }
                } else if let Some(id) = item.name.strip_prefix("books/") {
                    if let Ok(theirs) = serde_json::from_slice::<Book>(&item.data) {
                        if theirs.id != id {
                            continue;
                        }
                        let merged = match self.records.get(id) {
                            Some(mine) => mine.merged(&theirs),
                            None => theirs.clone(),
                        };
                        outcome.took |= self.records.get(id) != Some(&merged);
                        self.records.insert(id.to_string(), merged);
                        remote.insert(item.name, serde_json::to_value(&theirs)?);
                    }
                }
            }
            // What the Kindle did, on top.
            self.apply(&outbox, node.skew);
            self.save()?;
            // Whatever now differs from the account's copy is written, one version on.
            let mut writes: Vec<(String, Vec<u8>, Value)> = Vec::new();
            for (id, book) in &self.records {
                let name = format!("books/{id}");
                let value = serde_json::to_value(book)?;
                if remote.get(&name) != Some(&value) {
                    writes.push((name, crate::book::encode(book), value));
                }
            }
            let shelves = serde_json::to_value(&self.shelves)?;
            if !self.shelves.is_empty() && remote.get("shelves") != Some(&shelves) {
                writes.push(("shelves".into(), crate::book::encode(&self.shelves), shelves));
            }
            last = None;
            for (name, data, _) in &writes {
                let version = self.state.versions.get(name).copied().unwrap_or(0) + 1;
                match client.write(name, version, data).await {
                    Ok(()) => {
                        self.state.versions.insert(name.clone(), version);
                        outcome.sent += 1;
                    }
                    Err(e) => {
                        last = Some(anyhow!("{e}"));
                        break;
                    }
                }
            }
            self.save()?;
            if last.is_none() {
                break;
            }
        }
        if let Some(e) = last {
            return Err(e);
        }
        let _ = std::fs::remove_file(self.dirs.state.join("outbox.taking.json"));
        self.files(&node, &mut outcome).await?;
        self.save()?;
        self.export()?;
        Ok(outcome)
    }

    /// The plugin's outbox, moved aside so the plugin can start a new one. One a failed run left is taken too.
    fn take_outbox(&self) -> Outbox {
        let taking = self.dirs.state.join("outbox.taking.json");
        let fresh = self.dirs.state.join("outbox.json");
        let mut out: Outbox =
            std::fs::read(&taking).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or_default();
        if let Some(new) = std::fs::read(&fresh).ok().and_then(|b| serde_json::from_slice::<Outbox>(&b).ok()) {
            for (id, k) in new.books {
                let held = out.books.entry(id).or_default();
                if k.place.as_ref().map(|p| p.time) > held.place.as_ref().map(|p| p.time) {
                    held.place = k.place;
                }
                if k.finished.as_ref().map(|f| f.time) > held.finished.as_ref().map(|f| f.time) {
                    held.finished = k.finished;
                }
                held.highlights.extend(k.highlights);
                held.bookmarks.extend(k.bookmarks);
                for (name, s) in k.shelves {
                    let e = held.shelves.entry(name).or_insert_with(|| s.clone());
                    if s.time > e.time {
                        *e = s;
                    }
                }
            }
        }
        if let Ok(bytes) = serde_json::to_vec(&json!({"books": out.books.iter().map(|(id, k)| (id.clone(), k.to_json())).collect::<BTreeMap<_, _>>()})) {
            let _ = std::fs::write(&taking, bytes);
        }
        let _ = std::fs::remove_file(&fresh);
        out
    }

    fn apply(&mut self, outbox: &Outbox, skew: i64) {
        for (id, k) in &outbox.books {
            let Some(mut book) = self.records.get(id).cloned() else { continue };
            let file = self.state.paths.get(id).map(|p| self.books.join(p));
            let mut epub = match (&book.format[..], &file) {
                ("epub", Some(f)) => Epub::open(f).ok(),
                _ => None,
            };
            if let Some(p) = &k.place {
                let anchor = match (&book.format[..], &p.xp, p.page, epub.as_mut()) {
                    ("pdf", _, Some(page), _) => Some(format!("page:{}", page - 1)),
                    (_, Some(x), _, Some(e)) => point(e, x),
                    _ => None,
                };
                if let Some(anchor) = anchor {
                    let place = Stamped { value: Some(Place { anchor, progress: p.progress, chapter: None }), time: p.time + skew };
                    book.place = book.place.merged(&place);
                }
            }
            if let Some(f) = &k.finished {
                book.finished = book.finished.merged(&Stamped { value: f.value, time: f.time + skew });
            }
            for h in &k.highlights {
                let changed = h.changed + skew;
                let held = book.highlights.iter().find(|x| x.id == h.id).cloned();
                if held.as_ref().is_some_and(|x| x.changed >= changed) {
                    continue;
                }
                let anchor = match (&h.pos0, &h.pos1, epub.as_mut()) {
                    (Some(a), Some(b), Some(e)) => range(e, a, b),
                    _ => None,
                }
                .or_else(|| held.as_ref().map(|x| x.anchor.clone()));
                let Some(anchor) = anchor else { continue };
                let made = held.as_ref().map(|x| x.made).unwrap_or(h.made + skew);
                let mine = Highlight {
                    id: h.id.clone(),
                    anchor,
                    text: h.text.clone(),
                    tint: tint(&h.color).into(),
                    progress: h.progress,
                    made,
                    changed,
                    removed: h.removed,
                };
                book.highlights.retain(|x| x.id != h.id);
                book.highlights.push(mine);
            }
            book.highlights.sort_by(|a, b| a.id.cmp(&b.id));
            for b in &k.bookmarks {
                let changed = b.changed + skew;
                let held = book.bookmarks.iter().find(|x| x.id == b.id).cloned();
                if held.as_ref().is_some_and(|x| x.changed >= changed) {
                    continue;
                }
                let anchor = match (&book.format[..], &b.xp, b.page, epub.as_mut()) {
                    ("pdf", _, Some(page), _) => Some(format!("page:{}", page - 1)),
                    (_, Some(x), _, Some(e)) => point(e, x),
                    _ => None,
                }
                .or_else(|| held.as_ref().map(|x| x.anchor.clone()));
                let Some(anchor) = anchor else { continue };
                let made = held.as_ref().map(|x| x.made).unwrap_or(b.made + skew);
                book.bookmarks.retain(|x| x.id != b.id);
                book.bookmarks.push(Bookmark {
                    id: b.id.clone(),
                    anchor,
                    text: b.text.chars().take(120).collect(),
                    progress: b.progress,
                    made,
                    changed,
                    removed: b.removed,
                });
            }
            book.bookmarks.sort_by(|a, b| a.id.cmp(&b.id));
            for (name, s) in &k.shelves {
                let time = s.time + skew;
                let shelf = match self.shelves.iter().find(|x| !x.removed.value && x.name.value == *name) {
                    Some(x) => x.id.clone(),
                    None if s.value => {
                        let id = uuid();
                        self.shelves.push(Shelf {
                            id: id.clone(),
                            name: Stamped { value: name.clone(), time },
                            made: time,
                            removed: Stamped { value: false, time },
                            other: Default::default(),
                        });
                        id
                    }
                    None => continue,
                };
                let on = Stamped { value: s.value, time };
                let merged = match book.shelves.get(&shelf) {
                    Some(held) => held.merged(&on),
                    None => on,
                };
                book.shelves.insert(shelf, merged);
            }
            self.records.insert(id.clone(), book);
        }
    }

    /// Fetches every book the Kindle doesn't have, and takes off it every book taken out of the library.
    async fn files(&mut self, node: &ReadNode, outcome: &mut Outcome) -> Result<()> {
        std::fs::create_dir_all(&self.books)?;
        let remote = node.list().await?;
        let mut books: Vec<&Book> = self.records.values().collect();
        books.sort_by_key(|b| std::cmp::Reverse(if b.place.value.is_none() { b.added } else { b.place.time }));
        let mut taken: HashSet<String> = self.state.paths.values().cloned().collect();
        let mut new_paths = Vec::new();
        for book in books {
            let held = self.state.paths.get(&book.id).map(|p| self.books.join(p));
            if book.removed.value {
                if let Some(path) = held {
                    remove_book(&path);
                    new_paths.push((book.id.clone(), None));
                    outcome.removed += 1;
                }
                continue;
            }
            if held.as_ref().is_some_and(|p| p.exists()) {
                continue;
            }
            if !remote.contains_key(&book.id) {
                outcome.waiting += 1;
                continue;
            }
            let name = held
                .and_then(|p| p.file_name().map(|n| n.to_string_lossy().into_owned()))
                .unwrap_or_else(|| file_name(book, &taken));
            taken.insert(name.clone());
            node.download(&book.id, &self.books.join(&name)).await?;
            new_paths.push((book.id.clone(), Some(name)));
            outcome.downloaded += 1;
            // Kept as each arrives, so a run cut short doesn't fetch it again.
            for (id, p) in new_paths.drain(..) {
                match p {
                    Some(p) => self.state.paths.insert(id, p),
                    None => self.state.paths.remove(&id),
                };
            }
            self.save()?;
        }
        for (id, p) in new_paths {
            match p {
                Some(p) => self.state.paths.insert(id, p),
                None => self.state.paths.remove(&id),
            };
        }
        Ok(())
    }

    fn save(&self) -> Result<()> {
        let dir = self.dirs.state.join("records");
        std::fs::create_dir_all(&dir)?;
        for (id, book) in &self.records {
            let path = dir.join(format!("{id}.json"));
            let bytes = crate::book::encode(book);
            if std::fs::read(&path).ok().as_deref() != Some(&bytes[..]) {
                atomic(&path, &bytes)?;
            }
        }
        atomic(&self.dirs.state.join("shelves.json"), &crate::book::encode(&self.shelves))?;
        atomic(&self.dirs.state.join("state.json"), &serde_json::to_vec(&self.state)?)?;
        Ok(())
    }

    /// `library.json`: every book on the Kindle as KOReader would name its places.
    pub fn export(&self) -> Result<()> {
        let mut books = BTreeMap::new();
        let names: HashMap<&str, &str> =
            self.shelves.iter().filter(|s| !s.removed.value).map(|s| (s.id.as_str(), s.name.value.as_str())).collect();
        for (id, book) in &self.records {
            let Some(path) = self.state.paths.get(id) else { continue };
            if book.removed.value {
                continue;
            }
            let file = self.books.join(path);
            let mut epub = if book.format == "epub" { Epub::open(&file).ok() } else { None };
            let place = book.place.value.as_ref().map(|p| {
                let mut v = json!({"progress": p.progress, "time": book.place.time});
                locate(&mut v, &book.format, &p.anchor, epub.as_mut());
                v
            });
            let highlights: Vec<Value> = book
                .highlights
                .iter()
                .map(|h| {
                    let mut v = json!({"id": h.id, "text": h.text, "color": color(&h.tint), "progress": h.progress,
                        "made": h.made, "changed": h.changed, "removed": h.removed});
                    if let Some(e) = epub.as_mut() {
                        if let Some((a, b)) = xp_range(e, &h.anchor) {
                            v["pos0"] = a.into();
                            v["pos1"] = b.into();
                        }
                    }
                    v
                })
                .collect();
            let bookmarks: Vec<Value> = book
                .bookmarks
                .iter()
                .map(|b| {
                    let mut v = json!({"id": b.id, "text": b.text, "progress": b.progress, "made": b.made,
                        "changed": b.changed, "removed": b.removed});
                    locate(&mut v, &book.format, &b.anchor, epub.as_mut());
                    v
                })
                .collect();
            let shelves: BTreeMap<&str, &Stamped<bool>> =
                book.shelves.iter().filter_map(|(sid, s)| names.get(sid.as_str()).map(|n| (*n, s))).collect();
            let mut entry = json!({"path": file.to_string_lossy(), "format": book.format, "title": book.title.value,
                "author": book.author.value, "finished": book.finished, "highlights": highlights,
                "bookmarks": bookmarks, "shelves": shelves});
            // No nulls: KOReader's JSON reads them as a sentinel, not nil.
            if let Some(place) = place {
                entry["place"] = place;
            }
            books.insert(id.clone(), entry);
        }
        let library = json!({"books": books, "shelves": names.values().collect::<Vec<_>>(), "synced": crate::book::now()});
        atomic(&self.dirs.state.join("library.json"), &serde_json::to_vec(&library)?)
    }
}

impl Kindle {
    fn to_json(&self) -> Value {
        json!({"place": self.place, "finished": self.finished, "highlights": self.highlights,
            "bookmarks": self.bookmarks, "shelves": self.shelves})
    }
}

/// A place's anchor as KOReader's: `xp` in an EPUB, `page` (from 1) in a PDF.
fn locate(v: &mut Value, format: &str, anchor: &str, epub: Option<&mut Epub>) {
    if format == "pdf" {
        if let Some(n) = anchor.strip_prefix("page:").and_then(|n| n.split(':').next()).and_then(|n| n.parse::<i64>().ok()) {
            v["page"] = (n + 1).into();
        }
    } else if let Some(e) = epub {
        if let Some((a, _)) = xp_range(e, anchor) {
            v["xp"] = a.into();
        }
    }
}

/// A CFI (point or range) as XPointers for its start and end.
pub fn xp_range(epub: &mut Epub, anchor: &str) -> Option<(String, String)> {
    let (chapter, start, end) = cfi::parse(anchor)?;
    let chapter = chapter?;
    let tree = epub.tree(chapter)?;
    let a = cfi::resolve(tree, &start);
    let b = end.map(|e| cfi::resolve(tree, &e)).unwrap_or(a);
    Some((xp::write(tree, chapter, a), xp::write(tree, chapter, b)))
}

/// An XPointer as a CFI point.
pub fn point(epub: &mut Epub, x: &str) -> Option<String> {
    let chapter = xp::chapter(x)?;
    let tree = epub.tree(chapter)?;
    let p = xp::resolve(tree, x)?;
    Some(cfi::point(tree, chapter, p))
}

/// Two XPointers in one chapter as a CFI range.
pub fn range(epub: &mut Epub, a: &str, b: &str) -> Option<String> {
    let chapter = xp::chapter(a)?;
    if xp::chapter(b)? != chapter {
        return None;
    }
    let tree = epub.tree(chapter)?;
    let (pa, pb): (Position, Position) = (xp::resolve(tree, a)?, xp::resolve(tree, b)?);
    Some(cfi::range(tree, chapter, pa, pb))
}

/// Read's five tints as KOReader's highlight colours, and back.
fn color(tint: &str) -> &'static str {
    match tint {
        "green" => "green",
        "blue" => "blue",
        "pink" => "red",
        "purple" => "purple",
        _ => "yellow",
    }
}

fn tint(color: &str) -> &'static str {
    match color {
        "green" | "olive" => "green",
        "blue" | "cyan" => "blue",
        "red" | "orange" => "pink",
        "purple" => "purple",
        _ => "yellow",
    }
}

/// `Title.epub`, unique in the books folder.
fn file_name(book: &Book, taken: &HashSet<String>) -> String {
    let ext = if book.format == "pdf" { "pdf" } else { "epub" };
    let clean: String = book
        .title
        .value
        .chars()
        .map(|c| if "/\\:*?\"<>|".contains(c) || c.is_control() { '_' } else { c })
        .collect::<String>()
        .trim()
        .trim_start_matches('.')
        .chars()
        .take(96)
        .collect();
    let stem = if clean.is_empty() { book.id[..16].to_string() } else { clean };
    let mut name = format!("{stem}.{ext}");
    let mut n = 2;
    while taken.contains(&name) {
        name = format!("{stem} ({n}).{ext}");
        n += 1;
    }
    name
}

/// A book's file, and the folder KOReader keeps its settings in beside it.
fn remove_book(path: &Path) {
    let _ = std::fs::remove_file(path);
    if let (Some(dir), Some(stem)) = (path.parent(), path.file_stem()) {
        let _ = std::fs::remove_dir_all(dir.join(format!("{}.sdr", stem.to_string_lossy())));
    }
}

fn atomic(path: &Path, bytes: &[u8]) -> Result<()> {
    let tmp = path.with_extension("tmp");
    std::fs::write(&tmp, bytes)?;
    std::fs::rename(&tmp, path)?;
    Ok(())
}

fn uuid() -> String {
    let b: [u8; 16] = aza::crypto::random();
    let h = hex::encode([&b[..6], &[(b[6] & 0x0f) | 0x40], &b[7..8], &[(b[8] & 0x3f) | 0x80], &b[9..]].concat());
    format!("{}-{}-{}-{}-{}", &h[..8], &h[8..12], &h[12..16], &h[16..20], &h[20..32])
}
