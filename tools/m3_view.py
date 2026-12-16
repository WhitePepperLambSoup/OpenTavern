"""Show unit models read straight from the user's own StarCraft II install.

usage: python m3_view.py <out.png> <unit> [unit ...]
Reads MD34 models (.m3) and their DDS textures. Bind pose, one light, team colour from the texture's alpha.
"""
import io
import os
import re
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.stdout.reconfigure(encoding="utf-8")
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
import casc

GAME = os.environ.get("SC2_DIR") or os.path.join(os.environ.get("ProgramFiles(x86)", ""), "StarCraft II")
store = casc.Casc(GAME, os.path.join(HERE, "work"))
CELL, TEAM = 320, np.array([40, 90, 230], float)


GROUND = ""                                                                  # picture for surfaces made of "the ground here"


class Model:
    def __init__(self, data):
        self.d = data
        tag, off, n = struct.unpack_from("<4sII", data, 0)
        if tag[::-1] != b"MD34":
            raise ValueError("not an MD34 model: %r" % tag)
        self.sec = [struct.unpack_from("<4sIII", data, off + 16 * i) for i in range(n)]
        self.sec = [(t[::-1].decode("latin1").strip("\0"), o, c, v) for t, o, c, v in self.sec]
        self.vertices()
        self.parts()

    def first(self, tag):
        return next(((i,) + s for i, s in enumerate(self.sec) if s[0] == tag), None)

    FIXED = {("STG_", 0): 24, ("SEQS", 1): 96, ("SEQS", 2): 92, ("STC_", 4): 204, ("BONE", 1): 160, ("IREF", 0): 64,
             ("MAT_", 15): 268, ("MAT_", 16): 280, ("MAT_", 17): 280, ("MAT_", 18): 280, ("MAT_", 19): 340, ("MAT_", 20): 352}

    def size(self, i):
        """Bytes one entry of section i takes. Tables are padded to 16 bytes, so short ones cannot be measured."""
        k = self.sec[i][0], self.sec[i][3]
        if k in self.FIXED: return self.FIXED[k]
        nxt = min([s[1] for s in self.sec if s[1] > self.sec[i][1]] + [len(self.d)])
        return (nxt - self.sec[i][1]) // max(1, self.sec[i][2])

    def ref(self, at):
        return struct.unpack_from("<II", self.d, at)                          # (count, section)

    def vertices(self):
        o = self.first("MODL")[2]
        # name, flags, SEQS, STC_, STG_, 16 bytes, STS_, BONE, bone count -> vertex flags, vertex bytes
        at = next((a for a in [100] + list(range(60, 160, 4)) if self.ref(o + a)[0] and 0 < self.ref(o + a)[1] < len(self.sec)
                   and self.sec[self.ref(o + a)[1]][0] == "U8__" and self.sec[self.ref(o + a)[1]][2] == self.ref(o + a)[0]), 100)
        if self.sec[self.ref(o + at)[1] if self.ref(o + at)[1] < len(self.sec) else 0][0] != "U8__":    # an effect without a mesh: the bones stand right in front
            b = next((a for a in range(40, 160, 4) if 0 < self.ref(o + a)[1] < len(self.sec) and self.sec[self.ref(o + a)[1]][0] == "BONE"), None)
            if b is None: raise ValueError("no bones")
            self.vat, self.vflags, self.stride = b + 20, 0, 32
            self.pos = self.nrm = self.tan = np.zeros((0, 3)); self.side = np.zeros(0); self.uv = self.uv2 = np.zeros((0, 2))
            return
        self.vat = at                                                          # older and newer files put it a little elsewhere
        self.vflags, = struct.unpack_from("<I", self.d, o + at - 4)
        count, sec = self.ref(o + at)
        if self.sec[sec][0] != "U8__":
            raise ValueError("vertex data not where expected (found %s)" % self.sec[sec][0])
        uvs = sum(bool(self.vflags & f) for f in (0x20000, 0x40000, 0x80000, 0x100000, 0x40000000))
        colour = 4 if self.vflags & 0x200 else 0
        self.stride = 12 + 4 + 4 + 4 + colour + 4 * uvs + 4
        raw = np.frombuffer(self.d, np.uint8, count, self.sec[sec][1])
        if count % self.stride and count % (self.stride + 4) == 0: self.stride, colour = self.stride + 4, colour + 4
        if count % self.stride:
            raise ValueError("vertex size %d does not divide %d" % (self.stride, count))
        v = raw.reshape(-1, self.stride)
        self.pos = v[:, :12].copy().view("<f4").astype(float)
        self.nrm = v[:, 20:23] / 127.5 - 1.0
        self.side, self.tan = np.where(v[:, 23] > 127, 1.0, -1.0), v[:, -4:-1] / 127.5 - 1.0
        u = 24 + colour
        self.uv = v[:, u:u + 4].copy().view("<i2") / 2048.0
        self.uv2 = v[:, u + 4:u + 8].copy().view("<i2") / 2048.0 if uvs > 1 else self.uv

    def parts(self):
        self.draw, self.surface = [], []
        if not len(self.pos) or not self.first("DIV_"): return
        o = self.first("DIV_")[2]
        (fc, fs), (rc, rs), (bc, bs) = self.ref(o), self.ref(o + 12), self.ref(o + 24)
        faces = np.frombuffer(self.d, "<u2", fc, self.sec[fs][1]).astype(int)
        rsz, bsz = self.size(rs), 14
        regs = []
        for i in range(rc):
            b = self.sec[rs][1] + i * {3: 36, 4: 40, 5: 48}.get(self.sec[rs][3], rsz)
            v0, vn, f0, fn = struct.unpack_from("<4I", self.d, b + 8)
            regs.append((v0, vn, f0, fn))
            if self.sec[rs][3] >= 5:                                           # newer files say for each region how far its picture coordinates reach
                wide, off = struct.unpack_from("<2f", self.d, b + 40)
                if (wide, off) != (16.0, 0.0) and vn:
                    if not self.uv.flags.writeable or self.uv is self.uv2: self.uv, self.uv2 = self.uv.copy(), self.uv2.copy()
                    self.uv[v0:v0 + vn] = self.uv[v0:v0 + vn] / 16 * wide + off
                    self.uv2[v0:v0 + vn] = self.uv2[v0:v0 + vn] / 16 * wide + off
        self.draw, self.surface = [], []
        matm = self.first("MATM")
        for i in range(bc):
            b = self.sec[bs][1] + i * bsz
            reg, = struct.unpack_from("<H", self.d, b + 4)
            mat, = struct.unpack_from("<H", self.d, b + 10)
            kind, idx = struct.unpack_from("<II", self.d, matm[2] + 8 * mat)
            v0, vn, f0, fn = regs[reg]
            tri = faces[f0:f0 + fn].reshape(-1, 3) + v0
            if kind == 3:                                                      # several materials on top of each other
                for s, alpha, key in self.stack(idx):
                    if alpha <= 0 or (self.draw and not s): continue           # shields that only show in states of their own
                    self.draw.append((tri, 1, ("", s["blend"]))); self.surface.append(dict(s, alpha=alpha, fades=key))
                continue
            if kind == 4 and GROUND:                                           # wears the ground it stands on
                self.uv = self.uv.copy(); self.uv[v0:v0 + vn] = self.pos[v0:v0 + vn, :2] * (0.09375, -0.09375)
                self.draw.append((tri, 1, (GROUND, 0)))
                self.surface.append({"cut": 0, "flags": 0, "blend": 0, "shine": 20.0, "spec": 0.0, "emis": 1.0, "mix": 2, "diffuse": (GROUND, 0, 1.0, (1.0, 1.0), 0), "moves": {"diffuse": (0, 0, 0, 0, 0)}})
                continue
            self.draw.append((tri, kind, self.texture(idx) if kind == 1 else None))
            self.surface.append(self.material(idx) if kind == 1 else None)

    def stack(self, idx):
        """The layers of a composite material: (material, share, key of the share)."""
        i, _, o, _, _ = self.first("CMP_")
        mt, b, out = self.first("MATM")[2], o + idx * self.size(i), []
        for at in range(b + 12, b + self.size(i) - 4, 4):
            n, sec = self.ref(at)
            if not (0 < sec < len(self.sec) and self.sec[sec][0] == "CMS_" and 0 < n < 12): continue
            for z in range(n):
                m, _, _, key, alpha = struct.unpack_from("<IHHIf", self.d, self.sec[sec][1] + z * 24)
                kind, at2 = struct.unpack_from("<II", self.d, mt + 8 * m)
                if kind == 1: out.append((self.material(at2), alpha, key))
            break
        return out

    def material(self, idx):
        """Everything a standard material says: layers as name -> (path, channel, brightness, tiling), and its numbers."""
        i, _, o, n, v = self.first("MAT_")
        b = o + idx * self.size(i)
        flags, blend = struct.unpack_from("<2I", self.d, b + 16)
        shine, = struct.unpack_from("<f", self.d, b + 32)
        spec, emis = struct.unpack_from("<2f", self.d, b + 44)
        out = {"cut": self.d[b + 40], "flags": flags, "blend": blend, "shine": shine, "spec": spec, "emis": emis, "soft": 0 if flags & 0x40000 else struct.unpack_from("<f", self.d, b + 36)[0]}      # soft: over what depth it fades where it meets something
        out["mix"], out["mix2"] = struct.unpack_from("<2I", self.d, b + 216 + (12 if v >= 16 else 0) + (48 if v >= 19 else 0) + (12 if v >= 20 else 0))    # how each glow goes on: 0 times, 1 twice times, 2 add, 3 blend, 4 add as team colour
        s = 1 if v >= 16 else 0                                                # newer files have a gloss layer in between
        for name, j in (("diffuse", 0), ("decal", 1), ("specular", 2), ("glow", 3 + s), ("glow2", 4 + s), ("mask", 7 + s), ("mask2", 8 + s), ("normal", 9 + s)):
            c, sec = self.ref(b + (64 if v >= 20 else 52) + 12 * j)
            if c != 1 or not 0 < sec < len(self.sec) or self.sec[sec][0] != "LAYR": continue
            l, ver = self.sec[sec][1], self.sec[sec][3]
            pc, ps = self.ref(l + 4)
            path = self.d[self.sec[ps][1]:self.sec[ps][1] + pc].split(b"\0")[0].decode("utf-8", "replace").replace("\\", "/").lower() if pc and self.sec[ps][0] == "CHAR" else ""
            if struct.unpack_from("<I", self.d, l + 36)[0] & 0x400:            # a plain colour in place of a picture
                blue, green, red, alpha = self.d[l + 24:l + 28]
                path = "#%02x%02x%02x%02x" % (red, green, blue, alpha)
            uv, channel = struct.unpack_from("<I", self.d, l + 40)[0], self.d[l + 44]
            bright, = struct.unpack_from("<f", self.d, l + 56)
            tile = struct.unpack_from("<2f", self.d, l + (260 if ver >= 24 else 252))
            if path:
                out[name] = (path, channel, bright, tile, uv)
                k = 8 if ver >= 24 else 0                                      # how the picture lies on the surface, and a glow towards the rim
                rim, power = struct.unpack_from("<If", self.d, l + (416 if ver >= 24 else 336))
                low, high = struct.unpack_from("<2f", self.d, l + (424 if ver >= 24 else 344))
                out.setdefault("lie", {})[name] = (*struct.unpack_from("<2f", self.d, l + 188 + k), struct.unpack_from("<f", self.d, l + 224 + k)[0], struct.unpack_from("<f", self.d, l + 76)[0], rim if rim in (1, 2) else 0, power, low, high, struct.unpack_from("<f", self.d, l + 320 + k)[0], struct.unpack_from("<I", self.d, l + 36)[0])
                out.setdefault("moves", {})[name] = (struct.unpack_from("<I", self.d, l + 52)[0], struct.unpack_from("<I", self.d, l + 184 + k)[0], struct.unpack_from("<I", self.d, l + 72)[0], struct.unpack_from("<I", self.d, l + 212 + k)[0], struct.unpack_from("<I", self.d, l + 248 + k)[0])     # ids of the keys for brightness, sliding, added colour, turning, tiles
        return out

    def texture(self, idx):
        """Diffuse image path and blend mode of standard material idx."""
        i, _, o, n, v = self.first("MAT_")
        size = self.size(i)
        b = o + idx * size
        blend, = struct.unpack_from("<I", self.d, b + 20)
        for at in range(b + 40, b + size - 8, 4):                             # the first layer reference is the diffuse one
            c, s = self.ref(at)
            if c == 1 and 0 < s < len(self.sec) and self.sec[s][0] == "LAYR":
                pc, ps = self.ref(self.sec[s][1] + 4)
                if pc and self.sec[ps][0] == "CHAR":
                    p = self.d[self.sec[ps][1]:self.sec[ps][1] + pc].split(b"\0")[0].decode("utf-8", "replace")
                    return p.replace("\\", "/").lower(), blend
                return "", blend
        return "", blend


