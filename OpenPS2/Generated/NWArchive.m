// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWArchive.h"
#include <archive.h>
#include <archive_entry.h>
#include <xlocale.h>
#include <sys/mount.h>
@interface NWArchiveMember()
@property(nonatomic,readwrite,nullable) NSURL *temporaryURL;
@property(nonatomic,readwrite) NSString *name;
@end
@implementation NWArchiveMember
@end
static uint64_t NWArchiveRoom(NSURL *directory) {
    struct statfs volume;
    uint64_t room=statfs(directory.fileSystemRepresentation,&volume)==0?(uint64_t)volume.f_bavail*(uint64_t)volume.f_bsize:0;
    NSNumber *important=[directory resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey] error:nil][NSURLVolumeAvailableCapacityForImportantUsageKey];
    return MAX(room,important?important.unsignedLongLongValue:0);
}
@implementation NWArchiveReader
+ (NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error {
    return [self extract:url into:directory progress:nil error:error];
}
+ (NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory progress:(NSProgress *)progress error:(NSError **)error {
    locale_t utf8=newlocale(LC_CTYPE_MASK,"en_US.UTF-8",NULL);
    locale_t previous=utf8?uselocale(utf8):(locale_t)0;
    struct archive *reader=archive_read_new();
    archive_read_support_filter_none(reader);archive_read_support_filter_gzip(reader);
    archive_read_support_filter_bzip2(reader);archive_read_support_filter_xz(reader);
    archive_read_support_filter_lzma(reader);
    archive_read_support_format_zip(reader);archive_read_support_format_7zip(reader);
    archive_read_support_format_rar(reader);archive_read_support_format_rar5(reader);
    archive_read_support_format_tar(reader);archive_read_support_format_raw(reader);
    NSMutableArray<NWArchiveMember *> *members=[NSMutableArray array];
    NSString *failure=nil;
    BOOL cancelled=NO;
    BOOL suppliedTotal=progress.totalUnitCount>0;
    uint64_t total=0;unsigned entries=0;
    if(archive_read_open_filename(reader,url.fileSystemRepresentation,65536)!=ARCHIVE_OK) {
        failure=NSLocalizedString(@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.",nil);
    }
    struct archive_entry *entry=NULL;
    int status=ARCHIVE_OK;
    while(!failure && ((status=archive_read_next_header(reader,&entry))==ARCHIVE_OK || status==ARCHIVE_WARN)) {
        if(progress.cancelled){cancelled=YES;failure=NSLocalizedString(@"Importazione interrotta. L’archivio originale è conservato.",nil);break;}
        if(++entries>4096){failure=NSLocalizedString(@"L'archivio contiene troppi elementi (massimo 4096).",nil);break;}
        const char *raw=archive_entry_pathname_utf8(entry);
        if(!raw)raw=archive_entry_pathname(entry);
        NSString *name=raw?[[NSString alloc] initWithUTF8String:raw]:nil;
        if(!name){failure=NSLocalizedString(@"Un nome nell'archivio non è leggibile.",nil);break;}
        name=[name stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
        NSArray *parts=name.pathComponents;
        if(name.isAbsolutePath||[parts containsObject:@".."]||[name containsString:@":"]) {
            failure=NSLocalizedString(@"L'archivio contiene un percorso non valido.",nil);break;
        }
        if(archive_entry_symlink(entry)||archive_entry_hardlink(entry)) {
            failure=NSLocalizedString(@"L'archivio contiene collegamenti a file, che non vengono importati.",nil);break;
        }
        if(archive_entry_is_encrypted(entry)>0){failure=NSLocalizedString(@"Gli archivi protetti da password non sono supportati.",nil);break;}
        if(archive_entry_filetype(entry)==AE_IFDIR)continue;
        if(archive_entry_filetype(entry)!=AE_IFREG){failure=NSLocalizedString(@"L'archivio contiene un tipo di elemento non supportato.",nil);break;}
        if(archive_format(reader)==ARCHIVE_FORMAT_RAW)name=url.URLByDeletingPathExtension.lastPathComponent;
        NSString *extension=name.pathExtension.lowercaseString;
#if NW_COLLECTION_PS1
        BOOL disc = [@[@"cue", @"bin", @"iso"] containsObject:extension];
        uint64_t discLimit = [extension isEqualToString:@"cue"] ? 65536 : 900ull * 1024 * 1024;
#else
        BOOL disc = NO;
        uint64_t discLimit = 0;
#endif
        BOOL cartridge=[@[@"iso",@"cso",@"chd",@"pbp",@"elf",@"img",@"bin",@"cue",@"mdf",@"zso",@"rom",@"rom0",@"rom1",@"rom2",@"erom",@"nvm",@"mec",@"cci",@"cxi",@"app",@"3dsx",@"vpk",@"wua",@"wuhb",@"rvz",@"wia",@"gcm",@"gcz",@"ciso",@"dol",@"3ds",@"nup",@"znup",@"nro",@"nso"] containsObject:extension];
        uint64_t cartridgeLimit = [extension isEqualToString:@"nds"] ? 512ull * 1024 * 1024 : 32ull * 1024 * 1024;
#if NW_COMPUTERS
        if ([@[@"d64", @"d71", @"d81", @"g64", @"t64", @"tap", @"prg", @"p00", @"crt", @"adf", @"adz", @"dms", @"hdf", @"hdz", @"lha",
               @"dsk", @"cdt", @"sna", @"cpr", @"tzx", @"z80", @"szx", @"trd", @"scl", @"m3u"] containsObject:extension]) {
            cartridge = YES;
            if ([@[@"hdf", @"hdz", @"lha"] containsObject:extension]) cartridgeLimit = 512ull * 1024 * 1024;
        }
#endif
#if NW_COLLECTION_N64
        if ([@[@"n64", @"z64", @"v64"] containsObject:extension]) {
            cartridge = YES;
            cartridgeLimit = 64ull * 1024 * 1024;
        }
#endif
        BOOL unsupported=[@[@"sfc",@"smc",@"nes",@"nds",@"3ds",@"iso",@"chd",@"nsp",@"xci",@"sms",@"gg",@"md",@"gen",@"z64",@"n64",@"zip",@"7z",@"rar"] containsObject:extension];
        int64_t declared=archive_entry_size(entry);
        if(declared>68719476736ll) {
            failure=NSLocalizedString(@"Un elemento dell'archivio supera la dimensione consentita.",nil);break;
        }
        if(declared>0 && total+(uint64_t)declared>68719476736ull) {
            failure=NSLocalizedString(@"L'archivio supera i 64 GB decompressi.",nil);break;
        }
        NSURL *target=nil;FILE *output=NULL;
        if(cartridge || disc) {
            if(declared>0 && NWArchiveRoom(directory)<(uint64_t)declared+536870912ull){failure=NSLocalizedString(@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.",nil);break;}
            target=[directory URLByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingPathExtension:extension]];
            output=fopen(target.fileSystemRepresentation,"wb");
            if(!output){failure=NSLocalizedString(@"Spazio non disponibile per importare l'archivio.",nil);break;}
        }
        if(output && progress && !suppliedTotal && declared>0)progress.totalUnitCount=MAX(0,progress.totalUnitCount)+declared;
        uint64_t bytes=0;uint8_t buffer[65536];
        la_ssize_t count=0;
        while((count=archive_read_data(reader,buffer,sizeof(buffer)))>0) {
            if(progress.cancelled){cancelled=YES;failure=NSLocalizedString(@"Importazione interrotta. L’archivio originale è conservato.",nil);break;}
            bytes+=(uint64_t)count;total+=(uint64_t)count;
            if(total>68719476736ull || (cartridge && bytes>68719476736ull)) {
                failure=NSLocalizedString(@"L'archivio supera i limiti di decompressione.",nil);break;
            }
            if(output && fwrite(buffer,1,(size_t)count,output)!=(size_t)count) {
                failure=NSLocalizedString(@"Non riesco a scrivere il gioco estratto.",nil);break;
            }
            if(output && progress)progress.completedUnitCount+=(int64_t)count;
            if(output && (bytes>>26)!=((bytes-(uint64_t)count)>>26)) {
                if(NWArchiveRoom(directory)<536870912ull) {
                    failure=NSLocalizedString(@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.",nil);break;
                }
            }
        }
        if(output && fclose(output)!=0 && !failure)failure=NSLocalizedString(@"Non riesco a completare il file estratto.",nil);
        if(count<0 && !failure)failure=NSLocalizedString(@"L'archivio è danneggiato o protetto da password.",nil);
        if(!failure && (cartridge || disc)) {
            NWArchiveMember *member=[NWArchiveMember new];member.name=name.lastPathComponent;member.temporaryURL=target;
            [members addObject:member];
        } else if(!failure && unsupported) {
            NWArchiveMember *member=[NWArchiveMember new];member.name=name.lastPathComponent;
            [members addObject:member];
        }
    }
    if(!failure && status!=ARCHIVE_EOF)failure=NSLocalizedString(@"L'archivio è danneggiato o usa una funzione non supportata.",nil);
    archive_read_free(reader);
    if(utf8){uselocale(previous);freelocale(utf8);}
    if(failure) {
        if(error)*error=[NSError errorWithDomain:(cancelled?NSCocoaErrorDomain:@"WayfinderArchive") code:(cancelled?NSUserCancelledError:1) userInfo:@{NSLocalizedDescriptionKey:failure}];
        return nil;
    }
    return members;
}
@end
