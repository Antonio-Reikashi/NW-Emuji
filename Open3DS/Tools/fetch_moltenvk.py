#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import hashlib,json,sys,tarfile,urllib.request
ROOT=Path(__file__).resolve().parents[1]
out=ROOT/'Vendor/MoltenVK-1.4.1';out.mkdir(parents=True,exist_ok=True)
SOURCES=[('KhronosGroup/MoltenVK','refs/tags/v1.4.1','9985f141902a17de818e264d17c1ce334b748e499ee02fcb4703e4dc0038f89c'),
         ('KhronosGroup/SPIRV-Cross','adec7acbf41a988713cdb85f93f26c8ca5ea863e','1bed78fb2c43c877058c21bf1d9bfa2332df935960c6901bb141f4ef34cd9f03'),
         ('KhronosGroup/SPIRV-Headers','b824a462d4256d720bebb40e78b9eb8f78bbb305','c693867f10a7760ef1bcf85419d51783586768cc2c601d03841bc6a8b2554b9c'),
         ('KhronosGroup/SPIRV-Tools','262bdab48146c937467f826699a40da0fdfc0f1a','8f830936b057003be77e90d37068ff6066eb87a1bab0033f8f2f5feaa966ce56'),
         ('KhronosGroup/Vulkan-Headers','6aefb8eb95c8e170d0805fd0f2d02832ec1e099a','f7e54b9e95a3da54802d62ce7b4995cbad03ae2e4325c26377ea4ec04d0429f1'),
         ('USCiLab/cereal','a56bad8bbb770ee266e930c95d37fff2a5be7fea','12e10fb541270632f6683286ce8c7e8c321fe4addb53fa91ed498b95c1758f93')]
def source_name(repo,rev):return repo.split('/')[1]+'-'+rev.split('/')[-1]+'.tar.gz'
if '--source' in sys.argv:
    folder=out/'source';folder.mkdir(exist_ok=True)
    for repo,rev,sha in SOURCES:
        target=folder/source_name(repo,rev)
        if not target.exists():urllib.request.urlretrieve(f'https://github.com/{repo}/archive/{rev}.tar.gz',target)
        assert hashlib.sha256(target.read_bytes()).hexdigest()==sha,f'source archive digest mismatch: {target.name}'
    if (out/'MoltenVK/LICENSE').is_file():sys.exit(0)
url='https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.1/MoltenVK-all.tar'
digest='2c498bf8c98b88ba1e84c1f153403d4c1a8490c122d9e2a3df238b25d4e10557'
archive=out/'MoltenVK-all.tar'
if not archive.exists():urllib.request.urlretrieve(url,archive)
assert hashlib.sha256(archive.read_bytes()).hexdigest()==digest,'Official release digest mismatch'
with tarfile.open(archive) as source:
    paths=['MoltenVK/LICENSE','MoltenVK/MoltenVK/static/MoltenVK.xcframework/Info.plist']
    selected=[m for m in source.getmembers() if m.name in paths or m.name.startswith(('MoltenVK/MoltenVK/include/','MoltenVK/MoltenVK/static/MoltenVK.xcframework/ios-'))]
    source.extractall(out,members=selected,filter='data')
(out/'provenance.json').write_text(json.dumps(dict(url=url,archiveSHA256=digest,license='Apache-2.0',officialReleaseDigestVerified=True),indent=2)+'\n')
archive.unlink()
