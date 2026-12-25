import AzaUI
import SwiftUI

/// Moves one number to where it's going on a spring. It can be sent somewhere else, or caught, at any moment, and goes on
/// from where it is at the speed it has.
final class Glide: NSObject {
    /// With Reduce Motion, and in tests, things are where they're going at once.
    static var still: Bool {
        AppModel.isTesting || Motion.reduced
    }

    private(set) var value: CGFloat = 0
    private(set) var target: CGFloat = 0
    private var velocity: CGFloat = 0
    private let spring: Spring
    private weak var view: PlatformView?
    private var link: CADisplayLink?
    private var last: CFTimeInterval = 0
    /// Held by a finger: it waits there.
    var held: () -> Bool = { false }
    var moved: (CGFloat) -> Void = { _ in }
    var ended: () -> Void = {}

    #if os(macOS)
    typealias PlatformView = NSView
    #else
    typealias PlatformView = UIView
    #endif

    init(in view: PlatformView, _ motion: Motion = .quick) { (self.view, spring) = (view, motion.spring) } // aza: one of the system's four, for a number a finger moves too

    var running: Bool { link != nil }

    /// Sends it from where it is to somewhere, at the speed it already has or the finger's.
    func go(from value: CGFloat, to target: CGFloat, speed: CGFloat? = nil) {
        self.value = value
        self.target = target
        velocity = speed ?? (running ? velocity : 0)
        guard link == nil else { return }
        #if os(macOS)
        let link = view?.displayLink(target: self, selector: #selector(step))
        #else
        let link = Optional(CADisplayLink(target: self, selector: #selector(step)))
        link?.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 120, preferred: 120)
        #endif
        last = 0
        link?.add(to: .main, forMode: .common)
        self.link = link
    }

    func stop() {
        link?.invalidate()
        link = nil
        velocity = 0
    }

    @objc private func step(_ link: CADisplayLink) {
        let now = link.targetTimestamp
        defer { last = now }
        // A frame that came late moves it no further than one that came in time would by much: it never leaps.
        let passed = last == 0 ? link.duration : min(now - last, 1.0 / 16)
        if held() { velocity = 0; return }
        spring.update(value: &value, velocity: &velocity, target: target, deltaTime: passed)
        if abs(value - target) < 0.25, abs(velocity) < 8 {
            value = target
            stop()
            moved(value)
            ended()
        } else { moved(value) }
    }
}
