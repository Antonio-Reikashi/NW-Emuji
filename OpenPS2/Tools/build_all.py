# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build NW-Emuji from source: archive libraries, the 3DS, GameCube/Wii, Nintendo Switch, Wii U, Xbox 360 and Xbox engine
frameworks and the home computer engines, then the app with the PS2, PSP and PS Vita engines. The PS Vita engine is
built before, with OpenVita/Tools/build_engine.py.

    python3 OpenPS2/Tools/build_all.py simulator [--store]
    python3 OpenPS2/Tools/build_all.py device [--team TEAMID] [--store] [--bundle-id ID]

The team of a device build defaults to NW_TEAM_ID or ~/.config/nwemuji-build/local.json (Tools/local_config.py).

--store builds the configuration distributed on the App Store (only unencrypted software is accepted).
"""
import argparse, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

def run(args):
    print('>', ' '.join(str(a) for a in args), flush=True)
    subprocess.run([str(a) for a in args], check=True, cwd=ROOT)

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('platform', choices=['simulator', 'device'])
    p.add_argument('--store', action='store_true', help='App Store configuration')
    p.add_argument('--team', help='development team for a signed device build')
    p.add_argument('--bundle-id', help='app bundle identifier')
    p.add_argument('--jobs', type=int, default=6)
    p.add_argument('--skip-engines', action='store_true', help='reuse the engine frameworks already built')
    a = p.parse_args()
    if a.platform == 'device' and not a.team:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import local_config
        a.team = local_config.require('team', 'A device build')
    py = sys.executable
    if not a.skip_engines:
        run([py, 'OpenPlayer/Tools/build_archives.py'])
        if not (ROOT / 'Open3DS/Vendor/MoltenVK-1.4.1/MoltenVK/MoltenVK/static').is_dir():
            run([py, 'Open3DS/Tools/fetch_moltenvk.py'])
        three_ds = [py, 'Open3DS/Tools/build.py', a.platform, '--renderer', 'vulkan', '--jobs', str(a.jobs)]
        run(three_ds + (['--decrypted-only'] if a.store else []))
        dolphin = ['zsh', 'OpenDolphin/Tools/build_dolphincore.sh', '--source', 'OpenDolphin/Vendor/dolphin', '--jobs', str(a.jobs)]
        run(dolphin + (['--decrypted-only'] if a.store else []))
        run([py, 'OpenPS2/Tools/metal_driver_build.py', '--jobs', str(a.jobs)])
        run([py, 'OpenNX/Tools/build_engine.py', '--sdk', 'iphoneos' if a.platform == 'device' else 'iphonesimulator', '--jobs', str(a.jobs)])
        if (ROOT / 'OpenWiiU/core').is_dir():
            run(['bash', 'OpenPS2/Tools/wiiu_engine_build.sh'])
        if (ROOT / 'OpenX360/Vendor/xenia').is_dir():
            run(['bash', 'OpenPS2/Tools/x360_engine_build.sh'])
        if (ROOT / 'OpenXbox/Vendor/xbox').is_dir():
            run(['bash', 'OpenPS2/Tools/xbox_engine_build.sh'])
        if (ROOT / 'OpenComputers/Vendor/computers/build.sh').is_file():
            run(['bash', 'OpenComputers/Vendor/computers/build.sh', ROOT / 'OpenPS2/Vendor/Prebuilt/Computers'])
    app = [py, 'OpenPS2/Tools/build.py', a.platform, '--decrypted-only', 'on' if a.store else 'off',
           '--distribution', 'unified', '--emuji-retro', '--gamecube', 'on', '--switch', 'on', '--experimental-engine-slices', '--three-ds-renderer', 'vulkan', '--jobs', str(a.jobs)]
    for flag, name in (('--wiiu', 'WiiU/NWWiiUCore'), ('--x360', 'X360/NWX360Core'), ('--xbox', 'Xbox/NWXboxCore')):
        if (ROOT / 'OpenPS2/Vendor/Prebuilt' / (name + '.xcframework')).is_dir():
            app += [flag, 'on']
    if a.platform == 'device':
        app += ['--sign', '--experimental-device-3ds', '--team', a.team]
    if a.bundle_id:
        app += ['--bundle-id', a.bundle_id]
    if a.store:
        app += ['--no-overlays']
    run(app)
    if a.store:
        location = 'Device/Release-iphoneos' if a.platform == 'device' else 'Simulator/Release-iphonesimulator'
        bundle = ROOT / 'OpenPS2/Build' / location / 'Emuji.app'
        run([py, 'OpenPS2/Tools/check_licenses.py', '--app', bundle, '--require-retro'])

if __name__ == '__main__':
    main()
