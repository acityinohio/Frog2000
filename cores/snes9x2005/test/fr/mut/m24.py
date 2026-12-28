import sys; p=sys.argv[1]; s=open(p).read()
# H_FLIP byte reversal: byte 0 lands in lane 2 instead of lane 3
s=s.replace('"ins %0, %2, 24, 8', '"ins %0, %2, 16, 8', 1); open(p,"w").write(s)
