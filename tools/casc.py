"""Read-only access to the files of a local StarCraft II install (CASC storage, MNDX root).

usage: python casc.py <StarCraft II dir> list <regex> [limit]
       python casc.py <StarCraft II dir> get <regex> <out dir>

Everything is read from the user's own install and written only to <out dir>.
"""
import glob
import hashlib
import os
import pickle
import re
import struct
import sys
import zlib

import numpy as np


# ---------------------------------------------------------------- marisa trie (file names)
class Buf:
    def __init__(self, data, pos=0):
        self.d, self.p = data, pos

    def u32(self):
        v = struct.unpack_from("<I", self.d, self.p)[0]
        self.p += 4
        return v

    def u64(self):
        v = struct.unpack_from("<Q", self.d, self.p)[0]
        self.p += 8
        return v

    def vec(self):
        n = self.u64()
        v = self.d[self.p:self.p + n]
        self.p += n + (8 - n % 8) % 8
        return v


class Bits:
    def __init__(self, b):
        units = b.vec()
        self.size, self.ones = b.u32(), b.u32()
        b.vec(), b.vec(), b.vec()                       # rank and select indexes: rebuilt here
        self.bits = np.unpackbits(np.frombuffer(units, np.uint8), bitorder="little")[:self.size]

    def rank(self):
        return np.concatenate(([0], np.cumsum(self.bits, dtype=np.int64)))


class Flat:
    def __init__(self, b):
        units = np.frombuffer(b.vec(), np.uint8)
        width, _mask, size = b.u32(), b.u32(), b.u64()
        if not size or not width:
            self.v = np.zeros(size, np.int64)
            return
        bits = np.unpackbits(units, bitorder="little")[:size * width].reshape(size, width).astype(np.int64)
        self.v = bits @ (1 << np.arange(width, dtype=np.int64))


class Trie:
    def __init__(self, b):
        self.louds, self.term, self.link = Bits(b), Bits(b), Bits(b)
        self.base = np.frombuffer(b.vec(), np.uint8)
        extra = Flat(b).v
        self.tail = b.vec()
        self.tail_end = Bits(b)
        self.next = Trie(b) if self.link.ones and not self.tail else None
        b.vec()                                         # cache
        self.l1, self.flags = b.u32(), b.u32()
        n = len(self.base)
        self.n = n
        self.parent = np.flatnonzero(self.louds.bits)[:n] - np.arange(n) - 1
        links = np.full(n, -1, np.int64)
        at = np.flatnonzero(self.link.bits[:n])
        links[at] = self.base[at].astype(np.int64) | (extra[:len(at)] << 8)
        self.links = links.tolist()
        self.parent = self.parent.tolist()
        self.memo = {}

    def label(self, node):
        k = self.links[node]
        if k < 0:
            return bytes((int(self.base[node]),))
        s = self.memo.get(k)
        if s is None:
            s = self.memo[k] = self.next.up(k) if self.next else self.tail_at(k)
        return s

    def up(self, node):
        out = []
        while True:
            out.append(self.label(node))
            if node <= self.l1:
                return b"".join(out)
            node = self.parent[node]

    def tail_at(self, off):
        if self.tail_end.size:
            e = off
            while not self.tail_end.bits[e]:
                e += 1
            return bytes(self.tail[off:e + 1])
        return bytes(self.tail[off:self.tail.index(b"\0", off)])

    def keys(self):
        """All keys, indexed by key id."""
        pre = [b""] * self.n
        for i in range(1, self.n):                      # parents always come first
            pre[i] = pre[self.parent[i]] + self.label(i)
        return [pre[i].decode("utf-8", "replace") for i in np.flatnonzero(self.term.bits[:self.n])]


# ---------------------------------------------------------------- storage
def blte(d):
    if d[:4] != b"BLTE":
        raise ValueError("not BLTE")
    hs = struct.unpack(">I", d[4:8])[0]
    if hs:
        n = int.from_bytes(d[9:12], "big")
        sizes = [struct.unpack_from(">I", d, 12 + 24 * i)[0] for i in range(n)]
        pos = hs
    else:
        sizes, pos = [len(d) - 8], 8
    out = []
    for s in sizes:
        c = d[pos:pos + s]
        pos += s
        k = c[:1]
        if k == b"N":
            out.append(c[1:])
        elif k == b"Z":
            out.append(zlib.decompress(c[1:]))
        elif k == b"F":
            out.append(blte(c[1:]))
        else:
            raise ValueError("chunk type %r" % k)
    return b"".join(out)