tail = {}
for nme in store.names:
    if nme.endswith(".dds"):
        tail.setdefault(nme.rsplit("/", 1)[-1], nme)
images = {}


def image(path):
    if path not in images:
        hit = tail.get(path.rsplit("/", 1)[-1])
        images[path] = np.asarray(Image.open(io.BytesIO(store.read(hit))).convert("RGBA"), float) if hit and store.has(hit) else None
    return images[path]


def render(m, yaw=-35.0, pitch=32.0):
    a, e = np.radians(yaw), np.radians(pitch)
    rz = np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
    rx = np.array([[1, 0, 0], [0, np.sin(e), np.cos(e)], [0, np.cos(e), -np.sin(e)]])      # x right, y up, z towards the viewer reversed
    R = rx @ rz
    solid = [d for d in m.draw if d[1] == 1 and d[2][1] in (0, 1) and d[2][0]] or [d for d in m.draw if d[2] and d[2][0]]
    used = np.unique(np.concatenate([d[0].ravel() for d in solid]))
    p = m.pos @ R.T
    n = m.nrm @ R.T
    lo, hi = p[used, :2].min(0), p[used, :2].max(0)
    S = CELL * 2
    k = S * .88 / max(hi - lo)
    q = (p[:, :2] - (lo + hi) / 2) * k
    q = np.stack([S / 2 + q[:, 0], S / 2 - q[:, 1]], 1)
    img, zb = np.zeros((S, S, 4)), np.full((S, S), 1e9)
    light = np.array([-.45, .75, -.5])
    light /= np.linalg.norm(light)
    missing = set()
    for tri, kind, (path, blend) in solid:
        tex = image(path)
        if tex is None:
            missing.add(path)
            continue
        th, tw = tex.shape[:2]
        for t in tri:
            P = q[t]
            x0, y0 = np.maximum(np.floor(P.min(0)).astype(int), 0)
            x1, y1 = np.minimum(np.ceil(P.max(0)).astype(int) + 1, S)
            if x1 <= x0 or y1 <= y0:
                continue
            (ax, ay), (bx, by), (cx, cy) = P
            det = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
            if abs(det) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
            w0 = ((by - cy) * (gx - cx) + (cx - bx) * (gy - cy)) / det
            w1 = ((cy - ay) * (gx - cx) + (ax - cx) * (gy - cy)) / det
            w2 = 1 - w0 - w1
            z = w0 * p[t[0], 2] + w1 * p[t[1], 2] + w2 * p[t[2], 2]
            inside = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6) & (z < zb[y0:y1, x0:x1])
            if not inside.any():
                continue
            W = np.stack([w0[inside], w1[inside], w2[inside]], 1)
            uv = W @ m.uv[t]
            c = tex[(uv[:, 1] * th).astype(int) % th, (uv[:, 0] * tw).astype(int) % tw]
            nn = W @ n[t]
            nn /= np.linalg.norm(nn, axis=1, keepdims=True) + 1e-9
            lit = .55 + .75 * np.clip(nn @ light, 0, 1)
            mask = c[:, 3:4] / 255.0
            if blend == 1:
                keep, rgb = c[:, 3] > 127, c[:, :3]
            else:
                keep, rgb = np.ones(len(c), bool), c[:, :3] * mask + TEAM * (1 - mask) * (.35 + c[:, :3].mean(1, keepdims=True) / 255)
            ys, xs = np.nonzero(inside)
            ys, xs = ys[keep] + y0, xs[keep] + x0
            img[ys, xs, :3] = np.clip(rgb[keep] * lit[keep, None], 0, 255)
            img[ys, xs, 3] = 255
            zb[ys, xs] = z[inside][keep]
    return Image.fromarray(img.astype(np.uint8), "RGBA").resize((CELL, CELL), Image.LANCZOS), missing


if __name__ == "__main__":
    units = sys.argv[2:]
    cols = min(4, len(units))
    sheet = Image.new("RGBA", (cols * CELL, (len(units) + cols - 1) // cols * CELL), (26, 30, 38, 255))
    for k, u in enumerate(units):
        hits = [n for n in store.find(r"/units/.*/%s\.m3$" % re.escape(u.lower())) if store.has(n)]
        if not hits:
            print("%-12s no model found" % u)
            continue
        try:
            m = Model(store.read(hits[0]))
            pic, missing = render(m)
            sheet.alpha_composite(pic, (k % cols * CELL, k // cols * CELL))
            print("%-12s %6d vertices %6d triangles, %d parts, vertex size %d%s" % (u, len(m.pos), sum(len(d[0]) for d in m.draw), len(m.draw), m.stride, ", textures not found: %s" % sorted(missing) if missing else ""))
        except Exception as e:
            print("%-12s FAILED: %s: %s" % (u, type(e).__name__, e))
        ImageDraw.Draw(sheet).text((k % cols * CELL + 8, k // cols * CELL + 6), u, fill=(220, 220, 220, 255))
    sheet.convert("RGB").save(sys.argv[1])
