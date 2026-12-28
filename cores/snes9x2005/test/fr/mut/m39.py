import sys, os; p=sys.argv[1]; s=open(p).read()
# palette change keeps the fixed-colour table
assert '   fr_g.s.t2op = 0;\n   fr_g.s.tfkey = 0;' in s
s=s.replace('   fr_g.s.t2op = 0;\n   fr_g.s.tfkey = 0;','   fr_g.s.t2op = 0;',1); open(p,"w").write(s)
