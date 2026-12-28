# SPDX-License-Identifier: MIT
import sys
# lcheck.py UNITS0 UNITS OFFS EXEC NEWUNITS FIRSTIDX : count exec movable units whose new offset (rel. to FIRST) differs from the plan
d=sys.argv
old=[]
for l in open(d[1]):
    a,s,sec,f=l.split(None,3); old.append((sec,f.strip()))
U={int(l.split()[0]):l.split() for l in open(d[2])}
off={int(l.split()[0]):int(l.split()[1],16) for l in open(d[3])}
ex=[int(l.split()[0]) for l in open(d[4])]
new={}
for l in open(d[5]):
    a,s,sec,f=l.split(None,3); new[(sec,f.strip())]=int(a,16)
first=int(d[6]); fb=new[old[first]]
bad=[]
for u in ex:
    if not int(U[u][4]) or U[u][5].startswith('*libc'): continue
    k=old[u]
    if (new[k]-fb-(off[u]-off[first]))%8192: bad.append((old[u][0],(new[k]-fb-(off[u]-off[first]))%8192))
print('exec',len(ex),'misplaced',len(bad),bad[:5])
