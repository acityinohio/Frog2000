import sys, os; p=sys.argv[1]; s=open(p).read()
# slot check ignores the tile-cache flags (map entries only): a rewritten tile keeps its stale converted data
assert 'if (Tile != sl->map [i] || buffered [(base + (T & 0x3ff)) & mask] != want)' in s
s=s.replace('if (Tile != sl->map [i] || buffered [(base + (T & 0x3ff)) & mask] != want)','if (Tile != sl->map [i])',1); open(p,"w").write(s)
