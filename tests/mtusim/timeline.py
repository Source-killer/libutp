import sys, re
# timeline.py PATH END_S < mtusim output: packet size (the floor) over time
# prints "t floor" steps, and with -a only the seconds spent > 16 bytes below PATH
args = [a for a in sys.argv[1:] if a != '-a']
path, end = int(args[0]), float(args[1])
steps = []
for l in sys.stdin:
    m = re.match(r'\s*([\d.]+)\s+.*MTU \[(\w[\w-]*)\] floor:(\d+)', l)
    if m:
        t, tag, floor = float(m.group(1)), m.group(2), int(m.group(3))
        if not steps or steps[-1][1] != floor:
            steps.append((t, floor, tag))
low = 0.0
for i, (t, f, _) in enumerate(steps):
    t2 = steps[i + 1][0] if i + 1 < len(steps) else end
    if f < path - 16: low += max(0.0, min(t2, end) - t)
if '-a' in sys.argv:
    print(f"{low:.0f}")
else:
    for t, f, tag in steps: print(f"{t:9.3f} {f} {tag}")
    print(f"low_s {low:.0f}")
