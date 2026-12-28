import sys; p=sys.argv[1]; s=open(p).read()
# 16x16 map: b1/b2 boundary 63 -> 64
s=s.replace("Tile = q > 63 ? b2 [(q >> 1) & 31] : b1 [q >> 1];","Tile = q > 64 ? b2 [(q >> 1) & 31] : b1 [q >> 1];",1); open(p,'w').write(s)
