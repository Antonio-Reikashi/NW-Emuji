// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nihon-go Wayfinder
import Foundation
import CoreGraphics

struct NWStudyTextGeometry {
    private struct Glyph {
        let character: Character
        let range: NSRange
    }
    private let source: [Glyph]
    private let target: [Glyph]
    private let alignment: [Int?]
    private let box: (NSRange) -> CGRect?

    init(text: String, recognizedText: String, box: @escaping (NSRange) -> CGRect?) {
        func glyphs(_ text: String) -> [Glyph] {
            text.indices.compactMap { index in
                let character = text[index]
                guard !character.isWhitespace else { return nil }
                return Glyph(character: character, range: NSRange(index..<text.index(after: index), in: text))
            }
        }
        source = glyphs(recognizedText)
        target = glyphs(text)
        self.box = box
        if source.map(\.character) == target.map(\.character) {
            alignment = source.indices.map { Optional($0) }
        } else {
            alignment = Self.unambiguousAlignment(source: source.map(\.character), target: target.map(\.character))
        }
    }

    private static func unambiguousAlignment(source: [Character], target: [Character]) -> [Int?] {
        let n = source.count, m = target.count, stride = m + 1
        guard n > 0, m > 0, n <= 1024, m <= 1024, n*m <= 1_000_000 else { return Array(repeating: nil, count: m) }
        var prefix = Array(repeating: 0, count: (n+1)*stride)
        var suffix = prefix
        for i in 0..<n {
            for j in 0..<m {
                prefix[(i+1)*stride+j+1] = source[i] == target[j]
                    ? prefix[i*stride+j]+1 : max(prefix[i*stride+j+1], prefix[(i+1)*stride+j])
            }
        }
        for i in (0..<n).reversed() {
            for j in (0..<m).reversed() {
                suffix[i*stride+j] = source[i] == target[j]
                    ? suffix[(i+1)*stride+j+1]+1 : max(suffix[(i+1)*stride+j], suffix[i*stride+j+1])
            }
        }
        let longest = suffix[0]
        var aligned: [Int?] = (0..<m).map { j in
            guard !(0...n).contains(where: { prefix[$0*stride+j]+suffix[$0*stride+j+1] == longest }) else { return nil }
            let matches = (0..<n).filter { i in
                source[i] == target[j] && prefix[i*stride+j]+1+suffix[(i+1)*stride+j+1] == longest
            }
            return matches.count == 1 ? matches[0] : nil
        }
        let anchors = aligned.enumerated().compactMap { pair -> (target: Int, source: Int)? in
            pair.element.map { (pair.offset, $0) }
        }
        guard !anchors.isEmpty else { return aligned }
        var previous = (target: -1, source: -1)
        for next in anchors + [(target: m, source: n)] {
            let targetGap = previous.target+1..<next.target
            let sourceGap = previous.source+1..<next.source
            if (1...2).contains(targetGap.count), targetGap.count == sourceGap.count,
               zip(sourceGap, targetGap).allSatisfy({ source[$0] != target[$1] }) {
                for (i, j) in zip(sourceGap, targetGap) { aligned[j] = i }
            }
            previous = next
        }
        return aligned
    }

    func sourceRange(for range: NSRange) -> NSRange? {
        let indices = target.indices.filter { NSIntersectionRange(target[$0].range, range).length > 0 }
        guard !indices.isEmpty else { return nil }
        var mapped: [Int] = []
        for index in indices {
            guard NSIntersectionRange(target[index].range, range) == target[index].range,
                  let sourceIndex = alignment[index] else { return nil }
            mapped.append(sourceIndex)
        }
        guard zip(mapped, mapped.dropFirst()).allSatisfy({ $1 == $0+1 }),
              let first = mapped.first, let last = mapped.last else { return nil }
        return NSRange(location: source[first].range.location, length: NSMaxRange(source[last].range)-source[first].range.location)
    }

    func rectangles(for ranges: [NSRange]) -> [CGRect?] {
        let mapped = ranges.map { sourceRange(for: $0) }
        var rectangles = mapped.map { $0.flatMap { valid(box($0)) } }
        for index in rectangles.indices where rectangles[index] == nil {
            rectangles[index] = mapped[index].flatMap(glyphRectangle)
        }
        for index in conflictingIndices(rectangles) {
            rectangles[index] = mapped[index].flatMap(glyphRectangle)
        }
        for index in conflictingIndices(rectangles) { rectangles[index] = nil }
        return rectangles
    }

    private func glyphRectangle(_ range: NSRange) -> CGRect? {
        let glyphs = source.filter { NSIntersectionRange($0.range, range).length > 0 }
        guard !glyphs.isEmpty else { return nil }
        var result = CGRect.null
        for glyph in glyphs {
            guard let rectangle = valid(box(glyph.range)) else { return nil }
            result = result.union(rectangle)
        }
        return result.isNull ? nil : result
    }

    private func valid(_ rect: CGRect?) -> CGRect? {
        guard let rect, rect.minX.isFinite, rect.minY.isFinite,
              rect.width.isFinite, rect.height.isFinite, rect.width > 0, rect.height > 0 else { return nil }
        let image = CGRect(x: 0, y: 0, width: 1, height: 1)
        if image.contains(rect) { return rect }
        let clipped = rect.intersection(image)
        return clipped.isNull || clipped.isEmpty ? nil : clipped
    }

    private func conflictingIndices(_ rectangles: [CGRect?]) -> Set<Int> {
        var conflicts = Set<Int>()
        for i in rectangles.indices {
            guard let a = rectangles[i] else { continue }
            for j in rectangles.indices where j > i {
                guard let b = rectangles[j] else { continue }
                let overlap = a.intersection(b)
                guard !overlap.isNull else { continue }
                if overlap.width*overlap.height > min(a.width*a.height, b.width*b.height)*0.35 {
                    conflicts.insert(i); conflicts.insert(j)
                }
            }
        }
        return conflicts
    }
}

