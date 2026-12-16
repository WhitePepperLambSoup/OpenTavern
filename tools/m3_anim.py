"""Bones and animations of unit models, read from the user's own StarCraft II install.

usage: python m3_anim.py <out.png> <unit> [unit ...]     one row per unit: frames of its stand, walk, attack and death
"""
import re
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

import m3_view as mv

KINDS = 13                                               # key tables of an STC_ entry, in file order; 2 = vectors, 3 = rotations


def quat(q):
    x, y, z, w = q / (np.linalg.norm(q) + 1e-12)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)],
                     [2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)],
                     [2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)]])


class Animated(mv.Model):
    def __init__(self, data):
        super().__init__(data)
        d, o = self.d, self.first("MODL")[2]
        # bones: rest position, rotation and scale, each with the id its keys are filed under
        n, s = self.ref(o + self.vat - 20)
        base, size = self.sec[s][1], self.size(s)
        self.bones = []
        for i in range(n):
            b = base + i * size
            parent, = struct.unpack_from("<h", d, b + 20)
            at = b + 24
            loc = (struct.unpack_from("<I", d, at + 4)[0], np.array(struct.unpack_from("<3f", d, at + 8)))
            rot = (struct.unpack_from("<I", d, at + 40)[0], np.array(struct.unpack_from("<4f", d, at + 44)))
            scl = (struct.unpack_from("<I", d, at + 84)[0], np.array(struct.unpack_from("<3f", d, at + 88)))
            self.bones.append((parent, loc, rot, scl))
        c, s = self.ref(o + self.vat + 24)
        self.lookup = np.frombuffer(d, "<u2", c, self.sec[s][1]).astype(int)
        i = self.first("IREF")
        self.rest = np.frombuffer(d, "<f4", i[3] * 16, i[2]).reshape(-1, 4, 4).astype(float)
        # which bones each vertex follows
        if not len(self.pos):
            self.weight, self.follow = np.zeros((0, 4)), np.zeros((0, 4), int)
            self.sequences()
            return
        v = np.frombuffer(d, np.uint8, self.ref(o + self.vat)[0], self.sec[self.ref(o + self.vat)[1]][1]).reshape(-1, self.stride)
        self.weight, local = v[:, 12:16] / 255.0, v[:, 16:20].astype(int)
        self.follow = np.zeros_like(local)
        div = self.first("DIV_")[2]
        rc, rs = self.ref(div + 12)
        rsz = {3: 36, 4: 40, 5: 48}.get(self.sec[rs][3], self.size(rs))
        for k in range(rc):
            b = self.sec[rs][1] + k * rsz
            v0, vn = struct.unpack_from("<2I", d, b + 8)
            first, = struct.unpack_from("<H", d, b + 26)
            self.follow[v0:v0 + vn] = self.lookup[np.minimum(local[v0:v0 + vn] + first, len(self.lookup) - 1)]
        self.sequences()

    def text(self, at):
        c, s = self.ref(at)
        return self.d[self.sec[s][1]:self.sec[s][1] + c].split(b"\0")[0].decode("utf-8", "replace") if c else ""

    def sequences(self):
        """Name -> (length in ms, {key id: (kind, table)}). A sequence may be made of several layers."""
        d, o = self.d, self.first("MODL")[2]
        (qc, qs), (tc, ts), (gc, gs) = self.ref(o + 16), self.ref(o + 28), self.ref(o + 40)
        qz, tz, gz = self.size(qs), self.size(ts), self.size(gs)
        self.seq = {}
        for k in range(min(qc, gc)):
            q, g = self.sec[qs][1] + k * qz, self.sec[gs][1] + k * gz
            a, b = struct.unpack_from("<2I", d, q + 20)
            c, s = self.ref(g + 12)
            keys = {}
            for t in struct.unpack_from("<%dI" % c, d, self.sec[s][1]) if c else ():
                at = self.sec[ts][1] + t * tz
                (ic, is_), (rc, rs) = self.ref(at + 20), self.ref(at + 32)
                ids = struct.unpack_from("<%dI" % ic, d, self.sec[is_][1]) if ic else ()
                refs = struct.unpack_from("<%dI" % rc, d, self.sec[rs][1]) if rc else ()
                for i, r in zip(ids, refs):
                    kind, idx = r >> 16, r & 0xFFFF
                    if kind in (1, 2, 3, 4, 5, 7, 11) and i not in keys:
                        n, sec = self.ref(at + 48 + 12 * kind)
                        if idx < n: keys[i] = (kind, self.sec[sec][1] + 32 * idx)
            self.seq.setdefault(self.text(q + 8), (b - a, keys))

    def key(self, entry, ms, default):
        if entry is None: return default
        kind, at = entry
        (fc, fs), (kc, ks) = self.ref(at), self.ref(at + 20)
        if not fc or not kc: return default
        f = np.frombuffer(self.d, "<i4", fc, self.sec[fs][1])
        w = 3 if kind == 2 else 4
        k = np.frombuffer(self.d, "<f4", kc * w, self.sec[ks][1]).reshape(-1, w).astype(float)
        j = int(np.clip(np.searchsorted(f, ms, "right") - 1, 0, min(fc, kc) - 1))
        n = min(j + 1, min(fc, kc) - 1)
        u = 0 if n == j or f[n] == f[j] else np.clip((ms - f[j]) / (f[n] - f[j]), 0, 1)
        a, b = k[j], k[n]
        if kind == 3 and a @ b < 0: b = -b
        return a * (1 - u) + b * u

    def pose(self, name, ms):
        """Vertex positions and normals at a moment of an animation."""
        keys = self.seq[name][1]
        world = []
        for parent, loc, rot, scl in self.bones:
            p, q, s = self.key(keys.get(loc[0]), ms, loc[1]), self.key(keys.get(rot[0]), ms, rot[1]), self.key(keys.get(scl[0]), ms, scl[1])
            m = np.eye(4)
            m[:3, :3] = np.diag(s) @ quat(q)
            m[3, :3] = p
            world.append(m @ world[parent] if parent >= 0 else m)
        skin = np.stack([self.rest[i] @ world[i] for i in range(len(world))])
        P, N = np.zeros((len(self.pos), 3)), np.zeros((len(self.pos), 3))
        h = np.concatenate([self.pos, np.ones((len(self.pos), 1))], 1)
        for k in range(4):
            m, w = skin[self.follow[:, k]], self.weight[:, k:k + 1]
            P += w * np.einsum("ij,ijk->ik", h, m)[:, :3]
            N += w * np.einsum("ij,ijk->ik", self.nrm, m[:, :3, :3])
        return P, N


