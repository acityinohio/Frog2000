import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# sub screen not drawn for clip-to-black alone (k.c0 left out)
assert 'k.sub = subl && (bdmath || bgmath || objmath || k.c0);' in s
s=s.replace('k.sub = subl && (bdmath || bgmath || objmath || k.c0);','k.sub = subl && (bdmath || bgmath || objmath);',1); open(p,"w").write(s)
