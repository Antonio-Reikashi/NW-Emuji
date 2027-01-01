// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWArchive.h"
NS_ASSUME_NONNULL_BEGIN
@interface NWArchiveReader (Tree)
+ (BOOL)extractTree:(NSURL *)url into:(NSURL *)directory error:(NSError **)error;
@end
NS_ASSUME_NONNULL_END
