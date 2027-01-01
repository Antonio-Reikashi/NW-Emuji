// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics

extension FixedWidthInteger {
    @inlinable static func bounded<F: BinaryFloatingPoint>(_ value: F) -> Self {
        if let exact = Self(exactly: value.rounded(.towardZero)) { return exact }
        return value.isNaN ? 0 : value < 0 ? .min : .max
    }
}

extension Int {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension Int64 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension Int32 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension UInt {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension UInt64 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension UInt32 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension UInt16 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
extension UInt8 {
    init(_ value: Double) { self = .bounded(value) }
    init(_ value: Float) { self = .bounded(value) }
    init(_ value: CGFloat) { self = .bounded(value) }
}
