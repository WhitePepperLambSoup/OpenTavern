"""Reads the user's own StarCraft II replays: what units were made, when they died, what was chosen.

usage: python replay.py <file.SC2Replay>      prints what the replay contains
"""
import bz2
import os
import struct
import sys
import zlib

T = []
_s = 0x00100001
for _i in range(256):
    T.append([0] * 5)
for _i in range(256):
    for _j in range(5):
        _s = (_s * 125 + 3) % 0x2AAAAB
        _a = (_s & 0xFFFF) << 16
        _s = (_s * 125 + 3) % 0x2AAAAB
        T[_i][_j] = _a | (_s & 0xFFFF)


def mix(name, kind):
    a, b = 0x7FED7FED, 0xEEEEEEEE
    for c in name.upper().encode():
        a = (T[c][kind] ^ (a + b)) & 0xFFFFFFFF
        b = (c + a + b + (b << 5) + 3) & 0xFFFFFFFF
    return a


def undo(d, key):
    out, b = [], 0xEEEEEEEE
    for v, in struct.iter_unpack("<I", d[:len(d) & ~3]):
        b = (b + T[key & 0xFF][4]) & 0xFFFFFFFF
        v ^= (key + b) & 0xFFFFFFFF
        key = (((~key << 21) + 0x11111111) | (key >> 11)) & 0xFFFFFFFF
        b = (v + b + (b << 5) + 3) & 0xFFFFFFFF
        out.append(v)
    return struct.pack("<%dI" % len(out), *out)


class Archive:
    def __init__(self, path):
        self.d = d = open(path, "rb").read()
        self.user, self.base = b"", 0
        if d[:4] == b"MPQ\x1b":
            _, self.base, n = struct.unpack_from("<3I", d, 4)
            self.user = d[16:16 + n]
        _, _, _, shift, hp, bp, hn, bn = struct.unpack_from("<IIHHIIII", d, self.base + 4)
        self.sector = 512 << shift
        h = undo(d[self.base + hp:self.base + hp + hn * 16], mix("(hash table)", 3))
        b = undo(d[self.base + bp:self.base + bp + bn * 16], mix("(block table)", 3))
        self.hash = {(a, c): k for a, c, _, k in struct.iter_unpack("<IIII", h) if k < 0xFFFFFFFE}
        self.block = list(struct.iter_unpack("<4I", b))

    @staticmethod
    def open(d, size):
        if len(d) >= size: return d
        if d[0] == 2: return zlib.decompress(d[1:])
        if d[0] == 16: return bz2.decompress(d[1:])
        raise ValueError("compression %d" % d[0])

    def read(self, name):
        k = self.hash.get((mix(name, 1), mix(name, 2)))
        if k is None: return None
        at, packed, size, flags = self.block[k]
        at += self.base
        if not size: return b""
        if flags & 0x01000000: return self.open(self.d[at:at + packed], size)
        n = (size + self.sector - 1) // self.sector
        if not flags & 0x200: return self.d[at:at + size]
        o = struct.unpack_from("<%dI" % (n + 1), self.d, at)
        return b"".join(self.open(self.d[at + o[i]:at + o[i + 1]], min(self.sector, size - i * self.sector)) for i in range(n))


class Tagged:
    """The self-describing encoding of header, details and tracker events."""
    def __init__(self, d): self.d, self.at = d, 0

    def whole(self):
        b = self.d[self.at]; self.at += 1
        neg, v, sh = b & 1, b >> 1 & 63, 6
        while b & 128:
            b = self.d[self.at]; self.at += 1
            v |= (b & 127) << sh; sh += 7
        return -v if neg else v

    def value(self):
        k = self.d[self.at]; self.at += 1
        if k == 0: return [self.value() for _ in range(self.whole())]
        if k == 1:
            n = self.whole(); r = self.d[self.at:self.at + (n + 7) // 8]; self.at += (n + 7) // 8; return r
        if k == 2: n = self.whole(); r = self.d[self.at:self.at + n]; self.at += n; return r
        if k == 3: return self.whole(), self.value()
        if k == 4: self.at += 1; return self.value() if self.d[self.at - 1] else None
        if k == 5: return {self.whole(): self.value() for _ in range(self.whole())}
        if k == 6: self.at += 1; return self.d[self.at - 1]
        if k == 7: self.at += 4; return struct.unpack_from("<I", self.d, self.at - 4)[0]
        if k == 8: self.at += 8; return struct.unpack_from("<Q", self.d, self.at - 8)[0]
        if k == 9: return self.whole()
        raise ValueError("tag %d at %d" % (k, self.at))


def tracker(d):
    """(game loop, kind, fields) of every tracker event."""
    t, loop = Tagged(d), 0
    while t.at < len(d):
        s = t.value()                                                           # the step is a choice of differently sized numbers
        loop += s[1] if isinstance(s, tuple) else s
        kind = t.value()
        yield loop, kind, t.value()


NAMES = {0: "stats", 1: "born", 2: "died", 3: "owner", 4: "type", 5: "upgrade", 6: "init", 7: "done", 8: "positions", 9: "setup"}
if __name__ == "__main__":
    import collections
    for p in sys.argv[1:]:
        a = Archive(p)
        h = Tagged(a.user).value()
        print(os.path.basename(p), "version", h.get(1), "loops", h.get(3))
        print("  files:", {n: len(a.read(n) or b"") for n in ("replay.details", "replay.initData", "replay.game.events", "replay.message.events", "replay.tracker.events", "replay.attributes.events")})
        d = Tagged(a.read("replay.details")).value()
        print("  map files:", [c[8:].hex() for c in d.get(10) or []], "players", len(d.get(0) or []))
        e = a.read("replay.tracker.events")
        if not e: print("  no tracker events"); continue
        l = list(tracker(e))
        print("  events:", dict(collections.Counter(NAMES.get(k, k) for _, k, _ in l)))
        print("  units:", collections.Counter(f[2].decode() for _, k, f in l if k == 1).most_common(60))
