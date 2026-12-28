import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M3: the fused line leaves out OBJ priority 1
rep('fr_engine.c', '   for (kk = 1; kk < 4; kk++)\n      if (fr_obj.any & (1u << kk))\n      {\n         /* lanes FR_PAD', '   for (kk = 2; kk < 4; kk++)\n      if (fr_obj.any & (1u << kk))\n      {\n         /* lanes FR_PAD', 0)
