#if DEBUG || BENCH
import Foundation
import QuartzCore

/// `READ_BENCH=1` times what a reader waits for, on the library that's loaded, and writes it to `bench.json` in
/// the library folder; `READ_BENCH=launch` times only the launch. `scripts/bench.sh` runs both and prints a table.
/// Not in App Store builds: only Debug, and Release built with `BENCH`.
@MainActor
enum Bench {
    static let mode = ProcessInfo.processInfo.environment["READ_BENCH"]
    static var on: Bool { mode != nil }

    /// The book open in the reader.
    static weak var reader: EPUBReader?
    /// Syncs asked for (each is network for a signed-in reader).
    static var syncs = 0
    /// When the library first showed its books.
    private static var appeared: Double?
    private static var waiters: [(name: String, done: CheckedContinuation<Bool, Never>)] = []
    private static var results: [String: [Double]] = [:]
    private static var notes: [String: String] = [:]

    // MARK: What the app says

    /// The reader's page said something: "place" when it moved, "ready" when a chapter showed.
    /// When each event last happened.
    private static var happened: [String: Double] = [:]

    static func event(_ name: String) {
        guard on else { return }
        happened[name] = now
        let matched = waiters.filter { $0.name == name }
        waiters.removeAll { $0.name == name }
        for waiter in matched { waiter.done.resume(returning: true) }
    }

    static func libraryAppeared() {
        guard on, appeared == nil else { return }
        appeared = Date().timeIntervalSince1970
        mark("library shown")
    }

    /// How long after the process started the launch reached a step.
    static func mark(_ step: String) {
        guard on, let started = started else { return }
        record("launch " + step, (Date().timeIntervalSince1970 - started) * 1000)
    }

    private static let started = processStart()

    /// Waits for the page to say `name`, at most `timeout` seconds.
    /// Waits for an event. One that already happened since `since` counts: the native reader turns a page in the
    /// same call that asks it to, so its event comes before anything could wait for it.
    private static func next(_ name: String, timeout: Double = 15, since: Double? = nil) async -> Bool {
        if let since, let at = happened[name], at >= since { return true }
        return await withCheckedContinuation { done in
            waiters.append((name, done))
            Task {
                try? await Task.sleep(for: .seconds(timeout))
                if let i = waiters.firstIndex(where: { $0.name == name }) {
                    let waiter = waiters.remove(at: i)
                    waiter.done.resume(returning: false)
                }
            }
        }
    }

    private static var now: Double { CACurrentMediaTime() }

    private static func record(_ metric: String, _ ms: Double) { results[metric, default: []].append(ms) }

    /// Milliseconds of CPU this process has used, on every core. (The page's own work is the web process's.)
    private static func cpu() -> Double {
        var usage = rusage()
        getrusage(RUSAGE_SELF, &usage)
        func ms(_ t: timeval) -> Double { Double(t.tv_sec) * 1000 + Double(t.tv_usec) / 1000 }
        return ms(usage.ru_utime) + ms(usage.ru_stime)
    }

