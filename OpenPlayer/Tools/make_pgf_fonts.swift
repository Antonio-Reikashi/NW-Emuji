// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics
import CoreText
import Foundation

struct Output {
    let file: String
    let source: String
    let weight: Double
    let points: Double
    let italic: Bool
    let latinOnly: Bool
    let name: String
    let style: String
}

let regular = "NotoSansJP-Regular.otf", medium = "NotoSansJP-Medium.otf", bold = "NotoSansJP-Bold.otf"
let korean = "NotoSansKR.ttf"

func latinSet(_ big: Bool) -> [Output] {
    let points = big ? 10.125 : 7.0
    let first = big ? 0 : 8
    var outputs: [Output] = []
    let styles: [(String, Bool, String)] = [(regular, false, "Regular"), (regular, true, "Italic"),
                                            (bold, false, "Bold"), (bold, true, "Bold Italic")]
    for (index, style) in styles.enumerated() {
        for family in 0...1 {
            outputs.append(Output(file: "ltn\(first + index * 2 + family).pgf", source: style.0, weight: 0,
                                  points: points, italic: style.1, latinOnly: true, name: "Emuji Sans", style: style.2))
        }
    }
    return outputs
}

let outputs: [Output] = [
    Output(file: "jpn0.pgf", source: medium, weight: 0, points: 10.125, italic: false, latinOnly: false,
           name: "Emuji Sans JP", style: "Regular"),
    Output(file: "kr0.pgf", source: korean, weight: 400, points: 10.125, italic: false, latinOnly: false,
           name: "Emuji Sans KR", style: "Regular"),
] + latinSet(true) + latinSet(false)

let dpi = 128.0
let italicSkew: CGFloat = 0.21

struct Bits {
    var bytes: [UInt8] = []
    var position = 0

    mutating func put(_ value: UInt32, _ count: Int) {
        for i in 0..<count {
            if position >> 3 >= bytes.count { bytes.append(0) }
            if (value >> UInt32(i)) & 1 != 0 { bytes[position >> 3] |= UInt8(1 << (position & 7)) }
            position += 1
        }
    }

    mutating func put(signed value: Int32, _ count: Int) {
        put(UInt32(bitPattern: value) & (count == 32 ? 0xffff_ffff : (UInt32(1) << UInt32(count)) - 1), count)
    }

    mutating func alignToWord() {
        while bytes.count % 4 != 0 { bytes.append(0) }
        position = bytes.count * 8
    }
}

func bitsFor(_ value: Int) -> Int {
    var bits = 1
    while bits < 32 && (value >> bits) != 0 { bits += 1 }
    return bits
}

func makeFont(_ path: String, size: CGFloat, weight: Double, italic: Bool) -> CTFont {
    let url = URL(fileURLWithPath: path) as CFURL
    guard let list = CTFontManagerCreateFontDescriptorsFromURL(url) as? [CTFontDescriptor], var descriptor = list.first else {
        FileHandle.standardError.write("cannot open \(path)\n".data(using: .utf8)!)
        exit(1)
    }
    if weight > 0 {
        let axis = 0x7767_6874 as NSNumber
        let attributes = [kCTFontVariationAttribute as String: [axis: weight as NSNumber]] as CFDictionary
        descriptor = CTFontDescriptorCreateCopyWithAttributes(descriptor, attributes)
    }
    var matrix = CGAffineTransform(a: 1, b: 0, c: italic ? italicSkew : 0, d: 1, tx: 0, ty: 0)
    return CTFontCreateWithFontDescriptor(descriptor, size, &matrix)
}

func characters(of font: CTFont, latinOnly: Bool) -> [UInt32] {
    let set = CTFontCopyCharacterSet(font)
    var codes: [UInt32] = []
    for code in UInt32(0x20)...UInt32(0xfffd) {
        if (0x7f...0x9f).contains(code) || (0xd800...0xf8ff).contains(code) || (0xfe00...0xfe0f).contains(code) { continue }
        if latinOnly && !(code < 0x250 || (0x2000...0x206f).contains(code) || (0x20a0...0x20cf).contains(code) ||
                          (0x2100...0x214f).contains(code)) { continue }
        if CFCharacterSetIsLongCharacterMember(set, code) { codes.append(code) }
    }
    return codes
}

struct Glyph {
    var width = 0, height = 0, left = 0, top = 0
    var advance: Int32 = 0
    var pixels: [UInt8] = []
}

