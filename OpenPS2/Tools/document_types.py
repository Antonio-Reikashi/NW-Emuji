# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import re, sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import variant  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
PREFIX = 'com.nihongowayfinder.emuji'
CARTRIDGE = 'com.nihongowayfinder.cartridge'

SYSTEM = {'bin': 'com.apple.macbinary-archive', 'gz': 'org.gnu.gnu-zip-archive', 'zip': 'public.zip-archive'}
PUBLIC = {'iso': ('public.iso-image', ['public.disk-image', 'public.data'])}
NEVER = {'app', 'md', 'm3u', 'lha', 'cpr'}
TOO_BROAD = {'public.data', 'public.item', 'public.content', 'public.archive', 'public.disk-image', 'public.executable',
             'public.text', 'public.plain-text', 'com.apple.application', 'com.apple.application-bundle',
             'com.apple.disk-image', 'public.folder', 'public.directory'}

KINDS = {
    'disc': 'Immagine disco',
    'program': 'Programma ELF',
    'dol': 'Programma DOL',
    'archive': 'Archivio compresso',
    'psp': 'Gioco PSP',
    'vita': 'Pacchetto PS Vita',
    'pack': 'Pacchetto compresso',
    '3ds': 'Gioco Nintendo 3DS',
    'switch': 'Gioco Nintendo Switch',
    'cartridge': 'Cartuccia di gioco',
    'computer': 'Disco o cassetta per computer',
}

ALWAYS = ''
UNIFIED = 'NW_UNIFIED_COLLECTION'
DOLPHIN = 'NW_DOLPHIN'
SWITCH = 'NW_SWITCH'
RETRO = 'NW_UNIFIED_COLLECTION AND NW_EMUJI_RETRO'
N64 = 'NW_UNIFIED_COLLECTION AND NW_EMUJI_RETRO AND nw_native_n64'
C64, AMIGA, CPC, ZX, COMPUTERS = [f'NW_UNIFIED_COLLECTION AND NW_EMUJI_RETRO AND NW_COMPUTER{name}' for name in ('_C64', '_AMIGA', '_CPC', '_ZX', 'S')]

ROWS = [
    ('iso', 'disc', ('ps2', 'psp', 'gc'), ALWAYS, True),
    ('bin', 'disc', ('ps2', 'retro'), ALWAYS, True),
    ('img', 'disc', ('ps2',), ALWAYS, True),
    ('mdf', 'disc', ('ps2',), ALWAYS, True),
    ('chd', 'disc', ('ps2', 'psp'), ALWAYS, True),
    ('cso', 'disc', ('ps2', 'psp'), ALWAYS, True),
    ('zso', 'disc', ('ps2',), ALWAYS, True),
    ('gz', 'archive', ('ps2',), ALWAYS, True),
    ('elf', 'program', ('ps2', 'psp', '3ds', 'gc', 'wii'), ALWAYS, True),
    ('pbp', 'psp', ('psp',), ALWAYS, True),
    ('vpk', 'vita', ('vita',), ALWAYS, True),
    ('nwpk', 'pack', ('vita',), ALWAYS, True),
    ('3ds', '3ds', ('3ds',), UNIFIED, True),
    ('cci', '3ds', ('3ds',), UNIFIED, True),
    ('cxi', '3ds', ('3ds',), UNIFIED, True),
    ('3dsx', '3ds', ('3ds',), UNIFIED, True),
    ('zcci', '3ds', ('3ds',), UNIFIED, True),
    ('zcxi', '3ds', ('3ds',), UNIFIED, True),
    ('z3dsx', '3ds', ('3ds',), UNIFIED, True),
    ('gcm', 'disc', ('gc',), DOLPHIN, True),
    ('ciso', 'disc', ('gc',), DOLPHIN, True),
    ('gcz', 'disc', ('gc',), DOLPHIN, True),
    ('rvz', 'disc', ('gc', 'wii'), DOLPHIN, True),
    ('wia', 'disc', ('gc', 'wii'), DOLPHIN, True),
    ('dol', 'dol', ('gc', 'wii'), DOLPHIN, True),
    ('nup', 'switch', ('switch',), SWITCH, True),
    ('znup', 'switch', ('switch',), SWITCH, True),
    ('nro', 'switch', ('switch',), SWITCH, True),
    ('nso', 'switch', ('switch',), SWITCH, True),
    ('zip', 'archive', ('retro',), RETRO, True),
    *[(ext, 'cartridge', ('retro',), RETRO, True) for ext in
      ['gb', 'gbc', 'gba', 'sfc', 'smc', 'nes', 'sms', 'gg', 'gen', 'pce', 'sgx', 'ws', 'wsc', 'msx', 'msx2', 'rom',
       'a26', 'nds', 'sg', 'sg1000']],
    *[(ext, 'cartridge', ('retro',), N64, True) for ext in ['n64', 'z64', 'v64']],
    *[(ext, 'computer', ('computer',), C64, True) for ext in ['d64', 'd71', 'd81', 'g64', 't64', 'prg', 'p00', 'crt']],
    *[(ext, 'computer', ('computer',), AMIGA, True) for ext in ['adf', 'adz', 'dms', 'hdf', 'hdz']],
    *[(ext, 'computer', ('computer',), CPC, True) for ext in ['cdt']],
    *[(ext, 'computer', ('computer',), ZX, True) for ext in ['tzx', 'z80', 'szx', 'trd', 'scl']],
    *[(ext, 'computer', ('computer',), COMPUTERS, True) for ext in ['tap', 'dsk', 'sna']],
]
OWNER = {'rvz', 'wia', 'gcz', 'ciso', 'cso', 'zso', 'chd', 'vpk', 'cci', 'cxi', '3dsx', 'zcci', 'zcxi', 'z3dsx', 'gcm',
         'nwpk', 'nup', 'znup'}
