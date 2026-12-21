// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics
import CoreText
import Foundation

let cellWidth = 24, cellHeight = 30, baseline = 25
let sheetWidth = 128, sheetHeight = 32, columns = 5, rowsPerSheet = 1
let sheetBytes = sheetWidth * sheetHeight / 2
let emSize: CGFloat = 24
let oversample = 16
let sharedFontLimit = 0x332000 - 0x80

struct Mask {
    static let width = cellWidth * oversample, height = cellHeight * oversample
    var bits = [UInt8](repeating: 0, count: Mask.width * Mask.height)

    init() {}

    init(_ path: CGPath) {
        var edges: [(Double, Double, Double, Double)] = []
        var start = CGPoint.zero, pen = CGPoint.zero
        func line(_ a: CGPoint, _ b: CGPoint) {
            if a.y != b.y { edges.append((Double(a.x), Double(a.y), Double(b.x), Double(b.y))) }
        }
        path.applyWithBlock { pointer in
            let element = pointer.pointee
            let p = element.points
            switch element.type {
            case .moveToPoint:
                line(pen, start)
                start = p[0]; pen = p[0]
            case .addLineToPoint:
                line(pen, p[0]); pen = p[0]
            case .addQuadCurveToPoint:
                let steps = 12
                var last = pen
                for i in 1...steps {
                    let t = CGFloat(i) / CGFloat(steps), u = 1 - t
                    let q = CGPoint(x: u * u * pen.x + 2 * u * t * p[0].x + t * t * p[1].x,
                                    y: u * u * pen.y + 2 * u * t * p[0].y + t * t * p[1].y)
                    line(last, q); last = q
                }
                pen = p[1]
            case .addCurveToPoint:
                let steps = 16
                var last = pen
                for i in 1...steps {
                    let t = CGFloat(i) / CGFloat(steps), u = 1 - t
                    let a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t
                    let q = CGPoint(x: a * pen.x + b * p[0].x + c * p[1].x + d * p[2].x,
                                    y: a * pen.y + b * p[0].y + c * p[1].y + d * p[2].y)
                    line(last, q); last = q
                }
                pen = p[2]
            case .closeSubpath:
                line(pen, start); pen = start
            @unknown default:
                break
            }
        }
        line(pen, start)

        let scale = Double(oversample)
        var crossings: [(Double, Int)] = []
        for row in 0..<Mask.height {
            let y = Double(baseline) - (Double(row) + 0.5) / scale
            crossings.removeAll(keepingCapacity: true)
            for (x0, y0, x1, y1) in edges where (y0 <= y && y < y1) || (y1 <= y && y < y0) {
                crossings.append((x0 + (y - y0) * (x1 - x0) / (y1 - y0), y1 > y0 ? 1 : -1))
            }
            if crossings.isEmpty { continue }
            crossings.sort { $0.0 < $1.0 || ($0.0 == $1.0 && $0.1 < $1.1) }
            var winding = 0
            for k in 0..<(crossings.count - 1) {
                winding += crossings[k].1
                if winding == 0 { continue }
                let first = max(0, Int((crossings[k].0 * scale - 0.5).rounded(.up)))
                let last = min(Mask.width - 1, Int((crossings[k + 1].0 * scale - 0.5).rounded(.up)) - 1)
                if first <= last {
                    for i in first...last { bits[row * Mask.width + i] = 1 }
                }
            }
        }
    }

    mutating func add(_ other: Mask) {
        for i in 0..<bits.count where other.bits[i] != 0 { bits[i] = 1 }
    }

    mutating func cut(_ other: Mask) {
        for i in 0..<bits.count where other.bits[i] != 0 { bits[i] = 0 }
    }

    func levels() -> [UInt8] {
        var out = [UInt8](repeating: 0, count: cellWidth * cellHeight)
        let area = oversample * oversample
        for y in 0..<cellHeight {
            for x in 0..<cellWidth {
                var count = 0
                for sy in 0..<oversample {
                    let base = (y * oversample + sy) * Mask.width + x * oversample
                    for sx in 0..<oversample { count += Int(bits[base + sx]) }
                }
                out[y * cellWidth + x] = UInt8((count * 15 + area / 2) / area)
            }
        }
        return out
    }
}

