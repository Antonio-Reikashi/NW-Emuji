#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

def adapt(root):
    header=root/'Generated/NWArchive.h';source=root/'Generated/NWArchive.m'
    h=header.read_text();s=source.read_text()
    if 'progress:(nullable NSProgress *)progress error:(NSError **)error {' in s:return
    needle='+ (nullable NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error;'
    assert needle in h
    h=h.replace(needle,needle+'\n+ (nullable NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory progress:(nullable NSProgress *)progress error:(NSError **)error;')
    needle='+ (NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory error:(NSError **)error {'
    assert needle in s
    s=s.replace(needle,needle+'\n    return [self extract:url into:directory progress:nil error:error];\n}\n+ (NSArray<NWArchiveMember *> *)extract:(NSURL *)url into:(NSURL *)directory progress:(NSProgress *)progress error:(NSError **)error {',1)
    s=s.replace('NSString *failure=nil;','NSString *failure=nil;\n    BOOL cancelled=NO;\n    BOOL suppliedTotal=progress.totalUnitCount>0;',1)
    s=s.replace('        if(++entries>4096)', '        if(progress.cancelled){cancelled=YES;failure=@"Importazione interrotta. L’archivio originale è conservato.";break;}\n        if(++entries>4096)',1)
    s=s.replace('        uint64_t bytes=0;uint8_t buffer[65536];','        if(output && progress && !suppliedTotal && declared>0)progress.totalUnitCount=MAX(0,progress.totalUnitCount)+declared;\n        uint64_t bytes=0;uint8_t buffer[65536];',1)
    s=s.replace('            bytes+=(uint64_t)count;total+=(uint64_t)count;','            if(progress.cancelled){cancelled=YES;failure=@"Importazione interrotta. L’archivio originale è conservato.";break;}\n            bytes+=(uint64_t)count;total+=(uint64_t)count;',1)
    needle='''                failure=@"Non riesco a scrivere il gioco estratto.";break;
            }
'''
    assert needle in s
    s=s.replace(needle,needle+'            if(output && progress)progress.completedUnitCount+=(int64_t)count;\n',1)
    s=s.replace('[NSError errorWithDomain:@"WayfinderArchive" code:1 userInfo:', '[NSError errorWithDomain:(cancelled?NSCocoaErrorDomain:@"WayfinderArchive") code:(cancelled?NSUserCancelledError:1) userInfo:',1)
    header.write_text(h);source.write_text(s)

if __name__=='__main__':adapt(Path(__file__).resolve().parents[1])
