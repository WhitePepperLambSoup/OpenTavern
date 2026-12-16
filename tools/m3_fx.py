"""Particle systems and attachment points of models, for pack.py.

Order, sizes and versions of the fields follow structures.xml of https://github.com/SC2Mapster/m3addon (GPL-2.0-or-later, see NOTICE.md)."""
import re
import struct

import numpy as np

# field -> bytes, in file order; (name, size, first version, last version). Animated values: header 8, value, null value, 4.
F, V, C, I = 20, 36, 20, 16
PAR = [("bone", 4), ("mat", 4), ("more", 4, 17), ("speed1", F), ("speed2", F), ("rspeed", 4, 0, 12), ("angx", F), ("angy", F), ("sprx", F), ("spry", F), ("life1", F), ("life2", F), ("rlife", 4, 0, 12),
       ("kill", 4), ("u1", 4), ("u2", 4), ("gravity", 4), ("msize", 4, 12), ("mcol", 4, 12), ("malpha", 4, 12), ("mrot", 4, 12), ("hsize", 4, 17), ("hcol", 4, 17), ("halpha", 4, 17), ("hrot", 4, 17), ("u3", 80, 10, 11),
       ("size1", V, 12), ("rot1", V, 12), ("c1a", C), ("c1b", C), ("c1c", C), ("drag", 4), ("rmass", 4, 12, 12), ("mass", 4), ("mass2", 4), ("u4", 4, 12), ("trail", 4, 0, 12), ("force", 8, 12), ("u5", 16, 10, 11), ("u6", 4, 24),
       ("noise", 16), ("index", 4, 11), ("u7", 8, 10, 11), ("most", 4), ("rate", F), ("area", 4), ("areasize", V), ("areacut", V), ("radius", F), ("radcut", F), ("regions", 12, 17), ("emit", 4), ("rsize", 4), ("size2", V), ("u8", 40, 10, 11),
       ("rrot", 4, 12), ("rot2", V, 12), ("rcol", 4), ("c2a", C), ("c2b", C), ("c2c", C), ("u9", 4), ("burst", I), ("frames", 4), ("phase1", 4), ("cols", 2), ("rows", 2), ("colw", 4, 12), ("rowh", 4, 12), ("bounce", 4), ("friction", 4), ("u10", 4), ("u11", 20), ("type", 4), ("ratio", 4),
       ("u12", 8), ("u13", 4), ("u14", 4, 17), ("u15", 4), ("a1", F), ("a2", F), ("u16", 4), ("a3", F), ("a4", F), ("u17", 4), ("a5", F), ("a6", F), ("u18", 4), ("a7", F), ("a8", F), ("u19", 4), ("a9", F), ("a10", F), ("u20", 4), ("a11", 20), ("a12", 20), ("u21", 4), ("a13", F), ("a14", F), ("u22", 4), ("a15", 20), ("a16", 20), ("u23", 4), ("a17", 20), ("a18", 20), ("a19", F), ("a20", 20, 22),
       ("flags", 4), ("rflags", 4, 18), ("smooth", 12, 17), ("b1", F, 17), ("b2", 28, 17), ("b3", V, 17), ("b4", 28, 17), ("spawn", 12), ("wind", 4), ("lod", 8), ("b5", 20), ("b6", F), ("trailix", 4), ("trailp", 4), ("trailrate", F), ("b7", 8), ("model", 12), ("copies", 12), ("b8", 8, 23)]
SIZE = {12: 1316, 17: 1460, 18: 1464, 19: 1464, 21: 1464, 22: 1484, 23: 1492, 24: 1496}


def layout(v):
    out, at = {}, 0
    for f in PAR:
        lo, hi = (f[2] if len(f) > 2 else 0), (f[3] if len(f) > 3 else 99)
        if lo <= v <= hi: out[f[0]] = at; at += f[1]
    return out, at


