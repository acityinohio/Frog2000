import sys; p=sys.argv[1]; s=open(p).read()
# slot setup key misses the BG tile size
s=s.replace("PPU.BG [bg].SCSize | PPU.BG [bg].BGSize << 4 |","PPU.BG [bg].SCSize |",1); open(p,"w").write(s)
