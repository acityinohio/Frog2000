import sys; p=sys.argv[1]; s=open(p).read()
# fully-opaque word test looks at lane 0 only
s=s.replace("#define FR_FULL(v) (!((((v) - 0x01010101u) & ~(v)) & FR_H))","#define FR_FULL(v) (((v) & 0xff) != 0)",1); open(p,"w").write(s)
