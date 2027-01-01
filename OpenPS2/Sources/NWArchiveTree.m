// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWArchiveTree.h"
#include <archive.h>
#include <archive_entry.h>
#include <xlocale.h>
#include <sys/mount.h>

static const NSUInteger NWTreeMaxEntries = 200000;
static const uint64_t NWTreeMaxBytes = 64ull * 1024 * 1024 * 1024;
static const uint64_t NWTreeMargin = 512ull * 1024 * 1024;

static uint64_t NWTreeRoom(NSURL *directory) {
    struct statfs volume;
    uint64_t room = statfs(directory.fileSystemRepresentation, &volume) == 0 ? (uint64_t)volume.f_bavail * (uint64_t)volume.f_bsize : 0;
    NSNumber *important = [directory resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey] error:nil][NSURLVolumeAvailableCapacityForImportantUsageKey];
    return MAX(room, important ? important.unsignedLongLongValue : 0);
}

@implementation NWArchiveReader (Tree)

+ (BOOL)extractTree:(NSURL *)url into:(NSURL *)directory error:(NSError **)error {
    locale_t utf8 = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", NULL);
    locale_t previous = utf8 ? uselocale(utf8) : (locale_t)0;
    struct archive *reader = archive_read_new();
    archive_read_support_filter_none(reader);
    archive_read_support_filter_gzip(reader);
    archive_read_support_filter_bzip2(reader);
    archive_read_support_filter_xz(reader);
    archive_read_support_filter_lzma(reader);
    archive_read_support_format_zip(reader);
    archive_read_support_format_7zip(reader);
    archive_read_support_format_rar(reader);
    archive_read_support_format_rar5(reader);
    archive_read_support_format_tar(reader);
    NSString *failure = nil;
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *root = directory.URLByStandardizingPath;
    NSString *base = [root.path stringByAppendingString:@"/"];
    uint64_t total = 0;
    NSUInteger entries = 0;
    int status = ARCHIVE_OK;
    if (archive_read_open_filename(reader, url.fileSystemRepresentation, 65536) != ARCHIVE_OK) {
        failure = NSLocalizedString(@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.", nil);
    }
    struct archive_entry *entry = NULL;
    while (!failure && (status = archive_read_next_header(reader, &entry)) == ARCHIVE_OK) {
        if (++entries > NWTreeMaxEntries) { failure = NSLocalizedString(@"L'archivio supera i limiti di decompressione.", nil); break; }
        const char *raw = archive_entry_pathname_utf8(entry);
        if (!raw) raw = archive_entry_pathname(entry);
        NSString *name = raw ? [[NSString alloc] initWithUTF8String:raw] : nil;
        name = [name stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
        NSArray<NSString *> *parts = name.pathComponents;
        if (name.length == 0 || name.isAbsolutePath || [parts containsObject:@".."] || [name containsString:@":"]
            || archive_entry_symlink(entry) || archive_entry_hardlink(entry)) {
            failure = NSLocalizedString(@"L'archivio contiene un percorso non valido.", nil); break;
        }
        if (archive_entry_is_encrypted(entry) > 0) {
            failure = NSLocalizedString(@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.", nil); break;
        }
        NSURL *target = [root URLByAppendingPathComponent:name].URLByStandardizingPath;
        if (![target.path hasPrefix:base]) { failure = NSLocalizedString(@"L'archivio contiene un percorso non valido.", nil); break; }
        if (archive_entry_filetype(entry) == AE_IFDIR) {
            if (![fm createDirectoryAtURL:target withIntermediateDirectories:YES attributes:nil error:nil]) {
                failure = NSLocalizedString(@"Non riesco a scrivere il gioco estratto.", nil); break;
            }
            continue;
        }
        if (archive_entry_filetype(entry) != AE_IFREG) { failure = NSLocalizedString(@"L'archivio contiene un percorso non valido.", nil); break; }
        int64_t declared = archive_entry_size(entry);
        if (declared > 0 && total + (uint64_t)declared > NWTreeMaxBytes) {
            failure = NSLocalizedString(@"L'archivio supera i limiti di decompressione.", nil); break;
        }
        if (declared > 0 && NWTreeRoom(root) < (uint64_t)declared + NWTreeMargin) {
            failure = NSLocalizedString(@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.", nil); break;
        }
        if (![fm createDirectoryAtURL:target.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil]) {
            failure = NSLocalizedString(@"Non riesco a scrivere il gioco estratto.", nil); break;
        }
        FILE *output = fopen(target.fileSystemRepresentation, "wb");
        if (!output) { failure = NSLocalizedString(@"Non riesco a scrivere il gioco estratto.", nil); break; }
        uint8_t buffer[65536];
        la_ssize_t count = 0;
        while ((count = archive_read_data(reader, buffer, sizeof(buffer))) > 0) {
            total += (uint64_t)count;
            if (total > NWTreeMaxBytes) { failure = NSLocalizedString(@"L'archivio supera i limiti di decompressione.", nil); break; }
            if ((total >> 26) != ((total - (uint64_t)count) >> 26) && NWTreeRoom(root) < NWTreeMargin) {
                failure = NSLocalizedString(@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.", nil); break;
            }
            if (fwrite(buffer, 1, (size_t)count, output) != (size_t)count) {
                failure = NSLocalizedString(@"Non riesco a scrivere il gioco estratto.", nil); break;
            }
        }
        if (fclose(output) != 0 && !failure) failure = NSLocalizedString(@"Non riesco a scrivere il gioco estratto.", nil);
        if (count < 0 && !failure) {
            failure = NSLocalizedString(@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.", nil);
        }
    }
    if (!failure && status != ARCHIVE_EOF) {
        failure = NSLocalizedString(@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.", nil);
    }
    archive_read_free(reader);
    if (utf8) { uselocale(previous); freelocale(utf8); }
    if (failure) {
        if (error) *error = [NSError errorWithDomain:@"WayfinderArchive" code:1 userInfo:@{NSLocalizedDescriptionKey: failure}];
        return NO;
    }
    return YES;
}

@end