def pick(m, want):
    """The plainest animation of a kind: 'Stand' before 'Stand 01' before 'Stand Work'."""
    l = [n for n in m.seq if re.match(want, n, re.I)]
    return min(l, key=lambda n: (len(n), n)) if l else None


if __name__ == "__main__":
    units, C = sys.argv[2:], 200
    plan = [("Stand", .0), ("Walk", .0), ("Walk", .25), ("Walk", .5), ("Attack", .2), ("Attack", .5), ("Death", .3), ("Death", .95)]
    mv.CELL = C
    sheet = Image.new("RGBA", (C * len(plan), C * len(units)), (26, 30, 38, 255))
    for r, u in enumerate(units):
        n = next(x for x in mv.store.find(r"/units/.*/%s\.m3$" % re.escape(u.lower())) if mv.store.has(x))
        m = Animated(mv.store.read(n))
        print("%-10s %3d bones, %2d animations: %s" % (u, len(m.bones), len(m.seq), ", ".join(list(m.seq)[:12])))
        for c, (want, at) in enumerate(plan):
            name = pick(m, want)
            if not name: continue
            keep = m.pos, m.nrm
            m.pos, m.nrm = m.pose(name, m.seq[name][0] * at)
            pic, _ = mv.render(m)
            m.pos, m.nrm = keep
            sheet.alpha_composite(pic, (c * C, r * C))
            ImageDraw.Draw(sheet).text((c * C + 5, r * C + 4), "%s %s %d%%" % (u, name, at * 100), fill=(220, 220, 220, 255))
    sheet.convert("RGB").save(sys.argv[1])
