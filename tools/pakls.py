"""Looks into the local pack.  pakls.py <pak> [name part]   lists entries;   pakls.py <pak> =<name>  prints a text entry"""
import sys, struct
def table(p):
    f = open(p, "rb"); h = f.read(12); n, hs = struct.unpack("<II", h[4:]); t = f.read(hs); at = 0; d = {}
    for _ in range(n):
        l, = struct.unpack_from("<H", t, at); k = t[at + 2:at + 2 + l].decode("utf-8"); a, s = struct.unpack_from("<II", t, at + 2 + l); at += 10 + l; d[k] = (12 + hs + a, s)
    return f, d
def get(f, d, k): f.seek(d[k][0]); return f.read(d[k][1])
if __name__ == "__main__":
    f, d = table(sys.argv[1]); q = sys.argv[2] if len(sys.argv) > 2 else ""
    if q[:1] == "=": sys.stdout.write(get(f, d, q[1:]).decode("utf-8", "replace"))
    else:
        for k in d:
            if q.lower() in k.lower(): print(d[k][1], k)
