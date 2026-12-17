"""Makes the pack for phones out of the one for PC and Switch: the same entries in the same order, but block-compressed pictures as ASTC 4x4,
because the graphics chips of phones do not read DXT. Needs numpy and astc-encoder-py.
usage: python pack_phone.py <tavern.pak> <tavern_phone.pak>"""
import os, struct, sys, zlib
from concurrent.futures import ProcessPoolExecutor
import numpy as np

ASTC = 4                                                        # the number the loader knows 4x4 blocks by


def five(c):                                                    # 5:6:5 to three bytes, the way the chips do it
    c = c.astype(np.int32)
    r, g, b = c >> 11 & 31, c >> 5 & 63, c & 31
    return np.stack([r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2], -1)


def decode(fmt, w, h, d):
    """DXT1 (1), DXT3 (2) or DXT5 (3) to RGBA, filled up to whole blocks."""
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    raw = np.frombuffer(d, np.uint8, bw * bh * (8 if fmt == 1 else 16)).reshape(bw * bh, -1)
    col = raw[:, -8:]
    c = np.ascontiguousarray(col[:, :4]).view("<u2")
    a, b = five(c[:, 0]), five(c[:, 1])
    four = ((c[:, 0] > c[:, 1]) | (fmt != 1))[:, None]
    pal = np.stack([a, b, np.where(four, (2 * a + b) // 3, (a + b) // 2), np.where(four, (a + 2 * b) // 3, 0)], 1)
    alpha = np.full((len(raw), 4), 255, np.int32)
    alpha[~four[:, 0], 3] = 0
    pal = np.concatenate([pal, alpha[:, :, None]], 2)
    bits = np.ascontiguousarray(col[:, 4:]).view("<u4")[:, 0]
    ix = bits[:, None] >> (np.arange(16, dtype=np.uint32) * 2)[None] & 3
    px = np.take_along_axis(pal, ix.astype(np.int64)[:, :, None].repeat(4, 2), 1)
    if fmt == 2:
        v = np.ascontiguousarray(raw[:, :8]).view("<u8")[:, 0]
        px[:, :, 3] = (v[:, None] >> (np.arange(16, dtype=np.uint64) * np.uint64(4))[None] & np.uint64(15)).astype(np.int32) * 17
    if fmt == 3:
        p, q = raw[:, 0].astype(np.int32), raw[:, 1].astype(np.int32)
        k = np.arange(1, 7)
        eight = ((7 - k)[None] * p[:, None] + k[None] * q[:, None]) // 7
        k = np.arange(1, 5)
        six = np.concatenate([((5 - k)[None] * p[:, None] + k[None] * q[:, None]) // 5, np.zeros((len(p), 1), np.int32), np.full((len(p), 1), 255, np.int32)], 1)
        table = np.concatenate([p[:, None], q[:, None], np.where((p > q)[:, None], eight, six)], 1)
        v = np.zeros(len(raw), np.uint64)
        for i in range(6): v |= raw[:, 2 + i].astype(np.uint64) << np.uint64(8 * i)
        ix = (v[:, None] >> (np.arange(16, dtype=np.uint64) * np.uint64(3))[None] & np.uint64(7)).astype(np.int64)
        px[:, :, 3] = np.take_along_axis(table, ix, 1)
    return px.reshape(bh, bw, 4, 4, 4).swapaxes(1, 2).reshape(bh * 4, bw * 4, 4).astype(np.uint8)


_ctx = None


def encode(px):
    global _ctx
    import astc_encoder as A
    if _ctx is None:
        c = A.ASTCConfig(A.ASTCProfile.LDR, 4, 4, 1, 60.0)      # "medium"
        _ctx = (A, A.ASTCContext(c, 1), A.ASTCSwizzle.from_str("RGBA"))
    a, ctx, sw = _ctx
    return ctx.compress(a.ASTCImage(a.ASTCType.U8, px.shape[1], px.shape[0], 1, px.tobytes()), sw)


def chain(fmt, w, h, mips, d, at):
    """All levels of one picture, and where its data end."""
    o = []
    for _ in range(mips):
        n = max(1, (w + 3) // 4) * max(1, (h + 3) // 4)
        sz = n * (8 if fmt == 1 else 16)
        if at + sz > len(d): break
        b = encode(decode(fmt, w, h, d[at:at + sz]))
        assert len(b) == n * 16, (w, h, len(b))
        o.append(b)
        at += sz; w = max(1, w // 2); h = max(1, h // 2)
    return b"".join(o), at


def plain(raw):
    """The layers of the ground once more without compression, for chips that cannot read compressed layers."""
    f, w, h, m, many = struct.unpack_from("<5I", raw, 4)
    one, o = (len(raw) - 24) // many, []
    for k in range(many):
        at, x, y = 24 + k * one, w, h
        for _ in range(m):
            sz = max(1, (x + 3) // 4) * max(1, (y + 3) // 4) * (8 if f == 1 else 16)
            if at + sz > 24 + (k + 1) * one: break
            o.append(decode(f, x, y, raw[at:at + sz])[:y, :x].tobytes())
            at += sz; x = max(1, x // 2); y = max(1, y // 2)
    return raw[:4] + struct.pack("<5I", 5, w, h, m, many) + b"".join(o)


def turn(job):
    name, sz, full, d = job
    raw = zlib.decompress(d) if sz != full else d
    if raw[:4] == b"TEX1":
        f, w, h, m = struct.unpack_from("<4I", raw, 4)
        if f not in (1, 2, 3): return name, full, d
        raw = raw[:4] + struct.pack("<4I", ASTC, w, h, m) + chain(f, w, h, m, raw, 20)[0]
    elif raw[:4] == b"ARR1":
        f, w, h, m, many = struct.unpack_from("<5I", raw, 4)
        if f not in (1, 2, 3): return name, full, d
        one = (len(raw) - 24) // many
        raw = raw[:4] + struct.pack("<5I", ASTC, w, h, m, many) + b"".join(chain(f, w, h, m, raw[24 + k * one:24 + (k + 1) * one], 0)[0] for k in range(many))
    else: return name, full, d
    z = zlib.compress(raw, 9)
    return name, len(raw), z if len(z) < len(raw) * .97 else raw


def main(src, dst):
    sys.stdout.reconfigure(encoding="utf-8")
    d = open(src, "rb")
    magic, n, hs = struct.unpack("<4sII", d.read(12))
    if magic != b"PAK2": sys.exit("not a pack of the present kind: " + src)
    t, p, jobs = d.read(hs), 0, []
    for _ in range(n):
        l, = struct.unpack_from("<H", t, p)
        at, sz, full = struct.unpack_from("<3I", t, p + 2 + l)
        d.seek(12 + hs + at)
        jobs.append((t[p + 2:p + 2 + l], sz, full, d.read(sz)))
        p += 14 + l
    for name, sz, full, b in list(jobs):
        if name.startswith(b"ground/"):
            raw = zlib.decompress(b) if sz != full else b
            if raw[:4] == b"ARR1": r = plain(raw); z = zlib.compress(r, 9); jobs.append((b"flat/" + name[7:], len(z), len(r), z)); n += 1
    head, body, at, changed = [], [], 0, 0
    with ProcessPoolExecutor(os.cpu_count()) as ex:
        for k, (job, (name, full, b)) in enumerate(zip(jobs, ex.map(turn, jobs, chunksize=8))):
            changed += b is not job[3] and b != job[3]
            head.append(struct.pack("<H", len(name)) + name + struct.pack("<3I", at, len(b), full))
            body.append(b); at += len(b)
            if k % 1000 == 999: print("%d of %d" % (k + 1, n), flush=True)
    h = b"".join(head)
    with open(dst, "wb") as o:
        o.write(struct.pack("<4sII", b"PAK2", n, len(h)) + h)
        for b in body: o.write(b)
    print("%d entries, %d pictures turned into ASTC, %d bytes" % (n, changed, os.path.getsize(dst)))


if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    main(*sys.argv[1:])
