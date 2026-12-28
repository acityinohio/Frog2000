import sys, os; p=sys.argv[1]; s=open(p).read()
# fixed-colour table fast path taken over sub pixels
assert 'if (!zs && mm == FR_H && bw == FR_H)' in s
s=s.replace('if (!zs && mm == FR_H && bw == FR_H)','if (mm == FR_H && bw == FR_H)',1); open(p,"w").write(s)
