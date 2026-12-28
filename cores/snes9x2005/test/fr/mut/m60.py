import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: a continued column's priority is not collected
a = '               c->p += (k & 2) ? -8 : 8;\n               pri |= 1u << (k >> 2);'
assert s.count(a) == 1, a
s=s.replace(a, '               c->p += (k & 2) ? -8 : 8;', 1); open(p,"w").write(s)
