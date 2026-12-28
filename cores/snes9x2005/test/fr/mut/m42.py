import sys, os; p=sys.argv[1]; s=open(p).read()
# slot check skips the last visited column
assert '   for (i = 0; i < n; i++, Quot++)\n   {\n      uint32_t Tile, T, want;' in s
s=s.replace('   for (i = 0; i < n; i++, Quot++)\n   {\n      uint32_t Tile, T, want;','   for (i = 0; i + 1 < n; i++, Quot++)\n   {\n      uint32_t Tile, T, want;',1); open(p,"w").write(s)
