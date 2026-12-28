import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: a continued column steps its row pointer down also for V_FLIP
a = 'c->p += (k & 2) ? -8 : 8;'
assert s.count(a) == 1, a
s=s.replace(a, 'c->p += 8;', 1); open(p,"w").write(s)
