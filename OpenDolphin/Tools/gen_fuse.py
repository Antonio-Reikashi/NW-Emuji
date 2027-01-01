#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import bisect
import collections
import re

EXCLUDE = {'NWCheckIdleExt'}
RAW_FIRST = {'LoadIntDR': 'MemOp', 'PsqLoadDR': 'PsqOp', 'PsqStoreDR': 'PsqOp'}
RAW_ARITY = {'LoadIntDR': 5, 'PsqLoadDR': 5, 'PsqStoreDR': 2}
TYPES = [('unsigned long long', 'u64'), ('unsigned int', 'u32'), ('unsigned short', 'u16'),
         ('unsigned char', 'u8'), ('signed char', 's8'), ('short', 's16')]


def strip_parens(s):
    out, depth = [], 0
    for ch in s:
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        elif depth == 0:
            out.append(ch)
    return ''.join(out)


def source_name(demangled):
    s = strip_parens(demangled.replace('(anonymous namespace)::', ''))
    s = re.sub(r'&(?:int|void) ', '&', s)
    s = re.sub(r'^(?:int|void) ', '', s)
    for a, b in TYPES:
        s = s.replace(a, b)
    s = s.replace('CachedInterpreterEmitter::', '').replace('CachedInterpreter::', '')
    m = re.fullmatch(r'ThreadedAdapter<&(.*)>', s)
    if m:
        s = m.group(1)
        return None if s.split('<')[0] in EXCLUDE else ('A', s)
    base = s.split('<')[0]
    if base in RAW_FIRST and '<' in s:
        args = s[s.index('<') + 1:-1].split(', ')
        if len(args) == RAW_ARITY[base] and args[-1] in ('0', 'nullptr'):
            s = f'{base}<{", ".join(args[:-1])}>'
    return None if base in EXCLUDE else ('R', s)


def raw_with_next(name, nxt):
    base, args = name.split('<', 1)
    args = args[:-1].split(', ')
    if base in ('LoadIntDR', 'PsqLoadDR'):
        args += ['-1'] * (4 - len(args))
    return f'{base}<{", ".join(args + [nxt])}>'


def fn_expr(kind, name):
    return f'&ThreadedAdapter<CallbackCast({name})>' if kind == 'A' else f'&{name}'


class Table:
    def __init__(self, branch):
        self.branch = branch

    def fused_expr(self, first, second_expr):
        kind, name = first
        if kind == 'A':
            form = 'NWFusedBranch' if (name, second_expr) in self.branch else 'NWFused'
            return f'&{form}<CallbackCast({name}), {second_expr}>'
        return f'&{raw_with_next(name, second_expr)}'

    def entry(self, first, second_expr):
        kind, name = first
        if kind == 'A':
            form = 'NWFuseBranch' if (name, second_expr) in self.branch else 'NWFuse'
            return f'{form}<CallbackCast({name}), {second_expr}>(),'
        size = f'sizeof(AnyCallback) + sizeof({RAW_FIRST[name.split("<")[0]]})'
        return (f'NWFuseEntry{{&{name}, {second_expr}, {self.fused_expr(first, second_expr)}, '
                f'{size}}},')


def load(syms_path, files):
    syms, names = [], []
    for line in open(syms_path):
        p = line.split(' ', 2)
        if len(p) < 3:
            continue
        try:
            a = int(p[0], 16)
        except ValueError:
            continue
        syms.append(a)
        names.append(p[2].strip())
    anchor = next(a for a, n in zip(syms, names) if n.startswith('NWLabDumpPairs('))
    cache = {}

    def name_of(a):
        if a not in cache:
            i = bisect.bisect_right(syms, a) - 1
            cache[a] = source_name(names[i]) if i >= 0 and syms[i] == a else None
        return cache[a]

    blocks = []
    for f in files:
        lines = open(f).read().split('\n')
        slide = int(lines[0].split()[1], 16) - anchor
        rows, total = [], 0
        for line in lines[1:]:
            if not line.startswith('B '):
                continue
            x = line.split()
            recs = [name_of(int(y.split(':')[0], 16) - slide) for y in x[3:]]
            rows.append((int(x[2]), recs))
            total += int(x[2]) * len(recs)
        blocks += [(cnt / total, recs) for cnt, recs in rows]
    return blocks


def usable_first(r):
    return r is not None and (r[0] == 'A' or r[1].split('<')[0] in RAW_FIRST)


def main():
    ap = argparse.ArgumentParser(
        description='Writes CachedInterpreter_NWFuse.inc (fused successor records) from record-pair '
                    'dumps of desktop runs (NW_PAIRCOUNT), one dump per scene, equal weights.')
    ap.add_argument('--syms', required=True, help='nm -nC output of the binary that wrote the dumps')
    ap.add_argument('--pairs', type=int, default=500)
    ap.add_argument('--chains', type=int, default=200)
    ap.add_argument('--branch', default='', help='pairs (first<TAB>second) fused without inlining')
    ap.add_argument('--out', required=True)
    ap.add_argument('dumps', nargs='+')
    a = ap.parse_args()
    branch_pairs = set()
    if a.branch:
        for line in open(a.branch):
            x, y = line.rstrip('\n').split('\t')
            branch_pairs.add((x, y))
    blocks = load(a.syms, a.dumps)
    pairs, triples = collections.Counter(), collections.Counter()
    branch = set()
    for w, recs in blocks:
        for i in range(len(recs) - 1):
            x, y = recs[i], recs[i + 1]
            if not usable_first(x) or y is None:
                continue
            if (x[1], y[1]) in branch_pairs:
                if x[0] != 'A':
                    continue
                branch.add((x[1], fn_expr(*y)))
            pairs[(x, y)] += w
            if i + 2 < len(recs) and usable_first(y) and recs[i + 2] is not None:
                triples[(x, y, recs[i + 2])] += w
    chosen = [k for k, _ in pairs.most_common(a.pairs)]
    chosen_set = set(chosen)
    table = Table(branch)
    lines = [table.entry(x, fn_expr(*y)) for x, y in chosen]
    chains = 0
    for (x, y, z), _ in triples.most_common():
        if chains >= a.chains:
            break
        if (x, y) in chosen_set and (y, z) in chosen_set:
            lines.append(table.entry(x, table.fused_expr(y, fn_expr(*z))))
            chains += 1
    with open(a.out, 'w') as f:
        f.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
