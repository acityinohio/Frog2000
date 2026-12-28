import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the cross-band column check skips the map entry
a = 'if (*c->mp != c->tile || buffered'
assert s.count(a) == 1, a
s=s.replace(a, 'if (buffered', 1); open(p,"w").write(s)
