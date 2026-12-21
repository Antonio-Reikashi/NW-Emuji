#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
import re
from pathlib import Path

KEEP = re.compile(r'SPDX-|copyright|\(c\)\s*\d', re.I)


def comment_spans(text):
    spans, i, n = [], 0, len(text)
    while i < n:
        if text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            spans.append((i, j)); i = j; continue
        if text.startswith('/*', i):
            depth, j = 1, i + 2
            while j < n and depth:
                if text.startswith('*/', j):
                    depth -= 1; j += 2
                elif text.startswith('/*', j):
                    depth += 1; j += 2
                else:
                    j += 1
            spans.append((i, j)); i = j; continue
        m = re.match(r'(#+)("""|")', text[i:i + 12]) if text[i] == '#' else None
        if m:
            close = m.group(2) + m.group(1)
            j = text.find(close, i + len(m.group(0)))
            i = n if j < 0 else j + len(close); continue
        if text.startswith('"""', i):
            j = text.find('"""', i + 3)
            i = n if j < 0 else j + 3; continue
        if text[i] == '"':
            j, depth = i + 1, 0
            while j < n:
                c = text[j]
                if depth:
                    if c == '(':
                        depth += 1
                    elif c == ')':
                        depth -= 1
                    elif c == '"':
                        k = j + 1
                        while k < n and text[k] != '"':
                            k += 2 if text[k] == '\\' else 1
                        j = k
                    j += 1; continue
                if c == '\\' and text.startswith('\\(', j):
                    depth = 1; j += 2; continue
                if c == '\\':
                    j += 2; continue
                j += 1
                if c in '"\n':
                    break
            i = j; continue
        i += 1
    return spans


def strip(text):
    out, last = [], 0
    spans = comment_spans(text)
    header_end = 0
    for a, b in spans:
        if text[header_end:a].strip():
            break
        header_end = b
    keep_header = bool(KEEP.search(text[:header_end]))
    for a, b in spans:
        if KEEP.search(text[a:b]) or (keep_header and b <= header_end):
            continue
        ls = text.rfind('\n', 0, a) + 1
        le = text.find('\n', b)
        le = len(text) if le < 0 else le
        if text[ls:a].strip() == '' and text[b:le].strip() == '':
            out.append(text[last:ls]); last = min(le + 1, len(text))
        else:
            k = a
            while k > ls and text[k - 1] in ' \t':
                k -= 1
            out.append(text[last:k]); last = b
    out.append(text[last:])
    return ''.join(out)


def brand_copyright(text):
    return re.sub(r'(?m)^(//.*(?:Copyright|FileCopyrightText).*)Nihongo Wayfinder', r'\1Nihon-go Wayfinder', text)


def copy_without_comments(src, dst):
    text = brand_copyright(strip(Path(src).read_text()))
    dst = Path(dst)
    if not dst.exists() or dst.read_text() != text:
        dst.write_text(text)
