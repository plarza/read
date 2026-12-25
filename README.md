<p align="center"><img src="Shared/Assets.xcassets/Icon.imageset/icon.png" width="112" height="112" alt="Read"></p>

<h1 align="center">Read</h1>

<p align="center">An EPUB and PDF reader for iPhone, iPad and Mac.</p>

<p align="center"><img src="docs/showcase.webp" alt="Read on Mac and iPhone"></p>

Open a book and read it in pages or as a scroll, in the typeface, size and paper you like. Highlight in five colours,
bookmark, search inside a book or across the library, and sort books onto shelves. Sign in with aza and your books, your
place in each, highlights, bookmarks and shelves are on every device, including a jailbroken Kindle running KOReader.

## Run

```sh
mise run libraries          # Read's data, aza-sync, aza-store and AzaKit as one library: once, and after deps.lock changes
mise run project && open Read.xcodeproj
mise run deploy             # Mac app into /Applications, iPhone app to TestFlight
mise run import-readest     # copy this Mac's Readest library in
```

## How a book gets to the page

1. **Open.** An EPUB is read in place from its zip, and one cut short as far as it goes. Every book is named by its file's
   SHA-256. PDFs open in PDFKit.
2. **Set.** [Read's own engine](Core/Sources/ReadCore/) parses a chapter with libxml2 into one flat array, styles it with the
   book's CSS under the reader's settings, and breaks whole paragraphs into lines (Knuth and Plass) without shaping them:
   each word is shaped once by Core Text and remembered by its width. Only the lines on a page being drawn are shaped whole.
   Hyphens and commas hang past the edge, and letters give a hundredth before spaces open up. No WebKit or TextKit.
3. **Draw.** A page is a picture made off the main thread, with the ones beside it ready, so a turn only moves them.
   Selection, Look Up and Translate are the system's.
4. **Mark.** The place, highlights and bookmarks are EPUB CFIs, so the book's markup is never changed, and every version
   reads what older ones wrote.
5. **Sync.** Every detail, mark and shelf is a record of its own in [aza-sync](Libraries/data/src/lib.rs), and book files go
   by hash into the aza node. Each device keeps [its own place](Libraries/data/src/place.rs): one that went on from another
   replaces it; of two that knew nothing of each other the one further on stands, so a tablet from a drawer moves nobody back.
6. **Kindle.** The [KOReader plugin](kindle/plugin/azaread.koplugin/) signs in with aza by QR code and syncs through
   `readsync` ([`kindle/helper`](kindle/helper/)), on the same data crate, turning Read's CFIs into crengine's XPointers and
   back. The Kindle, a Paperwhite 3, runs KOReader only, on firmware 5.16.2.1.1, never updated past it.

## Build and test

Needs Xcode 27 and [mise](https://mise.jdx.dev), which brings the pinned tools. `mise tasks` lists every task.

```sh
mise run test                    # the engine, then UI tests on the simulator
mise run test:data               # the library's data and the Kindle's sync, on a pretend node
mise run compare                 # today's engine (58bfb10) against this one, on invented books (bench/books.py)
mise run testflight              # iPhone build to TestFlight
mise run kindle:build            # readsync into the KOReader plugin
mise run kindle:install          # onto the Kindle over USB, or SSH to $KINDLE
mise run kindle:check            # CFI and XPointer against crengine (Docker): after any CFI or Markup change
```

The importer (`Libraries/data/src/import.rs`, `OldNode.swift`) reads what Read kept before 2.0 and goes once every device has moved.
