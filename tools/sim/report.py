import os
import sys, collections
exec(open(os.environ['SIM'] + '/prof/unwind.py').read())
print('samples', n)
for title, c, k in (('self', selfc, 30), ('inclusive', incl, 60)):
    print('---', title)
    for f, v in c.most_common(k): print('%5.1f%% %s' % (100 * v / n, f))
for target in sys.argv[2:]:
    c = collections.Counter(); m = 0
    for ch in stacks:
        hit = next((i for i, x in enumerate(ch) if x.startswith(target)), None)
        if hit is None: continue
        m += 1; c[' < '.join(ch[hit:hit + 7])] += 1
    print('=== callers of', target, '%.1f%%' % (100 * m / n))
    for k, v in c.most_common(10): print('  %4.1f%% %s' % (100 * v / n, k))
