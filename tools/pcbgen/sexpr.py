"""Minimal S-expression reader/writer for KiCad files.

Atoms are kept as Python str; quoted strings are wrapped in QStr so they are written
back quoted. Lists are Python lists. Good enough for KiCad 6..9 symbol libraries and
for writing schematics; not a general purpose parser.
"""
from __future__ import annotations


class QStr(str):
    """A string that was quoted in the source (or must be quoted on output)."""


def parse(text: str):
    tokens = _tokenize(text)
    pos = 0

    def read():
        nonlocal pos
        tok = tokens[pos]
        pos += 1
        if tok == "(":
            out = []
            while tokens[pos] != ")":
                out.append(read())
            pos += 1
            return out
        return tok

    return read()


def _tokenize(text: str):
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            i += 1
        elif c in "()":
            out.append(c)
            i += 1
        elif c == '"':
            j = i + 1
            buf = []
            while text[j] != '"':
                if text[j] == "\\":
                    nxt = text[j + 1]
                    buf.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\"}.get(nxt, nxt))
                    j += 2
                else:
                    buf.append(text[j])
                    j += 1
            out.append(QStr("".join(buf)))
            i = j + 1
        else:
            j = i
            while j < n and text[j] not in ' \t\r\n()"':
                j += 1
            out.append(text[i:j])
            i = j
    return out


def _atom(a) -> str:
    if isinstance(a, QStr):
        return '"' + a.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(a, bool):
        return "yes" if a else "no"
    if isinstance(a, float):
        s = f"{a:.4f}".rstrip("0").rstrip(".")
        return "0" if s in ("-0", "") else s
    return str(a)


def dumps(node, indent: int = 0) -> str:
    """Serialise with KiCad-like formatting (one child list per line)."""
    if not isinstance(node, list):
        return _atom(node)
    pad = "\t" * indent
    if not any(isinstance(x, list) for x in node):
        return pad + "(" + " ".join(_atom(x) for x in node) + ")"
    head = []
    rest = []
    for x in node:
        (rest if isinstance(x, list) or rest else head).append(x)
    lines = [pad + "(" + " ".join(_atom(x) for x in head)]
    for x in rest:
        lines.append(dumps(x, indent + 1) if isinstance(x, list) else "\t" * (indent + 1) + _atom(x))
    lines.append(pad + ")")
    return "\n".join(lines)


def find(node, key):
    """First child list whose head is key."""
    for x in node:
        if isinstance(x, list) and x and x[0] == key:
            return x
    return None


def find_all(node, key):
    return [x for x in node if isinstance(x, list) and x and x[0] == key]
