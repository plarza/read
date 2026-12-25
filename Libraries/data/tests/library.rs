//! A few devices with one account: old data brought over, and what each does while the others aren't looking.

use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::sync::atomic::{AtomicU64, Ordering};

use aza_store::{Options, Schema as Tables};
use aza_sync::fake::{Client, Fault, Node};
use aza_sync::{Limits, Sync};
use read_data::{Fetch, Place, bring_files, import, place, schema};
use serde_json::{Value as Json, json};

const NOW: u64 = 1_766_000_000_000;

struct Folder(PathBuf);

impl Folder {
    fn new() -> Folder {
        static N: AtomicU64 = AtomicU64::new(0);
        let p = std::env::temp_dir().join(format!("read-data-{}-{}", std::process::id(), N.fetch_add(1, Ordering::Relaxed)));
        std::fs::create_dir_all(p.join("records")).unwrap();
        std::fs::create_dir_all(p.join("files")).unwrap();
        Folder(p)
    }
}

impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

struct Device {
    sync: Sync,
    log: Client,
    folder: Folder,
}

impl Device {
    async fn new(node: &Node, id: u8) -> Device {
        let folder = Folder::new();
        let sync = Sync::open_with(Options::new(folder.0.join("store.sqlite"), Tables::keep(&[])), schema(Fetch::Always).files(folder.0.join("new")), Limits::default(), Arc::new(|| NOW));
        sync.importer(import::item).await.unwrap();
        Device { sync, log: node.client(id), folder }
    }

    async fn updated(node: &Node, id: u8, old: &Path) -> Device {
        let d = Device::new(node, id).await;
        let from = old.to_owned();
        assert!(d.sync.import_local("before-sync", move |out| import::local(&from, out)).await.unwrap());
        d
    }

    async fn sync(&self) {
        self.sync.once("ab", self.log.clone()).await.unwrap(); // records, then files
    }

    async fn see(&self, sql: &'static str) -> Vec<String> {
        self.sync.store().read(move |db| db.query(sql, (), |r| r.get::<_, Option<String>>(0).map(Option::unwrap_or_default))).await.unwrap()
    }

    async fn places(&self) -> Vec<Place> {
        self.see("SELECT place FROM places ORDER BY id").await.iter().filter_map(|j| Place::from_json(j)).collect()
    }

    /// Turns to a page, knowing what this device knows.
    async fn read(&self, book: &str, progress: f64, now: u64) {
        let name = read_data::device(&self.sync).await.unwrap();
        let next = Place::next(format!("page:{progress}"), progress, None, now as i64, &self.places().await);
        let id = format!("{book}/{name}");
        self.sync.write_quietly(move |tx| tx.insert("places", &id, [("place", next.json().into())])).await.unwrap();
    }

    async fn shown(&self) -> f64 {
        let all = self.places().await;
        all[place::shown(&all).unwrap()].progress
    }
}

fn stamped(value: Json, time: u64) -> Json {
    json!({"value": value, "time": time})
}

fn record(id: &str, title: &str, time: u64, progress: f64, marks: &[(&str, u64, bool)]) -> Json {
    let highlights: Vec<Json> = marks
        .iter()
        .map(|(m, changed, removed)| json!({"id": m, "anchor": "epubcfi(/6/4!/4/2,/1:0,/1:9)", "text": m, "tint": "blue", "progress": 0.2, "made": 5, "changed": changed, "removed": removed}))
        .collect();
    json!({"id": id, "format": "epub", "size": 100, "added": 10, "language": "en", "title": stamped(title.into(), time), "author": stamped("Mira Fenwick".into(), 10),
        "cover": stamped(Json::Null, 10), "place": stamped(json!({"anchor": "epubcfi(/6/8!/4/2/1:0)", "progress": progress, "chapter": "Four"}), time),
        "finished": stamped(false.into(), 10), "removed": stamped(false.into(), 10), "highlights": highlights, "bookmarks": [], "shelves": {"s1": stamped(true.into(), time)}})
}

fn put(f: &Folder, r: &Json) {
    std::fs::write(f.0.join("records").join(format!("{}.json", r["id"].as_str().unwrap())), r.to_string()).unwrap();
}

fn hash(n: u8) -> String {
    format!("{n:02x}").repeat(32)
}

