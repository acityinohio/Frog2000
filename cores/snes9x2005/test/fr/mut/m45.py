import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the cross-band column check compares only the H word of the offset-table cell
a = '(c->sp [0] | (uint32_t) c->sp [vo] << 16) != c->hv'
assert s.count(a) == 1, a
s=s.replace(a, 'c->sp [0] != (c->hv & 0xffff)', 1); open(p,"w").write(s)
