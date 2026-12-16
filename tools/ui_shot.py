"""Draw the interface the map script has built, with the images of the user's own map and install.

usage: python ui_shot.py <dump.tsv> <out.png> [width height]
The dump comes from test_run (dump=<file>). Images that cannot be found are drawn as a thin grey box and listed.
"""
import collections
import io
import os
import re
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFont

sys.stdout.reconfigure(encoding="utf-8")
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
import casc

GAME = os.environ.get("SC2_DIR") or os.path.join(os.environ.get("ProgramFiles(x86)", ""), "StarCraft II")
W, H = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (1280, 720)
S = H / 1200.0
store = casc.Casc(GAME, os.path.join(HERE, "work"))

local = {}
for pkg in ("map", "assets", "egg", "achievements", "verify"):
    for r, _, fs in os.walk(os.path.join(HERE, "work", pkg)):
        for f in fs:
            if f.lower().endswith((".dds", ".tga", ".png", ".jpg")):
                p = os.path.join(r, f)
                rel = os.path.relpath(p, os.path.join(HERE, "work", pkg)).replace("\\", "/").lower()
                local.setdefault(rel, p)
                local.setdefault(rel.rsplit("/", 1)[-1], p)
tail = {}
for n in store.names:
    if n.endswith((".dds", ".tga")):
        tail.setdefault(n.rsplit("/", 1)[-1], n)

alias = {}                                           # "@UI/Name" -> image path
for n in store.find(r"^(mods/(core|liberty|swarm|void|voidmulti)\.sc2mod|campaigns/(liberty|swarm|void)\.sc2campaign)/base\.sc2data/gamedata/assets\.txt$"):
    for line in store.read(n).decode("utf-8-sig", "replace").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            alias[k.strip().lower()] = v.strip()

cache, missing = {}, collections.Counter()


def load(name):
    key = name.replace("\\", "/").lower().lstrip("/")
    if key in cache:
        return cache[key]
    path = key
    if path.startswith("@"):
        for k in (path[1:], path[1:] + "_terr", path[1:] + "_terran"):
            if k in alias:
                path = alias[k].replace("\\", "/").lower()
                break
    img, base = None, path.rsplit("/", 1)[-1]
    stem = base.rsplit(".", 1)[0]
    try:
        for k in (path, base, stem + ".dds", stem + ".tga"):
            if k in local:
                img = Image.open(local[k]).convert("RGBA")
                break
            if k in tail and store.has(tail[k]):
                img = Image.open(io.BytesIO(store.read(tail[k]))).convert("RGBA")
                break
    except Exception as e:
        missing["%s (%s)" % (name, e)] += 1
        cache[key] = None
        return None
    if img is None:
        missing[name] += 1
    cache[key] = img
    return img


# Text looks: the map's own style file says which font, height, alignment, colour and outline each name means.
styles = {}
for n in store.find(r"^mods/core\.sc2mod/(base|zhcn)\.sc2data/(ui|localizeddata)/fontstyles\.sc2style$"):
    styles.update({m.group(1).lower(): m.group(0) for m in re.finditer(r'<Style\s+name="([^"]+)"[^>]*>', store.read(n).decode("utf-8-sig", "replace"), re.I)})
for r, _, fs in os.walk(os.path.join(HERE, "work", "map")):
    for f in fs:
        if f.lower() == "fontstyles.sc2style":
            t = open(os.path.join(r, f), encoding="utf-8-sig", errors="replace").read()
            styles.update({m.group(1).lower(): m.group(0) for m in re.finditer(r'<Style\s+name="([^"]+)"[^>]*>', t, re.I)})
fontfile, fonts = {}, {}


def style(name):
    t = styles.get(name.lower(), "")
    g = lambda k, d: (re.search(r'\b%s="([^"]*)"' % k, t, re.I) or [None, d])[1]
    nums = [int(v) for v in re.findall(r"\d+", g("textcolor", "255,255,255,255"))[:4]]          # alpha first
    num = lambda k, d: int(re.sub(r"\D.*", "", g(k, d)) or 0)
    return {"font": g("font", ""), "px": num("height", "20") or 20, "h": g("hjustify", "Left").lower(), "v": g("vjustify", "Top").lower(),
            "col": tuple(nums[1:] + nums[:1]) if len(nums) == 4 else (255, 255, 255, 255), "flags": g("styleflags", ""), "line": num("outlinewidth", "0")}