struct Glyph {
    var code: UInt32
    var left: Int
    var width: Int
    var advance: Int
    var texels: [UInt8]
}

func openFont(_ path: String, size: CGFloat) -> CTFont {
    let url = URL(fileURLWithPath: path) as CFURL
    guard let list = CTFontManagerCreateFontDescriptorsFromURL(url) as? [CTFontDescriptor], let descriptor = list.first else {
        FileHandle.standardError.write("cannot open \(path)\n".data(using: .utf8)!)
        exit(1)
    }
    return CTFontCreateWithFontDescriptor(descriptor, size, nil)
}

func glyphID(_ font: CTFont, _ code: UInt32) -> CGGlyph? {
    guard let scalar = Unicode.Scalar(code) else { return nil }
    var units = Array(String(Character(scalar)).utf16)
    var ids = [CGGlyph](repeating: 0, count: units.count)
    guard CTFontGetGlyphsForCharacters(font, &units, &ids, units.count), ids[0] != 0 else { return nil }
    return ids[0]
}

func outline(_ font: CTFont, _ id: CGGlyph, _ transform: CGAffineTransform) -> CGPath? {
    var matrix = transform
    return CTFontCreatePathForGlyph(font, id, &matrix)
}

func advance(_ font: CTFont, _ id: CGGlyph) -> CGFloat {
    var glyph = id
    var size = CGSize.zero
    CTFontGetAdvancesForGlyphs(font, .horizontal, &glyph, &size, 1)
    return size.width
}

func textGlyph(_ font: CTFont, _ code: UInt32) -> Glyph? {
    guard let id = glyphID(font, code) else { return nil }
    let pen = Int(advance(font, id).rounded())
    guard let path = outline(font, id, .identity), !path.isEmpty else {
        return Glyph(code: code, left: 0, width: 0, advance: min(pen, 255),
                     texels: [UInt8](repeating: 0, count: cellWidth * cellHeight))
    }
    var scale: CGFloat = 1
    var box = path.boundingBoxOfPath
    func fits(_ b: CGRect) -> Bool {
        b.maxX.rounded(.up) - b.minX.rounded(.down) <= CGFloat(cellWidth) && b.maxY <= CGFloat(baseline) + 0.75 &&
            b.minY >= CGFloat(baseline - cellHeight) - 0.75
    }
    while !fits(box) && scale > 0.5 {
        scale -= 0.05
        box = path.boundingBoxOfPath.applying(CGAffineTransform(scaleX: scale, y: scale))
    }
    let left = Int(box.minX.rounded(.down))
    let width = min(cellWidth, Int(box.maxX.rounded(.up)) - left)
    let placed = outline(font, id, CGAffineTransform(translationX: CGFloat(-left), y: 0).scaledBy(x: scale, y: scale))!
    return Glyph(code: code, left: left, width: max(width, 0), advance: min(pen, 255), texels: Mask(placed).levels())
}

enum Shape {
    static func circle(_ cx: CGFloat, _ cy: CGFloat, _ r: CGFloat) -> CGPath {
        CGPath(ellipseIn: CGRect(x: cx - r, y: cy - r, width: 2 * r, height: 2 * r), transform: nil)
    }

    static func ellipse(_ cx: CGFloat, _ cy: CGFloat, _ rx: CGFloat, _ ry: CGFloat) -> CGPath {
        CGPath(ellipseIn: CGRect(x: cx - rx, y: cy - ry, width: 2 * rx, height: 2 * ry), transform: nil)
    }

