import sys, os; p=sys.argv[1]; s=open(p).read()
# OBJ window table limit off by one (4 spans taken, the table holds 3)
assert '   return k <= 3;\n}' in s
s=s.replace('   return k <= 3;\n}','   return k <= 4;\n}',1); open(p,"w").write(s)
