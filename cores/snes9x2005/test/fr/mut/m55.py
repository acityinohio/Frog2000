import sys, os; p=sys.argv[1]; p=p.replace("fr_engine.c", "fr_draw.h"); s=open(p).read()
# r11: OBJ-only math is taken with backdrop math
a = 'objonly = m2 != 2 && gen && !bgmath && !bdmath && !k.c0;'   # r12: mode 7 lines excluded
assert s.count(a) == 1, a
s=s.replace(a, 'objonly = m2 != 2 && gen && !bgmath && !k.c0;', 1); open(p,"w").write(s)
