"""Makes a pack that a small computer can load and draw quickly.

both()    which surfaces are seen from both sides
cut()     surfaces with holes: the triangles that have none are told apart from those that do
levels()  models with fewer triangles for small sizes on the screen, worked out by thin.cpp
write()   the order in the file is the order of loading; everything that shrinks is compressed
"""
import os
import struct
import subprocess
import zlib

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOTH, HOLES, MASK = 1024, 512, 4


# ---------------------------------------------------------------- both sides
def mirrored(m):
    """Bones that turn the surface inside out at some moment of some animation."""
    signs = []
    tables = [k for _, k in m.seq.values()]
    for i, (parent, loc, rot, scl) in enumerate(m.bones):
        own = {float(np.sign(np.prod(scl[1])))}
        for keys in tables:
            e = keys.get(scl[0])
            if not e or e[0] != 2: continue
            (_, _), (c, s) = m.ref(e[1]), m.ref(e[1] + 20)
            if c: own |= set(np.sign(np.prod(np.frombuffer(m.d, "<f4", c * 3, m.sec[s][1]).reshape(-1, 3), 1)).tolist())
        own -= {0.0}
        up = signs[parent] if 0 <= parent < i else {1.0}
        signs.append({a * b for a in own or {1.0} for b in up})
    return np.array([bool({a * np.sign(np.linalg.det(m.rest[i][:3, :3])) for a in s} - {1.0}) for i, s in enumerate(signs)] or [False])


def both(m, s, tri):
    if s["flags"] & 8: return BOTH
    if not hasattr(m, "inside_out"): m.inside_out = mirrored(m)
    v = np.unique(tri)
    return BOTH if (m.inside_out[np.minimum(m.follow[v], len(m.inside_out) - 1)] & (m.weight[v] > 0)).any() else 0


# ---------------------------------------------------------------- holes
def five(v): return np.stack([(v >> 11 & 31) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31], -1)


