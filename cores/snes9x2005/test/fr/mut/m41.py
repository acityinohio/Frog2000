import sys, os; p=sys.argv[1]; s=open(p).read()
# empty clip (every span empty) treated as no clip
assert '   return e == n ? 2 : 0;' in s
s=s.replace('   return e == n ? 2 : 0;','   return e == n ? 1 : 0;',1); open(p,"w").write(s)
