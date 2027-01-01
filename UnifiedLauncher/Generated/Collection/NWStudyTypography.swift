import SwiftUI

enum NWStudyTypography {
    static func heading(_ size:CGFloat)->Font{.custom("Georgia",size:size,relativeTo:.title)}
    static func japanese(_ size:CGFloat,strong:Bool=false)->Font{.custom(strong ? "HiraMinProN-W6" : "HiraMinProN-W3",size:size,relativeTo:.body)}
    static let body=Font.custom("Georgia",size:17,relativeTo:.body)
    static let meaning=Font.custom("Georgia",size:18,relativeTo:.body)
}
