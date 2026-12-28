import sys, os; p=os.path.join(os.path.dirname(sys.argv[1]), 'fr_draw.h'); s=open(p).read()
# OBJ on both screens with different windows: the sub screen takes the main screen's (0035; before it such ranges were declined)
a='if (FR_RARE(k.sub && (mainl & subl & 0x10) && mkm [4] != mks [4]))'
assert a in s
s=s.replace(a,'if (0)',1); open(p,"w").write(s)
