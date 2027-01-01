#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path

def prepare_controller(root: Path):
    vendor=root/'Vendor/ARMSX2/platforms/ios/Swift/Controls'
    glyph=(vendor/'ControllerGlyphs.swift').read_text()
    glyph=glyph.replace('if let letter=wayfinderFaceLetter {', 'if descriptor?.source != .imported, let letter=wayfinderFaceLetter {',1)
    glyph=glyph.replace('if let kind=wayfinderFaceKind {','if descriptor?.source != .imported, let kind=wayfinderFaceKind {',1)
    glyph=glyph.replace('else if let part=wayfinderPart {','else if descriptor?.source != .imported, let part=wayfinderPart {',1)
    glyph=glyph.replace('else if skin == .crispVector {', 'else if skin == .crispVector && descriptor?.source != .imported {',1)
    needle='    var body: some View {\n'
    assert needle in glyph
    glyph=glyph.replace(needle,'    @AppStorage("nw.controller.artwork.enabled") private var nwArtworkEnabled=false\n'+needle,1)
    branch='''        if nwArtworkEnabled && descriptor?.source != .imported && NWControllerArtwork.supports(fileName) {
            NWControllerArtwork(fileName:fileName,label:fallback,fontSize:fallbackFontSize)
        } else '''
    start=glyph.index('    var body: some View {')+len('    var body: some View {\n')
    assert glyph[start:].startswith('        if ')
    glyph=glyph[:start]+branch+glyph[start:].lstrip()
    (root/'Generated/WayfinderControllerGlyphs.swift').write_text('// Wayfinder presentation adaptation; GPL-3.0-or-later.\n'+glyph)
    settings=(vendor/'VirtualPadSettingsView.swift').read_text()
    needle='        Form {\n'
    assert needle in settings
    settings=settings.replace(needle,needle+'            NWControllerAppearanceSection()\n',1)
    (root/'Generated/WayfinderVirtualPadSettingsView.swift').write_text('// Wayfinder presentation adaptation; GPL-3.0-or-later.\n'+settings)

if __name__ == '__main__':
    prepare_controller(Path(__file__).resolve().parents[1])