def keys(m, entry):
    """Times and values of an animated number (kind 5 decimal, 7 whole)."""
    if entry is None: return None
    kind, at = entry
    (fc, fs), (kc, ks) = m.ref(at), m.ref(at + 20)
    n = min(fc, kc)
    if not n: return None
    return np.frombuffer(m.d, "<i4", n, m.sec[fs][1]).astype("<f4"), np.frombuffer(m.d, "<f4" if kind == 5 else "<i2", n, m.sec[ks][1]).astype("<f4")


def systems(m, material):
    """Every particle system as a dict; copies on other bones are written out as systems of their own."""
    s = m.first("PAR_")
    if not s: return []
    _, _, o, n, v = s
    L, size = layout(v)
    if v not in SIZE or size != SIZE[v]: raise ValueError("particle version %d of %d bytes is not known" % (v, size))
    copies, matm, out = m.first("PARC"), m.first("MATM"), []
    for i in range(n):
        b = o + i * size
        f = lambda k, j=0, at=0: struct.unpack_from("<f", m.d, b + L[k] + at + 4 * j)[0] if k in L else 0.0
        u = lambda k, at=0: struct.unpack_from("<I", m.d, b + L[k] + at)[0] if k in L else 0
        num = lambda k: f(k, 0, 8)                                             # the value itself follows an 8-byte header
        vec = lambda k: [f(k, j, 8) for j in range(3)]
        kind, idx = struct.unpack_from("<2I", m.d, matm[2] + 8 * u("mat"))
        look = material(kind, idx)
        if not look: continue
        rand = u("more") if v >= 17 else (u("rspeed") and 1) | (u("rlife") and 2)
        p = {"bone": u("bone"), "flags": u("flags"), "type": u("type"), "area": u("area"), "emit": u("emit"), "most": u("most"), "cols": max(1, u("cols") & 0xFFFF), "rows": max(1, u("cols") >> 16), "frames": u("frames"),
             "rand": rand | (4 if u("rsize") else 0) | (8 if u("rrot") else 0) | (16 if u("rcol") else 0), "look": look,
             "num": [num("speed1"), num("speed2"), num("angx"), num("angy"), num("sprx"), num("spry"), num("life1"), num("life2"), f("gravity"), f("drag"), f("msize") if v >= 12 else .5, f("mcol") if v >= 12 else .5, f("malpha") if v >= 12 else .5, f("mrot") if v >= 12 else .5,
                     f("hsize"), f("hcol"), f("halpha"), f("hrot"), *vec("size1"), *vec("size2"), *vec("rot1"), *vec("rot2"), num("rate"), *vec("areasize"), *vec("areacut"), num("radius"), num("radcut"), f("phase1"), f("ratio"), f("noise"), f("noise", 1), f("mass"), f("mass2")],
             "colour": [u(k, 8) for k in ("c1a", "c1b", "c1c", "c2a", "c2b", "c2c")], "rate": u("rate", 4), "burst": u("burst", 4), "more": {k: u(k, 4) for k in ("speed1", "size1", "c1a", "c1b", "c1c")}}
        out.append(p)
        c, sec = m.ref(b + L["copies"])
        if c and copies and m.sec[sec][0] == "U32_":
            for j in struct.unpack_from("<%dI" % c, m.d, m.sec[sec][1]):
                if j >= copies[3]: continue
                q, e = dict(p), copies[2] + 40 * j
                q["num"] = list(p["num"])
                q["num"][30] = struct.unpack_from("<f", m.d, e + 8)[0]
                q["rate"], q["burst"], q["bone"] = struct.unpack_from("<I", m.d, e + 4)[0], struct.unpack_from("<I", m.d, e + 24)[0], struct.unpack_from("<I", m.d, e + 36)[0]
                out.append(q)
    return out


RIB = {6: (748, 8, 8), 8: (756, 12, 4), 9: (760, 12, 4)}                        # version -> size, where the speed is, how far later fields move


