import sys; p=sys.argv[1]; s=open(p).read()
# colour memo trusted although ScreenColors changed this frame (IPPU.ColorsChanged ignored)
a="   if (!IPPU.ColorsChanged && fr_t2ok)\n      return;"
assert a in s
s=s.replace(a,"   if (fr_t2ok)\n      return;",1); open(p,"w").write(s)
