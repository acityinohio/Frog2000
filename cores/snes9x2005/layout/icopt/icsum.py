# SPDX-License-Identifier: MIT
import sys, bisect, subprocess
# icsum.py BIN PROF [N] : per-function cost 2.00*insn + 53.36*dmiss + 158.51*imiss (16k2w16 fit)
CI,CD,CM=2.00,53.36,158.51
syms=[]
for l in subprocess.run(['nm','-n',sys.argv[1]],capture_output=True,text=True).stdout.split('\n'):
    p=l.split()
    if len(p)==3 and p[1] in 'tTwW': syms.append((int(p[0],16),p[2]))
syms.sort(); addrs=[a for a,_ in syms]
def fn(pc):
    i=bisect.bisect_right(addrs,pc)-1
    return syms[i][1] if i>=0 else '?'
t={}
for l in open(sys.argv[2]):
    pc,n,im,dm=l.split(); f=fn(int(pc,16))
    a=t.setdefault(f,[0,0,0]); a[0]+=float(n); a[1]+=float(im); a[2]+=float(dm)
cost=lambda a: CI*a[0]+CM*a[1]+CD*a[2]
T=[sum(a[i] for a in t.values()) for i in range(3)]
print('TOTAL insns %.0f imiss %.0f dmiss %.0f  ms %.2f (i %.2f im %.2f dm %.2f)'%(T[0],T[1],T[2],cost(T)/918e3,CI*T[0]/918e3,CM*T[1]/918e3,CD*T[2]/918e3))
for f,a in sorted(t.items(),key=lambda x:-cost(x[1]))[:int(sys.argv[3]) if len(sys.argv)>3 else 30]:
    print('%-34s %5.2fms insns %8.0f imiss %6.0f dmiss %6.0f'%(f[:34],cost(a)/918e3,a[0],a[1],a[2]))
