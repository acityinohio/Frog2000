import sys, os; p=sys.argv[1]; d=os.path.dirname(p)
def rep(f, a, b, nth=0):
    f=os.path.join(d, f); s=open(f).read(); n=s.count(a)
    assert n >= nth + 1 and (nth or n == 1), (n, a)
    i=-1
    for _ in range(nth + 1): i=s.index(a, i + 1)
    s=s[:i]+b+s[i+len(a):]; open(f,"w").write(s)
# r12 M3: direct colour ($2130 bit 0) taken in mode 7 (BG1 drawn from ScreenColors, not DirectColourMaps)
rep('fr_engine.c', 'if ((GFX.r2130 & 1) || ((Memory.FillRAM [0x2133] & 0x40)', 'if ((0) || ((Memory.FillRAM [0x2133] & 0x40)', 0)
