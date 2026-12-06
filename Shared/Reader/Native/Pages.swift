import CoreGraphics
import Foundation

/// Where the text goes on screen: a page is the window's width, split into one or two columns (two only if `spread`). A column is never
/// wider than the reader's width (`measure`, in ems of the text's size; infinite runs it to the margins); what's left over goes to the
/// margins, so a wide window centres the text.
nonisolated struct Geometry: Equatable, Sendable {
    var width: CGFloat
    var height: CGFloat
    var columns: Int
    var column: CGFloat
    var gap: CGFloat
    var top: CGFloat
    var bottom: CGFloat

    init(size: CGSize, margin: CGFloat, textSize: CGFloat, paged: Bool, spread: Bool = true,
         measure ems: Double = Typography.standardWidth) {
        width = size.width.rounded(.down)
        height = size.height.rounded(.down)
        let m = (min(margin, width * 0.2)).rounded()
        let measure = ems.isFinite ? (textSize * ems).rounded() : .infinity
        columns = paged && spread && width >= max(880, min(measure, textSize * 34) * 1.6) ? 2 : 1
        column = min(((width - CGFloat(columns) * m * 2) / CGFloat(columns)).rounded(.down), measure)
        gap = (width / CGFloat(columns) - column).rounded(.down)
        top = 10
        bottom = 10
    }

    /// A column's text area.
    var columnSize: CGSize { CGSize(width: column, height: max(40, height - top - bottom)) }
    /// Where column `k` of a page starts.
    func columnOrigin(_ k: Int) -> CGPoint { CGPoint(x: gap / 2 + CGFloat(k) * (column + gap), y: top) }
}
