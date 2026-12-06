<div align="center">
  <img src="Shared/Assets.xcassets/Icon.imageset/icon.png" width="128" alt="">
  <h1>Read</h1>
</div>

Read is an ebook reader for iPhone, iPad and Mac, in SwiftUI with Liquid Glass. It reads EPUB and PDF, and with an aza account your books, where you are in each, your highlights, bookmarks and shelves are on every device.

## Features

- **EPUB and PDF**, including EPUB 2 and 3, books with broken markup, and publishers' scrambled fonts.
- **Pages or a scroll.** Tap the sides, swipe, or use the arrow keys and space bar to turn pages; one or two columns by the window's width.
- **Type and paper:** twenty-one typefaces, size, line spacing, margins, width, justification, hyphenation; Auto, White, Sepia, Grey and Black paper.
- **Contents**, from the book's own contents page or, when it has none, its chapters' headings. Links between chapters, with a way back.
- **Highlights** in five colours: select text, pick a colour; tap one to recolour or remove it. Listed per book.
- **Bookmarks**, listed per book.
- **Search** inside a book, and across every book from the library's search field: titles, authors and the words inside.
- **Library** sorted by recently read, title, author or date added; filtered by Reading, Finished or your own **shelves**.
- **Details:** correct a book's title, author or cover; mark it finished.
- **Sign in with aza** to sync everything above. The system's Look Up works on any selection.

## How it works

An EPUB is opened in place (`Zip`, `EPUB`) and set by Read's own engine (`Shared/Reader/Native`): each chapter's markup is read with libxml2, styled by the book's CSS under the reader's choices and set as text, then broken into lines on every core with Core Text (hyphenated where a line would end loose, justified by word spacing) and stacked into pages. Pages are drawn by `Surface`, whose selection, Look Up and Translate are the system's own. The place, highlights and bookmarks are EPUB CFIs, so the book's own markup is never changed. PDFs open in PDFKit. Every book is named by its file's SHA-256; its record (details, place, highlights, bookmarks, shelves) is JSON that merges field by field, the later word winning, and syncs as AzaKit sync data. The files go to the Read node at `read.aza.network` (`node/`), which signs in with aza and keeps files by hash. Search is SQLite FTS5.

## Develop

Needs Xcode 27 and [mise](https://mise.jdx.dev), which brings the pinned XcodeGen. `mise tasks` lists every task.

| Task | Command |
|---|---|
| Open the project | `mise run project && open Read.xcodeproj` |
| Sync tests and UI tests on the Simulator | `mise run test`, or `mise run test <test name>…` |
| Install on this Mac and send the iPhone build to TestFlight | `mise run deploy` |
| Send to TestFlight only | `mise run testflight` |
| Copy this Mac's Readest library in | `mise run import-readest` |
| Time search, opening, pages, the slider, launch, CPU and memory (Release, Simulator, this Mac's library) | `mise run bench out.json`, then `mise run bench:compare before.json after.json` |
| Build the Read node | `cd node && cargo build --release` |

The node runs on azalab-1 from this repository's flake (`nixosModules.default`, settings `READ_QUOTA`, `READ_QUOTAS`, `READ_MAX_TOTAL`).