    static func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat = 0) -> CGPath {
        r > 0 ? CGPath(roundedRect: CGRect(x: x, y: y, width: w, height: h), cornerWidth: r, cornerHeight: r, transform: nil)
              : CGPath(rect: CGRect(x: x, y: y, width: w, height: h), transform: nil)
    }

    static func polygon(_ points: [(CGFloat, CGFloat)]) -> CGPath {
        let path = CGMutablePath()
        path.addLines(between: points.map { CGPoint(x: $0.0, y: $0.1) })
        path.closeSubpath()
        return path
    }

    static func stroke(_ x0: CGFloat, _ y0: CGFloat, _ x1: CGFloat, _ y1: CGFloat, _ w: CGFloat) -> CGPath {
        let dx = x1 - x0, dy = y1 - y0, length = (dx * dx + dy * dy).squareRoot()
        let nx = -dy / length * w / 2, ny = dx / length * w / 2
        return polygon([(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)])
    }

    static func band(_ cx: CGFloat, _ cy: CGFloat, _ r0: CGFloat, _ r1: CGFloat, _ a0: CGFloat, _ a1: CGFloat) -> CGPath {
        let steps = 24
        var outer: [(CGFloat, CGFloat)] = [], inner: [(CGFloat, CGFloat)] = []
        for i in 0...steps {
            let a = (a0 + (a1 - a0) * CGFloat(i) / CGFloat(steps)) * .pi / 180
            outer.append((cx + r1 * cos(a), cy + r1 * sin(a)))
            inner.append((cx + r0 * cos(a), cy + r0 * sin(a)))
        }
        return polygon(outer + inner.reversed())
    }

    static func plus(_ cx: CGFloat, _ cy: CGFloat, _ arm: CGFloat, _ span: CGFloat) -> [CGPath] {
        [rect(cx - arm / 2, cy - span / 2, arm, span), rect(cx - span / 2, cy - arm / 2, span, arm)]
    }
}

enum Op {
    case add(CGPath)
    case cut(CGPath)
}

struct SymbolFonts {
    let regular: CTFont
    let bold: CTFont

    func letter(_ text: String, _ cx: CGFloat, _ cy: CGFloat, height: CGFloat, bold useBold: Bool = true) -> CGPath {
        let font = useBold ? bold : regular
        guard let id = glyphID(font, text.unicodeScalars.first!.value), let raw = outline(font, id, .identity) else {
            return CGMutablePath()
        }
        let box = raw.boundingBoxOfPath
        let s = height / box.height
        let t = CGAffineTransform(translationX: cx - box.midX * s, y: cy - box.midY * s).scaledBy(x: s, y: s)
        return outline(font, id, t)!
    }

    func fitted(_ code: UInt32, size: CGFloat = 19) -> CGPath {
        guard let id = glyphID(regular, code), let raw = outline(regular, id, .identity) else { return CGMutablePath() }
        let box = raw.boundingBoxOfPath
        let s = size / max(box.width, box.height)
        let t = CGAffineTransform(translationX: 12 - box.midX * s, y: 9 - box.midY * s).scaledBy(x: s, y: s)
        return outline(regular, id, t)!
    }
}