def pixels(t):
    """The sizes of a picture as the pack holds it, as numbers from 0 to 255."""
    kind, w, h, mips = struct.unpack_from("<4I", t, 4)
    if not kind: return [np.frombuffer(t, np.uint8, w * h * 4, 20).reshape(h, w, 4).astype(float)]
    p, out = 20, []
    for _ in range(mips):
        bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
        n = bw * bh
        size = n * (8 if kind == 1 else 16)
        if p + size > len(t): break
        b = np.frombuffer(t, np.uint8, size, p).reshape(n, -1)
        p += size
        c = b[:, -8:].astype(int)
        c0, c1 = c[:, 0] | c[:, 1] << 8, c[:, 2] | c[:, 3] << 8
        a, z, four = five(c0), five(c1), ((c0 > c1) | (kind != 1))[:, None]
        pal = np.stack([a, z, np.where(four, (2 * a + z) / 3, (a + z) / 2), np.where(four, (a + 2 * z) / 3, 0)], 1)
        i = np.stack([c[:, 4 + k // 4] >> k % 4 * 2 & 3 for k in range(16)], 1)
        rgb = pal[np.arange(n)[:, None], i]
        if kind == 1: al = np.where((i == 3) & ~four, 0, 255.0)
        elif kind == 2: al = np.stack([(b[:, k // 2] >> k % 2 * 4 & 15) * 17.0 for k in range(16)], 1)
        else:
            a0, a1 = b[:, 0].astype(float), b[:, 1].astype(float)
            pal = np.stack([a0, a1] + [np.where(a0 > a1, ((7 - k) * a0 + k * a1) / 7, ((5 - k) * a0 + k * a1) / 5 if k < 5 else 0 if k == 5 else 255.0) for k in range(1, 7)], 1)
            bits = sum(b[:, 2 + k].astype(np.uint64) << np.uint64(8 * k) for k in range(6))
            al = pal[np.arange(n)[:, None], np.stack([(bits >> np.uint64(3 * k) & np.uint64(7)).astype(int) for k in range(16)], 1)]
        out.append(np.concatenate([rgb, al[:, :, None]], 2).reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w])
        w, h = max(1, w // 2), max(1, h // 2)
    return out


seen, count = {}, {"holes": 0, "whole": 0, "gone": 0}


def cut(m, s, tri, bits, num, names, picture):
    """One surface as [(triangles, bits, numbers, names)]: what has no holes needs no test for them."""
    plain = [(tri, bits, num, names)]
    if not bits & HOLES or names[5] or s["blend"]: return plain
    count["holes"] += len(tri)
    lay = num[4 + 28:4 + 42]                                  # the layer of the holes: channel, way, flags, strength, tiles, offset, turn, plus, rim
    if lay[8] or lay[10] or any(any(k in q[1] for k in s["moves"]["mask"] if k) for q in m.seq.values()): return plain
    how, level, key = int(lay[2]), s["cut"], (names[MASK], lay[0], lay[2], lay[3], lay[9], s["cut"])
    if key not in seen:
        t, ok = picture(s["mask"][0]), []
        for q in pixels(t)[:5] if t else ():
            c = q[..., 0 if lay[0] < .5 else 3 if lay[0] < 2.5 else 0 if lay[0] < 3.5 else 1 if lay[0] < 4.5 else 2]
            ok.append((255 - c if how & 2 else c) * lay[3] + lay[9] * 255 >= level)
        seen[key] = ok
    if not seen[key]: return plain
    uv = (m.uv2 if how & 1 else m.uv)[tri] * np.array(s["mask"][3]) + np.array(lay[6:8])
    for a in range(2):
        if how & 4 << a: uv[..., a] = np.clip(uv[..., a], .004, .996)
    whole, none = np.ones(len(tri), bool), np.ones(len(tri), bool)
    for ok in seen[key]:                                       # every size the chip may read, with the neighbours it mixes in
        if ok.all(): none[:] = False; continue
        h, w = ok.shape
        sums = np.zeros((2 * h + 1, 2 * w + 1), int)
        sums[1:, 1:] = np.tile(ok, (2, 2)).cumsum(0).cumsum(1)
        a = np.floor(uv.min(1) * (w, h) - .51).astype(int)
        n = np.minimum(np.floor(uv.max(1) * (w, h) - .49).astype(int) + 2 - a, (w, h))
        a %= (w, h)
        b = a + n
        good = sums[b[:, 1], b[:, 0]] - sums[a[:, 1], b[:, 0]] - sums[b[:, 1], a[:, 0]] + sums[a[:, 1], a[:, 0]]
        whole &= good == n.prod(1)
        none &= good == 0
    count["whole"] += int(whole.sum()); count["gone"] += int(none.sum())
    num2 = list(num)
    num2[4 + 28:4 + 42] = [0] * 14; num2[4 + 70 + 2] = 0
    solid = (tri[whole], bits & ~HOLES, num2, names[:MASK] + [""] + names[MASK + 1:])
    rest = ~whole & ~none
    if not rest.any(): return [solid] if whole.any() else plain
    if whole.sum() < 80 or whole.sum() < .3 * len(tri): return [(tri[~none], bits, num, names)]
    return [solid, (tri[rest], bits, num, names)]


# ---------------------------------------------------------------- fewer triangles
def program(name):
    src, exe = os.path.join(HERE, "tools", name + ".cpp"), os.path.join(HERE, "work", name + (".exe" if os.name == "nt" else ""))
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(src): subprocess.check_call(["g++", "-std=c++17", "-O2", "-static", "-o", exe, src])
    return exe


def twins(d, parts, v, ix):
    """Two surfaces so close together that moving a corner would bring the lower one to light."""
    pos = np.frombuffer(d, "<f4", v * 9, 36).reshape(v, 9)[:, :3]
    idx = np.frombuffer(d, "<u2", ix, 36 + v * 36)
    own = [pos[np.unique(idx[a:a + c])] for a, c, blend, _ in parts if not blend and c >= 180]
    size = np.linalg.norm(np.ptp(pos, 0)) if v else 0
    for i, a in enumerate(own):
        for b in own[:i]:
            few, many = (a, b) if len(a) < len(b) else (b, a)
            few = few[::max(1, len(few) // 150)]
            gap = np.sqrt(((few[:, None] - many[None]) ** 2).sum(2).min(1))
            if (gap < size * .0015).mean() > .6 and np.median(gap) > 0: return True
    return False


def levels(files):
    exe, tmp = program("thin"), os.path.join(HERE, "work", "thin")
    keys = [k for k in files if k[:2] == "m/" and files[k][:4] == b"MDL8"]
    twin = set()
    with open(tmp + ".in", "wb") as f:
        f.write(struct.pack("<I", len(keys)))
        for k in keys:
            d = files[k]
            nv, ni = struct.unpack_from("<2I", d, 28)
            p = 36 + nv * 36 + ni * 2 + (ni & 1) * 2
            n, = struct.unpack_from("<I", d, p)
            f.write(struct.pack("<3I", nv, ni, n) + d[36:36 + nv * 36 + ni * 2])
            parts = [struct.unpack_from("<4I", d, p + 4 + i * 672) for i in range(n)]
            if twins(d, parts, nv, ni): twin.add(k)
            for a, c, blend, bits in parts:
                f.write(struct.pack("<3I", a, c, bits & 0x7FFFFFFF | (0x80000000 if blend else 0)))
    subprocess.check_call([exe, tmp + ".in", tmp + ".out", "3"], creationflags=0x4000 if os.name == "nt" else 0)
    before = after = made = 0
    with open(tmp + ".out", "rb") as f:
        for k in keys:
            d = files[k]
            nv, ni = struct.unpack_from("<2I", d, 28)
            p = 36 + nv * 36 + ni * 2 + (ni & 1) * 2
            n, = struct.unpack_from("<I", d, p)
            p += 4 + n * 672
            many, total = struct.unpack("<2I", f.read(8))
            before += ni // 3
            if many and k in twin: f.seek(nv * 2 + many * (4 + 8 * n) + total * 2, 1); many = 0
            if not many:
                files[k] = b"MDL9" + d[4:p] + struct.pack("<I", 0) + d[p:]
                after += ni // 3
                continue
            place = np.frombuffer(f.read(nv * 2), "<u2").astype(int)
            table = f.read(many * (4 + 8 * n))
            order = f.read(total * 2)
            v = np.frombuffer(d, "V36", nv, 36)
            w = v.copy()
            w[place] = v
            head = 36 + nv * 36 + ni * 2 + (ni & 1) * 2
            files[k] = b"MDL9" + d[4:28] + struct.pack("<2I", nv, total) + w.tobytes() + order + b"\0\0" * (total & 1) + d[head:p] + struct.pack("<I", many) + table + d[p:]
            made += many; after += total // 3
    for x in (".in", ".out"): os.remove(tmp + x)
    print("left as they are, one surface right on another:", *sorted(k[2:] for k in twin))
    print("fewer triangles: %d models, %d coarser ones, %d triangles became %d in all lists | holes: %d triangles, %d have none, %d nothing else" % (len(keys), made, before, after, count["holes"], count["whole"], count["gone"]))


# ---------------------------------------------------------------- the file
def pictures(d, files):
    """All pictures a model uses, in the order of its file: their names are 48 bytes of text each, and what stands in front may look like text as well."""
    out, at = [], 0
    while True:
        at = d.find(b".dds\0", at)
        if at < 0: return out
        a = at
        while a > 0 and at - a < 47 and 31 < d[a - 1] < 127: a -= 1
        out += [k for k in ("t/" + d[b:at + 4].decode("ascii") for b in range(a, at)) if k in files][:1]
        at += 5


def facts(d):
    """How long a model lasts when it is shown once, its box, and how wide its pictures on the ground are: all that is asked of it before it is there."""
    nv, ni = struct.unpack_from("<2I", d, 28)
    p = 36 + nv * 36 + ni * 2 + (ni & 1) * 2
    n, = struct.unpack_from("<I", d, p)
    p += 4 + n * 672
    many, = struct.unpack_from("<I", d, p)
    p += 4 + many * (4 + 8 * n)
    n, = struct.unpack_from("<I", d, p)
    p += 4 + n * 92
    n, = struct.unpack_from("<I", d, p)
    p, seqs = p + 4, []
    for _ in range(n):
        name, (length, tracks) = d[p:p + 8].split(b"\0")[0].decode(), struct.unpack_from("<2I", d, p + 8)
        seqs.append((name, length)); p += 16
        for _ in range(tracks):
            _, ch, c = struct.unpack_from("<2HI", d, p)
            p += 8 + c * (20 if ch == 1 else 16)
    length = sum(next((l for s, l in seqs if s == k), 0) for k in ("birth", "stand", "death"))
    return "%d\t" % (length or (seqs[0][1] if seqs else 600)) + "\t".join("%.9g" % x for x in struct.unpack_from("<6f", d, 4))


def write(path, files):
    rows = lambda name, *cells: [c for l in files.get(name, b"").decode("utf-8").split("\n") for f in [l.rstrip("\r").split("\t")] for i in cells if i < len(f) for c in [f[i]] if c in files]
    order, have = [], set()
    def add(*names):
        for k in names:
            if k in files and k not in have: have.add(k); order.append(k)
    models = list(dict.fromkeys(rows("props.tsv", 0) + rows("units.tsv", 1) + rows("named.tsv", 1) + rows("deaths.tsv", 3) + rows("links.tsv", 6) + rows("beams.tsv", 2) + rows("fx.tsv", 2, 4)))
    files["models.tsv"] = "\n".join(["MDL9"] + [k + "\t" + facts(files[k]) for k in models]).encode()      # its first line is what the program knows the version by
    add(*(k for k in files if k.endswith(".tsv")), *(k for k in files if k[:2] == "f/"), *(k for k in files if k[:2] == "i/"), "terrain", "cliffs", "water", *(k for k in files if k[:7] == "ground/"), *rows("land.tsv", *range(1, 5)), *(k for k in files if k[:3] == "t/#"))      # the last ones are single colours
    for k in models: add(*pictures(files[k], files), k)
    add(*(k for k in files if k[:2] != "a/"), *files)
    head, at, body = b"", 0, []
    for k in order:
        v = files[k]
        z = zlib.compress(v, 9) if k[:2] != "a/" and k != "models.tsv" else v
        if len(z) > len(v) * .95: z = v
        body.append(z)
        head += struct.pack("<H", len(k.encode())) + k.encode() + struct.pack("<3I", at, len(z), len(v))
        at += len(z) + (-len(z) % 16)
    with open(path, "wb") as o:
        o.write(struct.pack("<4s2I", b"PAK2", len(files), len(head)) + head)
        for z in body: o.write(z + b"\0" * (-len(z) % 16))
    print("file: %.1f MB, unpacked %.1f MB; read before playing: %.1f MB for %d models" % (os.path.getsize(path) / 1e6, sum(map(len, files.values())) / 1e6, sum(len(z) for k, z in zip(order, body) if k[:2] in ("m/", "t/", "gr", "te", "cl")) / 1e6, len(models)))


def table(path):
    """The file opened, and name -> (place, length, length unpacked) for both kinds of packs."""
    f = open(path, "rb")
    tag, n, size = struct.unpack("<4s2I", f.read(12))
    t, at, d, two = f.read(size), 0, {}, tag == b"PAK2"
    for _ in range(n):
        l, = struct.unpack_from("<H", t, at)
        k = t[at + 2:at + 2 + l].decode("utf-8")
        a, s = struct.unpack_from("<2I", t, at + 2 + l)
        d[k] = (12 + size + a, s, struct.unpack_from("<I", t, at + 10 + l)[0] if two else s)
        at += (14 if two else 10) + l
    return f, d


def get(f, d, k):
    f.seek(d[k][0])
    v = f.read(d[k][1])
    return zlib.decompress(v) if d[k][1] != d[k][2] else v