EXPORTED = {'nwpk'}


def rank(ext):
    return 'Owner' if ext in OWNER else 'Alternate'


def uti(ext, kind):
    if ext in SYSTEM:
        return SYSTEM[ext]
    if ext in PUBLIC:
        return PUBLIC[ext][0]
    if kind == 'cartridge':
        return f'{CARTRIDGE}.{ext}'
    return f'{PREFIX}.{ext}'


def declarations():
    out = []
    for ext, kind, _, _, _ in ROWS:
        if ext in SYSTEM:
            continue
        conforms = PUBLIC[ext][1] if ext in PUBLIC else ['public.data']
        out.append((uti(ext, kind), KINDS[kind], conforms, ext, ext in EXPORTED))
    return out


def rows_for(store, flags):
    def holds(condition):
        return all(term in flags for term in condition.split(' AND ') if term)
    return [row for row in ROWS if holds(row[3]) and (row[4] or not store)]


def _xml(value, indent):
    pad = '\t' * indent
    if isinstance(value, str):
        return f'{pad}<string>{value}</string>\n'
    if isinstance(value, list):
        return f'{pad}<array>\n' + ''.join(_xml(v, indent + 1) for v in value) + f'{pad}</array>\n'
    if isinstance(value, dict):
        body = ''.join(f'{pad}\t<key>{k}</key>\n' + _xml(v, indent + 1) for k, v in value.items())
        return f'{pad}<dict>\n{body}{pad}</dict>\n'
    raise TypeError(value)


def document_type(kind, rank_name, utis):
    return _xml({'CFBundleTypeName': KINDS[kind], 'CFBundleTypeRole': 'Viewer', 'LSHandlerRank': rank_name,
                 'LSItemContentTypes': utis}, 2)


def declaration(identifier, description, conforms, ext):
    return _xml({'UTTypeIdentifier': identifier, 'UTTypeDescription': description, 'UTTypeConformsTo': conforms,
                 'UTTypeTagSpecification': {'public.filename-extension': [ext]}}, 2)


def groups():
    out = {}
    for ext, kind, _, condition, store in ROWS:
        out.setdefault((condition, store, kind, rank(ext)), []).append(uti(ext, kind))
    return out


def cmake():
    lines = ['# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)',
             '# SPDX-License-Identifier: GPL-3.0-or-later',
             'set(NW_DOCUMENT_TYPES_PLIST "")', 'set(NW_IMPORTED_TYPES_PLIST "")', 'set(NW_EXPORTED_TYPES_PLIST "")']

    def block(condition, store, variable, text):
        terms = [t for t in condition.split(' AND ') if t] + ([] if store else ['NOT NW_DECRYPTED_ONLY'])
        escaped = text.replace('\\', '\\\\').replace('"', '\\"').replace('\t', '\\t').replace('\n', '\\n')
        body = f'string(APPEND {variable} "{escaped}")'
        if not terms:
            lines.append(body)
        else:
            lines.extend([f'if({" AND ".join(terms)})', '  ' + body, 'endif()'])

    for (condition, store, kind, rank_name), utis in groups().items():
        block(condition, store, 'NW_DOCUMENT_TYPES_PLIST', document_type(kind, rank_name, utis))
    rows = {ext: row for row in ROWS for ext in [row[0]]}
    for identifier, description, conforms, ext, exported in declarations():
        _, _, _, condition, store = rows[ext]
        variable = 'NW_EXPORTED_TYPES_PLIST' if exported else 'NW_IMPORTED_TYPES_PLIST'
        block(condition, store, variable, declaration(identifier, description, conforms, ext))
    return '\n'.join(lines) + '\n'


