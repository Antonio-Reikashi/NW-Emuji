import os, sys

here, work, out, triple, sysroot, flavor = sys.argv[1:7]
wide = ('Components/Denise/Denise', 'Components/Denise/PixelEngine')
dirs, units = [], []
for root, names, files in os.walk(work):
    names.sort()
    if any(f.endswith('.h') for f in files):
        rel = os.path.relpath(root, work)
        if rel.startswith('utlib') or rel.startswith('Components/CPU/Moira/') or rel.startswith('Components/CPU/Moira' + os.sep):
            continue
        dirs.append(root)
    units += [os.path.join(root, f) for f in sorted(files) if f.endswith(('.c', '.cpp'))]
for root, names, files in os.walk(work):
    names.sort()
    units_seen = set(units)
    for f in sorted(files):
        p = os.path.join(root, f)
        if f.endswith(('.c', '.cpp')) and p not in units_seen:
            units.append(p)
dirs = [d for d in dirs if d != work]
base = ['-I' + work, '-I' + os.path.join(work, 'utlib/include'), '-I' + os.path.join(work, 'rvlib')]
inc = base + ['-I' + d for d in dirs] + ['-I' + os.path.join(here, 'bridge'), '-I' + os.path.join(here, '..', 'common')]
common = ['-target', triple, '-isysroot', sysroot, '-fno-common', '-fvisibility=hidden', '-ffunction-sections', '-D_USE_MATH_DEFINES', '-DUSE_ZLIB=1', '-w', '-ffile-prefix-map=' + work + '=.', '-ffile-prefix-map=' + here + '=.']
if flavor in ('release', 'tune'):
    common += ['-O3', '-DNDEBUG', '-fno-strict-aliasing']
if flavor == 'tune':
    common += ['-DNW_AMIGA_TUNING']
if flavor == 'asan':
    common += ['-O1', '-g', '-DNDEBUG', '-fsanitize=address,undefined', '-fno-sanitize=alignment', '-fno-omit-frame-pointer', '-fno-strict-aliasing']
elif flavor == 'debug':
    common += ['-O1', '-g']
units += [os.path.join(here, 'bridge', f) for f in sorted(os.listdir(os.path.join(here, 'bridge'))) if f.endswith('.cpp')]
q = lambda s: s.replace('$', '$$').replace(' ', '$ ')
objs = []
lines = ['ninja_required_version = 1.8',
         'cflags = ' + ' '.join(common),
         'inc = ' + ' '.join(inc),
         'rule cxx', '  command = xcrun clang++ -std=c++20 -fvisibility-inlines-hidden $cflags $inc -MMD -MF $out.d -c $in -o $out', '  depfile = $out.d', '  deps = gcc', '  description = CXX $in',
         'rule cc', '  command = xcrun clang -std=c11 $cflags $inc -MMD -MF $out.d -c $in -o $out', '  depfile = $out.d', '  deps = gcc', '  description = CC $in',
         'rule merge', '  command = xcrun ld -r -arch arm64 -o $out @$out.rsp', '  rspfile = $out.rsp', '  rspfile_content = $in', '  description = LD $out',
         'rule seal', '  command = xcrun ld -r -arch arm64 -exported_symbol _NWComputerAmiga -o $out $in', '  description = SEAL $out']
for u in units:
    rel = os.path.relpath(u, work if u.startswith(work) else here).replace('..', 'up')
    o = 'obj/' + rel + '.o'
    objs.append(q(o))
    lines.append('build %s: %s %s' % (q(o), 'cc' if u.endswith('.c') else 'cxx', q(u)))
    if not rel.startswith(wide):
        lines.append('  cflags = $cflags -fno-vectorize')
lines.append('build open.o: merge ' + ' '.join(objs))
lines.append('build NWComputerAmiga.o: seal open.o')
lines.append('default NWComputerAmiga.o')
open(os.path.join(out, 'build.ninja'), 'w').write('\n'.join(lines) + '\n')
