import sys; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# sub-screen cover skip also used with layer math (S read where F filled)
a="fr_screen(fr_a.S, NULL, ps, np_sub, sl, row, 0, cov, ws ? mks : NULL);"
assert a in s
s=s.replace(a,"fr_screen(fr_a.S, NULL, ps, np_sub, sl, row, 0, 1, ws ? mks : NULL);",1); open(p,'w').write(s)
