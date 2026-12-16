"""Learns from self-play which traits and which cards help beyond what they cost.
usage: learn.py <weights out> <strength> <matches.jsonl> [more.jsonl ...] [prior=older.jsonl,...] [forget=name,...] [check=1]
prior: matches of an older version of the map; what they teach is the starting point that the new matches correct; forget: cards and choices for which that does not hold.
check: how well each way of learning foretells places of matches it has not seen.
A seat's final place is explained by its board in each round: number of copies of every card, next to what the board is worth,
life, tavern level and the round (all relative to the other seats of that match). What a card adds beyond those is its weight."""
import sys, json, collections
import numpy as np


def load(files):
    for f in files:
        for l in open(f, encoding="utf-8"):
            seed, tr, lines = json.loads(l)
            place, rounds, choices = {}, collections.defaultdict(dict), []
            for q in lines:
                a = q.rstrip("\r").split("\t")
                if a[0] == "place": place[int(a[2])] = int(a[1])
                elif a[0] == "round" and len(a) >= 8: rounds[int(a[1])][int(a[2])] = (int(a[3]), int(a[4]), int(a[5]), int(a[6]), [c for c in a[7].split(",") if c])
                elif a[0] == "choice": choices.append((int(a[1]), int(a[2]), a[3]))
            if len(place) == 8: yield seed, {int(p): t for p, t in tr.items()}, place, rounds, choices


def ridge(X, y, lam, groups):
    """coefficients and their errors; rows of one seat are not independent, so errors come from seat sums"""
    A = X.T @ X + np.diag(lam)
    inv = np.linalg.inv(A)
    b = inv @ (X.T @ y)
    r = (y - X @ b)[:, None] * X
    s = np.zeros((groups.max() + 1, X.shape[1]))
    np.add.at(s, groups, r)
    return b, np.sqrt(np.einsum("ij,jk,ki->i", inv, s.T @ s, inv))


def records(data, cnt, ch):
    """every board of every round after the first: what stood there, and the place in the end, both against the others of that match"""
    rows, ys, gr = [], [], []
    for m, (seed, tr, place, rounds, choices) in enumerate(data):
        for rd, st in rounds.items():
            if rd < 2: continue
            live = {p: v for p, v in st.items() if v[1] == 0 and v[0] > 0}
            if len(live) < 2: continue
            lv = {p: np.log(max(v[3], 300)) for p, v in live.items()}
            mean = lambda f: np.mean([f(p) for p in live])
            ml, mv, mt, mp = mean(lambda p: live[p][0]), mean(lambda p: lv[p]), mean(lambda p: live[p][2]), mean(lambda p: place[p])
            chosen = {p: [c for r, q, c in choices if q == p and r < rd] for p in live}
            for p, v in live.items():
                late = min(rd, 14) / 14
                z = {"#life": (v[0] - ml) / 30, "#life*late": (v[0] - ml) / 30 * late, "#value": (lv[p] - mv) * 2, "#value*late": (lv[p] - mv) * 2 * late, "#level": v[2] - mt, "#level*late": (v[2] - mt) * late}
                for c, n in collections.Counter(v[4]).items(): z[c] = min(n, 3) ** .5; cnt[c] += 1
                for c, n in collections.Counter(chosen[p]).items(): z["+" + c] = min(n, 3) ** .5; ch[c] += 1
                rows.append(z); ys.append(place[p] - mp); gr.append(m * 8 + p - 1)
    return rows, np.array(ys), np.array(gr)


def matrix(rows, names):
    at = {n: i for i, n in enumerate(names)}
    X = np.zeros((len(rows), len(names)))
    for i, z in enumerate(rows):
        for k, v in z.items(): X[i, at[k]] = v
    return X


def fit(X, y, gr, free, start=None):
    """start: card coefficients known before; what is learned here is the difference"""
    mu = X.mean(0)
    s = np.zeros(X.shape[1]) if start is None else np.where(free, 0, start)
    b, se = ridge(X - mu, y - (X - mu) @ s, np.where(free, 1.0, 400.0), gr)
    return b + s, se


