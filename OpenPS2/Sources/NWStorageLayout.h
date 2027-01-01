// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

static inline NSString *NWStorageDocuments(void) {
    return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
}
static inline NSString *NWStorageApplicationSupport(void) {
    return NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
}
static inline NSString *NWStorageUserFolder(NSString *kind, NSString *console) {
    return [[NWStorageDocuments() stringByAppendingPathComponent:kind] stringByAppendingPathComponent:console];
}
static inline NSString *NWStorageEngine(NSString *name) {
    return [[NWStorageApplicationSupport() stringByAppendingPathComponent:@"Engines"] stringByAppendingPathComponent:name];
}
static inline NSString *NWStorageDiagnostics(void) {
    NSString *folder = [NWStorageApplicationSupport() stringByAppendingPathComponent:@"Diagnostics"];
    [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return folder;
}
static inline NSString *NWStorageLogs(void) {
    NSString *folder = [NWStorageDiagnostics() stringByAppendingPathComponent:@"logs"];
    [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return folder;
}