#[tokio::test]
async fn two_old_devices_and_the_account_become_one_library() {
    let node = Node::new(NOW, 1 << 23);
    let (one, two) = (hash(1), hash(2));
    // The account has an older copy of the first book; the phone changed its title and marked it since, and never synced
    // that. The Mac has a mark of its own, removed one the phone still has, and read further, later.
    node.item(&format!("books/{one}"), record(&one, "Lantern", 100, 0.1, &[("both", 100, false)]).to_string().as_bytes());
    node.item("shelves", json!([{"id": "s1", "name": stamped("By the sea".into(), 50), "made": 50, "removed": stamped(false.into(), 50)}]).to_string().as_bytes());
    let (phone, mac) = (Folder::new(), Folder::new());
    put(&phone, &record(&one, "Lantern Road", 300, 0.3, &[("both", 100, false), ("phone", 300, false)]));
    put(&mac, &record(&one, "Lantern", 100, 0.6, &[("both", 400, true), ("mac", 350, false)]));
    let mut r = record(&one, "Lantern", 100, 0.6, &[("both", 400, true), ("mac", 350, false)]);
    r["place"]["time"] = 500.into();
    put(&mac, &r);
    // A book only the phone has; a record cut off half way; one that isn't a book's.
    put(&phone, &record(&two, "Tide Tables", 200, 0.0, &[]));
    std::fs::write(phone.0.join("records/cut.json"), &record(&two, "x", 1, 0.0, &[]).to_string()[..80]).unwrap();
    std::fs::write(phone.0.join("records/other.json"), "[1, 2]").unwrap();

    let (a, b, c) = (Device::updated(&node, 1, &phone.0).await, Device::updated(&node, 2, &mac.0).await, Device::new(&node, 3).await);
    for d in [&a, &b, &c, &a, &b] {
        d.sync().await;
    }
    for d in [&a, &b, &c] {
        assert_eq!(d.see("SELECT title FROM books ORDER BY title").await, ["Lantern Road", "Tide Tables"]);
        assert_eq!(d.see("SELECT id FROM marks ORDER BY id").await, ["mac", "phone"]);
        assert_eq!(d.see("SELECT name FROM shelves").await, ["By the sea"]);
        assert_eq!(d.see("SELECT book FROM shelved ORDER BY book").await, [one.clone(), two.clone()]);
        let lantern: Vec<Place> = d.see("SELECT place FROM places WHERE id LIKE '01%'").await.iter().filter_map(|j| Place::from_json(j)).collect();
        assert_eq!((lantern.len(), lantern[0].progress, lantern[0].anchor.as_str()), (1, 0.6, "epubcfi(/6/8!/4/2/1:0)"));
    }
    // Once is enough.
    let again = phone.0.clone();
    assert!(!a.sync.import_local("before-sync", move |out| import::local(&again, out)).await.unwrap());
}

#[tokio::test]
async fn files_come_over_and_a_run_cut_short_goes_on() {
    let node = Node::new(NOW, 1 << 23);
    let old = Folder::new();
    // Named by their hashes, as Read names them.
    let books: Vec<(String, Vec<u8>)> = (0..3u8).map(|n| (sha(&[n; 9000]), vec![n; 9000])).collect();
    for (k, (name, bytes)) in books.iter().enumerate() {
        std::fs::write(old.0.join("files").join(name), bytes).unwrap();
        // The third was taken out of the library.
        if k < 2 {
            put(&old, &record(name, "A book", 100, 0.0, &[]));
        }
    }
    let a = Device::updated(&node, 1, &old.0).await;
    a.sync.add_file(&old.0.join("files").join(&books[0].0)).await.unwrap(); // the first run got this far
    assert_eq!(bring_files(&a.sync, &old.0).await.unwrap(), 1);
    assert_eq!(bring_files(&a.sync, &old.0).await.unwrap(), 0);
    a.sync().await;
    let b = Device::new(&node, 2).await;
    b.sync().await;
    assert_eq!(node.files(), 2);
    assert_eq!(b.see("SELECT file FROM books ORDER BY file").await.len(), 2);
}

#[tokio::test]
async fn marks_made_offline_on_two_devices_all_survive_and_the_place_never_goes_back() {
    let node = Node::new(NOW, 1 << 23);
    let (phone, tablet) = (Device::new(&node, 1).await, Device::new(&node, 2).await);
    let book = hash(7);
    phone.sync.write({ let book = book.clone(); move |tx| tx.insert("books", &book, [("title", "Lantern Road".into())]) }).await.unwrap();
    phone.read(&book, 0.2, NOW).await;
    phone.sync().await;
    tablet.sync().await;
    assert_eq!(tablet.shown().await, 0.2);

    // Both without a network. The phone reads to 60%; days later the tablet turns one page. Each marks its page.
    tablet.log.fault(Fault::Away);
    for n in 3..=6 {
        phone.read(&book, n as f64 / 10.0, NOW + n).await;
    }
    for (d, m) in [(&phone, "phone"), (&tablet, "tablet")] {
        let book = book.clone();
        d.sync.write(move |tx| tx.insert("marks", m, [("book", book.as_str().into()), ("kind", "highlight".into())])).await.unwrap();
    }
    phone.sync().await;
    tablet.read(&book, 0.21, NOW + 9_000).await;
    assert!(tablet.sync.sync(&tablet.log).await.is_err());
    tablet.log.fault(Fault::None);
    tablet.sync().await;
    phone.sync().await;
    for d in [&phone, &tablet] {
        assert_eq!(d.shown().await, 0.6);
        assert_eq!(d.see("SELECT id FROM marks ORDER BY id").await, ["phone", "tablet"]);
    }
    // Knowing that, the tablet goes back on purpose, and there it stays.
    tablet.read(&book, 0.1, NOW + 9_100).await;
    tablet.sync().await;
    phone.sync().await;
    assert_eq!(phone.shown().await, 0.1);
    assert!(phone.folder.0.exists());
}

fn sha(bytes: &[u8]) -> String {
    use sha2::Digest;
    sha2::Sha256::digest(bytes).iter().map(|b| format!("{b:02x}")).collect()
}
