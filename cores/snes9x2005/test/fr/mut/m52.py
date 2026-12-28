import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# r11: OBJ-only math swaps the sub-screen and fixed-colour operations
a = 'fr_obj_fix(out, &k, lo, hi, opf, ops);'
assert s.count(a) == 1, a
s=s.replace(a, 'fr_obj_fix(out, &k, lo, hi, ops, opf);', 1); open(p,"w").write(s)
