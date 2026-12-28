import sys; p=sys.argv[1]; s=open(p).read()
# t2 memo not remade when ScreenColors change (only the op is compared)
s=s.replace("d |= (a [i] ^ b [i]) | (a [i + 1] ^ b [i + 1]) | (a [i + 2] ^ b [i + 2]) | (a [i + 3] ^ b [i + 3]);","d |= 0;",1); open(p,'w').write(s)
