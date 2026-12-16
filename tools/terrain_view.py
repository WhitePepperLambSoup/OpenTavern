"""Top-down picture of the map's terrain, from the user's own map and install.  usage: python terrain_view.py <out.png>"""
import io, os, re, struct, sys
import numpy as np
from PIL import Image
import xml.etree.ElementTree as ET
sys.stdout.reconfigure(encoding="utf-8")
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
import casc
store = casc.Casc(os.environ.get("SC2_DIR") or os.path.join(os.environ.get("ProgramFiles(x86)", ""), "StarCraft II"), os.path.join(HERE, "work"))
M = os.path.join(HERE, "work", "map")
rd = lambda n: open(os.path.join(M, n), "rb").read()


def terrain():
    r = ET.fromstring(rd("t3Terrain.xml").decode("utf-8-sig", "replace")).find("heightMap")
    vd = r.find("vertData")
    b = rd("t3HeightMap")
    w, h = struct.unpack_from("<II", b, 8)
    v = np.frombuffer(b, "<u2", w * h * 3, len(b) - w * h * 6).reshape(h, w, 3)
    height = v[:, :, 0] * float(vd.get("quantizeScale")) * 100 - float(vd.get("quantizeBias")) * 0
    k = rd("t3TextureMasks")
    mw, mh = struct.unpack_from("<II", k, 12)
    raw = np.frombuffer(k, np.uint8, mw * mh * 4, len(k) - mw * mh * 4)
    tex = [t.get("name") for t in r.find("textureList")]
    blocks = [int(t.get("tileSet")) for t in r.find("blockTextureSetList")]
    return dict(w=w, h=h, raw=v, height=height, mw=mw, mh=mh, mask=raw, tex=tex, blocks=blocks)


def layers(raw, mw, mh, report=True):
    """The eight blend layers, 4 bits a texel. Several storage orders are tried; the right one is the smooth one."""
    def nib(b, hi): return np.stack([b >> 4, b & 15] if hi else [b & 15, b >> 4], -1).reshape(b.shape[:-1] + (-1,))
    B, bw, bh, best = 64, mw // 64, mh // 64, None
    for hi in (0, 1):
        n = nib(raw.reshape(-1, 4), hi).reshape(-1)                                     # texels in file order
        tries = {
            "layer, row": n.reshape(8, mh, mw),
            "layer, block, row": n.reshape(8, bh, bw, B, B).transpose(0, 1, 3, 2, 4).reshape(8, mh, mw),
            "block, layer, row": n.reshape(bh, bw, 8, B, B).transpose(2, 0, 3, 1, 4).reshape(8, mh, mw),
            "block, row, layer": n.reshape(bh, bw, B, 8, B).transpose(3, 0, 2, 1, 4).reshape(8, mh, mw),
            "block, texel, layer": n.reshape(bh, bw, B, B, 8).transpose(4, 0, 2, 1, 3).reshape(8, mh, mw),
            "row, layer": n.reshape(mh, 8, mw).transpose(1, 0, 2),
            "texel, layer": n.reshape(mh, mw, 8).transpose(2, 0, 1),
        }
        for k, v in tries.items():
            q = v.astype(np.int16)
            rough = np.abs(np.diff(q, axis=2)).mean() + np.abs(np.diff(q, axis=1)).mean()
            if report: print("  %-22s %s nibble first: roughness %.4f" % (k, "high" if hi else "low", rough))
            if best is None or rough < best[0]: best = (rough, k, v)
    if report: print("using", best[1], "| share of texels with weight, per layer:", [round(float((best[2][i] > 0).mean()), 3) for i in range(8)])
    return best[2]


def texture_paths(names):
    """Terrain texture name -> image path, from the game data with the map's own changes on top."""
    out = {}
    docs = []
    for rr, _, fs in os.walk(os.path.join(HERE, "work", "sc2")):              # the data this map depends on, already extracted
        docs += [open(os.path.join(rr, f), encoding="utf-8-sig", errors="replace").read() for f in fs if f.lower() == "terraintexdata.xml"]
    for rr, _, fs in os.walk(M):
        docs += [open(os.path.join(rr, f), encoding="utf-8-sig").read() for f in fs if f.lower() == "terraintexdata.xml"]
    for d in docs:
        for e in ET.fromstring(d):
            t = e.find("Texture")
            if e.get("id") and t is not None: out[e.get("id")] = t.get("value")
            elif e.get("id"): out.setdefault(e.get("id"), "Assets\\Textures\\%s.dds" % e.get("id"))
    return {n: out.get(n, "Assets\\Textures\\%s.dds" % n) for n in names}


if __name__ == "__main__":
    T = terrain()
    print("height samples %dx%d, channels min/max:" % (T["w"], T["h"]), [(int(T["raw"][:, :, i].min()), int(T["raw"][:, :, i].max())) for i in range(3)])
    tail = {n.rsplit("/", 1)[-1]: n for n in store.names if n.endswith(".dds")}
    paths, img, lost = texture_paths(T["tex"]), {}, []
    for n in T["tex"]:
        f = paths[n].replace("\\", "/").lower().rsplit("/", 1)[-1]
        try: img[n] = np.asarray(Image.open(io.BytesIO(store.read(tail[f]))).convert("RGB").resize((64, 64), Image.LANCZOS), np.float32)
        except Exception as e: lost.append("%s -> %s (%s)" % (n, f, type(e).__name__))                # absent or encrypted: left out
    print("ground textures found %d of %d" % (len(img), len(T["tex"])), "missing:", lost)
    mw, mh = T["mw"], T["mh"]
    yy, xx = np.mgrid[0:mh, 0:mw]
    bx, by = xx // 64, yy // 64
    sets = np.array(T["blocks"]).reshape(mh // 64, mw // 64)
    L = layers(T["mask"], mw, mh)
    out = np.zeros((mh, mw, 3), np.float32)
    for layer in range(8):
        a = L[layer].astype(np.float32)[:, :, None] / 15
        col = np.zeros_like(out)
        for s in range(8):
            n = T["tex"][s * 8 + layer] if s * 8 + layer < len(T["tex"]) else None
            if n in img:
                sel = sets[by, bx] == s
                col[sel] = img[n][yy[sel] % 64, xx[sel] % 64]
        out = out * (1 - a) + col * a if layer else col
    Image.fromarray(np.clip(out, 0, 255).astype(np.uint8)[::-1]).resize((mw // 2, mh // 2), Image.LANCZOS).save(sys.argv[1])
    h = T["raw"][:, :, 0].astype(float); h = (h - h.min()) / (h.max() - h.min()) * 255
    Image.fromarray(h.astype(np.uint8)[::-1]).resize((T["w"] * 4, T["h"] * 4)).save(sys.argv[1].replace(".png", "_height.png"))
