//! Keeps the Kindle and the aza account the same, with the library every device has (`Libraries/data`).
//!
//! KOReader's side speaks XPointers and pages. The plugin writes what changed on the Kindle to `outbox.json`; this turns it
//! into CFIs and writes it to the library, which goes to the account and takes in what other devices did. Then it writes
//! `library.json`, every book with its place, highlights and bookmarks as XPointers, for the plugin to apply.

use std::collections::{BTreeMap, HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use anyhow::{Result, anyhow};
use aza_sync::log::Log;
use aza_sync::{FileState, Sync, Value as Cell};
use read_data::{Fetch, Place, import, place};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};

use crate::account::Dirs;
use crate::cfi::{self, Position};
use crate::epub::Epub;
use crate::xp;

type Millis = i64;

pub fn now() -> Millis {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_millis() as Millis).unwrap_or(0)
}

/// What only this Kindle knows.
#[derive(Default, Serialize, Deserialize)]
struct State {
    /// Each book's file, by name in the books folder.
    #[serde(default)]
    paths: BTreeMap<String, String>,
    /// What was last said to the plugin of each mark, place and finished book, and when it changed, by the Kindle's own
    /// clock: the plugin goes by that.
    #[serde(default)]
    said: BTreeMap<String, Said>,
}

#[derive(Clone, Default, Serialize, Deserialize)]
struct Said {
    book: String,
    what: String,
    changed: Millis,
    #[serde(default)]
    gone: bool,
    #[serde(default)]
    bookmark: bool,
}

/// What the plugin saw change on the Kindle, by book ID.
#[derive(Default, Serialize, Deserialize)]
struct Outbox {
    #[serde(default)]
    books: BTreeMap<String, Kindle>,
}

#[derive(Default, Serialize, Deserialize)]
struct Kindle {
    #[serde(skip_serializing_if = "Option::is_none")]
    place: Option<KPlace>,
    #[serde(skip_serializing_if = "Option::is_none")]
    finished: Option<Stamped>,
    #[serde(default)]
    highlights: Vec<KMark>,
    #[serde(default)]
    bookmarks: Vec<KMark>,
    /// A shelf's name → on it or not, and when that was set.
    #[serde(default)]
    shelves: BTreeMap<String, Stamped>,
}

#[derive(Clone, Serialize, Deserialize)]
struct Stamped {
    value: bool,
    time: Millis,
}

#[derive(Clone, Serialize, Deserialize)]
struct KPlace {
    xp: Option<String>,
    /// A PDF's page, from 1.
    page: Option<i64>,
    progress: f64,
    time: Millis,
}

#[derive(Clone, Serialize, Deserialize)]
struct KMark {
    id: String,
    pos0: Option<String>,
    pos1: Option<String>,
    xp: Option<String>,
    page: Option<i64>,
    #[serde(default)]
    text: String,
    #[serde(default)]
    color: String,
    #[serde(default)]
    progress: f64,
    #[serde(default)]
    made: Millis,
    changed: Millis,
    #[serde(default)]
    removed: bool,
}

#[derive(Default, Debug, Serialize)]
pub struct Outcome {
    pub downloaded: usize,
    /// Books the account hasn't got yet.
    pub waiting: usize,
    pub removed: usize,
}

struct Book {
    id: String,
    format: String,
    title: String,
    author: String,
    finished: bool,
}

struct Mark {
    id: String,
    book: String,
    bookmark: bool,
    anchor: String,
    text: String,
    tint: String,
    progress: f64,
    made: Millis,
}

pub async fn run(dirs: &Dirs, books: &Path) -> Result<Outcome> {
    let client = dirs.load("client")?.ok_or_else(|| anyhow!("signed out"))?;
    let identity = hex::encode(client.identity().map_err(|e| anyhow!("{e}"))?);
    let journal = client.journal().map_err(|e| anyhow!("{e}"))?;
    with(&dirs.state, books, &identity, journal).await
}

