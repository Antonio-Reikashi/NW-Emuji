#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import ast, io, re, tokenize
from pathlib import Path


def c_spans(t, raw=True):
    out, i, n = [], 0, len(t)
    while i < n:
        c = t[i]
        if t.startswith('//', i):
            j = i
            while True:
                j = t.find('\n', j)
                j = n if j < 0 else j
                if j < n and (t[j - 1] == '\\' or (t[j - 1] == '\r' and t[j - 2] == '\\')):
                    j += 1
                    continue
                break
            out.append((i, j)); i = j; continue
        if t.startswith('/*', i):
            j = t.find('*/', i + 2); j = n if j < 0 else j + 2
            out.append((i, j)); i = j; continue
        if c == '"':
            m = re.search(r'(?:u8|u|U|L)?R$', t[max(0, i - 3):i]) if raw else None
            k = i - len(m.group(0)) - 1 if m else -1
            if m and not (k >= 0 and (t[k].isalnum() or t[k] == '_')):
                d = t[i + 1:t.index('(', i)]
                i = t.index(')' + d + '"', i) + len(d) + 2; continue
            j = i + 1
            while j < n and t[j] != '"' and t[j] != '\n':
                j += 2 if t[j] == '\\' else 1
            i = j + 1; continue
        if c == "'":
            k = i - 1
            while k >= 0 and (t[k].isalnum() or t[k] in "_'."):
                k -= 1
            if i and t[i - 1].isalnum() and t[k + 1:k + 2].isdigit() and t[i + 1:i + 2].isalnum():
                i += 1; continue
            j = i + 1
            while j < n and t[j] != "'" and t[j] != '\n':
                j += 2 if t[j] == '\\' else 1
            i = j + 1; continue
        i += 1
    return out


def swift_spans(t):
    out, n = [], len(t)

    def string(i):
        h = 0
        while t[i] == '#':
            h += 1; i += 1
        q = '"""' if t.startswith('"""', i) else '"'
        i += len(q); close = q + '#' * h; esc = '\\' + '#' * h
        while i < n:
            if t.startswith(esc, i):
                if t.startswith('(', i + len(esc)):
                    i = code(i + len(esc) + 1, True); continue
                i += len(esc) + 1; continue
            if t.startswith(close, i):
                return i + len(close)
            if q == '"' and t[i] == '\n':
                raise ValueError(f'open string at line {t.count(chr(10), 0, i) + 1}')
            i += 1
        raise ValueError('open string at the end')

    def code(i, inside=False):
        depth = 0
        while i < n:
            c = t[i]
            if t.startswith('//', i):
                j = t.find('\n', i); j = n if j < 0 else j
                out.append((i, j)); i = j; continue
            if t.startswith('/*', i):
                d, j = 1, i + 2
                while j < n and d:
                    if t.startswith('*/', j): d -= 1; j += 2
                    elif t.startswith('/*', j): d += 1; j += 2
                    else: j += 1
                out.append((i, j)); i = j; continue
            if c == '"' or (c == '#' and re.match(r'#+"', t[i:i + 8])):
                i = string(i); continue
            if c == '#' and re.match(r'#+/', t[i:i + 8]):
                h = re.match(r'#+', t[i:]).group(0)
                i = t.index('/' + h, i + len(h) + 1) + 1 + len(h); continue
            if c == '/' and t[i + 1:i + 2] not in ('', ' ', '=', '\n', '/', '*'):
                b = t[:i].rstrip(' \t')
                if b[-1:] in tuple('(,=:[{!&|?;\n') or re.search(r'\b(?:return|in|case|if|while|where)$', b[-8:]):
                    m = re.compile(r'/(?:\\.|[^/\\\n])+/').match(t, i)
                    if m:
                        i = m.end(); continue
            if inside:
                if c == '(': depth += 1
                elif c == ')':
                    if depth == 0: return i + 1
                    depth -= 1
            i += 1
        return i

    code(0)
    return out


