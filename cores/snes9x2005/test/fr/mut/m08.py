import sys; p=sys.argv[1]; s=open(p).read()
# a non-blank column (Quot & 31 == 13) dropped as if its tile were blank (r10: fr_bg_build's blank branch)
a="      if (bf == BLANK_TILE)\n      {\n         if (nv < 32)"
assert s.count(a)==1
s=s.replace(a,"      if (bf == BLANK_TILE || (Quot & 31) == 13)\n      {\n         if (nv < 32)",1); open(p,'w').write(s)
