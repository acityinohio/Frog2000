# SPDX-License-Identifier: MIT
import sys
# realize.py UNITS OFFS EXEC FIRSTIDX > order : ld section-ordering file realising unit offsets
# (mod 8192, relative to unit FIRSTIDX, which is placed first; it must have the largest alignment)
# Round 5: executed units of 4 KiB and more are placed right after it, largest first, while the pool of
# unexecuted filler sections is still full (gsu_run could end up last, with no exact filling left).
units={}; order0=[]
for l in open(sys.argv[1]):
    p=l.split()
    i,a,s,al,mv,pat=int(p[0]),int(p[1],16),int(p[2],16),int(p[3]),int(p[4]),p[5]
    if pat.startswith('*libc.a'): mv=0
    units[i]=(a,s,al,mv,pat); order0.append(i)
off={int(l.split()[0]):int(l.split()[1],16) for l in open(sys.argv[2])}
ex={int(l.split()[0]) for l in open(sys.argv[3])}
first=int(sys.argv[4])
hot=[u for u in ex if units[u][3] and u!=first]
cold=[u for u in order0 if units[u][3] and u not in ex and units[u][2]==4 and units[u][1]>0 and u!=first]
cold.sort(key=lambda u:-units[u][1])
used=set(); seq=[first]; err=0; fill=0
cur=off[first]+units[first][1]
def plan(gap):
    out=[]; tmp=set()
    for u in cold:
        if gap<=1024: break
        if u in used or units[u][1]>gap-256: continue
        tmp.add(u); out.append(u); gap-=units[u][1]
    small=[u for u in cold if u not in used and u not in tmp and units[u][1]<=gap]
    reach={0:None}
    for u in reversed(small):
        s=units[u][1]
        for v in list(reach.keys()):
            w=v+s
            if w<=gap and w not in reach: reach[w]=(v,u)
        if gap in reach: break
    if gap not in reach: return None
    v=gap
    while v:
        pv,u=reach[v]; out.append(u); v=pv
    return out
rem=set(hot); big=sorted([u for u in hot if units[u][1]>=4096],key=lambda u:-units[u][1])
while rem:
    cands=sorted(rem,key=lambda u:(off[u]-cur)%8192)
    if big: cands=[big.pop(0)]
    done=False
    for u in cands[:40]:
        g=(off[u]-cur)%8192
        al=units[u][2]
        if (cur+g)%al: continue
        out=plan(g)
        if out is None: continue
        for x in out: used.add(x)
        fill+=sum(units[x][1] for x in out)
        seq+=out; cur+=g; seq.append(u); cur+=units[u][1]; rem.discard(u); done=True; break
    if not done:
        u=cands[0]; err+=1; sys.stderr.write('miss %s\n'%units[u][4])
        al=units[u][2]
        if cur%al: cur+=al-cur%al
        seq.append(u); cur+=units[u][1]; rem.discard(u)
for u in order0:
    if units[u][3] and u not in ex and u not in used and u!=first: seq.append(u)
print('.text : {')
for u in seq: print('  %s' % units[u][4])
print('}')
sys.stderr.write('hot %d filler %d bytes, misaligned %d, length %d\n'%(len(hot),fill,err,cur-off[first]))