def cmake_spans(t):
    out, i, n = [], 0, len(t)
    bracket = re.compile(r'\[(=*)\[')
    while i < n:
        c = t[i]
        if c == '#':
            m = bracket.match(t, i + 1)
            if m:
                e = ']' + m.group(1) + ']'; j = t.index(e, i) + len(e)
            else:
                j = t.find('\n', i); j = n if j < 0 else j
            out.append((i, j)); i = j; continue
        m = bracket.match(t, i) if c == '[' else None
        if m:
            e = ']' + m.group(1) + ']'; i = t.index(e, i) + len(e); continue
        if c == '"':
            j = i + 1
            while t[j] != '"':
                j += 2 if t[j] == '\\' else 1
            i = j + 1; continue
        i += 2 if c == '\\' else 1
    return out


def shell_spans(t):
    out, i, n, here = [], 0, len(t), []
    heredoc = re.compile(r"<<-?\s*(['\"]?)(\w+)\1")
    while i < n:
        c = t[i]
        if c == '\\':
            i += 2; continue
        if c == "'":
            i = t.index("'", i + 1) + 1; continue
        if c == '"':
            j = i + 1
            while t[j] != '"':
                j += 2 if t[j] == '\\' else 1
            i = j + 1; continue
        m = heredoc.match(t, i) if t.startswith('<<', i) and not t.startswith('<<<', i) else None
        if m:
            here.append(m.group(2)); i = m.end(); continue
        if c == '\n' and here:
            for w in here:
                i = re.compile(r'(?m)^\t*' + w + r'$').search(t, i + 1).end()
            here = []; continue
        if c == '#' and (i == 0 or t[i - 1] in ' \t\n;&|('):
            j = t.find('\n', i); j = n if j < 0 else j
            out.append((i, j)); i = j; continue
        i += 1
    return out


def python_spans(t):
    """Comments, and docstrings as (start, end, whether `pass` must take its place)."""
    lines = t.splitlines(True); at = [0]
    for line in lines:
        at.append(at[-1] + len(line))
    out = [(at[k.start[0] - 1] + k.start[1], at[k.end[0] - 1] + k.end[1])
           for k in tokenize.generate_tokens(io.StringIO(t).readline) if k.type == tokenize.COMMENT]

    def pos(line, col):
        return at[line - 1] + len(lines[line - 1].encode()[:col].decode())
    docs = []
    for node in ast.walk(ast.parse(t)):
        if not isinstance(node, (ast.Module, ast.FunctionDef, ast.ClassDef, ast.AsyncFunctionDef)) or not node.body:
            continue
        e = node.body[0]
        if isinstance(e, ast.Expr) and isinstance(e.value, ast.Constant) and isinstance(e.value.value, str):
            if '__doc__' in t:
                continue
            docs.append((pos(e.lineno, e.col_offset), pos(e.end_lineno, e.end_col_offset), len(node.body) == 1 and not isinstance(node, ast.Module)))
    return out, docs


C = {'.c', '.h', '.cpp', '.cc', '.hpp', '.inl', '.inc', '.m', '.mm', '.metal', '.comp', '.vert', '.frag', '.glsl', '.gradle', '.kt', '.java', '.js', '.S', '.s', '.def'}
KEEP_TOOL = re.compile(r'swiftlint:|NOLINT|clang-format (?:on|off)|swift-format-ignore|swift-tools-version|shellcheck |-\*-.*coding|coding[:=]\s*utf|pylint:|noqa|type: ignore|cmake-format:|#\s*syntax=|^\W*(?:intentional(?:ly)? )?fall[- ]?through\W*$|GCC diagnostic', re.I)
LEGAL = re.compile(r'SPDX-|copyright|\(c\)\s*(?:19|20)\d\d|all rights reserved|©|licensed under|released under|\bsee \S*licen[cs]e|LICENSE in the root|Open Font License', re.I)


def language(name):
    p = Path(name); s = p.suffix
    if s == '.in': s = Path(p.stem).suffix
    if s == '.swift': return 'swift'
    if s in C: return 'c'
    if s == '.py': return 'python'
    if s == '.cmake' or p.name == 'CMakeLists.txt': return 'cmake'
    if s in ('.sh', '.zsh', '.bash'): return 'shell'
    return None


