import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# r11: the fixed-colour table's backdrop is the plain backdrop
a = 'fr_g.s.ti [0] = k.bdf;'
assert s.count(a) == 1, a
s=s.replace(a, 'fr_g.s.ti [0] = k.back;', 1); open(p,"w").write(s)
