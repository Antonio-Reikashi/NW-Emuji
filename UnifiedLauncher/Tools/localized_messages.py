# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: MIT
import re

_OBJC_FAILURE = re.compile(r'failure=@"((?:[^"\\]|\\.)*)"')
_SWIFT_LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
_INTERPOLATION = re.compile(r'\\\(([^()]*(?:\([^()]*\)[^()]*)*)\)')


def objc_failures(text):
    return _OBJC_FAILURE.sub(lambda m: f'failure=NSLocalizedString(@"{m.group(1)}",nil)', text)


def library_failures(text):
    plain = 'init(_ message:String){self.message=message}'
    if plain in text:
        text = text.replace(plain, 'init(_ message:String){self.message=NSLocalizedString(message,comment:"")}')
    assert 'self.message=NSLocalizedString(message,comment:"")' in text, 'LibraryFailure initialiser changed'

    def literal(match):
        body = match.group(1)
        args = []

        def placeholder(m):
            args.append(m.group(1).strip())
            return '%@'
        key = _INTERPOLATION.sub(placeholder, body)
        if not args:
            return match.group(0)
        assert '%' not in body, body
        values = ','.join(f'String(describing:{a})' for a in args)
        return f'String(format:NSLocalizedString("{key}",comment:""),{values})'

    lines = []
    for line in text.split('\n'):
        if 'LibraryFailure(' in line and '\\(' in line:
            line = _SWIFT_LITERAL.sub(literal, line)
        lines.append(line)
    return '\n'.join(lines)