func symbols(_ fonts: SymbolFonts) -> [UInt32: [Op]] {
    typealias S = Shape
    let cx: CGFloat = 12, cy: CGFloat = 9
    var table: [UInt32: [Op]] = [:]

    func ring(_ r: CGFloat, _ w: CGFloat = 1.4) -> [Op] { [.add(S.circle(cx, cy, r)), .cut(S.circle(cx, cy, r - w))] }
    func frame(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat, _ t: CGFloat = 1.4) -> [Op] {
        [.add(S.rect(x, y, w, h, r)), .cut(S.rect(x + t, y + t, w - 2 * t, h - 2 * t, max(0, r - t)))]
    }
    func cross(_ inset: CGFloat, _ w: CGFloat) -> [Op] {
        [.add(S.stroke(1.5 + inset, -2 + inset, 22.5 - inset, 20 - inset, w)),
         .add(S.stroke(1.5 + inset, 20 - inset, 22.5 - inset, -2 + inset, w))]
    }
    func pad(_ arm: Int?) -> [Op] {
        var ops: [Op] = S.plus(cx, cy, 8, 22).map { .add($0) }
        ops += S.plus(cx, cy, 5.2, 19.2).map { .cut($0) }
        switch arm {
        case 0?: ops.append(.add(S.rect(cx - 2.6, cy + 2.6, 5.2, 7)))
        case 1?: ops.append(.add(S.rect(cx - 2.6, cy - 9.6, 5.2, 7)))
        case 2?: ops.append(.add(S.rect(cx - 9.6, cy - 2.6, 7, 5.2)))
        case 3?: ops.append(.add(S.rect(cx + 2.6, cy - 2.6, 7, 5.2)))
        default: break
        }
        return ops
    }
    func eyes() -> [Op] { [.add(S.circle(8.5, 12, 1.5)), .add(S.circle(15.5, 12, 1.5))] }

    for (offset, letter) in ["A", "B", "X", "Y"].enumerated() {
        table[0xE000 + UInt32(offset)] = ring(11) + [.add(fonts.letter(letter, cx, cy, height: 11))]
    }
    table[0xE004] = frame(1, 1, 22, 16, 4) + [.add(fonts.letter("L", cx, cy, height: 10))]
    table[0xE005] = frame(1, 1, 22, 16, 4) + [.add(fonts.letter("R", cx, cy, height: 10))]
    table[0xE006] = pad(nil)
    table[0xE007] = ring(11) + [.add(S.stroke(cx, cy - 0.7, cx, cy + 7, 1.6)), .add(S.stroke(cx - 0.7, cy, cx + 5, cy - 3, 1.6))]
    let face = frame(1.5, -2, 21, 21, 4)
    table[0xE008] = face + eyes() + [.add(S.band(cx, 8, 4.2, 5.8, 200, 340))]
    table[0xE009] = face + eyes() + [.add(S.stroke(6, 15.5, 10.5, 13.5, 1.4)), .add(S.stroke(18, 15.5, 13.5, 13.5, 1.4)),
                                     .add(S.band(cx, 1.5, 4.2, 5.6, 30, 150))]
    table[0xE00A] = face + eyes() + [.add(S.band(cx, 1, 4.2, 5.6, 25, 155))]
    table[0xE00B] = face + eyes() + [.add(S.rect(7.5, 4.5, 9, 1.5))]
    var sun: [Op] = [.add(S.circle(cx, cy, 4.6))]
    for k in 0..<8 {
        let a = CGFloat(k) * .pi / 4
        sun.append(.add(S.stroke(cx + 6.6 * cos(a), cy + 6.6 * sin(a), cx + 10.6 * cos(a), cy + 10.6 * sin(a), 1.6)))
    }
    table[0xE00C] = sun
    let puffs: [(CGFloat, CGFloat, CGFloat)] = [(7, 7, 4.5), (12.5, 11, 5.5), (17.5, 7.5, 4.5)]
    var cloud: [Op] = puffs.map { .add(S.circle($0.0, $0.1, $0.2)) } + [.add(S.rect(7, 2.5, 10.5, 5))]
    cloud += puffs.map { .cut(S.circle($0.0, $0.1, $0.2 - 1.4)) } + [.cut(S.rect(7, 3.9, 10.5, 4))]
    table[0xE00D] = cloud
    table[0xE00E] = [.add(S.band(cx, 9, 0, 10.5, 0, 180)), .add(S.rect(11.2, -0.5, 1.6, 10)),
                     .add(S.band(9.5, -0.5, 1.3, 2.9, 180, 360))]
    table[0xE00F] = [.add(S.circle(cx, 2, 6.5)), .cut(S.circle(cx, 2, 5.1)), .add(S.circle(cx, 12.5, 4.5)),
                     .cut(S.circle(cx, 12.5, 3.1)), .add(S.rect(8.5, 16.5, 7, 1.5)), .add(S.rect(9.8, 16.5, 4.4, 4.5))]
    table[0xE010] = [.add(S.rect(2, -2, 20, 21, 3)), .cut(fonts.letter("?", cx, 8.5, height: 15))]
    table[0xE011] = [.add(S.rect(2, -2, 20, 21, 3)), .cut(fonts.letter("!", cx, 8.5, height: 15))]
    table[0xE012] = frame(1.5, 1, 21, 15, 0.5) + [.add(S.stroke(2.5, 15, cx, 7.5, 1.4)), .add(S.stroke(21.5, 15, cx, 7.5, 1.4))]
    table[0xE013] = frame(6.5, -2.5, 11, 22, 2) + [.add(S.rect(10, -0.5, 4, 1.4))]
    table[0xE014] = frame(1.5, -1.5, 21, 16, 2.5) + S.plus(cx, 6.5, 3, 9).map { .add($0) } +
        frame(8, 14, 8, 5, 2) + [.cut(S.rect(9.4, 12.5, 5.2, 1.6))]
    for (offset, code) in [0x2660, 0x2666, 0x2665, 0x2663].enumerated() {
        table[0xE015 + UInt32(offset)] = [.add(fonts.fitted(UInt32(code), size: 18))]
    }
    for (offset, code) in [0x2192, 0x2190, 0x2191, 0x2193].enumerated() {
        table[0xE019 + UInt32(offset)] = [.add(fonts.fitted(UInt32(code), size: 20))]
    }
    table[0xE01D] = [.add(S.stroke(cx, -2, cx, 4, 1.4)), .add(S.stroke(cx, 14, cx, 20, 1.4)),
                     .add(S.stroke(1, cy, 7, cy, 1.4)), .add(S.stroke(17, cy, 23, cy, 1.4)), .add(S.circle(cx, cy, 1.6))]
    table[0xE01E] = [.add(S.rect(1.5, 0, 21, 14, 2.5)), .add(S.rect(5.5, 13, 5, 3.5)), .cut(S.circle(cx, 7, 4.6)),
                     .add(S.circle(cx, 7, 3))]
    table[0xE01F] = frame(1.5, -2, 21, 21, 0.5) + cross(2.5, 1.6)
    for (offset, angle) in [135, 90, 45, 0, -45, -90, -135, 180].enumerated() {
        let a = CGFloat(angle)
        table[0xE020 + UInt32(offset)] = [.add(S.band(cx, cy, 8.6, 11, a - 40, a + 40))]
    }
    table[0xE028] = cross(1.5, 1.8)
    for (offset, letter) in ["A", "B", "C"].enumerated() {
        table[0xE029 + UInt32(offset)] = frame(1.5, -2, 21, 22, 3) + [.add(fonts.letter(letter, cx, cy, height: 12))]
    }
    table[0xE070] = frame(1.5, -2, 21, 22, 4) + cross(4.5, 1.8)
    table[0xE071] = [.add(S.rect(1.5, -2, 21, 22, 4))] + cross(4.5, 2.2).map {
        if case .add(let path) = $0 { return Op.cut(path) }
        return $0
    }
    table[0xE072] = [.add(S.band(13, 8, 4.6, 6.6, -90, 90)), .add(S.rect(5, 12.6, 8, 2)), .add(S.rect(9, 1.4, 4, 2)),
                     .add(S.polygon([(3.5, 2.4), (9.5, 6.8), (9.5, -2)]))]
    table[0xE073] = [.add(S.polygon([(cx, 20), (1.5, 10.5), (4, 10.5), (4, -2), (20, -2), (20, 10.5), (22.5, 10.5)])),
                     .cut(S.rect(9.5, -2, 5, 7, 1))]
    table[0xE074] = [.add(S.ellipse(7.5, 6, 3.2, 5.2)), .add(S.ellipse(7.5, -1.5, 2.6, 2)),
                     .add(S.ellipse(16.5, 12, 3.2, 5.2)), .add(S.ellipse(16.5, 4.5, 2.6, 2))]
    table[0xE075] = ring(11, 1.2) + ring(8.6, 1.2) + [.add(fonts.letter("P", cx, cy, height: 9))]
    table[0xE076] = [.add(S.rect(1, -0.5, 15, 11.5, 2)), .add(S.polygon([(15, 5.2), (23, 11), (23, -0.6)])),
                     .add(S.circle(5, 15.5, 3.2)), .add(S.circle(12, 15.5, 3.2))]
    table[0xE077] = ring(11, 1.4) + [.add(S.circle(cx, cy, 6))]
    table[0xE078] = ring(10, 2) + [.cut(S.rect(9, 12, 6, 9)), .add(S.rect(11, 8, 2, 12))]
    table[0xE079] = pad(nil)
    for arm in 0..<4 { table[0xE07A + UInt32(arm)] = pad(arm) }
    return table
}

