<p align="center"><img src="docs/icon.png" width="112" height="112" alt="Read"></p>

<h1 align="center">Read</h1>

<p align="center">An EPUB and PDF reader for iPhone, iPad and Mac.</p>

<p align="center"><img src="docs/showcase.webp" alt="Read on Mac and iPhone"></p>

Open a book and read it in pages or as a scroll, in the typeface, size and paper you like. Highlight in five colours,
bookmark, search inside a book or across the library, and sort books onto shelves. Sign in with aza and your books, your
place in each, highlights, bookmarks and shelves are on every device, including a jailbroken Kindle running KOReader.

## Run

```sh
mise run project && open Read.xcodeproj
mise run deploy             # Mac app into /Applications, iPhone app onto the iPhone
```

## How a book gets to the page

All of it is C on what macOS and iOS bring, with a little Objective-C where the system has nothing else.

1. **Open.** An EPUB is [read in place](core/book/) from its zip, and one cut short as far as it goes. Every book is named by
   its file's SHA-256. A [PDF](core/pdf/) is drawn by Core Graphics; its words are read here.
2. **Set.** A chapter's markup becomes one flat array, styled by the book's CSS under the reader's settings.
   [Whole paragraphs](core/page/) are broken into lines (Knuth and Plass) before anything is shaped: each word is measured once
   and remembered. Hyphens and commas hang past the edge, and letters give a hundredth before spaces open up. Footnotes open
   in place; Japanese runs down the page with its readings beside it; tables, SVG, sound and film are part of it. No WebKit or TextKit.
3. **Draw.** [`ui/`](ui/) draws every screen on the engine in aza/std: one Metal layer, a thread of its own, and nothing runs
   while nothing moves. A book is a thing with boards, a spine and pages, as thick as it is long, and opens out of its
   cover into the page.
4. **Mark.** The place, highlights and bookmarks are EPUB CFIs, so the book's markup is never changed, and every version
   reads what older ones wrote.
5. **Sync.** Every detail, mark and shelf is a record of its own in [libaza's sync](core/library/), and book files go
   by hash into the aza node. Each device keeps its own place: one that went on from another replaces it; of two that knew
   nothing of each other the one further on stands, so a tablet from a drawer moves nobody back.
6. **Kindle.** The [KOReader plugin](kindle/plugin/azaread.koplugin/) signs in with aza by QR code and syncs through
   `readsync` ([`kindle/helper`](kindle/helper/)), on the same core, turning Read's CFIs into crengine's XPointers and
   back. The Kindle, a Paperwhite 3, runs KOReader only, on firmware 5.16.2.1.1, never updated past it.

[`hosts/`](hosts/) is the app around it: the iPhone's and iPad's in `ios.m`, the Mac's in `mac.m`.

## Build and test

Needs Xcode 27 and [mise](https://mise.jdx.dev), which brings the pinned tools. `mise tasks` lists every task.

```sh
mise run test                    # the core and the interface under the sanitizers, and the app in the simulator
mise run test:slow               # what takes minutes: threads, the Kindle, random things, every size, the Mac app
mise run pictures                # every screen, light and dark, into build/pictures
mise run bench                   # what a frame costs, on 256 invented books
tests/ui/run.sh do "open 0; wait 1; do contents" OUT.png pad dark   # any screen by a script; run.sh says what else it does
mise run kindle:build            # readsync into the KOReader plugin
mise run kindle:install          # onto the Kindle over USB, or SSH to $KINDLE
mise run kindle:check            # CFI and XPointer against crengine (Docker): after any change to core/book
```
