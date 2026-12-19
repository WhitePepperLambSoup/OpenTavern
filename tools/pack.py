"""Collect what this map needs from the user's own install into one local file for the engine.

usage: python pack.py <out.pak> [texture size, default 256]
The result holds game data of the user's own copy: it stays on their PC and SD card.
"""
import collections
import io
import os
import re
import struct
import sys
import zlib
import xml.etree.ElementTree as ET

import numpy as np

import m3_anim as ma
import m3_fx
import m3_view as mv
import land
import pack_fx
import pack_ui
import terrain_view as tv
import thin

HERE, store = mv.HERE, mv.store
SIZE = int(sys.argv[2]) if len(sys.argv) > 2 else 256


# ---------------------------------------------------------------- game data with inheritance
class Data:
    def __init__(self):
        self.e, self.dflt = collections.defaultdict(dict), {}
        for k in ["sc2/mods/%s.sc2mod" % m for m in ("core", "liberty", "swarm", "void")] + ["voidmulti"] + ["sc2/campaigns/%s.sc2campaign" % m for m in ("liberty", "swarm", "void")] + ["verify", "assets", "egg", "achievements", "al", "map"]:      # the order of src/paths.inc
            for r, _, fs in os.walk(os.path.join(HERE, "work", k)):
                if os.path.basename(r).lower() != "gamedata" or "base.sc2data" not in r.lower(): continue
                for f in sorted(fs):
                    if not f.lower().endswith(".xml"): continue
                    try: root = ET.parse(os.path.join(r, f)).getroot()
                    except ET.ParseError: continue
                    kind = re.sub(r"data\.xml$", "", f.lower())
                    for x in root:
                        i = x.get("id")
                        if i: self.e[kind].setdefault(i, []).append(x)
                        elif x.get("default") == "1": self.dflt.setdefault(x.tag, []).append(x)

    def chain(self, kind, i):
        out, seen = [], set()
        while i in self.e[kind] and i not in seen:
            seen.add(i)
            l = self.e[kind][i]
            out += reversed(l)
            i = next((x.get("parent") for x in reversed(l) if x.get("parent")), None)
        return out + list(reversed(self.dflt.get(self.e[kind][next(iter(seen))][0].tag, []))) if seen else []

    def get(self, kind, i, name, index=None):
        for x in self.chain(kind, i):
            if index is None and x.get(name) is not None: return x
            for c in x.findall(name):
                if index is None or c.get("index", "0") == index: return c
        return None

    def val(self, kind, i, name, default=""):
        c = self.get(kind, i, name)
        if c is None: return default
        return c.get("value") or c.get(name) or default


def model_path(D, model, unit=""):
    p = D.val("model", model, "Model")
    race = D.val("model", model, "Race") or D.val("unit", unit, "Race")
    for a, b in (("##id##", model), ("##race##", {"Terr": "Terran", "Prot": "Protoss"}.get(race, race))): p = p.replace(a, b)
    return p.replace("\\", "/").lower()


# ---------------------------------------------------------------- files
tail = {}
for n in store.names:
    if n.endswith((".m3", ".dds")): tail.setdefault(n.rsplit("/", 1)[-1], []).append(n)
local = {}
for k in ("assets", "egg", "map"):
    for r, _, fs in os.walk(os.path.join(HERE, "work", k)):
        for f in fs:
            if f.lower().endswith((".m3", ".dds", ".tga")): local[f.lower()] = os.path.join(r, f)


def fetch(path):
    f = path.rsplit("/", 1)[-1]
    if f[:1] == "#": return b"#" + bytes.fromhex(f[1:9])      # a plain colour
    if f in local: return open(local[f], "rb").read()
    for n in sorted(tail.get(f, []), key=lambda n: not n.endswith(path)):
        try: return store.read(n)
        except Exception: continue                        # encrypted or not downloaded: try the next copy, else it is reported
    return None