func symbolGlyph(_ code: UInt32, _ ops: [Op]) -> Glyph {
    var mask = Mask()
    for op in ops {
        switch op {
        case .add(let path): mask.add(Mask(path))
        case .cut(let path): mask.cut(Mask(path))
        }
    }
    return Glyph(code: code, left: 0, width: cellWidth, advance: cellWidth, texels: mask.levels())
}

func decode(_ bytes: [UInt8], _ encoding: String.Encoding) -> UInt32? {
    guard let text = String(data: Data(bytes), encoding: encoding), text.unicodeScalars.count == 1 else { return nil }
    return text.unicodeScalars.first!.value
}

func characterSet() -> [UInt32] {
    var codes = Set<UInt32>()
    let cp932 = String.Encoding(rawValue: CFStringConvertEncodingToNSStringEncoding(
        CFStringEncoding(CFStringEncodings.dosJapanese.rawValue)))
    for row in 0..<94 {
        for cell in 0..<94 {
            if let code = decode([UInt8(0xA1 + row), UInt8(0xA1 + cell)], .japaneseEUC) { codes.insert(code) }
        }
    }
    for lead in Array(0x81...0x9F) + Array(0xE0...0xFC) {
        for trail in Array(0x40...0x7E) + Array(0x80...0xFC) {
            if let code = decode([UInt8(lead), UInt8(trail)], cp932) { codes.insert(code) }
        }
    }
    for code in UInt32(0x20)...0x7E { codes.insert(code) }
    for code in UInt32(0xA0)...0xFF { codes.insert(code) }
    for code in UInt32(0xFF61)...0xFF9F { codes.insert(code) }
    let blocks: [ClosedRange<UInt32>] = [
        0x0100...0x017F, 0x0391...0x03C9, 0x0400...0x045F, 0x2010...0x205E, 0x20A0...0x20BF, 0x2100...0x214F,
        0x2150...0x218F, 0x2190...0x21FF, 0x2460...0x2473, 0x25A0...0x25FF, 0x2600...0x266F, 0x3000...0x30FF,
        0xFF01...0xFF60, 0xFFE0...0xFFEE,
    ]
    for block in blocks { for code in block { codes.insert(code) } }
    for code in [0x0152, 0x0153, 0x0178, 0x0192, 0x02C6, 0x02DC, 0x2122, 0x20AC, 0x2026, 0x2030] as [UInt32] {
        codes.insert(code)
    }
    return codes.filter { !(0xD800...0xF8FF).contains($0) && !(0x7F...0x9F).contains($0) }.sorted()
}