/// One round: what the Kindle did goes out, what others did comes in, and the books follow.
pub async fn with(state_dir: &Path, books_dir: &Path, identity: &str, log: impl Log) -> Result<Outcome> {
    std::fs::create_dir_all(state_dir)?;
    std::fs::create_dir_all(books_dir)?;
    let sync = read_data::open(Some(&state_dir.join("library")), Fetch::OnDemand)?;
    sync.importer(import::item).await?;
    // What `readsync` kept before this one had the same shape as the apps' files.
    let old = state_dir.to_owned();
    sync.import_local("before-sync", move |out| import::local(&old, out)).await?;
    // The old helper's own file stays as it was, to go back to; where each book is comes from it once.
    let mut state: State = read(&state_dir.join("kindle.json")).or_else(|| read(&state_dir.join("state.json"))).unwrap_or_default();

    take_outbox(&sync, state_dir, books_dir, &mut state).await?;
    // Connected for as long as the records and then the books take.
    let mut outcome = Outcome::default();
    let done: Result<()> = tokio::select! {
        ended = sync.run(identity, log) => Err(ended.into()),
        done = async {
            sync.flush().await?;
            files(&sync, state_dir, books_dir, &mut state, &mut outcome).await
        } => done,
    };
    // Without a network, the plugin still gets what's known here.
    export(&sync, state_dir, books_dir, &mut state).await?;
    save(state_dir, &state)?;
    let closed = sync.store().clone();
    done?;
    closed.close().await?;
    Ok(outcome)
}

fn read<T: serde::de::DeserializeOwned>(path: &Path) -> Option<T> {
    std::fs::read(path).ok().and_then(|b| serde_json::from_slice(&b).ok())
}

fn save(dir: &Path, state: &State) -> Result<()> {
    atomic(&dir.join("kindle.json"), &serde_json::to_vec(state)?)
}

async fn books(sync: &Sync) -> Result<Vec<Book>> {
    Ok(sync
        .store()
        .read(|db| {
            db.query("SELECT id, ifnull(format, 'epub'), ifnull(title, ''), ifnull(author, ''), ifnull(finished, 0) FROM books ORDER BY added DESC, id", (), |r| {
                Ok(Book { id: r.get(0)?, format: r.get(1)?, title: r.get(2)?, author: r.get(3)?, finished: r.get(4)? })
            })
        })
        .await?)
}

async fn marks(sync: &Sync) -> Result<Vec<Mark>> {
    let sql = "SELECT id, ifnull(book, ''), kind = 'bookmark', ifnull(anchor, ''), ifnull(text, ''), ifnull(tint, 'yellow'), ifnull(progress, 0.0) + 0.0, ifnull(made, 0) FROM marks ORDER BY id";
    Ok(sync
        .store()
        .read(move |db| {
            db.query(sql, (), |r| {
                Ok(Mark {
                    id: r.get(0)?,
                    book: r.get(1)?,
                    bookmark: r.get::<_, Option<bool>>(2)?.unwrap_or(false),
                    anchor: r.get(3)?,
                    text: r.get(4)?,
                    tint: r.get(5)?,
                    progress: r.get(6)?,
                    made: r.get(7)?,
                })
            })
        })
        .await?)
}

/// Every device's place in each book.
async fn places(sync: &Sync) -> Result<HashMap<String, Vec<(String, Place)>>> {
    let rows = sync.store().read(|db| db.query("SELECT id, place FROM places", (), |r| Ok((r.get::<_, String>(0)?, r.get::<_, Option<String>>(1)?)))).await?;
    let mut out: HashMap<String, Vec<(String, Place)>> = HashMap::new();
    for (id, json) in rows {
        if let (Some((book, device)), Some(p)) = (id.split_once('/'), json.and_then(|j| Place::from_json(&j))) {
            out.entry(book.into()).or_default().push((device.into(), p));
        }
    }
    Ok(out)
}

// What the Kindle did ------------------------------------------------------------------------------

/// The plugin's outbox, moved aside so the plugin can start a new one, and dropped once it's in the library. One a run cut
/// short left is taken first.
async fn take_outbox(sync: &Sync, dir: &Path, books_dir: &Path, state: &mut State) -> Result<()> {
    let (fresh, taking) = (dir.join("outbox.json"), dir.join("outbox.taking.json"));
    for left in [true, false] {
        if !left && std::fs::rename(&fresh, &taking).is_err() {
            break;
        }
        if let Some(outbox) = read::<Outbox>(&taking) {
            take(sync, outbox, books_dir, state).await?;
            save(dir, state)?;
        }
        let _ = std::fs::remove_file(&taking);
    }
    Ok(())
}

