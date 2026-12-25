//! What Read kept before aza-sync. Every detail of a record carried its own time, so copies merge exactly as they did. To
//! be deleted once every device has moved.
//!
//! | Old | New |
//! |---|---|
//! | item `books/<sha256>`, `records/<sha256>.json` | `books`; its marks in `marks`, its shelves in `shelved`, its place in `places/<sha256>/old` |
//! | item `shelves`, `shelves.json` | `shelves` |
//! | `files/<sha256>` | [`files`], for `bring_files` |
//!
//! The Kindle kept the same files in the same shape.

use std::path::{Path, PathBuf};

use aza_sync::{Error, Import, Item, Old, Result, Value};
use serde_json::Value as Json;

use crate::Place;

pub fn item(i: &Item<'_>, out: &mut Import<'_>) -> Result<()> {
    match i.name {
        "shelves" => shelves(&parse(i.data)?, out),
        n if n.starts_with("books/") => book(&parse(i.data)?, out),
        n => Err(Error::App(format!("nothing in Read is called {n}"))),
    }
}

/// What the app before this one left in its folder. A record that can't be read costs only itself: its item in the
/// account, or another device, may still have it.
pub fn local(folder: &Path, out: &mut Import<'_>) -> Result<()> {
    for path in names(&folder.join("records"))?.into_iter().filter(|p| p.extension().is_some_and(|e| e == "json")) {
        if let Some(b) = std::fs::read(&path).ok().and_then(|b| parse(&b).ok()).filter(|b| b["id"].is_string()) {
            book(&b, out)?;
        }
    }
    match std::fs::read(folder.join("shelves.json")).ok().and_then(|b| parse(&b).ok()) {
        Some(all) => shelves(&all, out),
        None => Ok(()),
    }
}

/// The books and covers in the folder, each named by its hash.
pub fn files(folder: &Path) -> Result<Vec<PathBuf>> {
    let hash = |p: &PathBuf| p.file_name().and_then(|n| n.to_str()).is_some_and(|n| n.len() == 64 && n.bytes().all(|b| b.is_ascii_hexdigit()));
    Ok(names(&folder.join("files"))?.into_iter().filter(hash).collect())
}

fn names(folder: &Path) -> Result<Vec<PathBuf>> {
    match std::fs::read_dir(folder) {
        Ok(all) => {
            let mut out: Vec<PathBuf> = all.filter_map(|e| Some(e.ok()?.path())).collect();
            out.sort();
            Ok(out)
        }
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(vec![]),
        Err(e) => Err(Error::App(format!("{}: {e}", folder.display()))),
    }
}

fn parse(b: &[u8]) -> Result<Json> {
    serde_json::from_slice(b).map_err(Error::app)
}

/// Milliseconds since 1970, as Read wrote them.
fn millis(j: &Json) -> u64 {
    j.as_f64().map_or(1, |n| n.round().max(1.0) as u64)
}

fn column(j: &Json) -> Value {
    match j {
        Json::Null => Value::Null,
        Json::Bool(b) => (*b).into(),
        Json::Number(n) => n.as_i64().map_or_else(|| n.as_f64().into(), Value::Int),
        Json::String(s) => s.as_str().into(),
        parts => parts.to_string().into(),
    }
}

fn list(j: &Json) -> &[Json] {
    j.as_array().map_or(&[], Vec::as_slice)
}

fn id(j: &Json) -> Result<&str> {
    j["id"].as_str().filter(|s| !s.is_empty()).ok_or_else(|| Error::App("a record without an ID".into()))
}

fn book(b: &Json, out: &mut Import<'_>) -> Result<()> {
    let own = id(b)?;
    let added = millis(&b["added"]);
    let (removed, changed) = (b["removed"]["value"] == true, millis(&b["removed"]["time"]).max(added));
    // Put back after it was taken out: all of it as of then, or another copy's removal would cover what's older.
    let back = if removed { 1 } else { changed };
    let at = |field: &str| Old::At(millis(&b[field]["time"]).max(back));
    let mut r = out.record("books", own);
    r.at(Old::At(added.max(back)));
    for field in ["format", "size", "language"] {
        if !b[field].is_null() {
            r.value(field, column(&b[field]));
        }
    }
    r.value("added", added as i64).value("file", own);
    for field in ["title", "author", "finished", "cover"] {
        r.at(at(field)).value(field, column(&b[field]["value"]));
    }
    // It's there since it was added or put back, however late it was read in: another copy's removal stands over that.
    r.made(Old::At(if removed { added } else { changed }));
    if removed {
        r.deleted(Old::At(changed));
    }
    drop(r);

    let p = &b["place"]["value"];
    if !p.is_null() {
        let time = millis(&b["place"]["time"]);
        let place = Place {
            anchor: p["anchor"].as_str().unwrap_or("").into(),
            at: time as i64,
            chapter: p["chapter"].as_str().map(String::from),
            knew: 0,
            progress: p["progress"].as_f64().unwrap_or(0.0).clamp(0.0, 1.0),
        };
        out.record("places", &format!("{own}/old")).at(Old::At(time)).value("place", place.json());
    }
    for (kind, all) in [("highlight", &b["highlights"]), ("bookmark", &b["bookmarks"])] {
        for m in list(all) {
            let Ok(mark) = id(m) else { continue };
            let at = Old::At(millis(&m["changed"]));
            let mut r = out.record("marks", mark);
            r.at(at).value("book", own).value("kind", kind);
            for field in ["anchor", "text", "tint", "progress", "made"] {
                if !m[field].is_null() {
                    r.value(field, column(&m[field]));
                }
            }
            if m["removed"] == true {
                r.made(at).deleted(at);
            }
        }
    }
    for (shelf, on) in b["shelves"].as_object().into_iter().flatten() {
        let at = Old::At(millis(&on["time"]));
        let mut r = out.record("shelved", &format!("{shelf}/{own}"));
        r.at(at).value("shelf", shelf.as_str()).value("book", own);
        if on["value"] != true {
            r.made(at).deleted(at);
        }
    }
    Ok(())
}

fn shelves(all: &Json, out: &mut Import<'_>) -> Result<()> {
    for s in list(all) {
        let Ok(own) = id(s) else { continue };
        let made = millis(&s["made"]);
        let (removed, changed) = (s["removed"]["value"] == true, millis(&s["removed"]["time"]).max(made));
        let back = if removed { 1 } else { changed };
        let mut r = out.record("shelves", own);
        r.at(Old::At(made.max(back))).value("made", made as i64);
        r.at(Old::At(millis(&s["name"]["time"]).max(back))).value("name", s["name"]["value"].as_str().unwrap_or(""));
        r.made(Old::At(if removed { made } else { changed }));
        if removed {
            r.deleted(Old::At(changed));
        }
    }
    Ok(())
}
