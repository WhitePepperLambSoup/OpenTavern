"""The interface part of the pack: images, fonts and text styles, all from the user's own map and install."""
import io
import os
import re
import struct
import xml.etree.ElementTree as ET

from PIL import Image

import m3_view as mv

HERE, store = mv.HERE, mv.store
PKG = ("map", "assets", "egg", "achievements", "al", "verify")
STANDARD = ["@UI/StandardGameTooltip", "@UI/StandardGlueButtonNormal", "@UI/StandardGlueButtonHover", "@UI/GlueDialogBorder", "@UI/StandardPulldown", "@UI/StandardPulldownHover",
            "@UI/StandardPulldownArrow", "@UI/StandardPulldownArrowHover", "@UI/StandardPulldownMenu", "@UI/StandardPulldownMenuSelected"]
OTHER = re.compile(r"(^|[\\/])(dede|enus|eses|esmx|frfr|itit|kokr|plpl|ptbr|ruru|zhtw)\.sc2", re.I)


def folders(p):
    """Folders of a package, the Chinese ones first; those of other languages last and only for what exists nowhere else."""
    l = [(r, fs) for r, _, fs in os.walk(os.path.join(HERE, "work", p))]
    return sorted(l, key=lambda x: 2 if OTHER.search(x[0]) else 0 if "zhcn.sc2" in x[0].lower() else 1)


def script():
    """The map's script with its strings written out (newer versions spell every letter as a number)."""
    s = open(os.path.join(HERE, "work", "map", "MapScript.galaxy"), "rb").read()
    plain = lambda t: re.sub(rb"\\x([0-9A-Fa-f]{2})|\\0([0-7]{1,3})", lambda m: bytes([int(m.group(1), 16) if m.group(1) else int(m.group(2), 8) & 255]), t)
    # one string per line: newer versions are a single line, where one odd string would put every later search out of step
    s = re.sub(rb'"((?:[^"\\\n]|\\.)*)"', lambda m: b'"' + plain(m.group(1)).replace(b'"', b"'").replace(b"\n", b" ") + b'"\n', s)
    return s.decode("utf-8", "replace")


def key(path):
    return path.replace("\\\\", "\\").replace("\\", "/").rsplit("/", 1)[-1].lower()


def picture(d):
    """DDS stays as it is, everything else becomes plain RGBA."""
    if d[:4] == b"DDS ":
        h, w = struct.unpack_from("<2I", d, 12)
        fmt = {b"DXT1": 1, b"DXT3": 2, b"DXT5": 3}.get(d[84:88])
        if fmt: return struct.pack("<4sIIII", b"TEX1", fmt, w, h, max(1, struct.unpack_from("<I", d, 28)[0])) + d[128:]
    im = Image.open(io.BytesIO(d)).convert("RGBA")
    if max(im.size) > 1920: im.thumbnail((1920, 1920), Image.LANCZOS)
    return struct.pack("<4sIIII", b"TEX1", 0, im.width, im.height, 1) + im.tobytes()


