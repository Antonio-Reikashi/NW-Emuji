// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import UIKit

@objc(NWOpenOCRLine) public final class NWOpenOCRLine: NSObject {
    private let line: NWOCRLine
    init(_ line: NWOCRLine) { self.line = line }
    @objc public var string: String { line.text }
    @objc public var bounds: CGRect { line.bounds }
    @objc public var alternatives: [String] { line.alternatives }
    @objc public var consensusAlternatives: [String] { line.consensusAlternatives }
    @objc public var confidence: Float { line.readingConfidence }
    @objc(rectanglesForRanges:text:)
    public func rectangles(for ranges: [NSValue], text: String) -> [Any] {
        guard let geometry = line.replacingText(text).geometry else {
            return ranges.map { _ in NSNull() }
        }
        let length = (text as NSString).length
        let valid = ranges.map(\.rangeValue).map { range in
            range.location >= 0 && range.length > 0 && range.location <= length && range.length <= length-range.location
                ? range : NSRange(location: 0, length: 0)
        }
        return geometry.rectangles(for: valid).map { rect -> Any in
            if let rect { return NSValue(cgRect: rect) }
            return NSNull()
        }
    }
}

@objc(NWOpenOCR) public final class NWOpenOCR: NSObject {
    @objc public static func recognize(_ image: UIImage) throws -> [NWOpenOCRLine] {
        guard let cg = image.cgImage else { return [] }
        var remaining = 24, characters = 3000
        return try NWGameTextRecognition.recognize(cg).map { source in
            var line = source
            line.alternatives = source.alternatives.filter { text in
                let count = (text as NSString).length
                guard remaining > 0, count <= 512, count <= characters else { return false }
                remaining -= 1; characters -= count; return true
            }
            line.consensusAlternatives = source.consensusAlternatives.filter { text in
                let count=(text as NSString).length
                guard remaining>0,count<=512,count<=characters else{return false}
                remaining-=1;characters-=count;return true
            }
            return NWOpenOCRLine(line)
        }
    }
}
