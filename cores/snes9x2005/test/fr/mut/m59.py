import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: fr_out_tab ignores the per-pixel math flags of a mixed line
a = '         bw &= ~(z & ~fw & ~*M);'
assert s.count(a) == 1, a
s=s.replace(a, '         (void) z;', 1); open(p,"w").write(s)
