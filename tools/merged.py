"""Prints data entries merged over all layers, one line each, following effect/behaviour links.  usage: python merged.py [-d depth] [-k kind] id ..."""
import re, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import entry
import xml.etree.ElementTree as ET
KINDS = {"abil": "CAbil", "effect": "CEffect", "behavior": "CBehavior", "weapon": "CWeapon", "unit": "CUnit", "validator": "CValidator", "upgrade": "CUpgrade", "mover": "CMover", "requirement": "CRequirement", "targetsort": "CTargetSort", "actor": "CActor"}
DROP = {"EditorCategories", "Name", "Tooltip", "InfoIcon", "Icon", "AlertIcon", "Alignment", "InfoFlags", "DisplayDuration", "CmdButtonArray", "OrderArray", "InfoTooltipPriority", "DisplayEffect", "Tip", "DisplayName", "CardLayouts", "Description", "Race", "Mob", "ScoreMake", "ScoreKill", "ScoreResult", "TechAliasArray", "GlossaryCategory", "GlossaryPriority", "GlossaryStrongArray", "GlossaryWeakArray", "Fidget", "SubgroupPriority", "MinimapRadius", "InnerRadius", "HotkeyCategory", "EditorFlags", "ResultFailed", "Sight", "DeathRevealRadius", "CostCategory", "CostResource", "Food", "AIEvalFactor", "DefaultError", "Description", "HotkeyAlias", "SelectAlias", "SubgroupAlias", "LeaderAlias", "TacticalAI", "AINotifyEffect"}


def load():
    m = {}
    for d, p in entry.files():
        try: r = ET.fromstring(re.sub(r"<\?const[^>]*\?>", "", open(p, encoding="utf-8-sig", errors="replace").read()))
        except ET.ParseError: continue
        for e in r:
            i = e.get("id")
            if not i or not e.tag.startswith("C"): continue
            k = next((k for k, c in KINDS.items() if e.tag.startswith(c)), None)
            if not k: continue
            m.setdefault((k, i.lower()), []).append(e)
    return m


def text(x):
    a = {k: v for k, v in x.attrib.items()}
    s = x.tag + ("[" + a.pop("index") + "]" if "index" in a else "")
    if list(a) in (["value"], ["Value"], ["Link"]): s += "=" + next(iter(a.values()))
    elif a: s += "(" + " ".join("%s=%s" % k for k in a.items()) + ")"
    if len(x): s += "{" + "; ".join(text(c) for c in x) + "}"
    return s


def show(m, k, i, depth, seen, ind=0):
    if (k, i.lower()) in seen or (k, i.lower()) not in m: return
    seen.add((k, i.lower()))
    l = m[(k, i.lower())]
    al = [x for e in l for x in e if x.tag not in DROP]
    print("  " * ind + "%s %s%s: " % (l[0].tag, i, " <" + l[0].get("parent") + ">" if l[0].get("parent") else "") + "; ".join(text(x) for x in al)[:1500])
    if l[0].get("parent"): show(m, k, l[0].get("parent"), depth, seen, ind + 1)
    if depth <= 0: return
    vals = []
    for x in al:
        for y in x.iter(): vals += [v for v in y.attrib.values()]
    for v in vals:
        v = v.replace("##id##", i)
        for kk in ("effect", "behavior", "validator", "weapon", "mover", "targetsort"):
            if (kk, v.lower()) in m and len(v) > 3 and v not in ("Target", "Caster", "Source", "Player", "Life", "Unknown"): show(m, kk, v, depth - 1, seen, ind + 1)


if __name__ == "__main__":
    a, depth, kind = sys.argv[1:], 2, None
    if "-d" in a: i = a.index("-d"); depth = int(a[i + 1]); del a[i:i + 2]
    if "-k" in a: i = a.index("-k"); kind = a[i + 1]; del a[i:i + 2]
    m = load()
    for x in a:
        for k in ([kind] if kind else KINDS): show(m, k, x, depth, set())
        print()
