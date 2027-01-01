"""Filtre Doxygen : présente un fichier QML comme une classe C++.

Doxygen ne lit pas le QML. Ce filtre, appelé par FILTER_PATTERNS dans le Doxyfile, garde les commentaires /** */ de l'objet racine et traduit ce qu'ils
décrivent : propriétés, signaux et fonctions. Il écarte les objets imbriqués, qui sont des détails internes, et conserve les numéros de ligne.

Usage : python tools/qml_doxygen.py Fichier.qml
"""
import os
import re
import sys

TOKEN = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`|[{}]', re.S)
PROPERTY = re.compile(r'\s*((?:default |required |readonly )*)property\s+(alias|[\w.<>]+)\s+(\w+)')
SIGNAL = re.compile(r'\s*signal\s+(\w+)\s*(?:\(([^)]*)\))?')
FUNCTION = re.compile(r'\s*function\s+(\w+)\s*\(([^)]*)\)')


def mask(text):
    """Remplace commentaires et chaînes par des espaces, pour compter les accolades sans se tromper."""
    def blank(m):
        t = m.group(0)
        return t if t in '{}' else re.sub(r'[^\n]', ' ', t)
    return TOKEN.sub(blank, text)


def convert(name, text):
    """Rend le pseudo-C++ d'un fichier QML."""
    lines, bare = text.split('\n'), mask(text).split('\n')
    out, depth, doc = [], 0, False
    for line, code in zip(lines, bare):
        shown, kept = '', line.strip()
        if doc or (depth <= 1 and kept.startswith('/**')):   # commentaire de la racine ou d'un de ses membres
            shown = line
            doc = '*/' not in line
        elif depth == 0:
            root = re.match(r'\s*([A-Z]\w*)\s*\{', code)
            if root:
                shown = 'class %s : public %s { public:' % (name, root.group(1))
        elif depth == 1:
            prop, sig, fun = PROPERTY.match(code), SIGNAL.match(code), FUNCTION.match(code)
            if prop:
                kind = 'var' if prop.group(2) == 'alias' else prop.group(2)
                shown = '%s%s %s;' % ('const ' if 'readonly' in prop.group(1) else '', kind, prop.group(3))
            elif sig:
                shown = 'Q_SIGNALS: void %s(%s); public:' % (sig.group(1), sig.group(2) or '')
            elif fun:
                args = ', '.join('var ' + a.split('=')[0].split(':')[0].strip() for a in fun.group(2).split(',') if a.strip())
                result = 'var' if out[-1].strip().endswith('*/') and '@return' in last_doc(out) else 'void'
                shown = '%s %s(%s);' % (result, fun.group(1), args)
        depth += code.count('{') - code.count('}')
        if depth == 0 and '}' in code:
            shown += ' };'
        out.append(shown)
    return '\n'.join(out)


def last_doc(out):
    """Rend le dernier commentaire écrit."""
    joined = '\n'.join(out)
    return joined[joined.rfind('/**'):]


if __name__ == '__main__':
    path = sys.argv[1]
    with open(path, encoding='utf-8') as source:
        sys.stdout.buffer.write(convert(os.path.splitext(os.path.basename(path))[0], source.read()).encode('utf-8'))
