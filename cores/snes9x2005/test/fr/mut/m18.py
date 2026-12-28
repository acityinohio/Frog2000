import sys; p=sys.argv[1]; s=open(p).read()
# tile conversion skipped for the last visited column (tile-cache state)
s=s.replace("      if (!bf)\n      {\n         BG.BitShift = b->bitshift;","      if (!bf && x + 8 >= 256)\n         bf = BLANK_TILE;\n      if (!bf)\n      {\n         BG.BitShift = b->bitshift;",1); open(p,'w').write(s)
