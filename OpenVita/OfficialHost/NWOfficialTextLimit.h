// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>

static inline NSString *NWOfficialLimitedText(NSString *text, NSUInteger limit) {
    if (limit == 0 || text.length <= limit) return text;
    NSRange next = [text rangeOfComposedCharacterSequenceAtIndex:limit];
    return [text substringToIndex:next.location];
}