def texture(d, most):
    """A block-compressed DDS without its largest levels: the Switch's graphics chip reads these formats directly."""
    if d and d[:1] == b"#": return struct.pack("<4sIIII", b"TEX1", 0, 1, 1, 1) + d[1:5]
    if not d or d[:4] != b"DDS ": return None
    h, w = struct.unpack_from("<2I", d, 12)
    mips, four = max(1, struct.unpack_from("<I", d, 28)[0]), d[84:88]
    fmt = {b"DXT1": 1, b"DXT3": 2, b"DXT5": 3}.get(four)
    if not fmt:
        from PIL import Image
        im = Image.open(io.BytesIO(d)).convert("RGBA")
        im.thumbnail((most, most))
        return struct.pack("<4sIIII", b"TEX1", 0, im.width, im.height, 1) + im.tobytes()
    at, b = 128, 8 if fmt == 1 else 16
    while mips > 1 and max(w, h) > most:
        at += max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * b
        w, h, mips = max(1, w // 2), max(1, h // 2), mips - 1
    return struct.pack("<4sIIII", b"TEX1", fmt, w, h, mips) + d[at:]


# ---------------------------------------------------------------- models
WANT = [("stand", r"Stand( 01)?$", 1), ("walk", r"Walk( 01)?$", 1), ("attack", r"Attack( \d+)?$", 2), ("death", r"Death( \d+)?$", 3), ("spell", r"Spell", 1), ("birth", r"Birth( 01)?$", 1), ("dance", r"(Stand )?Dance", 1), ("work", r"(Stand )?Work", 1)]


def short(path):
    """The name a picture has in the pack: at most 47 letters."""
    n = path.rsplit("/", 1)[-1]
    return n if len(n) < 48 else "%s~%08x.dds" % (n[:30], zlib.crc32(n.encode()))


LAYERS = ("diffuse", "glow", "mask", "glow2", "mask2")


def model(data, used):
    m = ma.Animated(data)
    parts, idx, slides = [], [], []
    plain = short
    def dust(kind, i, tiles=False):                           # what a particle is made of
        if kind == 9:                                         # a picture baked into the ground: one plain layer
            b = m.first("STBM")
            for at in range(b[2], b[2] + m.size(b[0]) - 4, 4):
                c, sec = m.ref(at)
                if c == 1 and 0 < sec < len(m.sec) and m.sec[sec][0] == "LAYR":
                    p = m.text(m.sec[sec][1] + 4).replace("\\", "/").lower()
                    if p: used[p] = max(used.get(p, 0), SIZE); return 1, 0, 1.0, 0.0, [1, 1, 0, 1] * 4, plain(p), "", "", ""
            return None
        s = m.material(i) if kind == 1 else None
        base = s and (s.get("diffuse") or s.get("glow") or s.get("glow2") or s.get("mask"))
        if not base: return None
        used[base[0]] = max(used.get(base[0], 0), SIZE)
        mask, two, glow = s.get("mask"), s.get("mask2"), s.get("glow") if s.get("diffuse") else s.get("glow2") if s.get("glow") else None
        for l in (mask, two, glow):
            if l: used[l[0]] = max(used.get(l[0], 0), SIZE)
        lit = not s["flags"] & 0x10 and s.get("diffuse") and s["blend"] < 2
        lay = []
        for k in (next(k for k in ("diffuse", "glow", "glow2", "mask") if s.get(k)), "mask", "mask2", "glow" if s.get("diffuse") else "glow2"):      # each picture: tiles, channel and how, strength
            l, o = s.get(k), base if tiles else (0, 0, 0, (1, 1))
            if not l: lay += [1, 1, 0, 1]; continue
            way = s["mix"] if k == "glow" else s["mix2"] if k == "glow2" else 2
            lay += [l[3][0] / (o[3][0] or 1), l[3][1] / (o[3][1] or 1), l[1] + (0 if l[4] == 6 else 8) + (16 if s["lie"][k][9] & 16 else 0) + (32 if way == 0 else 64 if way == 1 else 1024 if way == 4 else 0) + (0 if s["lie"][k][9] & 4 else 128) + (0 if s["lie"][k][9] & 8 else 256) + (512 if s["lie"][k][9] & 32 else 0), l[2]]
        first = next(k for k in ("diffuse", "glow", "glow2", "mask") if s.get(k))
        ways = [s["lie"][k][4:8] if k and s.get(k) else (0, 4, 0, 1) for k in (first, "mask", ("glow" if s.get("diffuse") else "glow2") if glow else None)]      # shown only towards the rim, or only away from it
        if s.get("normal") and any(x[0] for x in ways):
            l = s["normal"]; used[l[0]] = max(used.get(l[0], 0), SIZE)
            lay += [l[3][0], l[3][1], 0 if l[4] == 6 else 8, 0] + [x for k in ways for x in k] + [plain(l[0])]
        elif not tiles and mask and ways[1][0] == 1: lay[7] *= ways[1][2]      # without a normal map it faces the camera everywhere
        return (s["blend"], (32 if len(lay) > 16 else 0) | (1 if not lit else 0) | (2 if mask else 0) | (8 if two else 0) | (16 if glow else 0) | int(max(0, min(6, s["soft"])) * 1000) << 8,
                s["emis"] if not s.get("diffuse") else 1.0, s["emis"] if glow else 0.0, lay, plain(base[0]), *(plain(l[0]) if l else "" for l in (mask, two, glow)), *([base[3]] if tiles else []))
    trails = m3_fx.ribbons(m, dust)
    far = max([1.0] + [float(np.abs(x).max()) for x in (m.uv, m.uv2) if len(x)])
    much = 1 if far < 15.9 else 2 ** int(np.ceil(np.log2(far / 15.9)))       # coordinates beyond 16 are kept smaller and the tiles made up for it
    clouds, stains = m3_fx.systems(m, dust), m3_fx.splats(m, dust)
    for (tri, kind, t), s in zip(m.draw, m.surface):
        if kind != 1 or not s: continue
        own = next((k for k in ("diffuse", "glow", "glow2") if s.get(k)), None)
        if not own or not tri.size: continue
        see = s["blend"] or s["cut"]
        on = {"diffuse": own, "glow": "glow" if s.get("glow") and own == "diffuse" else None, "glow2": "glow2" if s.get("glow2") and own != "glow2" else None,
              "mask": "mask" if see and s.get("mask") else None, "mask2": "mask2" if see and s.get("mask2") else None}     # place in the shader -> layer of the material
        base = s[own]
        bits = (1 if s["flags"] & 0x10 or own != "diffuse" else 0) | (2 if own == "diffuse" and base[1] == 1 and s["blend"] == 0 else 0) | (4 if own != "diffuse" else 0) | (512 if s["cut"] and not s["blend"] and on["mask"] else 0)
        names, sp = [], s.get("specular")
        for k, most in (("diffuse", SIZE), ("normal", SIZE), ("specular", SIZE // 2), ("glow", SIZE // 2), ("mask", SIZE if s.get("mask") == s.get("diffuse") else SIZE // 2), ("mask2", SIZE // 2), ("glow2", SIZE // 2)):
            l = s.get(on.get(k, k)) if on.get(k, k) else None
            if l: used[l[0]] = max(used.get(l[0], 0), most)
            names.append(short(l[0]) if l else "")
        num = [s["shine"], s["spec"] * (sp[2] if sp else 0), s["cut"], (sp[1] + (16 if "lie" in s and s["lie"]["specular"][9] & 16 else 0)) if sp else 0]
        big = []
        for j, k in enumerate(LAYERS):
            l = s.get(on[k]) if on[k] else None
            if not l: num += [0] * 14; big.append(0); continue
            gain = s["emis"] if on[k] in ("glow", "glow2") else 1.0
            x, y, turn, plus, rim, power, low, high, more, how = s["lie"][on[k]] if "lie" in s else (0, 0, 0, 0, 0, 4, 0, 1, 1, 12)
            num += [l[1], s["mix"] if on[k] == "glow" else s["mix2"] if on[k] == "glow2" else 2, (l[4] == 1) + (2 if how & 16 else 0) + (0 if how & 4 else 4) + (0 if how & 8 else 8) + (16 if how & 32 else 0), l[2], l[3][0] * much, l[3][1] * much, x, y, turn, plus, rim, power, low, high]
            big.append(gain * more)
            for first, key in zip((0, 8, 24, 32, 40), s["moves"][on[k]]): slides.append((len(parts), first + j, key, much if first == 40 else 1.0))
        num += big
        if s.get("fades") and any(s["fades"] in q[1] for q in m.seq.values()):
            slides.append((len(parts), 16, s["fades"], 1.0))
            if not s["blend"]: s = dict(s, blend=1)
        mine = [x for x in slides if x[0] == len(parts)]
        for k, (some, b, n2, n3) in enumerate(thin.cut(m, s, tri, bits | thin.both(m, s, tri), num, names, lambda p: texture(fetch(p), SIZE))):
            if k: slides += [(len(parts), *x[1:]) for x in mine]
            parts.append((len(idx), some.size, s["blend"], b, s.get("alpha", 1.0), n2, n3))
            idx += some.ravel().tolist()
    if not parts and not clouds and not stains and not trails: raise ValueError("no ordinary surfaces")
    keep, inv = np.unique(np.array(idx, int), return_inverse=True)
    if len(keep) > 65535: raise ValueError("too many vertices")
    if len(m.bones) > 255: raise ValueError("too many bones")
    n = len(keep)
    v = np.zeros(n, np.dtype([("p", "<f4", 3), ("n", "i1", 4), ("t", "<i2", 2), ("b", "u1", 4), ("w", "u1", 4), ("g", "i1", 4), ("u", "<i2", 2)]))
    v["p"], v["t"] = m.pos[keep], np.clip(m.uv[keep] / much * 2048, -32768, 32767)
    v["u"] = np.clip(m.uv2[keep] / much * 2048, -32768, 32767)
    v["n"][:, :3], v["n"][:, 3] = np.clip(m.nrm[keep] * 127, -127, 127), m.side[keep] * 127
    v["g"][:, :3] = np.clip(m.tan[keep] * 127, -127, 127)
    v["b"], v["w"] = m.follow[keep], np.round(m.weight[keep] * 255)
    name = lambda s: s.encode()[:47].ljust(48, b"\0")
    lo, hi = (v["p"].min(0), v["p"].max(0)) if n else ((-.5, -.5, 0), (.5, .5, 1))
    out = [struct.pack("<4s3f3f", b"MDL8", *lo, *hi), struct.pack("<2I", n, len(idx)), v.tobytes(), inv.astype("<u2").tobytes()]
    if len(idx) & 1: out.append(b"\0\0")
    out.append(struct.pack("<I", len(parts)))
    for a, c, blend, bits, share, num, names in parts: out.append(struct.pack("<4I80f", a, c, blend, bits, share, *num) + b"".join(name(x) for x in names))
    out.append(struct.pack("<I", len(m.bones)))
    for i, (par, loc, rot, scl) in enumerate(m.bones):
        out.append(struct.pack("<i", par) + struct.pack("<10f", *loc[1], *rot[1], *scl[1]) + m.rest[i][:, :3].astype("<f4").tobytes())
    seqs = []
    for tag, pat, most in WANT:
        l = sorted((n for n in m.seq if re.match(pat, n, re.I)), key=lambda n: (len(n), n))[:most]
        seqs += [(tag, s) for s in l]
    if not seqs and m.seq: seqs = [("stand", min(m.seq, key=len))]
    out.append(struct.pack("<I", len(seqs)))
    for tag, s in seqs:
        length, keys = m.seq[s]
        tracks = []
        for b, bone in enumerate(m.bones):
            for ch in range(3):
                e = keys.get(bone[1 + ch][0])
                if not e: continue
                kind, at = e
                if kind not in (2, 3): continue
                (fc, fs), (kc, ks) = m.ref(at), m.ref(at + 20)
                c, w = min(fc, kc), 3 if kind == 2 else 4
                if not c or (ch == 1) != (kind == 3): continue
                f = np.frombuffer(m.d, "<i4", c, m.sec[fs][1])
                k = np.frombuffer(m.d, "<f4", c * w, m.sec[ks][1])
                tracks.append(struct.pack("<2HI", b, ch, c) + f.astype("<f4").tobytes() + k.tobytes())
        out.append(tag.encode().ljust(8, b"\0") + struct.pack("<2I", max(1, length), len(tracks)) + b"".join(tracks))
    places = m3_fx.attachments(m)
    if m3_fx.beam_end(m) >= 0: places.append(("beam end", m3_fx.beam_end(m)))
    out.append(struct.pack("<I", len(places)) + b"".join(a.lower().encode("utf-8", "replace")[:27].ljust(28, b"\0") + struct.pack("<I", b) for a, b in places))
    table = lambda k: struct.pack("<I", 0) if not k else struct.pack("<I", len(k[0])) + k[0].tobytes() + k[1].tobytes()
    out.append(struct.pack("<I", len(clouds)))
    rims = lambda lay: struct.pack("<16f", *lay[16:32]) + name(lay[32]) if len(lay) > 16 else b""
    for p in clouds:
        blend, bits, bright, gain, lay, *pics = p["look"]
        out.append(struct.pack("<6I2H4I18f", p["bone"], p["flags"], p["type"], p["area"], p["emit"], p["most"], p["cols"], p["rows"], p["frames"], p["rand"], blend, bits, bright, gain, *lay[:16]) + struct.pack("<6I45f", *p["colour"], *p["num"]) + b"".join(map(name, pics)) + rims(lay))
        for tag, s in seqs: out.append(table(m3_fx.keys(m, m.seq[s][1].get(p["rate"]))) + table(m3_fx.keys(m, m.seq[s][1].get(p["burst"]))))
    rows = []
    for part, which, key, gain in slides:                     # surfaces that light up, fade or slide
        for k, (tag, s) in enumerate(seqs):
            e = m.seq[s][1].get(key)
            pair = 8 <= which < 16 or which >= 40; turn = 32 <= which < 40
            if not e or e[0] != (1 if pair else 2 if turn else 5): continue
            (fc, fs), (kc, ks) = m.ref(e[1]), m.ref(e[1] + 20)
            c, w = min(fc, kc), 2 if pair else 3 if turn else 1
            if c: rows.append(struct.pack("<2HI", part, which, k) + struct.pack("<I", c) + np.frombuffer(m.d, "<i4", c, m.sec[fs][1]).astype("<f4").tobytes() + (np.frombuffer(m.d, "<f4", c * w, m.sec[ks][1])[2 if turn else 0::3 if turn else 1] * gain).astype("<f4").tobytes())
    out.append(struct.pack("<I", len(rows)) + b"".join(rows))
    out.append(struct.pack("<I", len(stains)))
    for *box, (blend, bits, bright, gain, lay, *pics) in stains: out.append(struct.pack("<4f2I18f", *box, blend, bits, bright, gain, *lay[:16]) + b"".join(map(name, pics)) + rims(lay))
    out.append(struct.pack("<I", len(trails)))
    for p in trails:
        blend, bits, bright, gain, lay, *pics, tile = p["look"]
        out.append(struct.pack("<5I2I18f3I15f", p["bone"], p["type"], p["cull"], p["flags"], p["on"], blend, bits, bright, gain, *lay[:16], *p["colour"], *p["num"]) + b"".join(map(name, pics)) + rims(lay))
        for tag, s in seqs: out += [table(m3_fx.track(m, m.seq[s][1].get(k), wide)) for k, wide in zip(p["keys"], (1, 1, 1, 3, 4, 4, 4))]
    return b"".join(out), [s[0] for s in seqs]


def props(D, files, used):
    """The decorations placed on the map: trees, rocks, lamps, walls."""
    out, have, lost = [], {}, collections.Counter()
    for o in ET.parse(os.path.join(HERE, "work", "map", "Objects")).getroot():
        if o.tag != "ObjectDoodad": continue
        k = o.get("Type")
        mod = (D.val("actor", k, "Model") or k).replace("##id##", k)
        path, n = model_path(D, mod), int(D.val("model", mod, "VariationCount") or 0)
        if not path.endswith(".m3"): lost[k + " (no model entry)"] += 1; continue
        base, var = path.rsplit("/", 1)[-1][:-3], int(o.get("Variation", "0"))
        f = next((x + ".m3" for x in ("%s_%02d" % (base, var), base, base + "_00") if x + ".m3" in tail), None)
        if f and f not in have:
            try:
                files["m/" + f] = model(fetch(f), used)[0]
                have[f] = True
            except Exception as e:
                have[f] = False
                lost["%s (%s)" % (k, str(e)[:40])] += 1
        if not f or not have[f]: lost[k] += 1; continue
        x, y, z = map(float, o.get("Position").split(","))
        flag = {q.get("Index"): q.get("Value") for q in o.findall("Flag")}
        s = [float(a) * float(b) for a, b in zip(o.get("Scale", "1,1,1").split(","), (D.val("model", mod, "ScaleMin") or "1,1,1").split(","))]
        out.append("m/%s\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%d" % (f, x, y, z, np.degrees(float(o.get("Rotation", "0"))), s[0], flag.get("HeightAbsolute") == "1"))
    return "\n".join(out).encode(), "decorations placed: %d of %d kinds %d | not shown: %s" % (len(out), len(out) + sum(v for k, v in lost.items() if "(" not in k), len(have), dict(lost))


def lights(D, src):
    """The light settings the script can choose between, with defaults filled in."""
    three = lambda t: [float(x) for x in t.split(",")]
    base = ET.parse(os.path.join(HERE, "work", "sc2", "mods", "core.sc2mod", "base.sc2data", "gamedata", "lightdata.xml")).getroot().find("SLightInfo")
    want = sorted(i for i in D.e["light"] if "\"%s\"" % i in src)
    out = []
    for i in want:
        tod = [t for x in D.chain("light", i) for t in x.findall("ToDInfoArray")] + [base]
        def num(name, d):
            for t in tod:
                for p in t.findall("Param"):
                    if p.get("index") == name: return float(p.get("value"))
            return d
        def pick(t, name): return t.get(name) or (t.find(name).get("value") if t.find(name) is not None else None)
        def lamp(which, name, d):
            for t in tod:
                for l in t.findall("DirectionalLight"):
                    if l.get("index") == which and pick(l, name): return pick(l, name)
            return d
        row = three(next(v for v in (pick(t, "AmbientColor") for t in tod) if v))
        for which in ("Key", "Fill", "Back"):
            k = float(lamp(which, "ColorMultiplier", "1"))
            row += three(lamp(which, "Direction", "0,0,-1")) + [c * k for c in three(lamp(which, "Color", "1,1,1"))]
        k = float(lamp("Key", "SpecColorMultiplier", "1"))
        row += [c * k for c in three(lamp("Key", "SpecularColor", "1,1,1"))]
        row += [num("HDRExposure", 1), num("HDRWhitePoint", 2), num("HDRSpecMultiplier", 1), num("HDREmisMultiplier", 1), num("TerrainHDRDiffuse", 1), num("TerrainHDRSpecular", 1), num("TerrainSpecularExp", 20)]
        out.append(i + "\t" + "\t".join("%.5f" % x for x in row))
    return "\n".join(out).encode(), "lights: " + " ".join(want)


def main():
    D = Data()
    src = pack_ui.script()
    units = {u for u in re.findall(r'"([A-Za-z][A-Za-z0-9_]+)"', src) if u in D.e["unit"]}
    for k in D.e["effect"]:                                  # units that effects of the map's own data bring in
        c = D.get("effect", k, "SpawnUnit")
        if c is not None and any("map" in (x.get("_", "")) for x in ()): units.add(c.get("value"))
    named = set(units)                                       # units the script speaks of; the rest come in through effects
    net = pack_fx.reach(D, src, units)
    units |= net["unit"]
    print("in play: " + ", ".join("%s %d" % (k, len(v)) for k, v in net.items()))
    actor = {}
    for i, l in D.e["actor"].items():
        if not l[0].tag.startswith("CActorUnit"): continue
        u = next((x.get("unitName") for x in reversed(l) if x.get("unitName")), None) or D.val("actor", i, "UnitName") or i
        u = u.replace("##id##", i)
        if u in D.e["unit"] and (u not in actor or i == u): actor[u] = i
    born = {}                                                # appearance tied to a unit by "when it is born"
    for i, l in D.e["actor"].items():
        for x in l:
            for on in x.findall("On"):
                for u in re.findall(r"Unit(?:Birth|Construction)\.(\w+)", on.get("Terms", "")):
                    if u in D.e["unit"] and l[0].tag.startswith("CActorUnit"): born.setdefault(u, i)
    for u in units:
        if u in actor: continue
        base = re.sub(r"(Burrowed|Flying|Uprooted|MirrorImage|Up)?(MP)?\d*$", "", u)
        for c in (u, base, base + "MP"):
            if c in born or c in actor: actor[u] = born.get(c) or actor[c]; break
    # what the ground looks like where models cut a hole into it
    T = tv.terrain()
    L = tv.layers(T["mask"], T["mw"], T["mh"], report=False)
    paths = tv.texture_paths([n for n in T["tex"] if n])
    cell = np.frombuffer(tv.rd("t3CellFlags"), "u1", (T["w"] - 1) * (T["h"] - 1), 32).reshape(T["h"] - 1, T["w"] - 1)
    k, most = T["mw"] // (T["w"] - 1), collections.Counter()
    for y, x in zip(*np.nonzero(cell & 4)):
        l = L[:, min(T["mh"] - 1, y * k), min(T["mw"] - 1, x * k)]
        n = T["tex"][T["blocks"][(y // 8) * (T["mw"] // 64) + x // 8] * 8 + int(l.argmax())]
        if n: most[n] += 1
    if most: mv.GROUND = paths[most.most_common(1)[0][0]].replace("\\", "/").lower()
    print("holes in the ground: %d cells, their floor: %s" % (int((cell & 4 > 0).sum()), mv.GROUND))
    files, used, table, bad = {}, {}, [], collections.Counter()
    have, nobody, want, dead = {}, [], collections.Counter(), []
    missile, token = {}, {}                                  # missiles have their own kind of actor; token: the unit it is written for
    for i, l in D.e["actor"].items():
        if not l[0].tag.startswith("CActorMissile"): continue
        u = next((x.get("unitName") for x in reversed(l) if x.get("unitName")), None) or D.val("actor", i, "UnitName") or i
        missile.setdefault(u.replace("##id##", i), i)
        token[i] = u.replace("##id##", i)
    for i, l in D.e["actor"].items():                        # or come with the birth of a missile they do not name
        if not l[0].tag.startswith("CActorMissile"): continue
        for x in l:
            for on in x.findall("On"):
                b = re.match(r"UnitBirth\.(\w+)$", on.get("Terms", "").strip()) if on.get("Send") == "Create" else None
                if b: missile.setdefault(b.group(1), i)
    ammo = {pack_fx.fill(D.val("effect", e, "AmmoUnit"), id=e) for e in net["effect"] if D.e["effect"][e][0].tag == "CEffectLaunchMissile"}
    def load(mod, u, quiet=False):
        path = model_path(D, mod, u)
        if not path.endswith(".m3"):
            if not quiet: bad["no model entry"] += 1
            return None
        if path not in have:
            data = fetch(path)
            try:
                if not data: raise ValueError("file not readable")
                blob, seqs = model(data, used)
                have[path] = "m/" + path.rsplit("/", 1)[-1]
                files[have[path]] = blob
            except Exception as e:
                have[path] = None
                if not quiet: bad["model: " + re.sub(r"\d+", "#", str(e))[:48]] += 1
        if not have[path]: return None
        s = D.get("model", mod, "ScaleMin")
        return have[path], float((s.get("value") or "1").split(",")[0]) if s is not None else 1.0
    for u in sorted(units):
        a = actor.get(u) or missile.get(u)
        if not a:
            bad["no actor"] += 1; nobody.append(u)
            if u in ammo: table.append(u + "\t-")             # a missile the game shows nothing of
            continue
        mod = D.val("actor", a, "Model", "##unitName##").replace("##unitName##", token.get(a, u)).replace("##id##", a)
        m = load(mod, u)
        if m: table.append("%s\t%s\t%.4f\t%s\t%s" % (u, m[0], m[1], D.val("unit", u, "Height", "0"), D.val("model", mod, "RadiusLoose") or D.val("model", mod, "SelectionRadius") or ".5"))
        elif u in ammo and "invisible" in model_path(D, mod, u): table.append(u + "\t-")
        if a in missile.values(): continue
        snd, voice, body = pack_fx.deaths(D, u, a)
        b = load(body, u, True) if body and body != mod else None
        snd, voice = (s if s in D.e["sound"] else "" for s in (snd, voice))
        for s in (snd, voice): want[s] = max(want[s], 4)
        say = next((c.get("value").replace("##unitName##", u) for x in D.chain("actor", a) for c in x.findall("SoundArray") if c.get("index") == "What" and c.get("value")), "")
        if u in named: want[say] = max(want[say], 4)
        dead.append("%s\t%s\t%s\t%s\t%.4f\t%s" % (u, snd or "-", voice or "-", b[0] if b else "-", b[1] if b else 1, say if say in D.e["sound"] else "-"))
    files["deaths.tsv"] = "\n".join(dead).encode()
    fx = []
    for e, (ls, lm, is_, im) in sorted(pack_fx.actions(D, net["effect"]).items()):
        a, b = load(lm, "", True) if lm else None, load(im, "", True) if im else None
        ls, is_ = (s if s in D.e["sound"] else "" for s in (ls, is_))
        for s in (ls, is_): want[s] = max(want[s], 8)
        fx.append("\t".join([e, ls or "-", a[0] if a else "-", is_ or "-", b[0] if b else "-", "%.4f" % (a[1] if a else 1), "%.4f" % (b[1] if b else 1)]))
    files["fx.tsv"] = "\n".join(fx).encode()
    rows = []
    for kind, what, event, where, who, snd, mod, sized in pack_fx.links(D, net, {v: k for k, v in actor.items()}):
        if snd: want[snd] = max(want[snd], 8)
        m = load(mod, who, True) if mod else None
        if snd or m: rows.append("\t".join([kind, what, event, where, who or "-", snd or "-", m[0] if m else "-", "%.4f" % (m[1] if m else 1), *map(str, sized)]))
    files["links.tsv"] = "\n".join(rows).encode()
    files["casts.tsv"] = "\n".join("\t".join(r) for r in pack_fx.casts(D, net, {u: a for u, a in actor.items() if u in units})).encode()
    rows = []
    for e, style, mod in pack_fx.beams(D, net["effect"]):
        m = load(mod, "", True)
        if m: rows.append("%s\t%s\t%s\t%.4f" % (e, style, m[0], m[1]))
        else: bad["beam without a model"] += 1
    for u, b in pack_fx.trails(D, missile, units):            # from a missile to its target while it flies: "@" and the missile
        m = load(D.val("actor", b, "Model", "##id##").replace("##id##", b), "", True)
        if m: rows.append("@%s\tm\t%s\t%.4f" % (u, m[0], m[1]))
    files["beams.tsv"] = "\n".join(rows).encode()
    print("beams: %d" % len(rows))
    files["tints.tsv"] = "\n".join("%s\t%s\t%.4f\t%.4f\t%.4f\t%.3f" % (b, who or "-", *c) for b, who, *c in pack_fx.tints(D, net, {v: k for k, v in actor.items()})).encode()
    looks, hit = pack_fx.shields(D, net["effect"])
    shown = {}                                                # how shields light up when they are hit; their models go with the named ones
    for k, v, ripple, *size in looks:
        for a in (v, ripple):
            m = load(D.val("actor", a, "Model", "##id##").replace("##id##", a), "", True) if a in D.e["actor"] else None
            if m: shown["a:" + a] = "a:%s\t%s\t%.4f\t0" % (a, m[0], m[1])
    files["shields.tsv"] = "\n".join(["V\t%s\t%s\t%s\t%.3f\t%.3f\t%.3f\t%.3f" % l for l in looks] + ["E\t%s\t%s" % x for x in sorted(hit.items())]).encode()
    print("tints %d, shield looks %d for %d effects" % (files["tints.tsv"].count(b"\n") + 1, len(looks), len(hit)))
    say, mute = [], []                                        # appearances the script asks for by name
    def several(mod):                                         # a model that comes in variations: 0, 1, 2 ...
        path, n, o = model_path(D, mod), int(D.val("model", mod, "VariationCount") or 0), []
        base = path.rsplit("/", 1)[-1][:-3]
        for i in range(n):
            f = "%s_%02d.m3" % (base, i)
            if f not in tail: continue
            if f not in have:
                try: files["m/" + f] = model(fetch(f), used)[0]; have[f] = "m/" + f
                except Exception as e: have[f] = None; bad["model: " + re.sub(r"\d+", "#", str(e))[:48]] += 1
            if have[f]: o.append((i, have[f]))
        s = D.get("model", mod, "ScaleMin")
        return o, float((s.get("value") or "1").split(",")[0]) if s is not None else 1.0
    joined = {h for h in re.findall(r'"([A-Za-z]\w*)"\n?\s*\+\s*\(*IntToString', src)}      # names put together from a word and a number
    joined = {i for k in ("actor", "model") for i in D.e[k] for h in joined if i.startswith(h) and i[len(h):].isdigit()}
    for s in sorted(set(re.findall(r'"([^"\\\n]+)"', src)) | joined):
        if s in D.e["actor"] and s not in D.e["unit"] and not D.e["actor"][s][0].tag.startswith("CActorSound"):
            m = load(D.val("actor", s, "Model", s).replace("##id##", s), "", True)
            on = [o.get("Terms", "") for x in D.chain("actor", s) for o in x.findall("On") if o.get("Send", "").startswith(("Destroy", "AnimBracketStop"))]
            if m: say.append("a:%s\t%s\t%.4f\t%d" % (s, m[0], m[1], any("AnimDone" in t or "TimerExpired" in t for t in on)))
        if s in D.e["model"]:
            m = load(s, "", True)
            if m: say.append("m:%s\t%s\t%.4f\t0" % (s, m[0], m[1]))
            kinds, size = several(s)
            if kinds and not m: say.append("m:%s\t%s\t%.4f\t0" % (s, kinds[0][1], size))
            say += ["m:%s#%d\t%s\t%.4f\t0" % (s, i, f, size) for i, f in kinds]
            if not m and not kinds: mute.append(s)
    say += [r for k, r in shown.items() if not any(s.startswith(k + "\t") for s in say)]
    files["named.tsv"] = "\n".join(say).encode()
    print("appearances tied to behaviours and effects: %d, named by the script: %d" % (len(rows), len(say)))
    print("named by the script but not shown: %s" % " ".join(mute))
    for s in set(re.findall(r'SoundLink\("([^"]+)"', src)) | {s for s in set(re.findall(r'"(\w+)"', src)) if s in D.e["sound"]}: want[s] = 99
    for s in ("UI_ActionButtonSelect", "UI_HoverTick", "UI_GenericButton"): want[s] = 8
    print(pack_fx.sounds(D, want, sorted(s for s in set(re.findall(r'"(\w+)"', src)) if s in D.e["soundtrack"]), files, store, os.path.join(HERE, "work")))
    print("effects with a look or sound: %d" % len(fx))
    files["units.tsv"] = "\n".join(table).encode()
    used[mv.GROUND] = SIZE
    print(land.pack(D, T, files, used, fetch, texture, short))
    files["props.tsv"], report = props(D, files, used)
    print(report)
    files["lights.tsv"], report = lights(D, src)
    print(report)
    lost = []
    for p in sorted(used):
        t = texture(fetch(p), used[p])
        if t: files["t/" + short(p)] = t
        else: lost.append(p)
    # terrain: heights, blend layers, cells left open; then the ground without its cliff steps, for its normals. The floors are in land.py
    files["terrain"] = struct.pack("<4s4I", b"TER1", T["w"], T["h"], T["mw"], T["mh"]) + np.clip(np.round(((T["raw"][:, :, 0].astype(float) + T["raw"][:, :, 1]) * 1.544724e-04 - 2.010113) * 2000), 0, 65535).astype("<u2").tobytes() + bytes(T["blocks"]) + (L[0::2] << 4 | L[1::2]).astype(np.uint8).tobytes() + (cell & 4).astype("u1").tobytes() + T["raw"][:, :, 0].astype("<u2").tobytes()
    n, gone, nofont = pack_ui.interface(files)
    print("interface images %d, not found %d: %s | fonts not found: %s" % (n - len(gone), len(gone), " ".join(gone[:40]), nofont))
    thin.levels(files)
    thin.write(sys.argv[1], files)
    print("units %d, with a model %d | models %d, textures %d, not readable %d" % (len(units), len(table), sum(k[:2] == "m/" for k in files), sum(k[:2] == "t/" for k in files), len(lost)))
    print("left out:", dict(bad.most_common()))
    print("no appearance defined:", " ".join(nobody))
    print("pack: %.1f MB (models %.1f, textures %.1f, ground %.1f, interface %.1f, fonts %.1f)" % (os.path.getsize(sys.argv[1]) / 1e6, *(sum(len(v) for k, v in files.items() if k[:2] == p or p == "g/" and (k[:7] == "ground/" or k in ("cliffs", "terrain", "water", "land.tsv"))) / 1e6 for p in ("m/", "t/", "g/", "i/", "f/"))))


if __name__ == "__main__":
    main()
