import sys, os; p=sys.argv[1]; s=open(p).read()
# slot check ignores the map entries (tile-cache flags only)
assert 'if (Tile != sl->map [i] || buffered [(base + (T & 0x3ff)) & mask] != want)' in s
s=s.replace('if (Tile != sl->map [i] || buffered [(base + (T & 0x3ff)) & mask] != want)','if (buffered [(base + (T & 0x3ff)) & mask] != want)',1); open(p,"w").write(s)
