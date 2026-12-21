#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import os
import sys
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument('--out', required=True)
ap.add_argument('--gen', required=True)
ap.add_argument('--icon', required=True)
a = ap.parse_args()
os.environ.setdefault('WG_FONT_OUT', str(Path(a.gen) / 'fonts'))
sys.argv = [sys.argv[0], '--switch', '--scale', '2.0', '--out', a.out,
            '--header', str(Path(a.gen) / 'gen_assets_switch.h'), '--icon', a.icon]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_assets
build_assets.main()
