"""Who uses a data entry: follows references upwards (effects, behaviours, abilities, weapons, units).

usage: python whouses.py [-d depth] id [id ...]
"""
import collections, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import merged as M

KINDS = ("effect", "behavior", "abil", "weapon", "unit")
NOT = {"Button", "LayoutButtons", "CmdButtonArray", "Name", "EditorCategories", "Face", "Icon", "Placeholder", "CursorEffect", "InfoTooltipPriority", "AINotifyEffect", "AffectedUnitArray", "LeaderAlias", "HotkeyAlias", "SelectAlias", "SubgroupAlias", "Cost", "Marker", "ProducedUnitArray"}


def index():
    r = collections.defaultdict(set)
    for (k, i), l in M.load().items():
        if k not in KINDS: continue
        for e in l:
            for x in e.iter():
                if x is e or x.tag in NOT: continue
                for a, v in x.attrib.items():
                    if a not in ("index", "removed"): r[str(v).lower()].add((k, i, x.tag))
    return r


if __name__ == "__main__":
    a, depth = sys.argv[1:], 4
    if a[0] == "-d": depth, a = int(a[1]), a[2:]
    r = index()

    def up(n, d, seen):
        for k, i, t in sorted(r.get(n, ())):
            print("  " * d + "<- %s %s (%s)" % (k, i, t))
            if i not in seen and d < depth and k != "unit": seen.add(i); up(i, d + 1, seen)
    for n in a:
        print(n)
        up(n.lower(), 1, {n.lower()})