def font(name, px):
    """The named font at a size; names the install does not carry fall back to the game's Chinese font."""
    base = name.replace("\\", "/").rsplit("/", 1)[-1].lower() or "ugcsg00m.ttf"
    key = (base, int(px))
    if key not in fonts:
        if base not in fontfile:
            hit = store.find(r"/%s$" % re.escape(base)) or store.find(r"/ugcsg00m\.ttf$")
            fontfile[base] = store.read(hit[0])
        fonts[key] = ImageFont.truetype(io.BytesIO(fontfile[base]), max(8, int(px)))
    return fonts[key]


def glyph_font(ch, name, px):
    """Latin fonts have no Chinese characters: those come from the Chinese font, as in the game."""
    return font("ugcsg00m.ttf" if ord(ch) > 0x2E7F else name, px)


def runs(text, colour):
    """Split marked-up text into lines of (colour, string)."""
    lines, cur, stack = [[]], colour, []
    for tok in re.split(r"(<[^>]*>|\n)", text):
        if not tok:
            continue
        if tok == "\n" or re.match(r"<n\s*/>", tok, re.I):
            lines.append([])
        elif re.match(r"<c\s", tok, re.I):
            stack.append(cur)
            m = re.search(r'val="([0-9A-Fa-f]{6})', tok)
            if m:
                v = int(m.group(1), 16)
                cur = (v >> 16, v >> 8 & 255, v & 255, 255)
        elif re.match(r"</c>", tok, re.I):
            cur = stack.pop() if stack else colour
        elif tok.startswith("<"):
            continue
        else:
            lines[-1].append((cur, tok))
    return lines


canvas = Image.new("RGBA", (W, H), (18, 20, 26, 255))
rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1], encoding="utf-8")]
rows = [r for r in rows if len(r) >= 13]
rows.sort(key=lambda r: (int(r[2]), int(r[3]), int(r[0])))
kinds = collections.Counter()
for cid, kind, dprio, prio, x, y, w, h, colour, itype, style_name, image, text in (r[:13] for r in rows):
    kind = int(kind)
    x, y, w, h = (float(v) * S for v in (x, y, w, h))
    kinds[kind] += 1
    if w < 1 or h < 1:
        continue
    c = int(colour) & 0xFFFFFFFF
    col = (c >> 24, c >> 16 & 255, c >> 8 & 255, c & 255) if c else (255, 255, 255, 255)
    if image:
        im = load(image)
        box = (int(round(x)), int(round(y)))
        size = (max(1, int(round(w))), max(1, int(round(h))))
        if im is None:
            ImageDraw.Draw(canvas).rectangle([box[0], box[1], box[0] + size[0], box[1] + size[1]], outline=(90, 90, 90, 255))
        elif size[0] < 4000 and size[1] < 4000:
            t = im.resize(size, Image.LANCZOS)
            if col != (255, 255, 255, 255):
                t = ImageChops.multiply(t, Image.new("RGBA", size, col))
            lay = Image.new("RGBA", (W, H))
            lay.paste(t, box)
            canvas = Image.alpha_composite(canvas, lay)
    if text:
        st = style(style_name)
        base = st["col"] if not c or (c >> 8) == 0 else col                  # black means "as the style says"
        px, d = st["px"] * 1.0 * S * 1.2, ImageDraw.Draw(canvas)
        out, width, high = [], max(w, 4), px * 1.18
        for line in runs(text.replace("\\n", "\n"), base):
            cur, used = [], 0.0
            for rc, t in line:
                for ch in t:
                    f = glyph_font(ch, st["font"], px)
                    cw = d.textlength(ch, font=f)
                    if used + cw > width + 1 and cur:
                        out.append((cur, used))
                        cur, used = [], 0.0
                    cur.append((ch, f, rc, used))
                    used += cw
            out.append((cur, used))
        while out and not out[-1][0]:
            out.pop()
        tall = len(out) * high
        ty = y + (0 if st["v"] == "top" else h - tall if st["v"] == "bottom" else (h - tall) / 2)
        for cur, used in out:
            tx = x + (0 if st["h"] == "left" else w - used if st["h"] == "right" else (w - used) / 2)
            for ch, f, rc, dx in cur:
                d.text((tx + dx, ty + high * .8), ch, font=f, fill=rc, anchor="ls", stroke_width=1 if st["line"] or "utline" in st["flags"] else 0, stroke_fill=(0, 0, 0, 255))
            ty += high
canvas.convert("RGB").save(sys.argv[2])
print("controls drawn:", dict(kinds), "| images used:", sum(v is not None for v in cache.values()), "| not found:", len(missing))
for k, v in missing.most_common(25):
    print("  %3d x %s" % (v, k))
