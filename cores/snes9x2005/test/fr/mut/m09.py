import sys; p=sys.argv[1]; s=open(p).read()
# palette mask off by one bit
s=s.replace("tmp [n].pal = (((((T >> 10) & palmask)","tmp [n].pal = (((((T >> 10) & (palmask >> 1))",1); open(p,'w').write(s)
