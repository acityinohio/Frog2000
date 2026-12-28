import sys; p=sys.argv[1]; s=open(p).read()
# OBJ first-wins -> last-wins (C coverage ignored)
s=s.replace("t = (w + FR_L) & FR_H & ~c;  /* opaque and free","t = (w + FR_L) & FR_H;  /* opaque and free",1); open(p,'w').write(s)