def styles():
    const, group, style = {}, {}, {}
    docs = [store.read(n) for n in sorted(store.find(r"^mods/core\.sc2mod/(base|zhcn)\.sc2data/(ui|localizeddata)/fontstyles\.sc2style$"))]
    for p in PKG:
        for r, fs in reversed(folders(p)):                       # later ones win: the Chinese styles last, no other language
            if not OTHER.search(r): docs += [open(os.path.join(r, f), "rb").read() for f in fs if f.lower() == "fontstyles.sc2style"]
    for d in docs:
        t = d.decode("utf-8-sig", "replace")
        for m in re.finditer(r"<Constant\s[^>]*>|<FontGroup\s.*?</FontGroup>|<Style\s[^>]*>", t, re.I | re.S):
            s = m.group(0)
            a = {k.lower(): v for k, v in re.findall(r'(\w+)\s*=\s*"([^"]*)"', s[:s.index(">") + 1])}
            if s[:5].lower() == "<cons": const[a["name"].lower()] = a.get("val", "")
            elif s[:5].lower() == "<font": group[a["name"].lower()] = re.findall(r'<CodepointRange[^>]*font="([^"]+)"', s, re.I)
            elif "name" in a: style[a["name"].lower()] = {**style.get(a["name"].lower(), {}), **a} if not a.get("template") else a

    def value(v, n=0):
        while v.startswith("#") and n < 9: v, n = const.get(v[1:].lower(), ""), n + 1
        return v

    def full(n, depth=0):
        s = style.get(n, {})
        out = {}
        for t in re.split(r"[,\s]+", s.get("template", "")):
            if t and depth < 12: out.update(full(t.split("/")[-1].lower(), depth + 1))
        out.update({k: value(v) for k, v in s.items() if k not in ("template", "name")})
        return out

    def font(v):
        g = group.get(v.lower())
        return key(value(g[-1]) if g else v or "ugcsg00m.ttf")

    def colour(v):
        v = value(v.strip())
        if re.fullmatch(r"[0-9A-Fa-f]{6}", v): return 0xFF000000 | int(v, 16)
        if re.fullmatch(r"[0-9A-Fa-f]{8}", v): return int(v, 16)
        n = [int(float(x)) for x in re.findall(r"[\d.]+", v)]
        if len(n) == 3: n = [255] + n
        return n[0] << 24 | n[1] << 16 | n[2] << 8 | n[3] if len(n) >= 4 else 0xFFFFFFFF

    out, fonts = [], set()
    for n in style:
        s = full(n)
        two = re.split(r"\s+-\s+", s.get("textcolor", "255,255,255,255"))
        num = lambda k, d: int(float((re.findall(r"-?[\d.]+", s.get(k, "")) or [d])[0]))
        f = font(s.get("font", ""))
        fonts.add(f)
        fl = s.get("styleflags", "").lower()
        bits = sum(b for w, b in (("bold", 1), ("glow", 2), ("shadow", 4), ("outline", 8), ("uppercase", 16)) if re.search(r"(?<!!)%s" % w, fl))
        out.append("%s\t%s\t%d\t%s\t%s\t%08X\t%08X\t%d\t%08X\t%d\t%d" % (n, f, num("height", 20), s.get("hjustify", "left")[:1].lower(), s.get("vjustify", "top")[:1].lower(),
                   colour(two[0]), colour(two[-1]), bits, colour(s.get("glowcolor", "0,0,0,0")), num("shadowoffset", 0), num("outlinewidth", 0)))
    return out, fonts


def interface(files):
    local = {}
    for p in PKG:
        for r, fs in folders(p):
            for f in fs: local.setdefault(f.lower(), os.path.join(r, f))
    tail, alias = {}, {}
    for n in store.names:
        if n.endswith((".dds", ".tga", ".ttf", ".otf")): tail.setdefault(n.rsplit("/", 1)[-1], []).append(n)
    for n in store.find(r"^(mods/(core|liberty|swarm|void|voidmulti)\.sc2mod|campaigns/(liberty|swarm|void)\.sc2campaign)/base\.sc2data/gamedata/assets\.txt$"):
        for l in store.read(n).decode("utf-8-sig", "replace").splitlines():
            if "=" in l:
                k, v = l.split("=", 1)
                alias[k.strip().lower()] = v.strip()

    def read(name):
        if name in local: return open(local[name], "rb").read()
        for n in sorted(tail.get(name, []), key=lambda n: ("mods/core" not in n, n)):
            try: return store.read(n)
            except Exception: continue                   # encrypted or not downloaded
        return None

    src = script()
    want = {key(s): s for s in re.findall(r'"([^"\n]+\.(?:dds|tga|png|jpg))"', src, re.I)}
    for f in local:
        if f.endswith((".dds", ".tga", ".png", ".jpg")): want.setdefault(f, f)
    extra = os.path.join(HERE, "work", "wanted_images.txt")        # names the running map asked for that no string in the script spells out
    if os.path.exists(extra):
        for l in open(extra, encoding="utf-8"): want.setdefault(key(l.strip()), l.strip())
    missing = []
    for k in sorted(want):
        stem = k.rsplit(".", 1)[0]
        d = next((x for x in (read(n) for n in (k, stem + ".dds", stem + ".tga")) if x), None)
        try: files["i/" + stem] = picture(d)
        except Exception: missing.append(k)
    for a in STANDARD:
        v = alias.get(a[1:].lower() + "_terr") or alias.get(a[1:].lower())
        d = read(key(v)) if v else None
        if d: files["i/" + a.lower().rsplit("/", 1)[-1]] = picture(d)
        else: missing.append(a)
    table, fonts = styles()
    files["styles.tsv"] = "\n".join(table).encode()
    for f in sorted(fonts | {"ugcsg00m.ttf", "bl.ttf"}):
        d = read(f)
        if d: files["f/" + f] = d
    return len(want), missing, [f for f in fonts if "f/" + f not in files]
