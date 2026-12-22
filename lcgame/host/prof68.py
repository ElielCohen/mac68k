"""Prints the per-function table from the files prof68.sh leaves (prof.syms, prof.counts)."""
import bisect, sys
syms = sorted((int(a, 16), n) for a, n in (l.split() for l in open("prof.syms")))
addrs = [a for a, _ in syms]
tot = {}
for l in open("prof.counts"):
    a, c = l.split()
    try: a = int(a, 16)
    except ValueError: continue
    i = bisect.bisect_right(addrs, a) - 1
    n = syms[i][1] if i >= 0 else "?"
    tot[n] = tot.get(n, 0) + int(c)
tot.pop("main", None)
s = sum(tot.values())
print("%8d  instructions per frame (benchmark loop left out)" % (s / 10))
for n, c in sorted(tot.items(), key=lambda x: -x[1])[:int(sys.argv[1]) if len(sys.argv) > 1 else 14]:
    print("%8d  %4.1f%%  %s" % (c / 10, 100.0 * c / s, n))
