import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the OBJ math range starts one word late
a = '         *plo = x;\n'
assert s.count(a) == 1, a
s=s.replace(a, '         *plo = x + 4;\n', 1); open(p,"w").write(s)
