import sys, os; p=sys.argv[1]; s=open(p).read()
# add backdrop of colour 0 inside the colour window not skipped (bdnone ignored)
assert '   if (!in || k->bdnone)' in s
s=s.replace('   if (!in || k->bdnone)','   if (!in)',1); open(p,"w").write(s)
