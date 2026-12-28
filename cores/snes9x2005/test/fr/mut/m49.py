import sys, os; p=sys.argv[1]; s=open(p).read()
# r11: the column continuation ignores BG3's horizontal offset
a = 'oc->lv == LineV &&\n       oc->h3 == HOff && '
assert s.count(a) == 1, a
s=s.replace(a, 'oc->lv == LineV &&\n       ', 1); open(p,"w").write(s)
