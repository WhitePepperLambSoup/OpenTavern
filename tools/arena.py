"""Plays many practice matches at once and compares two kinds of computer players.
usage: arena.py <matches> <first seed> "<traits of A>" "<traits of B>" [weights=file] [weights2=file, used by players with learned=2] [save=file]     traits: key=value key=value"""
import subprocess, sys, os, random, collections, json
from concurrent.futures import ThreadPoolExecutor
W = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE, SRC = os.environ.get("ARENA_EXE", W + "/work/arena.exe"), os.environ.get("ARENA_SRC", W + "/src")      # a frozen copy can play while the engine is being changed
BASE = ["1=0001", "2=0001", "3=0002", "4=0002", "5=0001", "6=0001", "7=0001"]


def play(seed, a, b, extra=()):
    """Four seats play by A, four by B. Returns (seats of A, places by seat, report lines)."""
    seats = random.Random(seed * 7 + 1).sample(range(1, 9), 4)
    opt = ["ai.%d.%s" % (p, t) for p in range(1, 9) for t in (a if p in seats else b)]
    if any(t == "smart=0" for t in a + b): opt.append("ai.mapai=1")
    r = subprocess.run([EXE, W + "/work", SRC, str(seed), "4200", *BASE, *opt, *extra], capture_output=True, timeout=1500)
    lines = r.stdout.decode("utf-8", "replace").split("\n")
    place = {int(l.split("\t")[2]): int(l.split("\t")[1]) for l in lines if l.startswith("place\t")}
    return seats, place, lines


def duel(n, first, a, b, extra=(), jobs=8, keep=None):
    with ThreadPoolExecutor(jobs) as ex: res = list(ex.map(lambda s: play(s, a, b, extra), range(first, first + n)))
    good = [r for r in res if len(r[1]) == 8]
    if keep is not None: keep += good
    pa = [r[1][p] for r in good for p in r[0]]
    m = sum(pa) / max(1, len(pa))
    # spread of the match means, for an honest error bar
    ms = [sum(r[1][p] for p in r[0]) / 4 for r in good]
    sd = (sum((x - m) ** 2 for x in ms) / max(1, len(ms) - 1)) ** .5 / max(1, len(ms)) ** .5
    return m, 9 - m, sd, len(good), sum(x == 1 for x in pa), sum(x <= 4 for x in pa) / max(1, len(pa))


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    n, first, a, b = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3].split(), sys.argv[4].split()
    extra = [x for x in sys.argv[5:] if x.startswith("weights")]
    keep = []
    m, o, sd, good, wins, top = duel(n, first, a, b, extra, keep=keep)
    print("A: mean place %.2f, B: %.2f (+-%.2f), matches %d of %d, A wins %d, A in the top half %.0f%%" % (m, o, sd, good, n, wins, top * 100))
    for x in sys.argv[5:]:
        if x.startswith("save="): json.dump(keep, open(x[5:], "w", encoding="utf-8"), ensure_ascii=False)
