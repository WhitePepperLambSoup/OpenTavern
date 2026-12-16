r"""Writes the map's script with readable names and line breaks to work\map_read.galaxy (names are UTF-8 spelled as hex digits)."""
import os, re
W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOK = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/|[A-Za-z_][A-Za-z0-9_]*|\d[\w.]*|\s+|.', re.S)


def read(tok):
    def g(m):
        try: return bytes.fromhex(m.group(0)).decode("utf-8")
        except Exception: return m.group(0)
    return re.sub(r"(?:E[3-9][89AB][0-9A-F][89AB][0-9A-F])+", g, re.sub(r"(?<=_)e(?=[3-9][0-9A-F]{5})", "E", tok))


def plain(s):
    """A string literal without needless escapes."""
    out, i = bytearray(), 1
    b = s.encode("utf-8")
    while i < len(b) - 1:
        c = b[i:i + 1]
        if c != b"\\": out += c; i += 1; continue
        m = re.match(rb"x([0-9A-Fa-f]{2})|([0-7]{3,4})", b[i + 1:])
        if m:
            v = int(m.group(1), 16) if m.group(1) else int(m.group(2), 8)
            out += b"\\" + bytes([v]) if v in (34, 92) else b"\\n" if v == 10 else bytes([v & 255]); i += 1 + m.end()
        else: out += b[i:i + 2]; i += 2
    return '"' + out.decode("utf-8", "replace") + '"'


def whole(p):
    out, deep, par, bol = [], 0, 0, True
    for m in TOK.finditer(open(p, encoding="utf-8", errors="replace").read()):
        t = m.group(0)
        if t[0] == '"': t = plain(t)
        elif t.isspace(): t = "" if bol else " "
        elif t[0].isalpha() or t[0] == "_": t = read(t)
        if not t: continue
        if t == "}": deep -= 1
        if bol: out.append("    " * deep); bol = False
        out.append(t)
        if t == "(": par += 1
        elif t == ")": par -= 1
        elif t == "{": deep += 1
        if t in "{}" or (t == ";" and par == 0) or t.startswith("//"): out.append("\n"); bol = True
        if t == '"' or (t[0] == '"' and len(out) > 3 and "include" in out[-3:-1]): out.append("\n"); bol = True
    return re.sub(r" +\n", "\n", "".join(out))


if __name__ == "__main__":
    for d, o in (("map", "map_read.galaxy"), ("april/map", "april_read.galaxy")):
        p = os.path.join(W, "work", d, "MapScript.galaxy")
        if os.path.exists(p): open(os.path.join(W, "work", o), "w", encoding="utf-8", newline="\n").write(whole(p))
