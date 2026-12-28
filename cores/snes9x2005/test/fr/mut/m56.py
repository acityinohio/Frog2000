import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: fr_out_tab uses the math table outside the sub colour window
a = '      else if (!bw)\n         FR_PUT4(o, cb, fw);'
assert s.count(a) == 1, a
s=s.replace(a, '      else if (!bw)\n         FR_PUT4(o, tb, fw);', 1); open(p,"w").write(s)
