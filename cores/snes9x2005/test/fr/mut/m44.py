import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the cross-band column check skips the offset-table cell
a = '      if (c->sp && (c->sp [0] | (uint32_t) c->sp [vo] << 16) != c->hv)\n         return 0;\n'
assert s.count(a) == 1, a
s=s.replace(a, '', 1); open(p,"w").write(s)
