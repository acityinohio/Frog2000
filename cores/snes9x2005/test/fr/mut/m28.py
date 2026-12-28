import sys, os; p=sys.argv[1]; s=open(p).read()
# slots from earlier bands never checked against VRAM
assert 'if (sl->ep == fr_ep || fr_slot_ok(b, sl))' in s
s=s.replace('if (sl->ep == fr_ep || fr_slot_ok(b, sl))','if (1)',1); open(p,"w").write(s)
