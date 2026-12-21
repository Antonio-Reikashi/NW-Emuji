# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import re
def adapt_archive(source,file_limit,total_limit):
    source,count=re.subn(r'BOOL cartridge=[^\n]+containsObject:extension\];', 'BOOL cartridge=[@[@"iso",@"cso",@"chd",@"pbp",@"elf",@"img",@"bin",@"cue",@"mdf",@"zso",@"rom",@"rom0",@"rom1",@"rom2",@"erom",@"nvm",@"mec"] containsObject:extension];',source,count=1)
    assert count==1
    entry_limit = r'(int64_t declared=archive_entry_size\(entry\);\n)        if\([^\n]+\) \{'
    source,count=re.subn(entry_limit, lambda m: m[1]+f'        if(declared>{file_limit}ll) {{',source,count=1)
    assert count==1
    source,count=re.subn(r'if\(declared>0 && total\+\(uint64_t\)declared>[^\n]+\) \{',f'if(declared>0 && total+(uint64_t)declared>{total_limit}ull) {{',source,count=1);assert count==1
    source,count=re.subn(r'if\(total>[^\n]+\) \{',f'if(total>{total_limit}ull || (cartridge && bytes>{file_limit}ull)) {{',source,count=1);assert count==1
    return source.replace("2 GB",f"{total_limit//(1024**3)} GB")