    /// This process's memory as the system counts it, now and at its peak, in MB.
    private static func memory() -> (now: Double, peak: Double) {
        var info = task_vm_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<integer_t>.size)
        let result = withUnsafeMutablePointer(to: &info) {
            $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count) }
        }
        guard result == KERN_SUCCESS else { return (0, 0) }
        return (Double(info.phys_footprint) / 1_048_576, Double(info.ledger_phys_footprint_peak) / 1_048_576)
    }

    /// The CPU a stretch of work used.
    private static func spent(_ metric: String, _ work: () async -> Void) async {
        let c = cpu()
        await work()
        record("cpu " + metric, cpu() - c)
    }

    /// CPU used over a few seconds of doing nothing, per second.
    private static func idle(_ metric: String) async {
        await quiet(1)
        let c = cpu()
        try? await Task.sleep(for: .seconds(5))
        record("cpu idle " + metric + " per s", (cpu() - c) / 5)
    }

    private static func time(_ metric: String, _ work: () async -> Void) async {
        let t = now
        await work()
        record(metric, (now - t) * 1000)
    }

    /// Lets everything the last step started finish, so it isn't counted against the next.
    private static func quiet(_ seconds: Double = 0.4) async { try? await Task.sleep(for: .seconds(seconds)) }

    // MARK: Running

    static func run(_ model: AppModel) async {
        let library = model.library
        // The library first.
        while appeared == nil { try? await Task.sleep(for: .milliseconds(20)) }
        if mode == "launch" {
            // The first second after, as the launch settles.
            let c = cpu()
            try? await Task.sleep(for: .seconds(2))
            record("cpu launch next 2 s", cpu() - c)
            return finish(library)
        }

        // The search index, built from nothing (its cache is cleared before a run).
        let indexStart = now
        await spent("index.build") { await library.reindex() }
        record("index.build", (now - indexStart) * 1000)
        notes["books"] = "\(library.books.count)"
        await idle("library")
        record("memory library MB", memory().now)

        await spent("search") { await search(library) }

        let epubs = library.books.filter { $0.format == .epub && library.file($0) != nil }
        guard let book = epubs.first(where: { $0.title.value.localizedCaseInsensitiveContains("Flash Boys") }) ?? epubs.max(by: { $0.size < $1.size })
        else { return finish(library) }
        notes["book"] = book.title.value
        await spent("search.book") { await searchBook(library, book) }
        await spent("open.book") { await opening(model) }
        await reading(model, book)
        record("memory peak MB", memory().peak)
        finish(library)
    }

    /// Typed words, across every book.
    private static func search(_ library: Library) async {
        for query in queries {
            for _ in 0..<5 {
                await time("search.library \(query)") { _ = await library.index.search(query, limit: 600, perBook: 12) }
            }
        }
        // Typing "market" at a quick typist's pace, as the field sees it: from the last key to the results.
        let c = cpu()
        for _ in 0..<5 {
            record("search.library typing", await typed("market", library: library, book: nil))
            await quiet(0.3)
        }
        record("cpu typing 5 words", cpu() - c)
    }

    private static func searchBook(_ library: Library, _ book: Book) async {
        for query in queries {
            for _ in 0..<5 {
                await time("search.book \(query)") { _ = await library.index.search(query, book: book.id) }
            }
        }
        for _ in 0..<5 {
            record("search.book typing", await typed("market", library: library, book: book.id))
            await quiet(0.3)
        }
    }

    private static let queries = ["a", "th", "the", "market", "brad katsuyama", "xylophonic"]

    /// Types a word one letter every 80 ms and waits for its results: the milliseconds from the last letter.
    private static func typed(_ word: String, library: Library, book: String?) async -> Double {
        var shown: [SearchHit]?
        var task: Task<Void, Never>?
        for end in word.indices {
            task?.cancel()
            let text = String(word[...end])
            // Exactly what the search fields do.
            task = Task {
                guard let found = await library.find(text, in: book) else { return }
                shown = found
            }
            if end != word.index(before: word.endIndex) { try? await Task.sleep(for: .milliseconds(80)) }
        }
        let last = now
        await task?.value
        _ = shown
        return (now - last) * 1000
    }

    /// Opening a book from the library until its first page shows.
    private static func opening(_ model: AppModel) async {
        let books = model.library.books.filter { $0.format == .epub && model.library.file($0) != nil }
            .sorted { $0.lastRead > $1.lastRead }.prefix(6)
        for book in books {
            let t = now
            happened["made"] = nil
            model.open(book)
            if await next("ready") {
                let m = happened["made"] ?? t
                record("open.book to reader made", (m - t) * 1000)
                record("open.book reader made to page shown", (now - m) * 1000)
                record("open.book", (now - t) * 1000)
                notes["open " + book.title.value.prefix(30)] = String(format: "%.0f ms, %.1f MB", (now - t) * 1000, Double(book.size) / 1_048_576)
            }
            await quiet()
            model.close()
            await quiet()
        }
    }

    private static func reading(_ model: AppModel, _ book: Book) async {
        model.open(book)
        guard await next("ready"), let reader else { return }
        await idle("reader")
        let open = OpenBook.epub(reader)
        let reading = cpu()

        // Reading as people read: a page every so often. How many syncs that asks for.
        let syncsBefore = syncs
        for _ in 0..<10 {
            let t = now
            reader.turn(1)
            _ = await next("place", timeout: 3, since: t)
            try? await Task.sleep(for: .seconds(5))
        }
        record("sync runs for 10 pages read 5 s apart", Double(syncs - syncsBefore))

        // Turning pages.
        for _ in 0..<40 {
            let t = now
            reader.turn(1)
            if await next("place", timeout: 3, since: t) {
                // And the new page drawn: the frame after the turn.
                await withCheckedContinuation { done in DispatchQueue.main.async { done.resume() } }
                record("page.turn", (now - t) * 1000)
            }
            await quiet(0.05)
        }

        // A chapter from the contents.
        let entries = reader.publication.contents.filter { reader.publication.chapter(path: $0.path) != nil }
        for entry in entries.prefix(12) {
            let t = now
            reader.go(to: entry)
            if await next("ready") { record("chapter.load", (now - t) * 1000) }
            await quiet(0.2)
        }

        // The slider, let go somewhere: in the same chapter, and in another.
        let starts = reader.publication.starts
        let long = (0..<starts.count).max { reader.publication.share($0) < reader.publication.share($1) } ?? 0
        reader.go(progress: starts[long] + reader.publication.share(long) * 0.1)
        _ = await next("ready")
        await quiet()
        for step in 1...10 {
            let target = starts[long] + reader.publication.share(long) * (0.1 + Double(step) * 0.08)
            let t = now
            await scrubbed(open, to: target)
            record("slider.release same chapter", (now - t) * 1000)
            await quiet(0.2)
        }
        for step in 1...10 {
            let target = Double(step) / 11
            let t = now
            await scrubbed(open, to: target)
            record("slider.release other chapter", (now - t) * 1000)
            await quiet(0.2)
        }

        // Dragging the slider for a second at 120 Hz: how many pages show on the way, and how long the last takes
        // to show once the finger stops.
        for (label, from, to) in [("same chapter", starts[long] + reader.publication.share(long) * 0.05, starts[long] + reader.publication.share(long) * 0.95),
                                  ("across the book", 0.05, 0.95)] {
            reader.go(progress: from)
            _ = await next("ready")
            await quiet()
            var pages = 0
            let counter = Task { while !Task.isCancelled { if await next("place", timeout: 5) { pages += 1 } } }
            let frames = 120
            for frame in 0...frames {
                let at = from + (to - from) * Double(frame) / Double(frames)
                open.scrubbing(to: at)
                try? await Task.sleep(for: .microseconds(8_333))
            }
            let during = pages
            counter.cancel()
            let t = now
            await scrubbed(open, to: to)
            record("slider.drag \(label) final page", (now - t) * 1000)
            record("slider.drag \(label) pages shown", Double(during))
            await quiet()
        }
        record("cpu reading", cpu() - reading)
        model.close()
    }

    /// Lets the slider go at `progress` and waits for the page there to show. If the page is there already (it
    /// followed the slider), there's nothing to wait for.
    private static func scrubbed(_ open: OpenBook, to progress: Double) async {
        let shown = Task { await next("shown", timeout: 5) }
        await Task.yield()
        open.scrubbed(to: progress)
        if let reader, reader.settled {
            shown.cancel()
            event("shown")
            return
        }
        _ = await shown.value
    }

    // MARK: Writing it down

    private static func finish(_ library: Library) {
        var out: [String: Any] = ["notes": notes]
        for (metric, values) in results {
            let sorted = values.sorted()
            func at(_ q: Double) -> Double { sorted[min(sorted.count - 1, Int((Double(sorted.count - 1) * q).rounded()))] }
            out[metric] = ["median": at(0.5), "p95": at(0.95), "min": sorted.first ?? 0, "n": sorted.count]
        }
        let data = (try? JSONSerialization.data(withJSONObject: out, options: [.prettyPrinted, .sortedKeys])) ?? Data()
        try? data.write(to: library.storage.root.appending(path: mode == "launch" ? "bench-launch.json" : "bench.json"))
        Log.note("bench: done")
        // scripts/bench.sh waits for the app to end.
        exit(0)
    }

    /// When this process started, from the kernel.
    private static func processStart() -> Double? {
        var info = kinfo_proc()
        var size = MemoryLayout<kinfo_proc>.stride
        var mib: [Int32] = [CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()]
        guard sysctl(&mib, 4, &info, &size, nil, 0) == 0 else { return nil }
        let start = info.kp_proc.p_starttime
        return Double(start.tv_sec) + Double(start.tv_usec) / 1_000_000
    }
}
#endif