func render(_ font: CTFont, _ id: CGGlyph, em: CGFloat) -> Glyph {
    var glyph = Glyph()
    var id = id
    var advance = CGSize.zero
    CTFontGetAdvancesForGlyphs(font, .horizontal, &id, &advance, 1)
    glyph.advance = Int32((advance.width * 64).rounded())

    let side = Int((em * 3).rounded(.up)), origin = Int(em.rounded(.up))
    var canvas = [UInt8](repeating: 0, count: side * side)
    canvas.withUnsafeMutableBytes { buffer in
        guard let context = CGContext(data: buffer.baseAddress, width: side, height: side, bitsPerComponent: 8,
                                      bytesPerRow: side, space: CGColorSpaceCreateDeviceGray(),
                                      bitmapInfo: CGImageAlphaInfo.none.rawValue) else { return }
        context.setAllowsFontSmoothing(false)
        context.setShouldSmoothFonts(false)
        context.setAllowsFontSubpixelPositioning(false)
        context.setShouldAntialias(true)
        context.setFillColor(gray: 1, alpha: 1)
        var position = CGPoint(x: origin, y: origin)
        CTFontDrawGlyphs(font, &id, &position, 1, context)
    }
    let level = canvas.map { UInt8((Int($0) * 15 + 127) / 255) }

    var minX = side, maxX = -1, minRow = side, maxRow = -1
    for row in 0..<side {
        for x in 0..<side where level[row * side + x] != 0 {
            minX = min(minX, x); maxX = max(maxX, x); minRow = min(minRow, row); maxRow = max(maxRow, row)
        }
    }
    if maxX < 0 { return glyph }
    glyph.width = maxX - minX + 1
    glyph.height = maxRow - minRow + 1
    glyph.left = minX - origin
    glyph.top = (side - minRow) - origin
    glyph.pixels.reserveCapacity(glyph.width * glyph.height)
    for row in minRow...maxRow {
        for x in minX...maxX { glyph.pixels.append(level[row * side + x]) }
    }
    return glyph
}

func encodeRows(_ out: inout Bits, _ values: [UInt8]) {
    var i = 0
    while i < values.count {
        var run = 1
        while i + run < values.count && run < 8 && values[i + run] == values[i] { run += 1 }
        if run > 1 {
            out.put(UInt32(run - 1), 4)
            out.put(UInt32(values[i]), 4)
            i += run
            continue
        }
        var literal = 1
        while i + literal < values.count && literal < 8 &&
              !(i + literal + 1 < values.count && values[i + literal] == values[i + literal + 1]) { literal += 1 }
        out.put(UInt32(16 - literal), 4)
        for k in 0..<literal { out.put(UInt32(values[i + k]), 4) }
        i += literal
    }
}

func le32(_ data: inout [UInt8], _ offset: Int, _ value: Int32) {
    let bits = UInt32(bitPattern: value)
    for i in 0..<4 { data[offset + i] = UInt8((bits >> UInt32(8 * i)) & 0xff) }
}

func le16(_ data: inout [UInt8], _ offset: Int, _ value: Int) {
    data[offset] = UInt8(value & 0xff)
    data[offset + 1] = UInt8((value >> 8) & 0xff)
}