def ribbons(m, material):
    """Trails that moving parts draw behind them, and the strips beams are made of."""
    s = m.first("RIB_")
    if not s: return []
    _, _, o, n, v = s
    if v not in RIB: raise ValueError("ribbon version %d is not known" % v)
    size, sp, _ = RIB[v]
    new, matm, out = v >= 8, m.first("MATM"), []
    at = dict(speed=sp, angx=52, angy=72, life=132, gravity=184 if new else 188, mids=188 if new else 192, size=220 if new else 208, c1=292 if new else 280, drag=352 if new else 340,
              type={6: 392, 8: 396, 9: 400}[v], div={6: 400, 8: 404, 9: 408}[v], len={6: 412, 8: 416, 9: 420}[v], on={6: 448, 8: 448, 9: 452}[v], flags={6: 468, 8: 468, 9: 472}[v])
    for i in range(n):
        b = o + i * size
        f = lambda k, j=0: struct.unpack_from("<f", m.d, b + at[k] + j)[0]
        u = lambda k, j=0: struct.unpack_from("<I", m.d, b + at[k] + j)[0]
        bone, mat = struct.unpack_from("<2I", m.d, b)
        look = material(*struct.unpack_from("<2I", m.d, matm[2] + 8 * mat), True)
        if not look or bone >= len(m.bones): continue
        out.append({"bone": bone, "type": u("type"), "cull": u("type", 4), "flags": u("flags"), "on": u("on", 8), "look": look,
                    "num": [f("speed", 8), f("angx", 8), f("angy", 8), f("life", 8), f("gravity"), f("drag"), f("mids"), f("mids", 4), f("mids", 8), f("size", 8), f("size", 12), f("size", 16), f("len", 8), *look[-1]],
                    "colour": [u("c1", 8 + 20 * k) for k in range(3)],
                    "keys": [u("on", 4), u("len", 4), u("speed", 4), u("size", 4), u("c1", 4), u("c1", 24), u("c1", 44)]})
    return out


def track(m, entry, wide):
    """Times and values of any animated field, as decimals (a colour becomes four numbers from 0 to 1)."""
    if entry is None: return None
    kind, at = entry
    if {1: 2, 2: 3, 3: 4, 4: 4, 5: 1, 7: 1, 11: 1}.get(kind) != wide: return None
    (fc, fs), (kc, ks) = m.ref(at), m.ref(at + 20)
    n = min(fc, kc)
    if not n: return None
    k = np.frombuffer(m.d, {4: "u1", 7: "<i2", 11: "<u4"}.get(kind, "<f4"), n * wide, m.sec[ks][1]).astype("<f4")
    return np.frombuffer(m.d, "<i4", n, m.sec[fs][1]).astype("<f4"), (k / 255 if kind == 4 else k).astype("<f4")


def beam_end(m):
    """The bone a beam model stretches to whatever it hits, or -1."""
    return next((i for i, b in enumerate(m.bones) if b[1][0] == 720369649), -1)


def attachments(m):
    s = m.first("ATT_")
    if not s: return []
    _, _, o, n, _ = s
    out = []
    for i in range(n):
        name, bone = m.text(o + 20 * i + 4), struct.unpack_from("<I", m.d, o + 20 * i + 16)[0]
        if bone < len(m.bones): out.append((name, bone))
    return out

def splats(m, material):
    """Pictures a model casts on the ground: (left, right, front, back, look)."""
    s = m.first("PROJ")
    if not s: return []
    _, _, o, n, _ = s
    matm, out = m.first("MATM"), []
    for i in range(n):
        b = o + i * 388
        kind, idx = struct.unpack_from("<2I", m.d, matm[2] + 8 * struct.unpack_from("<I", m.d, b + 8)[0])
        look = material(kind, idx)
        f = lambda at: struct.unpack_from("<f", m.d, b + at + 8)[0]
        box = (f(228), f(248), f(268), f(288))
        if kind != 9 and not struct.unpack_from("<I", m.d, b + 360)[0]: continue
        if look and abs(box[1] - box[0]) > .01 and abs(box[3] - box[2]) > .01: out.append((*box, look))
    return out
