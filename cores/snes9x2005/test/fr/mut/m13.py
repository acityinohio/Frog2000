import sys; p=sys.argv[1]; s=open(p).read()
# OBJ palettes >= 4 rule: all OBJ palettes get math
s=s.replace("mm = k->objmath ? fw & (fw << 1) & FR_H : 0;","mm = k->objmath ? fw & FR_H : 0;",1); open(p,'w').write(s)
