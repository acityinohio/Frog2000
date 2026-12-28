import sys, os; p=sys.argv[1]; s=open(p).read()
# BG window mask span one pixel short at its right edge
assert '         if (r > l)\n            memset(m + FR_PAD + l, 0xff, r - l);' in s
s=s.replace('         if (r > l)\n            memset(m + FR_PAD + l, 0xff, r - l);','         if (r > l + 1)\n            memset(m + FR_PAD + l, 0xff, r - l - 1);',1); open(p,"w").write(s)
