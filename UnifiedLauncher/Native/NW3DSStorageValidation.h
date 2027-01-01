// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>

static inline BOOL NW3DSResolvedStorageIsIsolated(NSURL *requestedUser,NSURL *actualUser,NSURL *actualShader) {
    if(!requestedUser.isFileURL || !actualUser.isFileURL || !actualShader.isFileURL)return NO;
    NSArray<NSString *> *expected=requestedUser.URLByResolvingSymlinksInPath.URLByStandardizingPath.pathComponents;
    NSArray<NSString *> *user=actualUser.URLByResolvingSymlinksInPath.URLByStandardizingPath.pathComponents;
    NSArray<NSString *> *shader=actualShader.URLByResolvingSymlinksInPath.URLByStandardizingPath.pathComponents;
    expected=[expected arrayByAddingObject:@"Azahar"];
    return [user isEqualToArray:expected] && shader.count>user.count && [[shader subarrayWithRange:NSMakeRange(0,user.count)] isEqualToArray:user];
}
