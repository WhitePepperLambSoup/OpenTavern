"""Prints data entries by id, from every layer of the game data in load order.  usage: python entry.py <id or /regex/> ... [-k Kind]"""
import glob, os, re, sys
W = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/work"
DIRS = ["sc2/mods/core.sc2mod", "sc2/mods/liberty.sc2mod", "sc2/mods/swarm.sc2mod", "sc2/mods/void.sc2mod", "voidmulti", "sc2/campaigns/liberty.sc2campaign", "sc2/campaigns/swarm.sc2campaign", "sc2/campaigns/void.sc2campaign", "verify", "assets", "egg", "achievements", "al", "map"]


def files():
    for d in DIRS:
        for r, _, fs in os.walk(W + "/" + d):
            if "gamedata" in r.lower():
                for f in sorted(fs):
                    if f.lower().endswith(".xml"): yield d, os.path.join(r, f)


if __name__ == "__main__":
    a = sys.argv[1:]; kind = None
    if "-k" in a: i = a.index("-k"); kind = a[i + 1]; del a[i:i + 2]
    for d, p in files():
        s = open(p, encoding="utf-8-sig", errors="replace").read()
        for x in a:
            pat = x[1:-1] if x[0] == "/" else re.escape(x)
            for m in re.finditer(r'^([ \t]*)<(C\w+)\b[^>]*\bid="(%s)"[^>]*?(/>|>.*?^\1</\2>)' % pat, s, re.M | re.S):
                if kind and not m.group(2).startswith("C" + kind): continue
                print("[%s/%s]" % (d.split("/")[-1], os.path.basename(p)), re.sub(r"\n[ \t]+", "\n  ", m.group(0).strip())[:2600])
