import sys, re, statistics as st
from collections import defaultdict
# sum.py <runs.txt>...: per label|scenario|loss: medians and counts
g = defaultdict(list)
for f in sys.argv[1:]:
    for l in open(f):
        lab, sc, loss, seed, line = l.rstrip('\n').split('|')
        d = dict(re.findall(r'(\w+):(-?\d+)', line))
        g[(sc, loss, lab)].append({k: int(v) for k, v in d.items()})
path = {'-u 1472 -p 1500': 1472, '-u 1472 -p 1400': 1372, '-u 8972 -p 1500 -i': 1472}
print('| scenario | loss | build | probes (median) | runs with untracked probe | untracked total | first DONE low (>16 B) | last DONE low (>16 B) | first DONE ms (median) |')
print('|---|---|---|---|---|---|---|---|---|')
for (sc, loss, lab), rs in sorted(g.items()):
    p = path[sc]
    print(f"| {sc} | {loss} | {lab} | {st.median(r['probes'] for r in rs):.0f} | {sum(r['untracked']>0 for r in rs)}/{len(rs)} | {sum(r['untracked'] for r in rs)} | {sum(0<=r['done_floor']<p-16 for r in rs)} | {sum(0<=r['last_floor']<p-16 for r in rs)} | {st.median(r['done_ms'] for r in rs):.0f} |")
