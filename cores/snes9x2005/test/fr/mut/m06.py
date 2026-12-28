import sys; p=sys.argv[1]; s=open(p).read()
# 16x16 quirk: drop the ((Tile >> 14) ^ Quot) & 1 term's xor (r10: in fr_bg_build; the first copy is mode 2's
# fr_opt_col, which only FR_M2 builds draw)
a="(((Tile >> 14) ^ Quot) & 1)"
i=s.index("static void fr_bg_build"); j=s.index(a,i)
s=s[:j]+"((Quot) & 1)"+s[j+len(a):]; open(p,'w').write(s)
