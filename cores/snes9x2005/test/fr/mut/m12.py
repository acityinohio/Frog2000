import sys; p=sys.argv[1]; s=open(p).read()
# add_h with the fixed colour halved too (0029: fr_lm_out's selection, both composes)
for n in "sl":
    a="fr_out_%sfadd_h)" % n
    assert s.count(a) == 1, a
    s=s.replace(a, "fr_out_%sadd_h)" % n)
open(p,'w').write(s)