def spans(text, kind):
    if kind == 'python': return python_spans(text)
    return {'swift': swift_spans, 'c': c_spans, 'cmake': cmake_spans, 'shell': shell_spans}[kind](text), []


def header_end(text, found):
    """The comments before the first code; the legal lines among them stay."""
    end = 0
    for a, b in found:
        if text[end:a].strip(): break
        end = b
    return end


def legal_block(block):
    """A header block comment with only its legal lines, or '' when it has none."""
    return block if LEGAL.search(block) else ''


TERMS = re.compile(r'licensed under th|Permission is hereby granted|Redistribution and use in source|THE SOFTWARE IS PROVIDED|provided .{0,3}as.is|General Public License as published|permission to use, copy, modify|Boost Software License|express or implied warrant', re.I | re.S)


def groups(text, found):
    """Comments that stand together (nothing but white space and at most one line end between them)."""
    out = []
    for a, b in found:
        if out and not text[out[-1][-1][1]:a].strip() and text.count('\n', out[-1][-1][1], a) <= 1: out[-1].append((a, b))
        else: out.append([(a, b)])
    return out


def strip(text, kind, ours=lambda a, b: True, header=True, kept=None):
    """`ours(a, b)`: whether the comment in text[a:b] is one we wrote. `kept`: a list that gets the legal comments left inside the code."""
    found, docs = spans(text, kind)
    end = header_end(text, found)
    terms = {s for g in groups(text, found) if TERMS.search(text[g[0][0]:g[-1][1]]) for s in g}
    kill = []
    for a, b in found:
        c = text[a:b]
        if a == 0 and c.startswith('#!'): continue
        if KEEP_TOOL.search(c): continue
        if (a, b) in terms or (header and b <= end and LEGAL.search(c)): continue
        if re.search(r'copyright|SPDX-|©', c, re.I):
            if kept is not None: kept.append(c)
            continue
        if not ours(a, b): continue
        kill.append((a, b, ''))
    kill += [(a, b, 'pass' if alone else '') for a, b, alone in docs if ours(a, b)]
    kill.sort()
    out, last, removed = [], 0, 0
    for a, b, put in kill:
        if a < last: continue
        ls, le = text.rfind('\n', 0, a) + 1, text.find('\n', b); le = len(text) if le < 0 else le
        before, after = text[max(ls, last):a], text[b:le]
        if not put and not before.strip() and not after.strip() and last <= ls:
            out.append(text[last:ls]); last = min(le + 1, len(text)); out.append('\x00')
        elif not put and not before.strip() and after.strip() == '\\' and last <= ls:
            out.append(text[last:ls]); last = min(le + 1, len(text))
        elif put:
            out.append(text[last:a] + put); last = b
        elif not after.strip():
            k = a
            while k > max(ls, last) and text[k - 1] in ' \t': k -= 1
            out.append(text[last:k]); last = b + len(after) if not after.strip(' \t\r') and '\r' not in after else b
        else:
            glue = text[a - 1:a].strip() and text[b:b + 1].strip()
            out.append(text[last:a] + (' ' if glue else '')); last = b
            if not glue and text[b:b + 1] == ' ' and (not before.strip() or before[-1:] == ' '): last = b + 1
        removed += 1
    out.append(text[last:])
    t = ''.join(out)
    t = re.sub(r'\x00+', '\x00', t)
    t = re.sub(r'(\{[ \t]*\n)\x00\n+', r'\1', t)
    t = re.sub(r'\n\n\x00\n+', '\n\n', t)
    t = re.sub(r'\n\x00(?=\n)', '\n', t) if False else t
    t = re.sub(r'\n[ \t]*\n\x00([ \t]*[}\])])', r'\n\1', t)
    t = t.replace('\x00', '')
    if kind == 'python': t = re.sub(r'\n{4,}', '\n\n\n', t)
    return t, removed


def clean_tree(folder):
    from pathlib import Path
    for path in sorted(Path(folder).rglob('*')):
        kind = language(path.name) if path.is_file() else None
        if kind:
            old = path.read_text()
            new = strip(old, kind)[0]
            if new != old:
                path.write_text(new)
