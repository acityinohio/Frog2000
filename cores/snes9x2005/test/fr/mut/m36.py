import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# bdnone without the back == 0 condition
assert 'k.bdnone = k.c0 && bdmath && k.bdop == 0 && k.back == 0;' in s
s=s.replace('k.bdnone = k.c0 && bdmath && k.bdop == 0 && k.back == 0;','k.bdnone = k.c0 && bdmath && k.bdop == 0;',1); open(p,"w").write(s)
