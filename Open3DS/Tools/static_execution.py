#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
ARCH='#if CITRA_ARCH(x86_64) || CITRA_ARCH(arm64)'
GUARDED='#if (CITRA_ARCH(x86_64) || CITRA_ARCH(arm64)) && !defined(NW_AZAHAR_STATIC_EXECUTION)'
FILES={'src/core/core.cpp':2,'src/core/arm/exclusive_monitor.cpp':2,'src/video_core/shader/shader.cpp':2}
def apply_static_execution(source):
    source=Path(source)
    for relative,count in FILES.items():
        path=source/relative;text=path.read_text()
        if text.count(GUARDED)==count and ARCH not in text:continue
        if text.count(ARCH)!=count or GUARDED in text:
            raise RuntimeError('Pinned source no longer matches static execution guards: '+relative)
        path.write_text(text.replace(ARCH,GUARDED))
if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('source',type=Path);a=p.parse_args();apply_static_execution(a.source)
