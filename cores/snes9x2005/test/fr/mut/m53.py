import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: OBJ-only math ignores the sub colour window
a = '            else if (b)\n               c = fr_op(opf, c, k->fixed);\n            out [px] = c;'
assert s.count(a) == 1, a
s=s.replace(a, '            else\n               c = fr_op(opf, c, k->fixed);\n            out [px] = c;', 1); open(p,"w").write(s)
