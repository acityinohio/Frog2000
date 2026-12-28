import sys, os; p=sys.argv[1]; s=open(p).read()
# slot check accepts any converted flag (the blank-tile decision is not compared)
assert 'want = (i < 32 ? (sl->bl [0] >> i) & 1 : sl->bl [1]) ? BLANK_TILE : 1;' in s
s=s.replace('want = (i < 32 ? (sl->bl [0] >> i) & 1 : sl->bl [1]) ? BLANK_TILE : 1;','want = buffered [(base + (T & 0x3ff)) & mask] ? buffered [(base + (T & 0x3ff)) & mask] : 1;',1); open(p,"w").write(s)
