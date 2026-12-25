//! A library of books, and what was read and marked in them.
//!
//! | Collection | ID | Holds |
//! |---|---|---|
//! | `books` | its file's SHA-256 | what it is, whether it's finished, its cover and its file |
//! | `places` | `<book>/<device>` | where that device is in it: [`Place`] |
//! | `marks` | a UUID | a highlight or a bookmark |
//! | `shelves` | a UUID | a shelf's name |
//! | `shelved` | `<shelf>/<book>` | that the book is on it |

pub mod import;
pub mod place;

use std::path::Path;

use aza_store::{Options, Schema as Tables};
use aza_sync::{Collection, FileState, Schema};

pub use aza_sync::{Error, Fetch, Result, Sync};
pub use place::Place;

/// Everything Read keeps, and the tables of this device alone. `covers`: whether they come by themselves; a Kindle makes its
/// own.
pub fn schema(covers: Fetch) -> Schema {
    Schema::new([
        ["format", "size", "title", "author", "language", "finished"]
            .into_iter()
            .fold(Collection::new("books"), Collection::value)
            .min("added")
            .file("cover", covers)
            .file("file", Fetch::OnDemand),
        // Each device's own, so none replaces another's: `place::shown` says which stands.
        Collection::new("places").value("place"),
        // `kind`: highlight or bookmark.
        ["book", "kind", "anchor", "text", "tint", "progress", "made"].into_iter().fold(Collection::new("marks"), Collection::value),
        Collection::new("shelves").value("name").min("made"),
        Collection::new("shelved").value("shelf").value("book"),
    ])
    .local(&["CREATE TABLE own (key TEXT PRIMARY KEY, value TEXT) STRICT", "CREATE INDEX marks_book ON marks(book)"])
}

/// Opens the library in a folder; nil keeps it in memory, for previews.
pub fn open(folder: Option<&Path>, covers: Fetch) -> Result<Sync> {
    let tables = Tables::keep(&[]);
    let Some(folder) = folder else { return Ok(Sync::open(Options::memory(tables), schema(covers))) };
    std::fs::create_dir_all(folder).map_err(Error::app)?;
    Ok(Sync::open(Options::new(folder.join("store.sqlite"), tables), schema(covers).files(folder.join("files"))))
}

/// This device's name in `places`: made once, and never one that a person's name could be read from.
pub async fn device(sync: &Sync) -> Result<String> {
    let key = "device";
    let held = sync.store().read(move |db| db.one("SELECT value FROM own WHERE key = ?1", (key,), |r| r.get::<_, String>(0))).await?;
    if let Some(held) = held {
        return Ok(held);
    }
    Ok(sync
        .store()
        .write(move |tx| {
            tx.run("INSERT OR IGNORE INTO own VALUES (?1, lower(hex(randomblob(8))))", (key,))?;
            Ok(tx.one("SELECT value FROM own WHERE key = ?1", (key,), |r| r.get::<_, String>(0))?.unwrap_or_default())
        })
        .await?)
}

/// Gives the account the books and covers an older version left in a folder, each by its hash. Those it has already are
/// passed over, so it can be cut short and run again. Answers how many it gave.
pub async fn bring_files(sync: &Sync, folder: &Path) -> Result<usize> {
    let mut count = 0;
    for path in import::files(folder)? {
        let name = path.file_name().and_then(|n| n.to_str()).unwrap_or("").to_string();
        // Only what a book still names: the rest was taken out of the library.
        let wanted = sync
            .store()
            .read({
                let name = name.clone();
                move |db| db.one("SELECT 1 FROM books WHERE file = ?1 OR cover = ?1", (name,), |r| r.get::<_, i64>(0))
            })
            .await?;
        if wanted.is_none() || matches!(sync.file(&name).await?, FileState::Here(_)) {
            continue;
        }
        // A file that isn't what its name says is damaged: another device may have it whole.
        if sync.add_file(&path).await? == name {
            count += 1;
        }
    }
    Ok(count)
}
