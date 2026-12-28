import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the fixed-colour table's key misses the fixed colour
a = 'return (uint32_t) k->fixed | (opf + 1) << 16 | ((k->bgall'
assert s.count(a) == 1, a
s=s.replace(a, 'return (opf + 1) << 16 | ((k->bgall', 1); open(p,"w").write(s)
