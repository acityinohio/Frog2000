import sys; p=sys.argv[1]; s=open(p).read()
# vflip row direction
s=s.replace("const int32_t r = (cls & 2) ? -(int32_t) row : (int32_t) row;","const int32_t r = (int32_t) row;",1); open(p,'w').write(s)
