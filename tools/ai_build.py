"""Turns the readable script src/tavern_ai.txt into a .galaxy file with the names as the map's script spells them."""
import re, os
W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAP = os.environ.get("TAVERN_WORK", W + "/work")
src = open(MAP + "/map/MapScript.galaxy", encoding="utf-8", errors="replace").read()


def read(tok):
    def g(m):
        try: return bytes.fromhex(m.group(0)).decode("utf-8")
        except Exception: return m.group(0)
    t = re.sub(r"(?<=_)e(?=[3-9][0-9A-F]{5})", "E", tok)
    return re.sub(r"(?:E[3-9][89AB][0-9A-F][89AB][0-9A-F])+", g, t)


names = {}
for tok in set(re.findall(r"[A-Za-z_][A-Za-z0-9_]*", src)):
    r = read(tok)
    if r != tok: names.setdefault(r, set()).add(tok)
def put(m):
    t = m.group(0)
    if t.isascii(): return t
    if len(names.get(t, ())) != 1: bad.add(t); return t
    return next(iter(names[t]))


for f in ("tavern_ai",):
    text, bad = open(W + "/src/" + f + ".txt", encoding="utf-8-sig").read(), set()
    out = "\n".join("" if l.lstrip().startswith("//") else re.sub(r"[A-Za-z_\u3000-\u9fff][A-Za-z0-9_\u3000-\u9fff]*", put, l.split(" // ")[0]) for l in text.split("\n"))
    for b in sorted(bad): print("unknown name:", b, [n for n in names if b[3:6] in n][:6])
    open(W + "/src/" + f + ".galaxy", "w", encoding="utf-8", newline="\n").write(out)
    print(f + ".galaxy written,", out.count("\n"), "lines,", len(bad), "unknown names")
