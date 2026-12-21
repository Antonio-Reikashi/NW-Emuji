#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import re, sys

root, pairs_file = sys.argv[1], sys.argv[2]
ops_src = open(root + '/Core/MIPS/IR/IRInterpreterOps.inl').read()
gen_src = open(root + '/Core/MIPS/IR/IRFusedGen.h').read()
handlers = '\n'.join(m.group(1) for m in re.finditer(r'#if defined\(NW_FUSED_GEN_HANDLERS\)[^\n]*\n(.*?)\n#endif', gen_src, re.S))
src = ops_src.replace('#include "Core/MIPS/IR/IRFusedGen.h"', handlers)

MAX_OPS = 4


def take_if1(lines):
    out, i = [], 0
    while i < len(lines):
        if lines[i].strip() != '#if 1':
            out.append(lines[i])
            i += 1
            continue
        depth, j, keep = 1, i + 1, True
        while j < len(lines):
            s = lines[j].strip()
            if s.startswith('#if'):
                depth += 1
            elif s.startswith('#endif'):
                depth -= 1
                if depth == 0:
                    break
            elif depth == 1 and s.startswith(('#else', '#elif')):
                keep = False
                j += 1
                continue
            if keep:
                out.append(lines[j])
            j += 1
        i = j + 1
    return out


def conditional_ok(lines):
    depth = 0
    for l in lines:
        s = l.strip()
        if s.startswith('#if'):
            depth += 1
        elif s.startswith('#endif'):
            depth -= 1
        elif s.startswith(('#else', '#elif')):
            if depth == 0:
                return False
        elif s.startswith('#'):
            return False
        if 'IR_NEXT' in l and depth:
            return False
    return depth == 0


bodies = {}
parts = re.split(r'\n\t\tIR_CASE\((\w+)\)[^\n]*', src)
for name, body in zip(parts[1::2], parts[2::2]):
    lines = [re.sub(r'\s*//.*$', '', l) for l in take_if1(body.split('\n')) if not l.lstrip().startswith('//')]
    skip = lambda l: not l.strip() or l.lstrip().startswith(('#', '//'))
    while lines and skip(lines[0]):
        lines.pop(0)
    while lines and skip(lines[-1]):
        lines.pop()
    if not conditional_ok(lines):
        continue
    bodies[name] = '\n'.join(lines)

CALLS_OUT = {'Syscall', 'SyscallUnresolved', 'Interpret', 'CallReplacement', 'Break', 'Breakpoint', 'MemoryCheck',
             'ValidateAddress8', 'ValidateAddress16', 'ValidateAddress32', 'ValidateAddress128', 'LoadKernel8',
             'LoadKernel8Ext', 'LoadKernel16', 'LoadKernel16Ext', 'LoadKernel32', 'StoreKernel8', 'StoreKernel16',
             'StoreKernel32'}


def can_lead(op):
    b = bodies.get(op)
    if b is None or op in CALLS_OUT or b.count('IR_NEXT') != 1 or 'return' in b:
        return False
    stripped = b.rstrip()
    while stripped.endswith('}'):
        stripped = stripped[:-1].rstrip()
    return stripped.endswith('IR_NEXT;')


def can_end(op):
    return op in bodies and op not in CALLS_OUT and bool(bodies[op].strip())


def lead_part(op):
    b = bodies[op]
    i = b.rindex('IR_NEXT;')
    return b[:i] + 'inst++;' + b[i + len('IR_NEXT;'):]


if len(sys.argv) > 3 and sys.argv[3] == '--eligible':
    for op in sorted(bodies):
        print(op, int(can_lead(op)), int(can_end(op)))
    sys.exit(0)

chains = []
for l in open(pairs_file):
    ops = l.split()
    if not ops or l.startswith('#'):
        continue
    assert 2 <= len(ops) <= MAX_OPS, l
    assert all(can_lead(op) for op in ops[:-1]) and can_end(ops[-1]), l
    chains.append(ops)
assert len(set(map(tuple, chains))) == len(chains), 'duplicate entry'

targs = lambda ops: ', '.join(f'IROp::{op}' for op in ops)
out = ['#if defined(NW_IR_PAIRS_HANDLERS)']
for ops in chains:
    out.append(f'\t\tIR_FUSED({targs(ops)})')
    for k, op in enumerate(ops):
        out.append('\t\t{')
        out.append(lead_part(op) if k + 1 < len(ops) else bodies[op])
        out.append('\t\t}')
out += ['#endif', '', '#if defined(NW_IR_PAIRS_TABLE)']
for ops in chains:
    out.append(f'\t{{ {{ {targs(ops)} }}, {len(ops)}, &ThreadedFused<{targs(ops)}> }},')
out += ['#endif', '']
open(root + '/Core/MIPS/IR/IRThreadedPairsGen.h', 'w').write('\n'.join(out))
print(len(chains), 'fused sequences')
