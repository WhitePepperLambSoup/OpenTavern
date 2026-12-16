"""Looks into the local pack.  pakls.py <pak> [name part]   lists entries;   pakls.py <pak> =<name>  prints a text entry"""
import sys
from thin import table, get
if __name__ == "__main__":
    f, d = table(sys.argv[1]); q = sys.argv[2] if len(sys.argv) > 2 else ""
    if q[:1] == "=": sys.stdout.write(get(f, d, q[1:]).decode("utf-8", "replace"))
    else:
        for k in d:
            if q.lower() in k.lower(): print(d[k][2], k)
