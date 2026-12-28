import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: a palette change keeps the fixed-colour table
a = '   fr_g.s.tfkey = 0;\n   fr_g.s.tikey = 0;\n}'
assert s.count(a) == 1, a
s=s.replace(a, '   fr_g.s.tfkey = 0;\n}', 1); open(p,"w").write(s)
