"""Unpacks the newest 星际酒馆 in the user's own Battle.net cache, with everything it depends on, into work\\.

usage: python unpack.py            the version of the newest replay; the folders there before go to work\\<date of that version>
"""
import glob
import os
import shutil
import sys
import time

import replay as R

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.path.join(HERE, "work")
MARK = {"map": "MapScript.galaxy", "verify": "Base.SC2Data\\Lib7FDB8FD8.galaxy", "achievements": "Base.SC2Data\\LibAE8FC9D3.galaxy", "al": "Base.SC2Data\\Lib5AE2E270.galaxy"}


def main():
    cache = {os.path.basename(p)[:-5]: p for p in glob.glob(os.path.join(os.environ["ProgramData"], "Blizzard Entertainment", "Battle.net", "Cache", "**", "*.s2ma"), recursive=True)}
    games = [p for p in glob.glob(os.path.join(os.environ["USERPROFILE"], "Documents", "StarCraft II", "**", "*.SC2Replay"), recursive=True) if os.path.basename(p).startswith("星际酒馆") and "埃蒙" not in p]
    newest = max(games, key=os.path.getmtime)
    need = [c[8:].hex() for c in R.Tagged(R.Archive(newest).read("replay.details")).value()[10]]
    lost = [h for h in need if h not in cache]
    if lost: sys.exit("not in the cache: %s" % lost)
    got = {}
    for h in need:
        if os.path.getsize(cache[h]) < 1000: continue                           # only a pointer to data of the game itself
        a = R.Archive(cache[h])
        names = [n for n in (a.read("(listfile)") or b"").decode("utf-8", "replace").replace("\r", "").split("\n") if n]
        low = {n.lower() for n in names}
        kind = next((k for k, m in MARK.items() if m.lower() in low), None)
        if not kind: kind = "assets" if any(n.endswith((".tga", ".dds")) for n in low) and len(names) > 100 and "base.sc2data\\gamedata\\unitdata.xml" not in low else "egg" if len(names) < 60 else "other_" + h[:8]
        got[kind] = (h, a, names)
    old = os.path.join(WORK, "before_" + time.strftime("%Y%m%d_%H%M%S"))
    for k, (h, a, names) in got.items():
        to = os.path.join(WORK, k)
        if os.path.exists(to): os.makedirs(old, exist_ok=True); shutil.move(to, os.path.join(old, k))
        n = bad = 0
        for f in names:
            try: d = a.read(f)
            except Exception as e: d = None; print("  cannot read", k, f, e)
            if d is None: bad += 1; continue
            p = os.path.normpath(os.path.join(to, f))
            if not p.startswith(to): continue
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as o: o.write(d)
            n += 1
        print("%-14s %s  %d files, %d not readable" % (k, h[:8], n, bad))
    print("the folders from before:", old if os.path.exists(old) else "none")


if __name__ == "__main__": main()
