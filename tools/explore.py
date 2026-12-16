"""Self-play with random traits: what every seat tried, held and reached is kept for learn.py.  usage: explore.py <matches> <first seed> <out.json> [weights=file]"""
import sys, json, random, subprocess
from concurrent.futures import ThreadPoolExecutor
from arena import W, BASE, EXE, SRC
RANGE = {"l2": [2], "l3": [4, 5, 6], "l4": [6, 7, 8, 9], "l5": [8, 9, 10, 11, 12], "l6": [10, 11, 12, 13, 30], "swap": [10, 20, 40, 80], "race": [0, 15, 40, 80], "pair": [15, 30, 60], "triple": [300, 900, 1500, 2500],
         "support": [100, 250, 400], "supportstar": [60, 110, 200], "wait": [90, 110, 140], "floor": [40, 55, 70, 85], "star": [0, 60, 150], "upgraded": [60, 120, 250], "cheap": [1, 2, 3], "lock": [110, 130, 170], "noise": [8, 20, 35], "supportmin": [200, 350, 500],
         "grow": [0, 100, 300, 600], "learned": [0, 1]}


def one(seed):
    r = random.Random(seed)
    tr = {p: {k: r.choice(v) for k, v in RANGE.items()} for p in range(1, 9)}
    q = subprocess.run([EXE, W + "/work", SRC, str(seed), "4200", *BASE, *["ai.%d.%s=%d" % (p, k, v) for p in tr for k, v in tr[p].items()], *EXTRA], capture_output=True)
    return seed, tr, [l for l in q.stdout.decode("utf-8", "replace").split("\n") if l[:5] in ("place", "round", "choic", "match")]


if __name__ == "__main__":
    EXTRA = [a for a in sys.argv[4:] if a.startswith("weights=")]
    n, first = int(sys.argv[1]), int(sys.argv[2])
    done = 0
    with ThreadPoolExecutor(8) as ex, open(sys.argv[3], "w", encoding="utf-8") as f:
        for r in ex.map(one, range(first, first + n)):
            f.write(json.dumps(r, ensure_ascii=False) + "\n"); f.flush(); done += 1
    print("matches", done)
