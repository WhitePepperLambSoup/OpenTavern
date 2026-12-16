"""Several kinds of computer players in the same matches, seats mixed anew each time: mean place of every kind and the differences, with errors.
usage: league.py <matches> <first seed> <out.jsonl> "name: key=value key=value" "name: ..." [weights=file] [weights2=file ...] [show=1]
The number of kinds has to divide 8, or a name says how many seats it gets: "name*2: ...", 8 in all. out.jsonl is in the form explore.py writes, learn.py can read it. show=1: only count what is in out.jsonl."""
import sys, json, random, subprocess, os
from concurrent.futures import ThreadPoolExecutor
from arena import W, BASE, EXE, SRC
MAIN = os.environ.get("TAVERN_WORK", W + "/work")


def seats(seed, names):
    l = [n for n in names for _ in range(SEATS.get(n, 8 // len(names)))]
    random.Random(seed * 13 + 5).shuffle(l)
    return dict(zip(range(1, 9), l))


def one(seed):
    at = seats(seed, list(KINDS))
    opt = ["ai.%d.%s" % (p, t) for p in at for t in KINDS[at[p]]]
    if any(t == "smart=0" for k in KINDS.values() for t in k): opt.append("ai.mapai=1")
    q = subprocess.run([EXE, MAIN, SRC, str(seed), "4200", *BASE, *opt, *EXTRA], capture_output=True, creationflags=0x4000)
    return seed, {p: {"kind": k} for p, k in at.items()}, [l for l in q.stdout.decode("utf-8", "replace").split("\n") if l[:5] in ("place", "round", "choic", "match", "error")]


def table(file):
    got = []
    for l in open(file, encoding="utf-8"):
        seed, tr, lines = json.loads(l)
        place = {a[2]: int(a[1]) for a in (q.rstrip("\r").split("\t") for q in lines) if a[0] == "place"}
        if len(place) == 8: got.append({k: [place[p] for p in place if tr[p]["kind"] == k] for k in {t["kind"] for t in tr.values()}})
    def say(v):
        m = sum(v) / len(v)
        return m, (sum((x - m) ** 2 for x in v) / max(1, len(v) - 1) / len(v)) ** .5
    names = sorted(got[0], key=lambda k: say([sum(g[k]) / len(g[k]) for g in got])[0])
    print("%d matches" % len(got))
    for k in names:
        al = [x for g in got for x in g[k]]
        print("  %-14s mean place %.2f +- %.2f   first %2.0f%%  top half %2.0f%%  last %2.0f%%" % (k, *say([sum(g[k]) / len(g[k]) for g in got]), *(100 * sum(c(x) for x in al) / len(al) for c in (lambda x: x == 1, lambda x: x <= 4, lambda x: x == 8))))
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            m, s = say([sum(g[b]) / len(g[b]) - sum(g[a]) / len(g[a]) for g in got])
            print("  %-14s better than %-14s by %.2f +- %.2f places (%.1f times the error)" % (a, b, m, s, m / max(s, 1e-9)))


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    KINDS = {a.split(":", 1)[0].split("*")[0]: a.split(":", 1)[1].split() for a in sys.argv[4:] if ":" in a and not a.startswith(("weights", "net"))}        # learned=2 in a kind: it knows weights2
    SEATS = {a.split("*")[0]: int(a.split("*")[1].split(":")[0]) for a in sys.argv[4:] if "*" in a.split(":")[0]}
    EXTRA = [a for a in sys.argv[4:] if a.startswith(("weights", "net"))]
    if "show=1" not in sys.argv:
        with ThreadPoolExecutor(8) as ex, open(sys.argv[3], "a", encoding="utf-8") as f:
            for r in ex.map(one, range(int(sys.argv[2]), int(sys.argv[2]) + int(sys.argv[1]))): f.write(json.dumps(r, ensure_ascii=False) + "\n"); f.flush()
    table(sys.argv[3])
