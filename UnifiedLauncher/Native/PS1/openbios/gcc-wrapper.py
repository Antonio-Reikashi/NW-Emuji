#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: MIT
import sys, subprocess, os, tempfile
Z = '@ZIG@'; G = '@GNU@'
a = sys.argv[1:]
if '-Q' in a: sys.exit(1)
def run(c):
    r = subprocess.run(c)
    if r.returncode: sys.exit(r.returncode)
out = a[a.index('-o') + 1] if '-o' in a else None
srcs = [x for x in a if x.endswith(('.c', '.s', '.S', '.cpp', '.cc'))]
incs = [x for x in a if x.startswith('-I')]
if '-M' in a:
    open(a[a.index('-MF') + 1], 'w').write(''); sys.exit(0)
if '-c' in a:
    src = srcs[0]
    asflags = ['-march=mips1', '-32', '-EL', '-mfp32', '-non_shared', '-g', *incs]
    for x in a:
        if x.startswith('-Wa,'): asflags += x[4:].split(',')
    if src.endswith('.s'):
        run([G + 'as', *asflags, '-o', out or src[:-2] + '.o', src])
    else:
        drop = ('-mno-llsc', '-mno-shared', '-ffat-lto-objects', '-fno-fuse-ops-with-volatile-access', '-g')
        cf = [x for x in a if x not in drop and x not in ('-c', src) and not x.startswith('-Wl,')]
        if '-o' in cf: i = cf.index('-o'); del cf[i:i + 2]
        t = tempfile.mktemp(suffix='.s')
        run([Z, 'c++' if src.endswith(('.cpp', '.cc')) else 'cc', '-target', 'mipsel-freestanding-none', '-Wno-unused-command-line-argument',
             '-fno-asynchronous-unwind-tables', '-fno-unwind-tables', '-fno-integrated-as', '-mno-check-zero-division',
             '-Xclang', '-target-feature', '-Xclang', '+noabicalls', '-w', '-S', *cf, '-o', t, src])
        run([G + 'as', '-march=mips1', '-32', '-EL', '-mfp32', '-non_shared', *incs, '-o', out or os.path.splitext(src)[0] + '.o', t])
        os.unlink(t)
    sys.exit(0)
ld = [G + 'ld', '-EL', '-static', '-nostdlib', '--build-id=sha1']
i = 0
while i < len(a):
    x = a[i]
    if x.startswith('-Wl,'): ld += x[4:].split(',')
    elif x.startswith('-T'): ld.append(x)
    elif x == '-o': ld += ['-o', a[i + 1]]; i += 1
    elif x.endswith(('.o', '.a')): ld.append(x)
    i += 1
run(ld)