func build(_ output: Output, sources: URL, destination: URL) {
    let em = CGFloat(output.points * dpi / 72)
    let em64 = Int32((em * 64).rounded())
    let source = sources.appendingPathComponent(output.source).path
    let font = makeFont(source, size: em, weight: output.weight, italic: output.italic)
    let boxWidth = Int((em * 1.06).rounded()), boxHeight = Int((em * 1.12).rounded())
    let maxTop = Int(em.rounded()), minBottom = -Int((em * 0.3).rounded())
    func fits(_ glyph: Glyph) -> Bool {
        glyph.width <= boxWidth && glyph.height <= boxHeight && glyph.top <= maxTop &&
            glyph.top - glyph.height >= minBottom && glyph.left >= -1
    }
    var smaller: [Int: CTFont] = [:]

    var codes: [UInt32] = []
    var glyphs: [Glyph] = []
    for code in characters(of: font, latinOnly: output.latinOnly) {
        var unit = UniChar(code)
        var id: CGGlyph = 0
        guard CTFontGetGlyphsForCharacters(font, &unit, &id, 1), id != 0 else { continue }
        var glyph = render(font, id, em: em)
        var percent = 95
        while !fits(glyph) && percent >= 60 {
            let scaled = smaller[percent] ?? makeFont(source, size: em * CGFloat(percent) / 100, weight: output.weight,
                                                      italic: output.italic)
            smaller[percent] = scaled
            let advance = glyph.advance
            glyph = render(scaled, id, em: em)
            glyph.advance = advance
            percent -= 5
        }
        if !fits(glyph) { continue }
        codes.append(code)
        glyphs.append(glyph)
    }

    var records = Bits()
    var pointers: [Int] = []
    var maxWidth = 0, maxHeight = 0
    var maxAscender = Int32.min, maxDescender = Int32.max, maxLeft = Int32.min, minCenter = Int32.max
    var maxTopV = Int32.min, maxAdvance = Int32.min
    let emTop = Int((em * 0.88).rounded())
    for glyph in glyphs {
        pointers.append(records.bytes.count / 4)
        var record = Bits()
        record.put(0, 14)
        record.put(UInt32(glyph.width), 7)
        record.put(UInt32(glyph.height), 7)
        record.put(signed: Int32(glyph.left), 7)
        record.put(signed: Int32(glyph.top), 7)
        record.put(1, 6)
        record.put(0, 7)
        record.put(0, 9)
        let metrics: [Int32] = [
            Int32(glyph.width * 64), Int32(glyph.height * 64),
            Int32(glyph.left * 64), Int32(-(glyph.width * 64) / 2),
            Int32(glyph.top * 64), Int32(max(0, emTop - glyph.top) * 64),
            glyph.advance, em64,
        ]
        for value in metrics { record.put(signed: value, 32) }
        if glyph.width > 0 && glyph.height > 0 { encodeRows(&record, glyph.pixels) }
        record.alignToWord()
        guard record.bytes.count < 1 << 14 else { fatalError("glyph record too large") }
        record.bytes[0] = UInt8(record.bytes.count & 0xff)
        record.bytes[1] = (record.bytes[1] & 0xc0) | UInt8((record.bytes.count >> 8) & 0x3f)
        records.bytes += record.bytes
        records.position = records.bytes.count * 8

        maxAdvance = max(maxAdvance, glyph.advance)
        if glyph.width > 0 {
            maxWidth = max(maxWidth, glyph.width)
            maxHeight = max(maxHeight, glyph.height)
            maxAscender = max(maxAscender, metrics[4])
            maxDescender = min(maxDescender, metrics[4] - metrics[1])
            maxLeft = max(maxLeft, metrics[2])
            minCenter = min(minCenter, metrics[3])
            maxTopV = max(maxTopV, metrics[5])
        }
    }

    let first = Int(codes.first!), last = Int(codes.last!)
    let mapBits = bitsFor(glyphs.count)
    let absent = UInt32((1 << mapBits) - 1)
    var map = Bits()
    var next = 0
    for code in first...last {
        if next < codes.count && Int(codes[next]) == code {
            map.put(UInt32(next), mapBits)
            next += 1
        } else {
            map.put(absent, mapBits)
        }
    }
    map.alignToWord()
    let pointerBits = bitsFor(pointers.last!)
    var table = Bits()
    for pointer in pointers { table.put(UInt32(pointer), pointerBits) }
    table.alignToWord()

    var file = [UInt8](repeating: 0, count: 392)
    le16(&file, 2, 392)
    file.replaceSubrange(4..<8, with: Array("PGF0".utf8))
    le32(&file, 8, 2)
    le32(&file, 12, 6)
    le32(&file, 16, Int32(last - first + 1))
    le32(&file, 20, Int32(glyphs.count))
    le32(&file, 24, Int32(mapBits))
    le32(&file, 28, Int32(pointerBits))
    file[32] = 4; file[33] = 4; file[34] = 4
    let size64 = Int32((output.points * 64).rounded()), resolution64 = Int32(dpi * 64)
    le32(&file, 36, size64); le32(&file, 40, size64)
    le32(&file, 44, resolution64); le32(&file, 48, resolution64)
    for (offset, text) in [(53, output.name), (117, output.style)] {
        let bytes = Array(text.utf8.prefix(63))
        file.replaceSubrange(offset..<(offset + bytes.count), with: bytes)
    }
    le16(&file, 182, first)
    le16(&file, 184, last)
    let header: [Int32] = [maxAscender, maxDescender, maxLeft, maxAscender, minCenter, maxTopV,
                           maxAdvance, em64, Int32(maxWidth * 64), Int32(maxHeight * 64)]
    for (index, value) in header.enumerated() { le32(&file, 212 + index * 4, value) }
    le16(&file, 252, maxWidth)
    le16(&file, 254, maxHeight)
    file += map.bytes + table.bytes + records.bytes
    file += [UInt8](repeating: 0, count: 128)

    let target = destination.appendingPathComponent(output.file)
    do {
        try Data(file).write(to: target)
    } catch {
        FileHandle.standardError.write("cannot write \(target.path)\n".data(using: .utf8)!)
        exit(1)
    }
    print(String(format: "%@: %d glyphs, U+%04X..U+%04X, %d bytes, max %dx%d", output.file, glyphs.count, first, last,
                 file.count, maxWidth, maxHeight))
}

let arguments = CommandLine.arguments
guard arguments.count == 3 else {
    print("usage: make_pgf_fonts <source font folder> <output folder>")
    exit(2)
}
let sources = URL(fileURLWithPath: arguments[1]), destination = URL(fileURLWithPath: arguments[2])
for output in outputs { build(output, sources: sources, destination: destination) }
