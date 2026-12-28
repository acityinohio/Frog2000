import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M3b: fr_out_g7's one-colour backdrop swaps sub depth 0 and 1
rep('fr_engine.c', 'const uint32_t bd = (bw ? k->bp1 : k->bp0) & 0xffff', 'const uint32_t bd = (bw ? k->bp0 : k->bp1) & 0xffff', 0)
