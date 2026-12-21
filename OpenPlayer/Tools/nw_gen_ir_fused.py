#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import re, sys

src = open(sys.argv[1]).read()

def body_of(op):
    m = re.search(r'\n\t\tIR_CASE\(%s\)[^\n]*\n(.*?)\n\t\t\tIR_NEXT;\n' % op, src, re.S)
    assert m, op
    b = m.group(1)
    assert b.count('{') == b.count('}'), op
    assert 'IR_EXIT' not in b and 'return' not in b and 'goto' not in b, op
    return b

EXIT_COND = {
    'ExitToConstIfEq': 'mips->r[inst->src1] == mips->r[inst->src2]',
    'ExitToConstIfNeq': 'mips->r[inst->src1] != mips->r[inst->src2]',
    'ExitToConstIfGtZ': '(s32)mips->r[inst->src1] > 0',
    'ExitToConstIfGeZ': '(s32)mips->r[inst->src1] >= 0',
    'ExitToConstIfLtZ': '(s32)mips->r[inst->src1] < 0',
    'ExitToConstIfLeZ': '(s32)mips->r[inst->src1] <= 0',
}
TERMINAL = {
    'ExitToConst': '\t\t\tIR_EXIT_CONST(inst->constant);',
    'ExitToReg': '\t\t\tIR_EXIT_REG(mips->r[inst->src1]);',
}
SHORT = {'Downcount': 'Dc', 'ExitToConst': 'Exit', 'ExitToConstIfEq': 'ExitIfEq', 'ExitToConstIfNeq': 'ExitIfNeq',
         'ExitToReg': 'ExitToReg'}