async fn take(sync: &Sync, outbox: Outbox, books_dir: &Path, state: &mut State) -> Result<()> {
    let formats: HashMap<String, String> = books(sync).await?.into_iter().map(|b| (b.id, b.format)).collect();
    let held: HashMap<String, Mark> = marks(sync).await?.into_iter().map(|m| (m.id.clone(), m)).collect();
    let places = places(sync).await?;
    let device = read_data::device(sync).await?;
    let mut shelves: BTreeMap<String, String> =
        sync.store().read(|db| db.query("SELECT ifnull(name, ''), id FROM shelves ORDER BY made DESC, id DESC", (), |r| Ok((r.get(0)?, r.get(1)?)))).await?.into_iter().collect();

    type Write = Box<dyn FnOnce(&aza_sync::SyncTx<'_>) -> aza_sync::Result<()> + Send>;
    let mut writes: Vec<Write> = Vec::new();
    for (id, k) in outbox.books {
        let Some(format) = formats.get(&id) else { continue };
        let mut epub = if format == "epub" { state.paths.get(&id).and_then(|p| Epub::open(&books_dir.join(p)).ok()) } else { None };
        if let Some(p) = &k.place {
            if let Some(anchor) = anchor(epub.as_mut(), format, p.xp.as_deref(), p.page) {
                let known = places.get(&id).map(Vec::as_slice).unwrap_or_default();
                let next = Place::next(anchor, p.progress.clamp(0.0, 1.0), None, p.time, known.iter().map(|(_, p)| p));
                let row = format!("{id}/{device}");
                writes.push(Box::new(move |tx| tx.insert("places", &row, [("place", Cell::from(next.json()))]).map(drop)));
            }
        }
        if let Some(f) = k.finished {
            let (id, on) = (id.clone(), f.value);
            state.said.insert(format!("finished/{id}"), Said { book: id.clone(), what: on.to_string(), changed: f.time, ..Said::default() });
            writes.push(Box::new(move |tx| tx.set("books", &id, "finished", on).map(drop)));
        }
        for (bookmark, m) in k.highlights.into_iter().map(|m| (false, m)).chain(k.bookmarks.into_iter().map(|m| (true, m))) {
            if m.removed {
                state.said.insert(m.id.clone(), Said { book: id.clone(), changed: m.changed, gone: true, bookmark, ..Said::default() });
                writes.push(Box::new(move |tx| tx.delete("marks", &m.id).map(drop)));
                continue;
            }
            let was = held.get(&m.id);
            let anchor = if bookmark {
                anchor(epub.as_mut(), format, m.xp.as_deref(), m.page)
            } else {
                epub.as_mut().and_then(|e| range(e, m.pos0.as_deref()?, m.pos1.as_deref()?))
            };
            let Some(anchor) = anchor.or_else(|| was.map(|w| w.anchor.clone())) else { continue };
            let text: String = if bookmark { m.text.chars().take(120).collect() } else { m.text.clone() };
            let tint = if bookmark { "yellow" } else { tint(&m.color) };
            let made = was.map_or(m.made, |w| w.made);
            state.said.insert(m.id.clone(), Said { book: id.clone(), what: said(&anchor, &text, tint), changed: m.changed, gone: false, bookmark });
            let book = id.clone();
            writes.push(Box::new(move |tx| {
                let kind = if bookmark { "bookmark" } else { "highlight" };
                let mut fields: Vec<(&str, Cell)> =
                    vec![("book", book.into()), ("kind", kind.into()), ("anchor", anchor.into()), ("text", text.into()), ("progress", m.progress.into()), ("made", made.into())];
                if !bookmark {
                    fields.push(("tint", tint.into()));
                }
                tx.insert("marks", &m.id, fields).map(drop)
            }));
        }
        for (name, on) in k.shelves {
            let new = !shelves.contains_key(&name);
            if new && !on.value {
                continue;
            }
            let shelf = shelves.entry(name.clone()).or_insert_with(uuid).clone();
            let book = id.clone();
            writes.push(Box::new(move |tx| {
                if new {
                    tx.insert("shelves", &shelf, [("name", Cell::from(name)), ("made", on.time.into())])?;
                }
                let row = format!("{shelf}/{book}");
                if on.value { tx.insert("shelved", &row, [("shelf", Cell::from(shelf)), ("book", book.into())]).map(drop) } else { tx.delete("shelved", &row).map(drop) }
            }));
        }
    }
    if !writes.is_empty() {
        sync.write_durable(move |tx| writes.into_iter().try_for_each(|w| w(tx))).await?;
    }
    Ok(())
}

/// A place of KOReader's as Read's.
fn anchor(epub: Option<&mut Epub>, format: &str, xp: Option<&str>, page: Option<i64>) -> Option<String> {
    match (format, page) {
        ("pdf", Some(page)) => Some(format!("page:{}", page - 1)),
        _ => point(epub?, xp?),
    }
}

// The books ---------------------------------------------------------------------------------------

/// Fetches every book the Kindle doesn't have, the one read last first, and takes off it every book taken out of the
/// library.
async fn files(sync: &Sync, dir: &Path, books_dir: &Path, state: &mut State, outcome: &mut Outcome) -> Result<()> {
    let mut all = books(sync).await?;
    let ids: HashSet<&str> = all.iter().map(|b| b.id.as_str()).collect();
    let gone: Vec<String> = state.paths.keys().filter(|id| !ids.contains(id.as_str())).cloned().collect();
    for id in gone {
        if let Some(path) = state.paths.remove(&id) {
            remove_book(&books_dir.join(path));
            outcome.removed += 1;
        }
    }
    let read = places(sync).await?;
    all.sort_by_key(|b| std::cmp::Reverse(read.get(&b.id).and_then(|p| p.iter().map(|(_, p)| p.at).max()).unwrap_or(0)));
    let mut taken: HashSet<String> = state.paths.values().cloned().collect();
    for book in &all {
        if state.paths.get(&book.id).is_some_and(|p| books_dir.join(p).exists()) {
            continue;
        }
        let from = match sync.file(&book.id).await? {
            FileState::Here(path) => path,
            FileState::Remote { .. } => match sync.fetch(&book.id).await {
                Ok(path) => path,
                Err(aza_sync::Error::NoFile) => {
                    outcome.waiting += 1;
                    continue;
                }
                Err(e) => return Err(e.into()),
            },
            FileState::Waiting => {
                outcome.waiting += 1;
                continue;
            }
        };
        let name = state.paths.get(&book.id).cloned().unwrap_or_else(|| file_name(book, &taken));
        // It appears under its name only once it's whole.
        let part = books_dir.join(format!("{name}.part"));
        std::fs::copy(&from, &part)?;
        std::fs::rename(&part, books_dir.join(&name))?;
        taken.insert(name.clone());
        state.paths.insert(book.id.clone(), name);
        outcome.downloaded += 1;
        // Kept as each arrives, so a run cut short doesn't fetch it again; and here once, not twice.
        save(dir, state)?;
        let _ = sync.unload(&book.id).await;
    }
    Ok(())
}

// For the plugin ----------------------------------------------------------------------------------

fn said(anchor: &str, text: &str, tint: &str) -> String {
    format!("{anchor}\n{tint}\n{text}")
}

/// `library.json`: every book on the Kindle as KOReader would name its places.
async fn export(sync: &Sync, dir: &Path, books_dir: &Path, state: &mut State) -> Result<()> {
    let device = read_data::device(sync).await?;
    let (all, marks, places) = (books(sync).await?, marks(sync).await?, places(sync).await?);
    let names: HashMap<String, String> =
        sync.store().read(|db| db.query("SELECT id, ifnull(name, '') FROM shelves", (), |r| Ok((r.get(0)?, r.get(1)?)))).await?.into_iter().collect();
    let on: Vec<(String, String)> =
        sync.store().read(|db| db.query("SELECT ifnull(shelf, ''), ifnull(book, '') FROM shelved", (), |r| Ok((r.get(0)?, r.get(1)?)))).await?;
    let now = now();
    // When what's said of a thing last changed, by this Kindle's clock.
    let mut changed = |key: String, book: &str, what: String, bookmark: bool| -> Millis {
        let s = state.said.entry(key).or_insert_with(|| Said { changed: now, what: what.clone(), book: book.into(), ..Said::default() });
        if s.what != what || s.gone {
            // Always later than what the plugin has.
            *s = Said { changed: now.max(s.changed + 1), what, book: book.into(), gone: false, bookmark };
        }
        s.bookmark = bookmark;
        s.changed
    };

    let mut by_book: HashMap<&str, Vec<&Mark>> = HashMap::new();
    marks.iter().for_each(|m| by_book.entry(&m.book).or_default().push(m));
    let mut out = BTreeMap::new();
    for book in &all {
        let Some(path) = state.paths.get(&book.id) else { continue };
        let file = books_dir.join(path);
        let mut epub = if book.format == "epub" { Epub::open(&file).ok() } else { None };
        let (mut highlights, mut bookmarks) = (Vec::new(), Vec::new());
        for m in by_book.get(book.id.as_str()).into_iter().flatten() {
            let changed = changed(m.id.clone(), &book.id, said(&m.anchor, &m.text, &m.tint), m.bookmark);
            let mut v = json!({"id": m.id, "text": m.text, "progress": m.progress, "made": m.made, "changed": changed, "removed": false});
            if m.bookmark {
                locate(&mut v, &book.format, &m.anchor, epub.as_mut());
                bookmarks.push(v);
            } else {
                v["color"] = color(&m.tint).into();
                if let Some((a, b)) = epub.as_mut().and_then(|e| xp_range(e, &m.anchor)) {
                    (v["pos0"], v["pos1"]) = (a.into(), b.into());
                }
                highlights.push(v);
            }
        }
        let finished = changed(format!("finished/{}", book.id), &book.id, book.finished.to_string(), false);
        let shelves: BTreeMap<&str, Value> = names
            .iter()
            .map(|(id, name)| (name.as_str(), on.iter().any(|(s, b)| s == id && *b == book.id)))
            .map(|(name, value)| (name, json!({"value": value})))
            .collect();
        let mut entry = json!({"path": file.to_string_lossy(), "format": book.format, "title": book.title, "author": book.author,
            "finished": {"value": book.finished, "time": finished}, "highlights": highlights, "bookmarks": bookmarks, "shelves": shelves});
        // Only another device's place: KOReader knows its own.
        let own = places.get(&book.id).map(Vec::as_slice).unwrap_or_default();
        let list: Vec<Place> = own.iter().map(|(_, p)| p.clone()).collect();
        if let Some(k) = place::shown(&list).filter(|&k| own[k].0 != device) {
            let p = &list[k];
            let mut v = json!({"progress": p.progress, "time": changed(format!("place/{}", book.id), &book.id, format!("{} {}", p.at, p.anchor), false)});
            locate(&mut v, &book.format, &p.anchor, epub.as_mut());
            // No nulls: KOReader's JSON reads them as a sentinel, not nil.
            entry["place"] = v;
        }
        out.insert(book.id.clone(), entry);
    }
    // Marks removed elsewhere, for the plugin to take off.
    let here: HashSet<&str> = marks.iter().map(|m| m.id.as_str()).collect();
    for (id, s) in state.said.iter_mut().filter(|(id, _)| !id.contains('/')) {
        if here.contains(id.as_str()) {
            continue;
        }
        if !s.gone {
            (s.gone, s.changed) = (true, now.max(s.changed + 1));
        }
        if let Some(entry) = out.get_mut(&s.book) {
            let list = entry[if s.bookmark { "bookmarks" } else { "highlights" }].as_array_mut().expect("a list");
            list.push(json!({"id": id, "text": "", "progress": 0.0, "made": s.changed, "changed": s.changed, "removed": true}));
        }
    }
    let library = json!({"books": out, "shelves": names.values().collect::<Vec<_>>(), "synced": now});
    atomic(&dir.join("library.json"), &serde_json::to_vec(&library)?)
}

/// A place's anchor as KOReader's: `xp` in an EPUB, `page` (from 1) in a PDF.
fn locate(v: &mut Value, format: &str, anchor: &str, epub: Option<&mut Epub>) {
    if format == "pdf" {
        if let Some(n) = anchor.strip_prefix("page:").and_then(|n| n.split(':').next()).and_then(|n| n.parse::<i64>().ok()) {
            v["page"] = (n + 1).into();
        }
    } else if let Some((a, _)) = epub.and_then(|e| xp_range(e, anchor)) {
        v["xp"] = a.into();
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
    let clean: String = book.title.chars().map(|c| if "/\\:*?\"<>|".contains(c) || c.is_control() { '_' } else { c }).collect();
    let clean: String = clean.trim().trim_start_matches('.').chars().take(96).collect();
    let stem = if clean.is_empty() { book.id.chars().take(16).collect() } else { clean };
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
    let tmp: PathBuf = path.with_extension("tmp");
    std::fs::write(&tmp, bytes)?;
    std::fs::rename(&tmp, path)?;
    Ok(())
}

fn uuid() -> String {
    let b: [u8; 16] = aza::crypto::random();
    let h = hex::encode([&b[..6], &[(b[6] & 0x0f) | 0x40], &b[7..8], &[(b[8] & 0x3f) | 0x80], &b[9..]].concat());
    format!("{}-{}-{}-{}-{}", &h[..8], &h[8..12], &h[12..16], &h[16..20], &h[20..32])
}

#[cfg(test)]
mod tests {
    use super::*;
    use aza_sync::fake::{Fault, Node};
    use std::io::Write;

    const WHO: &str = "ab";

    fn epub() -> Vec<u8> {
        let mut z = zip::ZipWriter::new(std::io::Cursor::new(Vec::new()));
        for (name, text) in [
            ("META-INF/container.xml", r#"<container><rootfiles><rootfile full-path="b.opf"/></rootfiles></container>"#),
            ("b.opf", r#"<package><manifest><item id="a" href="a.xhtml"/><item id="b" href="b.xhtml"/></manifest><spine><itemref idref="a"/><itemref idref="b"/></spine></package>"#),
            ("a.xhtml", "<html><head><title>x</title></head><body><p>First words.</p></body></html>"),
            ("b.xhtml", "<html><head><title>x</title></head><body><h2>Two</h2><p>The crossing took eleven minutes.</p><p>Then it was morning.</p></body></html>"),
        ] {
            z.start_file(name, zip::write::SimpleFileOptions::default()).unwrap();
            z.write_all(text.as_bytes()).unwrap();
        }
        z.finish().unwrap().into_inner()
    }

    fn folder(name: &str) -> PathBuf {
        let p = std::env::temp_dir().join(format!("readsync-{}-{name}", std::process::id()));
        let _ = std::fs::remove_dir_all(&p);
        std::fs::create_dir_all(&p).unwrap();
        p
    }

    fn library(dir: &Path) -> Value {
        read(&dir.join("library.json")).unwrap()
    }

    #[tokio::test]
    async fn a_phone_and_a_kindle() {
        let (root, node) = (folder("both"), Node::new(now() as u64, 1 << 23));
        let phone = read_data::open(Some(&root.join("phone")), Fetch::Always).unwrap();
        let log = node.client(1);
        let id = phone.add_file(&{ let p = root.join("in.epub"); std::fs::write(&p, epub()).unwrap(); p }).await.unwrap();
        let device = read_data::device(&phone).await.unwrap();
        let at = |anchor: &str, progress: f64, known: &[Place]| Place::next(anchor.into(), progress, None, now(), known);
        let first = at("epubcfi(/6/4!/4/4/1:4)", 0.4, &[]);
        phone.write({ let (id, device, first) = (id.clone(), device.clone(), first.clone()); move |tx| {
            tx.insert("books", &id, [("title", "Lantern: Road".into()), ("format", "epub".into()), ("file", id.as_str().into())])?;
            tx.insert("places", &format!("{id}/{device}"), [("place", first.json().into())])?;
            tx.insert("marks", "m1", [("book", id.as_str().into()), ("kind", "highlight".into()), ("anchor", "epubcfi(/6/4!/4/4/1,:4,:12)".into()), ("tint", "pink".into()), ("text", "crossing".into())])
        }}).await.unwrap();
        phone.once(WHO, log.clone()).await.unwrap();

        // The Kindle gets the book, opens where the phone left it, with the highlight in KOReader's red.
        let (state, books) = (root.join("state"), root.join("books"));
        let kindle = node.client(2);
        assert_eq!(with(&state, &books, WHO, kindle.clone()).await.unwrap().downloaded, 1);
        assert_eq!(std::fs::read(books.join("Lantern_ Road.epub")).unwrap(), epub());
        let l = library(&state);
        let b = &l["books"][&id];
        assert_eq!(b["place"]["xp"], "/body/DocFragment[2]/body/p[1]/text().4");
        assert_eq!((&b["highlights"][0]["pos0"], &b["highlights"][0]["pos1"], &b["highlights"][0]["color"]),
            (&json!("/body/DocFragment[2]/body/p[1]/text().4"), &json!("/body/DocFragment[2]/body/p[1]/text().12"), &json!("red")));

        // Read on, marked, shelved and finished on the Kindle, without a network; then the network is back.
        std::fs::write(state.join("outbox.json"), json!({"books": {&id: {
            "place": {"xp": "/body/DocFragment[2]/body/p[2]/text().5", "progress": 0.8, "time": now()},
            "finished": {"value": true, "time": now()},
            "highlights": [{"id": "k1", "pos0": "/body/DocFragment[2]/body/p[2]/text().12", "pos1": "/body/DocFragment[2]/body/p[2]/text().19", "text": "morning", "color": "blue", "progress": 0.8, "made": 5, "changed": 6, "removed": false},
                           {"id": "m1", "changed": 7, "removed": true}],
            "bookmarks": [], "shelves": {"By the sea": {"value": true, "time": 9}}}}}).to_string()).unwrap();
        kindle.fault(Fault::Away);
        assert!(with(&state, &books, WHO, kindle.clone()).await.is_err());
        assert!(!state.join("outbox.json").exists() && !state.join("outbox.taking.json").exists());
        kindle.fault(Fault::None);
        with(&state, &books, WHO, kindle.clone()).await.unwrap();
        phone.once(WHO, log.clone()).await.unwrap();
        let see = |sql: &'static str| phone.store().read(move |db| db.query(sql, (), |r| r.get::<_, String>(0)));
        assert_eq!(see("SELECT id || ' ' || anchor || ' ' || tint FROM marks").await.unwrap(), ["k1 epubcfi(/6/4!/4/6/1,:12,:19) blue"]);
        assert_eq!(see("SELECT name FROM shelves JOIN shelved ON shelves.id = shelf").await.unwrap(), ["By the sea"]);
        assert_eq!(see("SELECT CAST(finished AS TEXT) FROM books").await.unwrap(), ["1"]);
        let all: Vec<Place> = see("SELECT place FROM places").await.unwrap().iter().filter_map(|j| Place::from_json(j)).collect();
        assert_eq!(all[place::shown(&all).unwrap()].anchor, "epubcfi(/6/4!/4/6/1:5)");
        // Its own place isn't offered back to it, and its mark isn't newer than it is.
        let l = library(&state);
        assert!(l["books"][&id]["place"].is_null());
        assert_eq!(l["books"][&id]["highlights"][0]["changed"], 6);

        // The phone takes the Kindle's highlight off and the book out of the library.
        phone.write(|tx| tx.delete("marks", "k1")).await.unwrap();
        phone.once(WHO, log.clone()).await.unwrap();
        with(&state, &books, WHO, kindle.clone()).await.unwrap();
        let gone = library(&state)["books"][&id]["highlights"].as_array().unwrap().iter().find(|h| h["id"] == "k1").cloned().unwrap();
        assert!(gone["removed"] == true && gone["changed"].as_i64().unwrap() > 6);
        phone.write({ let id = id.clone(); move |tx| tx.delete("books", &id) }).await.unwrap();
        phone.once(WHO, log.clone()).await.unwrap();
        assert_eq!(with(&state, &books, WHO, kindle).await.unwrap().removed, 1);
        assert_eq!(std::fs::read_dir(&books).unwrap().count(), 0);
        let _ = std::fs::remove_dir_all(root);
    }
}
