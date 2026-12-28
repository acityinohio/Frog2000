import sys, os; p=sys.argv[1]; s=open(p).read()
# fixed-colour table keyed on the colour only (not the operation)
assert 'const uint32_t key = (uint32_t) k->fixed | (opf + 1) << 16;' in s
s=s.replace('const uint32_t key = (uint32_t) k->fixed | (opf + 1) << 16;','const uint32_t key = (uint32_t) k->fixed | 1 << 16;',1); open(p,"w").write(s)
