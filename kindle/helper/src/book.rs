//! Read's records (`Shared/Core/Book.swift`), field for field, and how two copies merge: each detail from whichever
//! set it later, every highlight and bookmark from both. Fields this build doesn't know are kept as they came.

use std::collections::BTreeMap;

use serde::{Deserialize, Deserializer, Serialize};
use serde_json::{Map, Value};

/// Milliseconds since 1970, as Read writes times.
pub type Millis = i64;

fn millis<'de, D: Deserializer<'de>>(d: D) -> Result<Millis, D::Error> {
    Ok(f64::deserialize(d)?.round() as Millis)
}

pub fn now() -> Millis {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_millis() as Millis).unwrap_or(0)
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Stamped<T> {
    pub value: T,
    #[serde(deserialize_with = "millis")]
    pub time: Millis,
}

impl<T: Clone + PartialEq> Stamped<T> {
    pub fn merged(&self, other: &Self) -> Self {
        if other.time > self.time { other.clone() } else { self.clone() }
    }
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Place {
    /// An EPUB CFI, or `page:12` (from 0) in a PDF.
    pub anchor: String,
    pub progress: f64,
    #[serde(skip_serializing_if = "Option::is_none", default)]
    pub chapter: Option<String>,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Highlight {
    pub id: String,
    pub anchor: String,
    pub text: String,
    pub tint: String,
    pub progress: f64,
    #[serde(deserialize_with = "millis")]
    pub made: Millis,
    #[serde(deserialize_with = "millis")]
    pub changed: Millis,
    #[serde(default)]
    pub removed: bool,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Bookmark {
    pub id: String,
    pub anchor: String,
    pub text: String,
    pub progress: f64,
    #[serde(deserialize_with = "millis")]
    pub made: Millis,
    #[serde(deserialize_with = "millis")]
    pub changed: Millis,
    #[serde(default)]
    pub removed: bool,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Book {
    pub id: String,
    pub format: String,
    pub size: i64,
    #[serde(deserialize_with = "millis")]
    pub added: Millis,
    pub title: Stamped<String>,
    pub author: Stamped<String>,
    pub cover: Stamped<Option<String>>,
    pub place: Stamped<Option<Place>>,
    pub finished: Stamped<bool>,
    pub removed: Stamped<bool>,
    #[serde(default)]
    pub highlights: Vec<Highlight>,
    #[serde(default)]
    pub bookmarks: Vec<Bookmark>,
    #[serde(default)]
    pub shelves: BTreeMap<String, Stamped<bool>>,
    #[serde(skip_serializing_if = "Option::is_none", default)]
    pub language: Option<String>,
    #[serde(flatten)]
    pub other: Map<String, Value>,
}

impl Book {
    pub fn merged(&self, other: &Book) -> Book {
        let mut out = self.clone();
        out.added = self.added.min(other.added);
        out.title = self.title.merged(&other.title);
        out.author = self.author.merged(&other.author);
        out.cover = self.cover.merged(&other.cover);
        out.place = self.place.merged(&other.place);
        out.finished = self.finished.merged(&other.finished);
        out.removed = self.removed.merged(&other.removed);
        out.language = self.language.clone().or_else(|| other.language.clone());
        out.highlights = union(&self.highlights, &other.highlights, |h| (&h.id, h.changed));
        out.bookmarks = union(&self.bookmarks, &other.bookmarks, |b| (&b.id, b.changed));
        for (id, s) in &other.shelves {
            let merged = match out.shelves.get(id) {
                Some(mine) => mine.merged(s),
                None => s.clone(),
            };
            out.shelves.insert(id.clone(), merged);
        }
        for (k, v) in &other.other {
            out.other.entry(k.clone()).or_insert_with(|| v.clone());
        }
        out
    }
}

/// Every item from both, the later-changed copy of each, ordered by ID.
fn union<T: Clone>(a: &[T], b: &[T], key: impl Fn(&T) -> (&String, Millis)) -> Vec<T> {
    let mut by_id: BTreeMap<String, T> = BTreeMap::new();
    for item in a.iter().chain(b) {
        let (id, changed) = key(item);
        match by_id.get(id) {
            Some(held) if key(held).1 >= changed => {}
            _ => {
                by_id.insert(id.clone(), item.clone());
            }
        }
    }
    by_id.into_values().collect()
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Shelf {
    pub id: String,
    pub name: Stamped<String>,
    #[serde(deserialize_with = "millis")]
    pub made: Millis,
    pub removed: Stamped<bool>,
    #[serde(flatten)]
    pub other: Map<String, Value>,
}

impl Shelf {
    pub fn merged(&self, other: &Shelf) -> Shelf {
        let mut out = self.clone();
        out.made = self.made.min(other.made);
        out.name = self.name.merged(&other.name);
        out.removed = self.removed.merged(&other.removed);
        out
    }

    pub fn merge_all(a: &[Shelf], b: &[Shelf]) -> Vec<Shelf> {
        let mut by_id: BTreeMap<String, Shelf> = BTreeMap::new();
        for s in a.iter().chain(b) {
            let merged = match by_id.get(&s.id) {
                Some(held) => held.merged(s),
                None => s.clone(),
            };
            by_id.insert(s.id.clone(), merged);
        }
        let mut out: Vec<Shelf> = by_id.into_values().collect();
        out.sort_by(|x, y| (x.made, &x.id).cmp(&(y.made, &y.id)));
        out
    }
}

/// A record as Read writes it: JSON with sorted keys, slashes as they are, times in whole milliseconds.
pub fn encode<T: Serialize>(value: &T) -> Vec<u8> {
    // serde_json's maps are sorted, so going through a Value sorts every object's keys.
    serde_json::to_vec(&serde_json::to_value(value).expect("records serialize")).expect("values serialize")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_record_reads_and_writes_back_the_same() {
        let json = r#"{"added":1763959123719,"author":{"time":1763959123719,"value":"Isaac Asimov"},"bookmarks":[],"cover":{"time":1763959123719,"value":null},"finished":{"time":1763959123719,"value":false},"format":"epub","highlights":[{"anchor":"epubcfi(/6/4!/4/2,/1:0,/1:5)","changed":1,"id":"a","made":1,"progress":0.5,"removed":false,"text":"Hello","tint":"yellow"}],"id":"05ed","language":"en-US","place":{"time":1763959123719,"value":{"anchor":"epubcfi(/6/4!/4/2/1:0)","progress":0.25}},"removed":{"time":1763959123719,"value":false},"shelves":{},"size":3718571,"title":{"time":1763959123719,"value":"Second Foundation"},"zfuture":7}"#;
        let book: Book = serde_json::from_str(json).unwrap();
        assert_eq!(String::from_utf8(encode(&book)).unwrap(), json);
    }

    #[test]
    fn merging_takes_each_detail_from_whichever_set_it_later() {
        let json = r#"{"added":5,"author":{"time":1,"value":"A"},"cover":{"time":1,"value":null},"finished":{"time":1,"value":false},"format":"epub","id":"x","place":{"time":1,"value":null},"removed":{"time":1,"value":false},"size":1,"title":{"time":1,"value":"T"}}"#;
        let a: Book = serde_json::from_str(json).unwrap();
        let mut b = a.clone();
        b.finished = Stamped { value: true, time: 9 };
        b.added = 2;
        let m = a.merged(&b);
        assert!(m.finished.value);
        assert_eq!(m.added, 2);
        assert_eq!(b.merged(&a), m);
    }
}
