import sys; p=sys.argv[1]; s=open(p).read()
# slot setup key misses the name base
s=s.replace("PPU.BG [bg].SCBase | (uint32_t) PPU.BG [bg].NameBase << 16;","PPU.BG [bg].SCBase;",1); open(p,"w").write(s)