SEQS = [
    ('NW_PSP_IR_SUPERINST2', ['Downcount', 'Load32', 'Load32']),
    ('NW_PSP_IR_SUPERINST2', ['Downcount', 'SetConst', 'SetConst', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['Downcount', 'SetConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_SUPERINST2', ['Downcount', 'SetConst', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['Downcount', 'OptAddConst', 'Store32']),
    ('NW_PSP_IR_SUPERINST2', ['SetConst', 'SetConst', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['SetConst', 'SetConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_SUPERINST2', ['Load32', 'Load32', 'Load32', 'Load32']),
    ('NW_PSP_IR_SUPERINST2', ['FMov', 'FMov', 'FMov', 'FMov']),
    ('NW_PSP_IR_SUPERINST2', ['FMov', 'FMov']),
    ('NW_PSP_IR_SUPERINST2', ['LoadFloat', 'LoadFloat', 'LoadFloat']),
    ('NW_PSP_IR_SUPERINST2', ['Load32', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['ExitToConstIfEq', 'Load32']),
    ('NW_PSP_IR_SUPERINST2', ['ExitToConstIfNeq', 'Load32']),
    ('NW_PSP_IR_SUPERINST2', ['ExitToConstIfEq', 'Mov']),
    ('NW_PSP_IR_SUPERINST2', ['ExitToConstIfNeq', 'Mov', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['Store32', 'Mov']),
    ('NW_PSP_IR_SUPERINST2', ['Store32', 'OptAddConst']),
    ('NW_PSP_IR_SUPERINST2', ['Mov', 'ExitToConst']),
    ('NW_PSP_IR_SUPERINST2', ['Mov', 'Store32']),
    ('NW_PSP_IR_SUPERINST2', ['OptAddConst', 'Store32']),
    ('NW_PSP_IR_SUPERINST2', ['OptAddConst', 'AndConst', 'ExitToReg']),
    ('NW_PSP_IR_ADDRFOLD', ['ShlImm', 'Add', 'LoadFloat']),
    ('NW_PSP_IR_ADDRFOLD', ['ShlImm', 'Add', 'Load32']),
    ('NW_PSP_IR_ADDRFOLD', ['ShlImm', 'Add']),
    ('NW_PSP_IR_ADDRFOLD', ['Add', 'Load32']),
    ('NW_PSP_IR_ADDRFOLD', ['Add', 'LoadFloat']),
    ('NW_PSP_IR_ADDRFOLD', ['Add', 'Store32']),
    ('NW_PSP_IR_ADDRFOLD', ['AddConst', 'Load32']),
    ('NW_PSP_IR_CMPBRANCH', ['Load32', 'SltU', 'XorConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltU', 'XorConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['Load32', 'SltU', 'ExitToConstIfNeq']),
    ('NW_PSP_IR_CMPBRANCH', ['Slt', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['Slt', 'ExitToConstIfNeq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltU', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltU', 'ExitToConstIfNeq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltConst', 'ExitToConstIfNeq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltUConst', 'ExitToConstIfEq']),
    ('NW_PSP_IR_CMPBRANCH', ['SltUConst', 'ExitToConstIfNeq']),
    ('NW_PSP_IR_CMPBRANCH', ['FCmp', 'FpCondToReg']),
]

def name(seq):
    return 'NWG_' + '_'.join(SHORT.get(o, o) for o in seq)

def handler(seq):
    out = ['\t\tIR_CASE(%s)' % name(seq), '\t\t{']
    for k, op in enumerate(seq):
        last = k == len(seq) - 1
        if k:
            out.append('\t\t\tinst++;')
        if op in TERMINAL:
            assert last, seq
            out.append(TERMINAL[op])
        elif op in EXIT_COND:
            out.append('\t\t\tif (%s)\n\t\t\t\tIR_EXIT_CONST(inst->constant);' % EXIT_COND[op])
        elif op == 'Downcount':
            out.append('\t\t\tIR_DOWNCOUNT -= (int)inst->constant;')
        else:
            out.append('\t\t\t{\n' + body_of(op) + '\n\t\t\t}')
    if seq[-1] not in TERMINAL:
        out.append('\t\t\tIR_NEXT;')
    out.append('\t\t}')
    return '\n'.join(out)

opts = []
for o, _ in SEQS:
    if o not in opts:
        opts.append(o)
names = [name(s) for _, s in SEQS]
assert len(set(names)) == len(names)

h = []
def gated(lines_of):
    out = []
    for o in opts:
        lines = lines_of(o)
        if o == 'NW_PSP_IR_CMPBRANCH':
            out += ['#if defined(NW_PSP_IR_CMPBRANCH)'] + lines + ['#endif']
        else:
            out += lines
    return out
assert opts[-1] == 'NW_PSP_IR_CMPBRANCH'
h.append('#if defined(NW_FUSED_GEN_ENUM)')
h += gated(lambda o: ['\t%s,' % name(s) for oo, s in SEQS if oo == o])
h.append('#endif\n')
h.append('#if defined(NW_FUSED_GEN_META)')
h += gated(lambda o: ['\t{ IROp::%s, "%s", "" },' % (name(s), 'NW:' + '+'.join(SHORT.get(x, x) for x in s)) for oo, s in SEQS if oo == o])
h.append('#endif\n')
for o in opts:
    h.append('#if defined(NW_FUSED_GEN_DISPATCH) && defined(%s)' % o)
    h += ['\t\tdispatch[(int)IROp::%s] = &&L_%s;' % (name(s), name(s)) for oo, s in SEQS if oo == o]
    h.append('#endif')
h.append('')
for o in opts:
    h.append('#if defined(NW_FUSED_GEN_HANDLERS) && defined(%s)' % o)
    h += [handler(s) for oo, s in SEQS if oo == o]
    h.append('#endif')
h.append('')
h.append('#if defined(NW_FUSED_GEN_PATTERNS)')
for o in opts:
    h.append('#if defined(%s)' % o)
    for oo, s in sorted([x for x in SEQS if x[0] == o], key=lambda x: -len(x[1])):
        h.append('\t{ IROp::%s, %d, { %s } },' % (name(s), len(s), ', '.join('IROp::' + x for x in s)))
    h.append('#endif')
h.append('#endif')
open(sys.argv[2], 'w').write('\n'.join(h) + '\n')
print('%d sequences' % len(SEQS))
