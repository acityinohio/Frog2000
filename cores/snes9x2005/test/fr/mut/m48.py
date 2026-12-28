import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: a layer's base or size change keeps its mode 2 columns
a = '   fr_g.s.oc [bg & 1].ep = 0; /* r11'
assert s.count(a) == 1, a
s=s.replace(a, '   (void) 0; /* r11', 1); open(p,"w").write(s)
