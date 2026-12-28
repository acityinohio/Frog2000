import sys; p=sys.argv[1]; s=open(p).read()
# pass-list memo key misses BG3 priority
a="const uint32_t key = layers | (PPU.BG3Priority ? 32 : 0) | 64 | mode2 << 7;"
assert a in s
s=s.replace(a,"const uint32_t key = layers | 64 | mode2 << 7;",1); open(p,"w").write(s)
