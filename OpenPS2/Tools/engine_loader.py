#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the C file through which the app reaches an engine framework that it does not link.

  engine_loader.py HEADER PREFIX FRAMEWORK OUT.c [--missing CODE]

Every function of HEADER whose name starts with PREFIX gets a function of the same name and signature in OUT.c. The
first call of any of them opens Frameworks/FRAMEWORK.framework/FRAMEWORK, so the engine is mapped only once a console
that uses it is started, never at app launch. A function the framework lacks, or every function when the framework is
not in the app, answers like an engine that does not support the call: CODE for int results, an empty value for the
others, and a short text for `const char*` results.

The configure stops on a declaration it cannot read, so that a new kind of signature is noticed here instead of
compiling into a wrong call.
"""
from pathlib import Path
import argparse, re, sys

COMMENT = re.compile(r'//[^\n]*|/\*.*?\*/', re.S)
PARAMETER = re.compile(r'^(?P<type>.*?[\s\*])(?P<name>[A-Za-z_]\w*)$')


def declarations(text, prefix):
    text = re.sub(r'^[ \t]*#.*$', ';', COMMENT.sub('', text), flags=re.M)
    found = []
    for match in re.finditer(r'(?:^|(?<=[;{}]))\s*(?P<head>[^;{}#]*?\b' + re.escape(prefix) + r'\w*\s*\([^;{}]*?\))\s*;', text, re.S):
        head = ' '.join(match.group('head').split())
        if head.startswith('typedef') or '(*' in head:
            continue
        signature = re.fullmatch(r'(?P<result>[\w\s\*]+?)\s*(?P<name>' + re.escape(prefix) + r'\w*)\s*\((?P<args>.*)\)', head)
        if not signature:
            sys.exit(f'engine_loader: cannot read the declaration "{head}"')
        args = signature.group('args').strip()
        params = []
        if args and args != 'void':
            for arg in (a.strip() for a in args.split(',')):
                parameter = PARAMETER.match(arg)
                if not parameter or '(' in arg or '[' in arg:
                    sys.exit(f'engine_loader: cannot read the parameter "{arg}" of {signature.group("name")}')
                params.append((parameter.group('type').strip(), parameter.group('name')))
        result = ' '.join(signature.group('result').replace('*', ' * ').split()).replace(' *', '*')
        found.append((result, signature.group('name'), params))
    named = set(re.findall(r'\b(' + re.escape(prefix) + r'\w*)\s*\(', text)) - set(re.findall(r'\(\s*\*\s*(\w+)\s*\)', text))
    missing = named - {name for _, name, _ in found}
    if missing:
        sys.exit('engine_loader: declarations not read: ' + ', '.join(sorted(missing)))
    return found


def fallback(result, missing):
    if result == 'void':
        return None
    if result == 'const char*':
        return '"engine not available"'
    if result.endswith('*'):
        return '0'
    if result == 'int':
        return missing
    return '0'


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('header', type=Path)
    p.add_argument('prefix')
    p.add_argument('framework')
    p.add_argument('out', type=Path)
    p.add_argument('--missing', default='-1', help='int result of a call the engine cannot answer')
    a = p.parse_args()
    functions = declarations(a.header.read_text(), a.prefix)
    if not functions:
        sys.exit(f'engine_loader: no {a.prefix} functions in {a.header}')
    lines = [
        f'// Written by OpenPS2/Tools/engine_loader.py from {a.header.name}: {a.framework}.framework is opened by the first call.',
        '#include <dlfcn.h>',
        '#include <pthread.h>',
        f'#include "{a.header.resolve()}"',
        '',
        'static void* engine;',
        'static pthread_once_t engine_once = PTHREAD_ONCE_INIT;',
        '',
        'static void open_engine(void) {',
        f'    engine = dlopen("@rpath/{a.framework}.framework/{a.framework}", RTLD_NOW | RTLD_LOCAL);',
        '}',
        '',
        'static void* engine_symbol(const char* name) {',
        '    pthread_once(&engine_once, open_engine);',
        '    return engine ? dlsym(engine, name) : 0;',
        '}',
    ]
    for result, name, params in functions:
        typed = ', '.join(f'{t} {n}' for t, n in params) or 'void'
        types = ', '.join(t for t, _ in params) or 'void'
        names = ', '.join(n for _, n in params)
        value = fallback(result, a.missing)
        call = f'(({result} (*)({types}))function)({names})'
        lines += ['', f'{result} {name}({typed}) {{',
                  '    static _Atomic(void*) function;',
                  f'    if (!function) function = engine_symbol("{name}");']
        if value is None:
            lines += [f'    if (function) {call};', '}']
        else:
            lines += [f'    return function ? {call} : {value};', '}']
    text = '\n'.join(lines) + '\n'
    if not a.out.is_file() or a.out.read_text() != text:
        a.out.parent.mkdir(parents=True, exist_ok=True)
        a.out.write_text(text)


if __name__ == '__main__':
    main()