if __name__ == "__main__":
    opt = dict(a.split("=", 1) for a in sys.argv[3:] if a.startswith(("prior=", "check=", "forget=")))
    out, strength, data = sys.argv[1], float(sys.argv[2]), list(load([a for a in sys.argv[3:] if not a.startswith(("prior=", "check=", "forget="))]))
    print("matches", len(data))
    # ---- traits
    seats = [(t, place[p]) for _, tr, place, _, _ in data for p, t in tr.items()]
    print("== traits: mean place by value (lower is better, error about %.2f for a third of the seats)" % (2.29 / np.sqrt(len(seats) / 3)))
    for k in (seats[0][0] if seats and seats[0][0] else {}):
        by = collections.defaultdict(list)
        for t, pl in seats: by[t.get(k, "-")].append(pl)
        print("  %-11s" % k, "  ".join("%s: %.2f" % (v, np.mean(by[v])) for v in sorted(by, key=str)))
    # ---- cards and choices
    cnt, ch = collections.Counter(), collections.Counter()
    rows, y, gr = records(data, cnt, ch)
    old = records(list(load(opt["prior"].split(","))), collections.Counter(), collections.Counter()) if "prior" in opt else None
    names = sorted({k for z in rows + (old[0] if old else []) for k in z})
    at = {n: i for i, n in enumerate(names)}
    free = np.array([n[0] == "#" for n in names])
    X, start = matrix(rows, names), None
    if old: start = fit(matrix(old[0], names), old[1], old[2], free)[0] * np.array([n.lstrip("+") not in opt.get("forget", "").split(",") for n in names])
    if "check" in opt:
        part, left = gr // 8 % 5, {}
        for k in range(5):
            a, o = part != k, part == k
            ways = {"nothing about cards": np.where(free, 1, 0), "new matches": 1}
            if old: ways.update({"old matches": 0, "both": 2})
            for w in ways:
                if w == "nothing about cards": b = np.zeros(len(names)); b[free] = fit(X[a][:, free], y[a], gr[a], free[free])[0]
                elif w == "old matches": b = start.copy(); s = np.where(free, 0, start); b[free] = fit(X[a][:, free], y[a] - (X[a] - X[a].mean(0)) @ s, gr[a], free[free])[0]
                else: b = fit(X[a], y[a], gr[a], free, start if w == "both" else None)[0]
                left[w] = left.get(w, 0) + (((y[o] - (X[o] - X[a].mean(0)) @ b)) ** 2).sum()
        for w in left: print("   unseen matches, %-20s explained %.2f%%" % (w, 100 * (1 - left[w] / (y ** 2).sum())))
    b, se = fit(X, y, gr, free, start)
    X = X - X.mean(0)
    print("== %d board records, %d cards, %d choices; explained %.1f%%" % (len(rows), len(cnt), len(ch), 100 * (1 - np.var(y - X @ b) / np.var(y))))
    for n in names:
        if n[0] == "#": print("  %-12s %+.3f +- %.3f" % (n, b[at[n]], se[at[n]]))
    for kind, pre, c in (("cards", "", cnt), ("choices", "+", ch)):
        l = sorted((b[at[pre + n]], se[at[pre + n]], c[n], n) for n in c)
        print("== best and worst %s (places gained per copy held, negative is good)" % kind)
        for q in l[:14] + [None] + l[-14:]: print("   ..." if q is None else "  %+.3f +- %.3f  %5d  %s" % q)
    # ---- weights: one place better is worth `strength` more; small evidence is already pulled towards nothing
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        for n in names:
            if n[0] == "#" or not n.lstrip("+"): continue
            w = float(np.clip(np.exp(-strength * b[at[n]]), .3, 3.3))
            f.write("%s\t%d\n" % (n.lstrip("+"), round(1000 * w)))
    print("written", out)
