import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: fr_paint_opt paints both priorities
a = 'if ((k ^ want) & 0xfc)'
assert s.count(a) == 1, a
s=s.replace(a, 'if ((k ^ want) & 0xf8)', 1); open(p,"w").write(s)
