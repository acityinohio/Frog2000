import sys, os; p=sys.argv[1]; s=open(p).read()
# a clip with a span starting at 0 treated as drawing everywhere
assert 'else if (cd->Left [i][w] == 0 && cd->Right [i][w] >= 256)' in s
s=s.replace('else if (cd->Left [i][w] == 0 && cd->Right [i][w] >= 256)','else if (cd->Left [i][w] == 0)',1); open(p,"w").write(s)