struct Writer {
    var bytes: [UInt8] = []

    mutating func u8(_ v: Int) { bytes.append(UInt8(truncatingIfNeeded: v)) }
    mutating func u16(_ v: Int) { u8(v); u8(v >> 8) }
    mutating func u32(_ v: Int) { u16(v); u16(v >> 16) }
    mutating func text(_ s: String) { bytes += Array(s.utf8) }
    mutating func align(_ n: Int) { while bytes.count % n != 0 { bytes.append(0) } }
    mutating func put32(_ at: Int, _ v: Int) { for i in 0..<4 { bytes[at + i] = UInt8(truncatingIfNeeded: v >> (8 * i)) } }
}

func morton(_ x: Int, _ y: Int) -> Int {
    var m = 0
    for bit in 0..<3 { m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1) }
    return m
}

func buildFont(_ glyphs: [Glyph]) -> [UInt8] {
    let perSheet = columns * rowsPerSheet
    let sheets = (glyphs.count + perSheet - 1) / perSheet
    var w = Writer()

    w.text("CFNT"); w.u16(0xFEFF); w.u16(0x14); w.u32(0x0300_0000)
    let fileSizeAt = w.bytes.count; w.u32(0)
    w.u32(5)

    let alternate = glyphs.firstIndex { $0.code == 0x3F } ?? 0
    w.text("FINF"); w.u32(0x20)
    w.u8(1)
    w.u8(cellHeight)
    w.u16(alternate)
    w.u8(0); w.u8(cellWidth); w.u8(cellWidth)
    w.u8(1)
    let finfOffsets = w.bytes.count; w.u32(0); w.u32(0); w.u32(0)
    w.u8(cellHeight); w.u8(cellWidth); w.u8(baseline); w.u8(0)

    let tglp = w.bytes.count
    w.text("TGLP"); let tglpSizeAt = w.bytes.count; w.u32(0)
    w.u8(cellWidth); w.u8(cellHeight); w.u8(baseline); w.u8(cellWidth)
    w.u32(sheetBytes); w.u16(sheets); w.u16(0xB)
    w.u16(columns); w.u16(rowsPerSheet); w.u16(sheetWidth); w.u16(sheetHeight)
    let sheetDataAt = w.bytes.count; w.u32(0)
    w.align(0x80)
    let sheetData = w.bytes.count
    w.put32(sheetDataAt, sheetData)
    var texture = [UInt8](repeating: 0, count: sheets * sheetBytes)
    let tileRow = sheetWidth / 8 * 32
    for (index, glyph) in glyphs.enumerated() {
        let base = index / perSheet * sheetBytes
        let slot = index % perSheet
        let x0 = slot % columns * (cellWidth + 1) + 1, y0 = slot / columns * (cellHeight + 1) + 1
        for y in 0..<cellHeight {
            for x in 0..<cellWidth {
                let value = glyph.texels[y * cellWidth + x]
                if value == 0 { continue }
                let px = x0 + x, py = y0 + y
                let m = morton(px & 7, py & 7)
                let at = base + (py >> 3) * tileRow + (px >> 3) * 32 + m / 2
                texture[at] |= m & 1 == 0 ? value : value << 4
            }
        }
    }
    w.bytes += texture
    w.align(4)
    w.put32(tglpSizeAt, w.bytes.count - tglp)

    let cwdh = w.bytes.count
    w.text("CWDH"); let cwdhSizeAt = w.bytes.count; w.u32(0)
    w.u16(0); w.u16(glyphs.count - 1); w.u32(0)
    for glyph in glyphs { w.u8(glyph.left); w.u8(glyph.width); w.u8(glyph.advance) }
    w.align(4)
    w.put32(cwdhSizeAt, w.bytes.count - cwdh)

    let ascii = glyphs.prefix { $0.code <= 0x7E }
    precondition(ascii.count == 0x7F - 0x20 && ascii.first?.code == 0x20, "printable ASCII must come first")
    let cmapDirect = w.bytes.count
    w.text("CMAP"); w.u32(0x18)
    w.u16(0x20); w.u16(0x7E); w.u16(0); w.u16(0)
    let nextAt = w.bytes.count; w.u32(0)
    w.u16(0); w.u16(0)
    let rest = glyphs.enumerated().filter { $0.element.code > 0x7E }
    let cmapScan = w.bytes.count
    w.put32(nextAt, cmapScan + 8)
    w.text("CMAP"); let scanSizeAt = w.bytes.count; w.u32(0)
    w.u16(Int(rest.first!.element.code)); w.u16(Int(rest.last!.element.code)); w.u16(2); w.u16(0); w.u32(0)
    w.u16(rest.count)
    for (index, glyph) in rest { w.u16(Int(glyph.code)); w.u16(index) }
    w.align(4)
    w.put32(scanSizeAt, w.bytes.count - cmapScan)

    w.put32(finfOffsets, tglp + 8)
    w.put32(finfOffsets + 4, cwdh + 8)
    w.put32(finfOffsets + 8, cmapDirect + 8)
    w.put32(fileSizeAt, w.bytes.count)
    return w.bytes
}

