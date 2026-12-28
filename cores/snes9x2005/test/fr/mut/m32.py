import sys, os; p=sys.argv[1]; s=open(p).read()
# main clip-to-black outside the colour window shows the backdrop instead of black
assert '            o16 [(x << 2) + j] = BLACK;' in s
s=s.replace('            o16 [(x << 2) + j] = BLACK;','            o16 [(x << 2) + j] = cols [0];',1); open(p,"w").write(s)
