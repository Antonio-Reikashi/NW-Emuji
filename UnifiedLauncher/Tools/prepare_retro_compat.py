#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import re
import shutil
import sys

def replace_once(path, before, after):
    text = path.read_text()
    if text.count(before) != 1:
        raise SystemExit(f"The upstream revision of {path.name} no longer matches the Wayfinder patch")
    path.write_text(text.replace(before, after))


def crc16(data):
    value = 0xFFFF
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = (value >> 1) ^ 0xA001 if value & 1 else value >> 1
    return value


def set_nickname(path, name):
    text = path.read_text()
    start = text.index('uint8_t user_d_stub[]={')
    end = text.index('};', start)
    data = [int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', text[start:end])]
    if len(data) != 512 or data[0x1a] != 3:
        raise SystemExit(f"The upstream revision of {path.name} no longer matches the Wayfinder patch")
    encoded = name.encode('utf-16-le')
    for base in (0, 0x100):
        block = data[base:base + 0x70]
        block[0x06:0x1a] = list(encoded.ljust(20, b'\0'))
        block[0x1a] = len(name)
        value = crc16(block)
        data[base:base + 0x70] = block
        data[base + 0x72], data[base + 0x73] = value & 0xff, value >> 8
    rows = ',\n'.join('      ' + ','.join(f'0x{b:02x}' for b in data[i:i + 8]) for i in range(0, 512, 8))
    path.write_text(text[:start] + 'uint8_t user_d_stub[]={\n' + rows + '\n    ' + text[end:])


def prepare(collection, target):
    adapter = target / 'Sources/Core'
    sky = target / 'Vendor/SkyEmu/src'
    adapter.mkdir(parents=True, exist_ok=True)
    for name in ('NWSkyGBA.c', 'NWSkyGBA.h', 'NWSkyNDS.h', 'NWSkyNDS.inc', 'NWSkyNDSModels.inc', 'NWSkyNDSFine.inc', 'NWSkyNDSRow.inc'):
        shutil.copyfile(collection / 'Sources/Core' / name, adapter / name)
    vendor = collection / 'Vendor/SkyEmu/src'
    sky.mkdir(parents=True, exist_ok=True)
    for name in ('arm7.h', 'gb.h', 'gba.h', 'gba_bios.h', 'nds.h', 'nds_rom_database.h',
                 'sb_types.h', 'shared.h', 'sb_instr_tables.h', 'sb_instr_impl.h'):
        shutil.copyfile(vendor / name, sky / name)
    shutil.copytree(vendor / 'freebios', sky / 'freebios', dirs_exist_ok=True)
    set_nickname(sky / 'nds.h', 'Emuji')
    swi = 'static FORCE_INLINE void arm7_software_interrupt(arm7_t* cpu, uint32_t opcode){\n'
    replace_once(sky / 'arm7.h', swi, (
        'static _Thread_local bool nw_gba_sqrt_fix;\n' + swi
        + '  if(nw_gba_sqrt_fix && cpu->registers[0]==0 && '
          '(arm7_get_thumb_bit(cpu) ? (opcode&0xff) : ((opcode>>16)&0xff))==0x08)return;\n'
    ))


if __name__ == '__main__':
    prepare(*map(Path, sys.argv[1:]))
