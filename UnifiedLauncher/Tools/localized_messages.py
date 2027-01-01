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


_ERROR_DESCRIPTION = re.compile(r'var errorDescription:String\? \{"((?:[^"\\]|\\.)*)"\}')
_SESSION_FORMATS = [
    ('LibraryFailure("Manca il firmware per \\(system.title): \\(missing.joined(separator:", ")).")',
     'LibraryFailure(String(format:NSLocalizedString("Manca il firmware per %@: %@.",comment:""),system.title,missing.joined(separator:", ")))'),
    ('LibraryFailure("Importa prima i firmware di \\(system.title) nelle impostazioni: \\(missing.joined(separator:", ")).")',
     'LibraryFailure(String(format:NSLocalizedString("Importa prima i firmware di %@ nelle impostazioni: %@.",comment:""),system.title,missing.joined(separator:", ")))'),
    ('LibraryFailure("Audio non disponibile: "+error.localizedDescription)',
     'LibraryFailure(NSLocalizedString("Audio non disponibile: ",comment:"")+error.localizedDescription)'),
]


def session_failures(text):
    text = _ERROR_DESCRIPTION.sub(lambda m: f'var errorDescription:String? {{NSLocalizedString("{m.group(1)}",comment:"")}}', text)
    for plain, localized in _SESSION_FORMATS:
        text = text.replace(plain, localized)
    return text


def touch_hints(text):
    return re.sub(r'accessibilityHint="((?:[^"\\]|\\.)*)"', lambda m: f'accessibilityHint=NSLocalizedString("{m.group(1)}",comment:"")', text)


def library_messages(text):
    plain = 'message="Non riesco a leggere la libreria. I file originali sono stati conservati. "+error.localizedDescription'
    return text.replace(plain, 'message=NSLocalizedString("Non riesco a leggere la libreria. I file originali sono stati conservati. ",comment:"")+error.localizedDescription')
