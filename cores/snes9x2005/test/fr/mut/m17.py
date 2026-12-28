import sys; p=sys.argv[1]; s=open(p).read()
# slot cache key ignores the fine scroll
s=s.replace("const uint32_t key = (HOffset & (b->t16 ? 0x3ff : 0x1ff))","const uint32_t key = (HOffset & (b->t16 ? 0x3f8 : 0x1f8))",1); open(p,'w').write(s)
