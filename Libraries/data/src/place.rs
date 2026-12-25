//! Where a reader is in a book, when each device says for itself.

use serde::{Deserialize, Serialize};

/// Where one device is.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Place {
    /// An EPUB CFI, or `page:12` (from 0) in a PDF. Empty when only the progress is known.
    pub anchor: String,
    /// When it got there, in ms since 1970; always later than every place it knew of, whatever its clock says.
    pub at: i64,
    #[serde(skip_serializing_if = "Option::is_none", default)]
    pub chapter: Option<String>,
    /// The latest `at` of any device's place it had seen by then: it went on from there.
    pub knew: i64,
    /// From 0 to 1, through the whole book.
    pub progress: f64,
}

impl Place {
    /// The next place on a device that knows of `all`.
    pub fn next<'a>(anchor: String, progress: f64, chapter: Option<String>, now: i64, all: impl IntoIterator<Item = &'a Place>) -> Place {
        let knew = all.into_iter().map(|p| p.at).max().unwrap_or(0);
        Place { anchor, at: now.max(knew + 1), chapter, knew, progress }
    }

    pub fn from_json(json: &str) -> Option<Place> {
        serde_json::from_str(json).ok()
    }

    pub fn json(&self) -> String {
        serde_json::to_string(self).expect("a place is JSON")
    }
}

/// Which of a book's places stands.
///
/// One that went on from another replaces it, further on or back. Of two that knew nothing of each other, the one
/// further on stands: a tablet that was in a drawer, opened at an old page and turned once, moves nobody back.
pub fn shown(all: &[Place]) -> Option<usize> {
    let replaced = |q: &Place| all.iter().any(|p| p.knew >= q.at && q.knew < p.at);
    let order = |a: &Place, b: &Place| a.progress.total_cmp(&b.progress).then(a.at.cmp(&b.at)).then_with(|| a.anchor.cmp(&b.anchor));
    (0..all.len()).filter(|&k| !replaced(&all[k])).max_by(|&a, &b| order(&all[a], &all[b]))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn at(progress: f64, at: i64, knew: i64) -> Place {
        Place { anchor: format!("page:{}", (progress * 100.0) as i64), at, chapter: None, knew, progress }
    }

    #[test]
    fn a_device_from_a_drawer_moves_nobody_back() {
        // The phone read to 60%. The tablet, still at 20% and without a network, turned a page later than that.
        let all = [at(0.6, 1000, 500), at(0.21, 9000, 400)];
        assert_eq!(shown(&all), Some(0));
        // Told of it, the phone reads on, and is ahead of both.
        let next = Place::next("page:61".into(), 0.61, None, 9500, &all);
        assert_eq!(shown(&[next, all[1].clone()]), Some(0));
    }

    #[test]
    fn going_back_on_purpose_stands() {
        let phone = at(0.6, 1000, 0);
        // The tablet knew, and went back to the start.
        let tablet = Place::next("page:0".into(), 0.0, None, 2000, [&phone]);
        assert_eq!(shown(&[phone, tablet]), Some(1));
    }

    #[test]
    fn a_clock_that_is_slow_loses_nothing() {
        let phone = at(0.4, 5000, 0);
        let kindle = Place::next("page:45".into(), 0.45, None, 100, [&phone]);
        assert!(kindle.at > phone.at);
        assert_eq!(shown(&[phone, kindle]), Some(1));
    }
}
