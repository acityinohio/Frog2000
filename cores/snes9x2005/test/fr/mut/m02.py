import sys; p=sys.argv[1]; s=open(p).read()
# BG3 priority: BG3/1 not moved last (z 17 -> z 6 order)
s=s.replace("FR_PE(4, 3) << 20 | FR_PE(2, 1) << 25","FR_PE(2, 1) << 20 | FR_PE(4, 3) << 25",1); open(p,'w').write(s)