class Casc:
    def __init__(self, root, cache=None):
        self.root = os.path.join(root, "SC2Data")
        info = [l.split("|") for l in open(os.path.join(root, ".build.info"), encoding="utf-8").read().splitlines() if l]
        cols = [c.split("!")[0] for c in info[0]]
        row = next(dict(zip(cols, r)) for r in info[1:] if dict(zip(cols, r)).get("Active") == "1")
        k = row["Build Key"]
        self.version = row["Version"]
        cfg = {}
        for l in open(os.path.join(self.root, "config", k[:2], k[2:4], k), encoding="utf-8"):
            if " = " in l:
                a, v = l.strip().split(" = ", 1)
                cfg[a] = v.split()
        self.idx = {}
        newest = {}
        for p in glob.glob(os.path.join(self.root, "data", "*.idx")):
            n = os.path.basename(p)
            if n[:2] not in newest or n > newest[n[:2]][0]:
                newest[n[:2]] = (n, p)
        for _, p in newest.values():
            d = open(p, "rb").read()
            size = struct.unpack_from("<I", d, 0x20)[0]
            for o in range(0x28, 0x28 + size - 17, 18):
                off = int.from_bytes(d[o + 9:o + 14], "big")
                self.idx.setdefault(d[o:o + 9], (off >> 30, off & 0x3FFFFFFF, struct.unpack_from("<I", d, o + 14)[0]))
        self.files = {}
        self.enc = {}
        self._encoding(self.ekey(bytes.fromhex(cfg["encoding"][1])))
        cache = cache and os.path.join(cache, "names-%s.pkl" % k)
        if cache and os.path.exists(cache):
            self.names = pickle.load(open(cache, "rb"))     # written by this script only
        else:
            self.names = self._root(self.ckey(bytes.fromhex(cfg["root"][0])))
            if cache:
                os.makedirs(os.path.dirname(cache), exist_ok=True)
                pickle.dump(self.names, open(cache, "wb"))

    def ekey(self, e):
        n, off, size = self.idx[e[:9]]
        f = self.files.get(n)
        if f is None:
            f = self.files[n] = open(os.path.join(self.root, "data", "data.%03d" % n), "rb")
        f.seek(off)
        return blte(f.read(size)[30:])

    def ckey(self, c):
        d = self.ekey(self.enc[c])
        if hashlib.md5(d).digest() != c:
            raise ValueError("content hash mismatch")
        return d

    def _encoding(self, d):
        _, ver, cl, el, cp, ep, cn, en, _, es = struct.unpack(">2sBBBHHIIBI", d[:22])
        pos = 22 + es + cn * 32
        page = cp * 1024
        for i in range(cn):
            o, end = pos + i * page, pos + (i + 1) * page
            while o < end and d[o]:
                n = d[o]
                self.enc[d[o + 6:o + 22]] = d[o + 22:o + 38]
                o += 22 + 16 * n

    def _root(self, d):
        if d[:4] != b"MNDX":
            raise ValueError("root is %r, expected MNDX" % d[:4])
        h = Buf(d, 4)
        hver, fver = h.u32(), h.u32()
        if hver == 2:
            self.build = (h.u32(), h.u32())
        mar_off, mar_n, mar_size, ck_off, ck_n, name_n, ck_size = (h.u32() for _ in range(7))
        tries = []
        for i in range(mar_n):
            _, size, _, off, _ = struct.unpack_from("<5I", d, mar_off + i * mar_size)
            if d[off:off + 4] != b"MAR\0":
                raise ValueError("bad MAR block")
            tries.append(Trie(Buf(d[off:off + size], 4)))
        pkgs, names = tries[0].keys(), tries[1].keys()
        print("root: %d packages, %d names (header says %d), %d content entries" % (len(pkgs), len(names), name_n, ck_n), file=sys.stderr)
        out, g = {}, 0
        for i in range(ck_n):
            flags, ck, size = struct.unpack_from("<I16sI", d, ck_off + i * ck_size)
            p = flags & 0x00FFFFFF
            if g < len(names):
                full = (pkgs[p] + "/" + names[g]) if p < len(pkgs) else names[g]
                out[full.replace("\\", "/").lower()] = (ck, size)
            if flags & 0x80000000:
                g += 1
        return out

    def find(self, rx):
        r = re.compile(rx, re.I)
        return sorted(n for n in self.names if r.search(n))

    def has(self, name):
        e = self.enc.get(self.names[name][0])
        return bool(e) and e[:9] in self.idx

    def read(self, name):
        return self.ckey(self.names[name.lower()][0])


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    c = Casc(sys.argv[1], os.path.join(here, "work"))
    hits = c.find(sys.argv[3])
    print("version", c.version, "| blobs", len(c.idx), "| names", len(c.names), "| matches", len(hits))
    if sys.argv[2] == "list":
        for n in hits[:int(sys.argv[4]) if len(sys.argv) > 4 else 60]:
            print("%9d %s %s" % (c.names[n][1], " " if c.has(n) else "-", n))
    else:
        out, ok = os.path.abspath(sys.argv[4]), 0
        for n in hits:
            if not c.has(n):
                print("not on disk:", n)
                continue
            p = os.path.abspath(os.path.join(out, n))
            if not p.startswith(out + os.sep):
                continue
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(c.read(n))
            ok += 1
        print("written", ok)
