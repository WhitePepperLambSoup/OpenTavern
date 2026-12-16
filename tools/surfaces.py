"""The surfaces of the models whose name contains a word. python tools/surfaces.py <pack> <word>"""
import struct, sys
d = open(sys.argv[1], 'rb').read()
n, hl = struct.unpack_from('<2I', d, 4)
at, F = 12, {}
for _ in range(n):
    k = struct.unpack_from('<H', d, at)[0]; name = d[at + 2:at + 2 + k].decode(); o, s = struct.unpack_from('<2I', d, at + 2 + k); at += 10 + k
    F[name] = (12 + hl + o, s)
for l in d[F['units.tsv'][0]:sum(F['units.tsv'])].decode().splitlines():
    if sys.argv[2].lower() in l.lower(): print('unit', l)
for k, (o, s) in F.items():
    if k[:2] != 'm/' or sys.argv[2].lower() not in k: continue
    p = o + 4; lo_hi = struct.unpack_from('<6f', d, p); p += 24
    nv, ni = struct.unpack_from('<2I', d, p); p += 8 + nv * 36 + ni * 2 + (ni & 1) * 2
    print(k, 'box %.2f %.2f %.2f .. %.2f %.2f %.2f' % lo_hi, 'vertices', nv)
    c = struct.unpack_from('<I', d, p)[0]; p += 4
    for i in range(c):
        a, b, blend, bits = struct.unpack_from('<4I', d, p); num = struct.unpack_from('<80f', d, p + 16); p += 336
        names = []
        for j in range(7):
            t = d[p:p + 48].split(b'\0')[0].decode('utf-8', 'replace'); p += 48
            if t: names.append('dnseabf'[j] + ':' + t + ('' if 't/' + t in F else ' (MISSING)') + ('' if 't/' + t not in F else ' %dx%d f%d' % (struct.unpack_from('<I', d, F['t/' + t][0] + 8)[0], struct.unpack_from('<I', d, F['t/' + t][0] + 12)[0], struct.unpack_from('<I', d, F['t/' + t][0] + 4)[0])))
        print('  %d: %d triangles, blend %d, bits %x, num %s | %s' % (i, b // 3, blend, bits, ' '.join('%.3g' % x for x in num[:5]) + ''.join(' [%s]' % ' '.join('%.3g' % x for x in num[5 + j * 14:19 + j * 14]) if any(num[5 + j * 14:19 + j * 14]) else ' -' for j in range(5)), ', '.join(names)))
