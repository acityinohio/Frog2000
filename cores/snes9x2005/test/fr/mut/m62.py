import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# r11: the sparse-clause count reads the columns of mode 2 layers that are not drawn (the bug the first r11 frdiff found)
a = '            if (!(bgs & (1u << n)))\n               ;\n            else if (m2)'
assert s.count(a) == 1, a
s=s.replace(a, '            if (m2)', 1)
a = '            else\n               cnt += sl [n]->start [8];'
assert s.count(a) == 1, a
s=s.replace(a, '            else if (bgs & (1u << n))\n               cnt += sl [n]->start [8];', 1); open(p,"w").write(s)
