import sys; p=sys.argv[1]; s=open(p).read()
# Mode 0 palette base per layer dropped
s=s.replace("b->startpal  = mode == 0 ? bg << 5 : 0;","b->startpal  = 0;",1); open(p,'w').write(s)
