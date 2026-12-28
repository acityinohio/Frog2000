import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M5: SetupOBJ's sentinel left out on lines with 31 sprites
rep('gfx.c', '            if (n < 32)\n               L->OBJ[n].Sprite = -1;', '            if (n < 31)\n               L->OBJ[n].Sprite = -1;', 0)
