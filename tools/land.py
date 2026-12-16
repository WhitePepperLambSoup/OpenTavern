"""What the ground is made of besides its heights: bumps and gloss of the floors, cliffs, water, lava and fog, from the user's own map and install.

Used by pack.py. Files in the pack:
  land.tsv        numbers: tiling, fog, the floors of each block set, cliff materials, waters
  ground/colour   the floors, one layer each (gloss in alpha); ground/bump their normal maps
  ground/ripple   the pictures of the moving water surface
  cliffs          every cliff tile of the map in place: "CLF1", vertices, indices, pieces (28 bytes a vertex: place, normal + share, tangent + side, picture x y, own height)
  water           the cells that water or lava fills
"""
import collections
import os
import re
import struct
import xml.etree.ElementTree as ET

import numpy as np

import m3_view as mv
import terrain_view as tv

STEP, ZERO = 1.544724e-4, 1.010113                                 # height units of the map file


def stack(datas, texture, most):
    """Pictures of one size and format as the layers of one texture."""
    t = [texture(d, most) for d in datas]
    if not t or any(x is None or x[:20] != t[0][:20] for x in t): return None
    return b"ARR1" + t[0][4:20] + struct.pack("<I", len(t)) + b"".join(x[20:] for x in t)


def scale_of(T):
    r = ET.fromstring(tv.rd("t3Terrain.xml").decode("utf-8-sig", "replace")).find("heightMap")
    u = [float(x) for x in r.get("uvtiling").split()]
    cliff = np.full(((T["h"] - 1) // 2, (T["w"] - 1) // 2, 2), -1)
    for e in r.find("cliffCellList"):
        i = int(e.get("i"))
        if e.get("f") == "1": cliff[i // cliff.shape[1], i % cliff.shape[1]] = int(e.get("cid")), int(e.get("cvar"))
    sets = [e.get("name") for e in r.find("cliffSetList")]
    return (u[0] / (T["w"] - 1), u[1] / (T["h"] - 1), u[2], u[3]), cliff, sets, r.get("tileSet")


def cliffs(D, T, cliff, sets):
    """Every 2x2 tile with a step in it. The letters of a tile's name are the levels of its corners: south west, south east, north east, north west."""
    flat = T["raw"][:, :, 0] * STEP - ZERO                          # the ground without its levels
    gy, gx = np.gradient(flat)                                      # its slope, as the plain ground next to a piece has it
    level, lift = T["raw"][:, :, 2].astype(int), T["raw"][:, :, 1] * STEP - ZERO
    b = tv.rd("t3VertCol"); count, at = {}, 32                      # the map keeps how many points each tile has: a check for the choice made here
    for _ in range(struct.unpack_from("<I", b, 8)[0]):
        _, kind, x, y = struct.unpack_from("<2I2f", b, at); n, = struct.unpack_from("<I", b, at + 32); at += 36 + n
        if kind == 2: count[(int(round(x)) // 2, int(round(y)) // 2)] = n
    made, names = {}, {}
    for n in mv.store.names:
        m = re.search(r"/cliffs/([^/]+)/\1_([a-d]{4})_(\d+)\.m3$", n)
        if m: names.setdefault((m[1], m[2]), {})[int(m[3])] = n
    vert, idx, piece, base, right, lost = [], collections.defaultdict(list), [], 0, 0, collections.Counter()
    done = np.zeros(cliff.shape[:2], bool)
    for cy, cx in zip(*np.nonzero(cliff[:, :, 0] >= 0)):
        s, var = cliff[cy, cx]
        mesh = D.val("cliff", sets[s], "CliffMesh", "##id##").replace("##id##", sets[s]).lower()
        w = "".join("abcd"[level[2 * cy + j, 2 * cx + i]] for i, j in ((0, 0), (2, 0), (2, 2), (0, 2)))
        k = next((k for k in range(4) if (mesh, w[k:] + w[:k]) in names), None)
        if k is None: lost[mesh + " " + w] += 1; continue
        have = names[mesh, w[k:] + w[:k]]
        f = have.get(int(var)) or have[sorted(have)[int(var) % len(have)]]
        if f not in made:
            m = mv.Model(mv.store.read(f))
            colour = np.ones(len(m.pos))
            if m.vflags & 0x200:
                c, sec = m.ref(m.first("MODL")[2] + m.vat)
                colour = np.frombuffer(m.d, np.uint8, c, m.sec[sec][1]).reshape(-1, m.stride)[:, 27] / 255.0
            made[f] = m, np.concatenate([t[0].reshape(-1, 3) for t in m.draw]), colour
        m, tri, colour = made[f]
        right += count.get((cx, cy)) == len(m.pos)
        done[cy, cx] = True
        turn = lambda v: np.stack([[v[:, 0], v[:, 1]], [-v[:, 1], v[:, 0]], [-v[:, 0], -v[:, 1]], [v[:, 1], -v[:, 0]]][k] + [v[:, 2]], 1)
        p, n, g = turn(m.pos), turn(m.nrm), turn(m.tan)
        x, y = np.clip(p[:, 0] + 2 * cx + 1, 2 * cx, 2 * cx + 2), np.clip(p[:, 1] + 2 * cy + 1, 2 * cy, 2 * cy + 2)
        ix, iy = np.minimum(x.astype(int), T["w"] - 2), np.minimum(y.astype(int), T["h"] - 2)
        fx, fy = x - ix, y - iy
        mid = lambda a: (a[iy, ix] * (1 - fx) + a[iy, ix + 1] * fx) * (1 - fy) + (a[iy + 1, ix] * (1 - fx) + a[iy + 1, ix + 1] * fx) * fy
        z = mid(flat)
        n[:, 0] -= mid(gx) * n[:, 2]; n[:, 1] -= mid(gy) * n[:, 2]
        low = min(lift[2 * cy + j, 2 * cx + i] for j in (0, 2) for i in (0, 2))                       # a piece stands on its lowest corner
        vert.append((np.stack([x, y, z + low + p[:, 2]], 1), n, g, m.side, m.uv, colour, p[:, 2], np.full(len(p), s)))
        idx[(int(cy) // 4, int(cx) // 4, int(s))].append(tri + base)
        base += len(p)
        corner = ((0, 0), (2, 0), (2, 2), (0, 2))                    # a narrow band under every level edge: edges split in different places would let the background shine through
        for q in range(4):
            (ax, ay), (bx, by) = corner[q], corner[(q + 1) % 4]
            if level[2 * cy + ay, 2 * cx + ax] != level[2 * cy + by, 2 * cx + bx]: continue
            e = [(2 * cx + ax + (bx - ax) * u / 2, 2 * cy + ay + (by - ay) * u / 2) for u in range(3)]
            side = (0.015 * np.sign(by - ay), -0.015 * np.sign(bx - ax))
            pos = np.array([(a + o * side[0], b + o * side[1], flat[int(b), int(a)] + lift[2 * cy + ay, 2 * cx + ax] - 0.006) for a, b in e for o in (-1, 1)])
            up = np.array([(-gx[int(b), int(a)], -gy[int(b), int(a)], 1.0) for a, b in e for _ in range(2)])
            vert.append((pos, up, np.tile((1.0, 0.0, 0.0), (6, 1)), np.ones(6), np.zeros((6, 2)), np.zeros(6), np.zeros(6), np.full(6, -1)))
            idx[(int(cy) // 4, int(cx) // 4, int(s))].append(np.array([(0, 1, 2), (1, 3, 2), (2, 3, 4), (3, 5, 4)]) + base)
            base += 6
    if not base: return b"", lost, ""
    pos, nrm, tan, side, uv, colour, own, sort = (np.concatenate([v[i] for v in vert]) for i in range(8))
    for s in range(len(sets)):                                      # neighbouring tiles share their normals where the data asks for it
        mesh = D.val("cliff", sets[s], "CliffMesh", "##id##").replace("##id##", sets[s])
        if D.val("cliffmesh", mesh, "WeldNormals", "1") == "0": continue
        q = np.nonzero(sort == s)[0]
        if not len(q): continue
        _, same = np.unique(np.round(pos[q] * 50).astype(int), axis=0, return_inverse=True)
        sum_ = np.zeros((same.max() + 1, 3)); np.add.at(sum_, same.ravel(), nrm[q]); nrm[q] = sum_[same.ravel()]
    edge = own < 0.02                                                # the lowest floor lies exactly on the rounded heights of the plain ground
    pos[edge, 2] = np.where(sort[edge] < 0, pos[edge, 2], np.round(pos[edge, 2] * 2000) / 2000)
    nrm /= np.maximum(1e-6, np.linalg.norm(nrm, axis=1))[:, None]
    v = np.zeros(base, np.dtype([("p", "<f4", 3), ("n", "i1", 4), ("g", "i1", 4), ("t", "<i2", 2), ("z", "<f4")]))
    v["p"], v["z"], v["t"] = pos, own, np.clip(np.round(uv * 2048), -32768, 32767)
    v["n"][:, :3], v["n"][:, 3] = np.round(nrm * 127), np.round(colour * 127)
    v["g"][:, :3], v["g"][:, 3] = np.clip(np.round(tan * 127), -127, 127), side * 127
    out, first = [], 0
    for (by, bx, s), l in sorted(idx.items()):
        t = np.concatenate(l); out.append(t.astype("<u4").tobytes()); piece.append((bx, by, s, first, t.size)); first += t.size
    cells = np.repeat(np.repeat(done, 2, 0), 2, 1).astype("u1")
    return (struct.pack("<4s3I", b"CLF1", base, first, len(piece)) + cells.tobytes() + b"\0" * (-cells.size % 4) + v.tobytes() + b"".join(out) + b"".join(struct.pack("<5I", *p) for p in piece),
            lost, "%d tiles, %d different, %d points, %d triangles, point count as in the map file for %d" % (done.sum(), len(made), base, first // 3, right))


def water(D, T, say):
    """Cells of the water areas where the ground is lower than the surface."""
    b = tv.rd("t3Water")
    h = (T["raw"][:, :, 0].astype(float) + T["raw"][:, :, 1]) * STEP - 2 * ZERO
    low = np.minimum(np.minimum(h[:-1, :-1], h[1:, :-1]), np.minimum(h[:-1, 1:], h[1:, 1:]))
    cells, names = collections.defaultdict(set), []
    for i in range(struct.unpack_from("<I", b, 8)[0]):
        o = 32 + 56 * i
        n = b[o:o + 32].split(b"\0")[0].decode()
        x0, y0, x1, y1 = struct.unpack_from("<4f", b, o + 40)
        if n not in names: names.append(n)
        s = D.get("water", n, "State")
        top = float(s.find("Height").get("value") if s.find("Height") is not None else s.get("Height"))
        for y in range(int(y0), int(y1)):
            for x in range(int(x0), int(x1)):
                if 0 <= x < T["w"] - 1 and 0 <= y < T["h"] - 1 and low[y, x] < top: cells[n].add((x, y))
    rows, out, first = [], [], 0
    for n in names:
        s = D.get("water", n, "State")
        num = lambda k, d: (s.find(k).get("value") if s.find(k) is not None else s.get(k)) or d
        c = sorted(cells[n], key=lambda p: (p[1] // 8, p[0] // 8, p[1], p[0]))
        lava = D.val("water", n, "IsLava", "0") == "1"
        rows.append("\t".join(map(str, ["water", n, int(lava), num("Height", "9"), *num("Color", "0.1,0.35,0.5,0.3").split(","), num("ColorFallOff", "0.1"), num("Specularity", "100"), num("SpecularScaler", "2.45"),
                                        num("MinReflection", "0.3"), num("ReflectivityPower", "8"), num("TextureRoughness", "1"), num("CausticsFallOff", "0"), first, len(c)])))
        out += c; first += len(c)
        say.append("%s%s at %s fills %d cells" % (n, " (lava)" if lava else "", num("Height", "9"), len(c)))
    return rows, np.array(out, "<u2").reshape(-1, 2).tobytes()


def lava(D, used, size):
    """The layers of the model that stands for lava."""
    m = mv.Model(mv.store.read(next(n for n in mv.store.names if n.endswith("/" + D.val("model", D.val("water", "Char2", "LavaModel", "DefaultLava"), "Model").replace("\\", "/").lower().rsplit("/", 1)[-1]))))
    import m3_anim as ma
    a = ma.Animated(m.d)
    length, keys = next(iter(a.seq.values()))
    out = []
    for s in m.surface:
        l = s.get("diffuse") or s["glow"]
        way = [0, 0]
        e = keys.get(s["moves"]["glow" if not s.get("diffuse") else "diffuse"][1])
        if e:
            k, sec = m.ref(e[1] + 20)
            v = np.frombuffer(m.d, "<f4", k * 2, m.sec[sec][1]).reshape(-1, 2)
            way = (v[-1] - v[0]) / length * 1000
        out.append(dict(pic=l[0], strength=l[2] * (1 if s.get("diffuse") else s["emis"]), tile=l[3], way=way, glow=s["glow"][0] if s.get("diffuse") else "", emis=s["emis"] * s["glow"][2], cut=s["mask"][2] if s.get("mask") else 1, shine=s["shine"], spec=s["spec"], blend=s["blend"],
                        normal=s["normal"][0] if s.get("normal") else ""))
    return out


def pack(D, T, files, used, fetch, texture, short):
    say, rows = [], []
    tile, cliff, sets, name = scale_of(T)
    rows.append("tiling\t%r\t%r\t%r\t%r" % tile)
    if D.val("terrain", name, "FogEnabled") == "1":
        c = [float(x) / 255 for x in D.val("terrain", name, "FogColor").split(",")][1:]
        rows.append("fog\t%.5f\t%.5f\t%.5f\t%s\t%s\t%s" % (*c, D.val("terrain", name, "FogDensity", "0"), D.val("terrain", name, "FogFalloff", "0.2"), D.val("terrain", name, "FogStartingHeight", "0")))
        say.append("fog " + rows[-1].replace("\t", " ")[4:])
    # the floors
    paths, floors, at = tv.texture_paths([n for n in T["tex"] if n]), [], []
    inuse = set(T["blocks"])
    for i, n in enumerate(T["tex"]):
        if not n or i // 8 not in inuse: at.append(-1); continue
        if n not in floors: floors.append(n)
        at.append(floors.index(n))
    low = lambda p: p.replace("\\", "/").lower()
    bump = [low(D.val("terraintex", n, "Normalmap")).replace("##id##", n.lower()) for n in floors]
    files["ground/colour"] = stack([fetch(low(paths[n])) for n in floors], texture, 512) or b""
    files["ground/bump"] = stack([fetch(b) for b in bump], texture, 512) or b""
    rows.append("floors\t" + "\t".join(map(str, at)))
    say.append("floors %d, with normal maps %s" % (len(floors), "yes" if files["ground/bump"] else "NO"))
    # cliffs
    files["cliffs"], lost, text = cliffs(D, T, cliff, sets)
    say.append("cliffs: " + text + (" | no model for %s" % dict(lost) if lost else ""))
    for i, s in enumerate(sets):
        f = low(D.val("cliff", s, "CliffMaterial", "Assets\\Cliffs\\##id##_Material\\##id##_Material.m3").replace("##id##", s))
        m = mv.Model(fetch(f) or mv.store.read(next(n for n in mv.store.names if n.endswith(f.rsplit("/", 1)[-1])))); q = m.surface[0]
        names = []
        for k in ("diffuse", "normal", "specular", "glow"):
            l = q.get(k)
            if l: used[l[0]] = max(used.get(l[0], 0), 512)
            names.append("t/" + short(l[0]) if l else "")
        size = 0.0
        if q["diffuse"][4] in (16, 17, 18):                          # laid on from three sides: the scale stands at the end of newer layers
            o = next(s2[1] for s2 in m.sec if s2[0] == "LAYR" and m.ref(s2[1] + 4)[0])
            size = struct.unpack_from("<f", m.d, o + 384)[0]
        rows.append("\t".join(map(str, ["cliff", *names, q["shine"], q["spec"] * (q["specular"][2] if q.get("specular") else 0), q["emis"] * (q["glow"][2] if q.get("glow") else 0), size, int(bool(q["flags"] & 2))])))
    # water
    w, cells = water(D, T, say)
    rows += w
    files["water"] = cells
    ids = sorted({n.rsplit("/", 1)[-1] for n in mv.store.names if re.search(r"/defaultwater\d+\.dds$", n)})
    files["ground/ripple"] = stack([fetch(n) for n in ids], texture, 128) or b""
    from PIL import Image
    import io
    sky = fetch("battlestation_nebula_diff.dds")                    # what the water mirrors: open space, no more than its mean colour
    rows.append("sky\t%.4f\t%.4f\t%.4f" % tuple(np.asarray(Image.open(io.BytesIO(sky)).convert("RGB"), float).mean((0, 1)) / 255) if sky else "sky\t0\t0\t0")
    if any("\t1\t" in r for r in w):
        for l in lava(D, used, 512):
            for p, most in ((l["pic"], 512), (l["glow"], 512), (l["normal"] if l["glow"] else "", 512)):
                if p: used[p] = max(used.get(p, 0), most)
            rows.append("\t".join(map(str, ["lava", "t/" + short(l["pic"]), "t/" + short(l["glow"]) if l["glow"] else "", "t/" + short(l["normal"]) if l["glow"] and l["normal"] else "", l["strength"], *l["tile"], *(round(float(x), 6) for x in l["way"]), l["emis"], l["cut"], l["shine"], l["spec"], l["blend"]])))
    files["land.tsv"] = "\n".join(rows).encode()
    return "\n".join("ground: " + s for s in say)
