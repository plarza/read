<p align="center"><img src="Shared/Assets.xcassets/Icon.imageset/icon.png" width="112" height="112" alt="Read"></p>

<h1 align="center">Read</h1>

<p align="center">An EPUB and PDF reader for iPhone, iPad and Mac.</p>

<p align="center"><img src="docs/showcase.webp" alt="Read on Mac and iPhone"></p>

Open a book and read it in pages or as a scroll, in the typeface, size and paper you like.
Highlight in five colours, bookmark, search inside a book or across the library, and sort books
onto shelves. Sign in with aza and your books, your place in each, highlights, bookmarks and
shelves are on every device, including a jailbroken Kindle running KOReader.

## Run

```sh
mise run project && open Read.xcodeproj
mise run deploy             # Mac app into /Applications, iPhone app to TestFlight
mise run import-readest     # copy this Mac's Readest library in
```

## How a book gets to the page

1. **Open.** An EPUB is read in place from its zip ([`Shared/Core`](Shared/Core/)). Every book
   is named by its file's SHA-256. PDFs open in PDFKit.
2. **Set.** [Read's own engine](Shared/Reader/Native/) parses each chapter with libxml2, styles
   it with the book's CSS under the reader's settings, and breaks it into lines with Core Text,
   hyphenated and justified, then into pages: no WebKit or TextKit, and nothing hybrid. Selection, Look Up and Translate are the system's.
3. **Mark.** The place, highlights and bookmarks are EPUB CFIs, so the book's markup is never
   changed, and every build still reads the ones older builds wrote. Search is SQLite FTS5.
4. **Sync.** Each book's record is JSON that merges field by field, later edit winning, and
   syncs as AzaKit sync data ([`Shared/Sync`](Shared/Sync/)). Files go by hash to the
   [Read node](node/) at `read.aza.network`.
5. **Kindle.** The [KOReader plugin](kindle/plugin/azaread.koplugin/) signs in with aza by QR
   code and syncs through `readsync` ([`kindle/helper`](kindle/helper/)), which converts Read's
   CFIs to crengine's XPointers and back. The Kindle, a Paperwhite 3, runs KOReader only, on
   firmware 5.16.2.1.1, never updated past it.

## Build and test

Needs Xcode 27 and [mise](https://mise.jdx.dev), which brings the pinned XcodeGen.
`mise tasks` lists every task.

```sh
mise run test                    # sync tests and UI tests on the simulator
mise run test <test name>        # just the named tests
mise run bench build/after.json  # Release timings with this Mac's library
mise run bench:compare build/before.json build/after.json
mise run testflight              # iPhone build to TestFlight
(cd node && cargo build --release)
mise run kindle:build            # readsync into the KOReader plugin
mise run kindle:install          # onto the Kindle over USB, or SSH to $KINDLE
mise run kindle:check            # CFI and XPointer against crengine (Docker): after any CFI or Markup change
```

The node runs on azalab-1 from this repository's flake (`nixosModules.default`).
