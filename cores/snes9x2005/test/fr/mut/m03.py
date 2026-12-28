import sys; p=sys.argv[1]; s=open(p).read()
# priority bit of the class from T instead of Tile
s=s.replace("c = ((Tile & 0x2000) >> 11) | ((T >> 14) & 3);","c = ((T & 0x2000) >> 11) | ((T >> 14) & 3);",1); open(p,'w').write(s)
