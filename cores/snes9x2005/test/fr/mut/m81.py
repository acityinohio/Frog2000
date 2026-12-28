import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M5: SetupOBJ's first run reaches line 239
rep('gfx.c', '(Y0 + H < SNES_HEIGHT_EXTENDED ? Y0 + H : SNES_HEIGHT_EXTENDED)', '(Y0 + H < SNES_HEIGHT_EXTENDED + 1 ? Y0 + H : SNES_HEIGHT_EXTENDED + 1)', 0)
