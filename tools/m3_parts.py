"""Prints every surface of a model with its material.  usage: m3_parts.py <model.m3> ..."""
import sys
FILES, sys.argv = sys.argv[1:], sys.argv[:1]
import pack, m3_anim as ma
for f in FILES:
    d = pack.fetch(f)
    if not d: print(f, "not found"); continue
    m = ma.Animated(d)
    print("==", f, "sections", sorted({t for t, *_ in m.sec if t[:3] in ("MAT", "CMP", "DIS", "VOL", "TER", "CRE", "VON", "STB", "REF", "LFS", "PAR", "RIB", "PRO", "LIT")}))
    for k, ((tri, kind, t), s) in enumerate(zip(m.draw, m.surface)):
        p = m.pos[tri.ravel()] if tri.size else None
        print(" part %d kind %d triangles %d height %s" % (k, kind, len(tri), "%.2f..%.2f" % (p[:, 2].min(), p[:, 2].max()) if p is not None else ""))
        if s: print("    ", {a: b for a, b in s.items() if a != "moves"})
