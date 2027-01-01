// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import CoreGraphics
import Foundation

func nwJSONSafe(_ value: Any) -> Any {
    switch value {
    case let dictionary as [String: Any]: return dictionary.mapValues(nwJSONSafe)
    case let array as [Any]: return array.map(nwJSONSafe)
    case let number as Double: return number.isFinite ? number : NSNull()
    case let number as CGFloat: return number.isFinite ? number : NSNull()
    case let number as Float: return number.isFinite ? number : NSNull()
    case let number as NSNumber:
        let double = number.doubleValue
        return double.isFinite ? number : NSNull()
    default: return value
    }
}
