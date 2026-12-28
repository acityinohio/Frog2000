import sys; p=sys.argv[1]; s=open(p).read()
# OBJ tile budget off by one
s=s.replace("if (X < -7 || --t < 0 || X == 256)","if (X < -7 || --t < -1 || X == 256)",1); open(p,'w').write(s)
