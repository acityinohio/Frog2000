import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M3: OBJ priority 0 painted over BG1 instead of under it
rep('fr_engine.c', '            fr_obj_under(L, 0);', '            fr_obj_paint(L, 0);', 0)
rep('fr_engine.c', 'fr_m7_mpaint(L, ML, 0, layers & 1, objm);', 'fr_m7_mpaint(L, ML, 0, 0, objm);', 0)
