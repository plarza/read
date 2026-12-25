//! `readsync`: aza Read's sync for KOReader on a Kindle. The plugin runs it; every command prints one line of JSON.
//!
//! ```text
//! readsync <state dir> <key dir> <books dir> signin-start   {"qr": …}: show it, the aza app scans it
//! readsync <state dir> <key dir> <books dir> signin-wait    {"identity": …} once the aza app approves
//! readsync <state dir> <key dir> <books dir> sync           {"took": …, "sent": …, "downloaded": …, …}
//! readsync <state dir> <key dir> <books dir> status         {"signedIn": …}
//! readsync <state dir> <key dir> <books dir> signout
//! readsync check <epub> <words.tsv>                         XPointer ↔ CFI against crengine's own words
//! ```

mod account;
mod book;
mod cfi;
mod epub;
mod sync;
mod tree;
mod xp;

use std::path::{Path, PathBuf};

use anyhow::{Result, bail};
use serde_json::json;

#[tokio::main(flavor = "current_thread")]
async fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.first().map(String::as_str) {
        Some("check") => return finish(check(Path::new(&args[1]), Path::new(&args[2]))),
        Some("dump") => return finish(dump(Path::new(&args[1]), &args[2])),
        _ => {}
    }
    if args.len() < 4 {
        eprintln!("usage: readsync <state dir> <key dir> <books dir> signin-start|signin-wait|sync|status|signout");
        std::process::exit(2);
    }
    let dirs = account::Dirs { state: PathBuf::from(&args[0]), keys: PathBuf::from(&args[1]) };
    let books = PathBuf::from(&args[2]);
    let answer = match args[3].as_str() {
        "signin-start" => account::start(&dirs, args.get(4).map(String::as_str).unwrap_or("Kindle")).await.map(|qr| json!({"qr": qr})),
        "signin-wait" => account::finish(&dirs).await.map(|id| json!({"identity": id})),
        "status" => Ok(json!({"signedIn": dirs.load("client").ok().flatten().is_some()})),
        "signout" => {
            dirs.forget();
            Ok(json!({"signedIn": false}))
        }
        "sync" => {
            let mut sync = sync::Sync::open(dirs, books);
            sync.run().await.map(|o| serde_json::to_value(o).unwrap())
        }
        other => Err(anyhow::anyhow!("unknown command {other}")),
    };
    match answer {
        Ok(v) => println!("{v}"),
        Err(e) => {
            let said = format!("{e:#}");
            // The aza node refuses a client whose sign-in was revoked in the aza app: this one is over.
            let revoked = said.contains("403");
            if revoked {
                account::Dirs { state: PathBuf::from(&args[0]), keys: PathBuf::from(&args[1]) }.forget();
            }
            println!("{}", json!({"error": said, "signedOut": revoked || said == "signed out"}));
            std::process::exit(1);
        }
    }
}

fn finish(r: Result<()>) {
    if let Err(e) = r {
        eprintln!("{e:#}");
        std::process::exit(1);
    }
}

/// For each of crengine's words (`xpointer<TAB>word`), XPointer → CFI → XPointer gives the same XPointer, and the
/// CFI's place holds the word.
fn check(book: &Path, words: &Path) -> Result<()> {
    let mut epub = epub::Epub::open(book)?;
    let words = std::fs::read_to_string(words)?;
    let (mut ok, mut bad) = (0, 0);
    for line in words.lines() {
        let Some((xp_in, word)) = line.split_once('\t') else { continue };
        let Some(ch) = xp::chapter(xp_in) else { continue };
        let Some(tree) = epub.tree(ch) else {
            bad += 1;
            if bad < 20 {
                println!("NO TREE {xp_in}");
            }
            continue;
        };
        let Some(pos) = xp::resolve(tree, xp_in) else {
            bad += 1;
            if bad < 20 {
                println!("UNRESOLVED {xp_in}");
            }
            continue;
        };
        let c = cfi::point(tree, ch, pos);
        let (cch, local, _) = cfi::parse(&c).unwrap();
        let back = cfi::resolve(tree, &local);
        let xp_out = xp::write(tree, cch.unwrap(), back);
        let here = xp::text_at(tree, back, word.chars().count());
        let word_ok = here.chars().filter(|c| c.is_alphanumeric()).collect::<String>()
            == word.chars().filter(|c| c.is_alphanumeric()).collect::<String>();
        if xp_out == xp_in && word_ok {
            ok += 1;
        } else {
            bad += 1;
            if bad < 20 {
                println!("MISMATCH {xp_in}\n      -> {c}\n      -> {xp_out}\n      word {word:?} here {here:?}");
            }
        }
    }
    println!("{ok} ok, {bad} bad, {} chapters", epub.chapters.len());
    Ok(())
}

/// The children of the element an XPointer names, for finding why a place doesn't convert.
fn dump(book: &Path, xp_in: &str) -> Result<()> {
    let mut epub = epub::Epub::open(book)?;
    let tree = epub.tree(xp::chapter(xp_in).unwrap()).unwrap();
    let Some(cfi::Position::Before(e)) = xp::resolve(tree, xp_in) else { bail!("not an element") };
    for &c in &tree.node(e).children {
        let n = tree.node(c);
        if n.is_element() { println!("<{}>", n.name) } else { println!("text {:?}", n.text) }
    }
    Ok(())
}