let arguments = CommandLine.arguments
guard arguments.count == 3 else {
    print("usage: make_emuji_sans <NotoSansJP .otf> <output cbf_std.bcfnt>")
    exit(2)
}
let source = arguments[1]
let font = openFont(source, size: emSize)
let boldPath = (source as NSString).deletingLastPathComponent + "/NotoSansJP-Bold.otf"
let fonts = SymbolFonts(regular: font, bold: FileManager.default.fileExists(atPath: boldPath) ? openFont(boldPath, size: emSize) : font)

var glyphs: [Glyph] = []
for code in characterSet() {
    if let glyph = textGlyph(font, code) { glyphs.append(glyph) }
}
for (code, ops) in symbols(fonts).sorted(by: { $0.key < $1.key }) { glyphs.append(symbolGlyph(code, ops)) }
glyphs.sort { $0.code < $1.code }

let data = buildFont(glyphs)
guard data.count <= sharedFontLimit else {
    FileHandle.standardError.write("font is \(data.count) bytes, over the shared font block (\(sharedFontLimit))\n".data(using: .utf8)!)
    exit(1)
}
do {
    try Data(data).write(to: URL(fileURLWithPath: arguments[2]))
} catch {
    FileHandle.standardError.write("cannot write \(arguments[2])\n".data(using: .utf8)!)
    exit(1)
}
print(String(format: "%@: %d glyphs, %d sheets, %d bytes", arguments[2], glyphs.count,
             (glyphs.count + columns - 1) / columns, data.count))
