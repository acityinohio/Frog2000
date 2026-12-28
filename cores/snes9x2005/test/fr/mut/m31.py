import sys, os; p=sys.argv[1]; s=open(p).read()
# OBJ window table read as the union of its spans (Value ignored)
assert 'if (Windows [j].Value && r > l)' in s
s=s.replace('if (Windows [j].Value && r > l)','if (j + 1 < k && r > l)',1); open(p,"w").write(s)
