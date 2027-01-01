// SPDX-License-Identifier: GPL-2.0-or-later
#import "NWArchive.h"
#include <archive.h>
#include <archive_entry.h>
#include <xlocale.h>
@interface NWPSPArchiveMember()
@property(nonatomic,readwrite,nullable) NSURL *temporaryURL;
@property(nonatomic,readwrite) NSString *name;
@end
@implementation NWPSPArchiveMember
@end
@implementation NWPSPArchiveReader
+ (NSArray<NWPSPArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error {
    locale_t utf8=newlocale(LC_CTYPE_MASK,"en_US.UTF-8",NULL);
    locale_t previous=utf8?uselocale(utf8):(locale_t)0;
    struct archive *reader=archive_read_new();
    archive_read_support_filter_none(reader);archive_read_support_filter_gzip(reader);
    archive_read_support_filter_bzip2(reader);archive_read_support_filter_xz(reader);
    archive_read_support_filter_lzma(reader);
    archive_read_support_format_zip(reader);archive_read_support_format_7zip(reader);
    archive_read_support_format_rar(reader);archive_read_support_format_rar5(reader);
    archive_read_support_format_tar(reader);archive_read_support_format_raw(reader);
    NSMutableArray<NWPSPArchiveMember *> *members=[NSMutableArray array];
    NSString *failure=nil;
    uint64_t total=0;unsigned entries=0;
    if(archive_read_open_filename(reader,url.fileSystemRepresentation,65536)!=ARCHIVE_OK) {
        failure=@"Non riesco ad aprire l'archivio. Potrebbe essere incompleto o usare una compressione non supportata.";
    }
    struct archive_entry *entry=NULL;
    int status=ARCHIVE_OK;
    while(!failure && ((status=archive_read_next_header(reader,&entry))==ARCHIVE_OK || status==ARCHIVE_WARN)) {
        if(++entries>4096){failure=@"L'archivio contiene troppi elementi (massimo 4096).";break;}
        const char *raw=archive_entry_pathname_utf8(entry);
        if(!raw)raw=archive_entry_pathname(entry);
        NSString *name=raw?[[NSString alloc] initWithUTF8String:raw]:nil;
        if(!name){failure=@"Un nome nell'archivio non è leggibile.";break;}
        name=[name stringByReplacingOccurrencesOfString:@"\\" withString:@"/"];
        NSArray *parts=name.pathComponents;
        if(name.isAbsolutePath||[parts containsObject:@".."]||[name containsString:@":"]) {
            failure=@"L'archivio contiene un percorso non valido.";break;
        }
        if(archive_entry_symlink(entry)||archive_entry_hardlink(entry)) {
            failure=@"L'archivio contiene collegamenti a file, che non vengono importati.";break;
        }
        if(archive_entry_is_encrypted(entry)>0){failure=@"Gli archivi protetti da password non sono supportati.";break;}
        if(archive_entry_filetype(entry)==AE_IFDIR)continue;
        if(archive_entry_filetype(entry)!=AE_IFREG){failure=@"L'archivio contiene un tipo di elemento non supportato.";break;}
        if(archive_format(reader)==ARCHIVE_FORMAT_RAW)name=url.URLByDeletingPathExtension.lastPathComponent;
        NSString *extension=name.pathExtension.lowercaseString;
        BOOL cartridge=[@[@"iso",@"cso",@"chd",@"pbp",@"elf"] containsObject:extension];
        BOOL unsupported=[@[@"sfc",@"smc",@"nes",@"nds",@"3ds",@"iso",@"chd",@"nsp",@"xci",@"sms",@"gg",@"md",@"gen",@"z64",@"n64",@"zip",@"7z",@"rar"] containsObject:extension];
        int64_t declared=archive_entry_size(entry);
        if(declared>2048ll*1024*1024 || (cartridge&&declared>2048ll*1024*1024)) {
            failure=@"Un elemento dell'archivio supera la dimensione consentita.";break;
        }
        if(declared>0 && total+(uint64_t)declared>4096ull*1024*1024) {
            failure=@"L'archivio supera i 4 GB decompressi.";break;
        }
        NSURL *target=nil;FILE *output=NULL;
        if(cartridge) {
            target=[directory URLByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingPathExtension:extension]];
            output=fopen(target.fileSystemRepresentation,"wb");
            if(!output){failure=@"Spazio non disponibile per importare l'archivio.";break;}
        }
        uint64_t bytes=0;uint8_t buffer[65536];
        la_ssize_t count=0;
        while((count=archive_read_data(reader,buffer,sizeof(buffer)))>0) {
            bytes+=(uint64_t)count;total+=(uint64_t)count;
            if(total>4096ull*1024*1024 || (cartridge && bytes>2048ull*1024*1024)) {
                failure=@"L'archivio supera i limiti di decompressione.";break;
            }
            if(output && fwrite(buffer,1,(size_t)count,output)!=(size_t)count) {
                failure=@"Non riesco a scrivere il gioco estratto.";break;
            }
        }
        if(output && fclose(output)!=0 && !failure)failure=@"Non riesco a completare il file estratto.";
        if(count<0 && !failure)failure=@"L'archivio è danneggiato o protetto da password.";
        if(!failure && cartridge) {
            NWPSPArchiveMember *member=[NWPSPArchiveMember new];member.name=name.lastPathComponent;member.temporaryURL=target;
            [members addObject:member];
        } else if(!failure && unsupported) {
            NWPSPArchiveMember *member=[NWPSPArchiveMember new];member.name=name.lastPathComponent;
            [members addObject:member];
        }
    }
    if(!failure && status!=ARCHIVE_EOF)failure=@"L'archivio è danneggiato o usa una funzione non supportata.";
    archive_read_free(reader);
    if(utf8){uselocale(previous);freelocale(utf8);}
    if(failure) {
        if(error)*error=[NSError errorWithDomain:@"WayfinderArchive" code:1 userInfo:@{NSLocalizedDescriptionKey:failure}];
        return nil;
    }
    return members;
}
@end
