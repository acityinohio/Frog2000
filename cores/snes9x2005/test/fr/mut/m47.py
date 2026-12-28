import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the cross-band column check skips the tile-cache flag
a = ' || buffered [c->tn] != (c->cls == 0xff ? BLANK_TILE : 1))'
assert s.count(a) == 1, a
s=s.replace(a, ')', 1); open(p,"w").write(s)