def _set(text, pattern, source):
    match = re.search(pattern, text, re.S)
    assert match, f'{source}: list not found ({pattern})'
    return set(re.findall(r'"([A-Za-z0-9]+)"', match.group(1)))


def swift_lists(root=ROOT, switch=True):
    shell = root / 'OpenPS2/Shell'
    files = (shell / 'Compat/NWPS2Files.swift').read_text()
    library = variant.resolve((shell / 'Compat/NWPlayerLibrary.swift').read_text(), switch)
    probe = (shell / 'ShellDiscProbe.swift').read_text()
    catalog = (shell / 'ShellLibraryCatalog.swift').read_text()
    cartridges = (root / 'UnifiedLauncher/Generated/Collection/GameLibrary.swift').read_text()
    n3ds_store = _set(probe, r'static let n3dsExtensions: Set<String> = \[(.*?)\]', 'ShellDiscProbe')
    return {
        'ps2': _set(files, r'static let gameTypes=Set\(\[(.*?)\]\)', 'NWPS2Files'),
        'psp': _set(library, r'var extensions:Set<String>\{.*?self == \.psp \? \[(.*?)\]', 'NWPlayerLibrary'),
        'gc': _set(library, r'static let gameCubeTypes:Set<String>=\[(.*?)\]', 'NWPlayerLibrary'),
        'wii': _set(library, r'static let wiiTypes:Set<String>=\[(.*?)\]', 'NWPlayerLibrary'),
        'switch': _set(library, r'static let switchTypes:Set<String>=\[(.*?)\]', 'NWPlayerLibrary'),
        '3ds': _set(probe, r'static let n3dsGameTypes: Set<String> = \[(.*?)\]', 'ShellDiscProbe'),
        '3ds-store': n3ds_store,
        'vita': {e.lower() for e in _set(catalog, r'case \.vita: \[(.*?)\]', 'ShellLibraryCatalog')},
        'vita-pack': {'nwpk'} if '"psv"' in probe and 'case "psv": return .vita' in probe else set(),
        'retro': _set(cartridges, r'var extensions=\[(.*?)\]', 'GameLibrary'),
        'n64': _set(cartridges, r'extensions \+= \[(.*?)\]', 'GameLibrary'),
        'computer': {ext for ext, _ in re.findall(r'"([a-z0-9]+)": \[("[^\]]*)\]', (shell / 'ShellComputerProbe.swift').read_text().split('static let extensions')[1].split('\n    ]\n')[0])},
    }


def check(root=ROOT, switch=None):
    switch = variant.switch_enabled() if switch is None else switch
    lists = swift_lists(root, switch)
    problems = []

    def table(console, store=None):
        return {ext for ext, _, consoles, _, in_store in ROWS
                if console in consoles and (store is None or in_store == store)}

    def compare(name, mine, theirs):
        if mine != theirs:
            problems.append(f'{name}: table {sorted(mine)} != importer {sorted(theirs)}')

    for console in ['ps2', 'psp', 'gc', 'wii', 'switch']:
        compare(console, table(console) if console != 'switch' or switch else set(), lists[console])
    compare('3ds (store)', table('3ds', True), (lists['3ds'] | lists['3ds-store']) - NEVER)
    compare('vita', table('vita'), lists['vita'] | lists['vita-pack'])
    retro = {ext for ext, kind, consoles, _, _ in ROWS if 'retro' in consoles and kind != 'archive'}
    compare('classic consoles', retro, (lists['retro'] | lists['n64']) - NEVER)
    compare('home computers', table('computer'), lists['computer'] - NEVER)
    for ext, kind, _, _, _ in ROWS:
        if ext in NEVER:
            problems.append(f'{ext}: never claimed')
        if uti(ext, kind) in TOO_BROAD:
            problems.append(f'{ext}: {uti(ext, kind)} would claim unrelated files')
    names = [row[0] for row in ROWS]
    problems += [f'{ext}: listed twice' for ext in sorted({e for e in names if names.count(e) > 1})]
    problems += [f'{ext}: Owner rank for an extension not in the table' for ext in sorted(OWNER - set(names))]
    return problems


if __name__ == '__main__':
    found = check()
    print('\n'.join(found) if found else 'document types: PASS (table matches the importers)')
    sys.exit(1 if found else 0)
