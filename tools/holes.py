"""Which pictures do the models in a pack ask for that the pack does not hold? python tools/holes.py <pack>"""
import struct, sys, re, collections
d = open(sys.argv[1], 'rb').read()
n, hl = struct.unpack_from('<2I', d, 4)
at, F = 12, {}
for _ in range(n):
    k = struct.unpack_from('<H', d, at)[0]; name = d[at + 2:at + 2 + k].decode(); o, s = struct.unpack_from('<2I', d, at + 2 + k); at += 10 + k
    F[name] = (12 + hl + o, s)
units = collections.defaultdict(list)
for l in d[F['units.tsv'][0]:sum(F['units.tsv'])].decode().splitlines():
    u, m = l.split('\t')[:2]; units[m].append(u)
tex = {k[2:] for k in F if k[:2] == 't/'}
miss, whole = collections.defaultdict(set), []
for k, (o, s) in F.items():
    if k[:2] != 'm/' or d[o:o + 4] != b'MDL8': continue
    p = o + 28; nv, ni = struct.unpack_from('<2I', d, p); p += 8 + nv * 36 + ni * 2 + (ni & 1) * 2
    np_ = struct.unpack_from('<I', d, p)[0]; p += 4; gone = 0
    for _ in range(np_):
        p += 336
        for a in range(7):
            t = d[p:p + 48].split(b'\0')[0].decode('utf-8', 'replace'); p += 48
            if t and t not in tex: miss[t].add((k, a)); gone += a == 0
    if gone: whole.append((k, gone, np_))
    for t in set(re.findall(rb'[ -~]{4,47}\.(?:dds|tga)', d[p:o + s])):
        t = t.decode()
        if t not in tex: miss[t].add((k, 9))
print('pictures missing: %d, models with a surface without its own picture: %d' % (len(miss), len(whole)))
for k, g, t in sorted(whole, key=lambda x: (not units[x[0]], x[0])): print('  %-46s %d of %d surfaces  units: %s' % (k, g, t, ' '.join(units[k][:6])))
print('names cut at 47 letters:', [t for t in miss if len(t) >= 47])
for t, w in sorted(miss.items()): print('   ', t, sorted({'dnseabf'[a] if a < 7 else 'fx' for _, a in w}), len(w))
