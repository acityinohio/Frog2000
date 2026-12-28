#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""firstlink.py NAME: the device player with $W/out/cores/snes9x2005-NAME.{a,order}, padded until the core's start, memset and the
data sections have the cache phase of another player ($O0/player/frog2000-snes9x2005.debug, any older core).  Goes by single symbols, so
functions may have moved or changed; test/pad-player.sh compares every symbol and needs a link of the same core.  The result is
that reference ("OLD") for it.  Environment: W, O0, X (tool prefix), FROG2000, OUT=$W/out with cores/snes9x2005.info."""
import os,subprocess,sys,shutil
W=os.environ['W'];X=os.environ['X'];OUT=W+'/out';N=sys.argv[1]
REF=os.environ['O0']+'/player/frog2000-snes9x2005.debug'
A=OUT+'/cores/snes9x2005-'+N; D=OUT+'/pad-'+N; os.makedirs(D,exist_ok=True)
def sy(f):
    r={}
    for l in subprocess.run([X+'nm',f],capture_output=True,text=True).stdout.split('\n'):
        p=l.split()
        if len(p)==3: r.setdefault(p[2],int(p[0],16))
    return r
ref=sy(REF); K=[('t0','gen_asm_run'),('t1','st_ref.part.0'),('t2','memset'),('ro','snes_lut.0'),('rr','S9xDSPStateVars'),('da','S9xAPUCycles'),('sb','S9xColsBright'),('bs','st_dsp')]
P=dict(t0=3200,t1=4460,t2=6848,ro=6852,rr=188,da=8156,sb=320,bs=784)
o=open(A+'.order').read().split('\n'); q=[]
for l in o:
    q.append(l)
    if l.startswith('.text') and '{' in l: q.append('  *(.text.frogpad0)')
open(D+'/c.order','w').write('\n'.join(q)); shutil.copy(OUT+'/cores/snes9x2005.info',D+'/c.info')
open(D+'/c.a','w').write('EXTERN(frogpad0 frogpad1 frogpad2 frogpad3 frogpad4 frogpad5 frogpad6 frogpad7) INPUT(%s/pad.o %s.a %s/pad2.o)'%(D,A,D))
S=[('t0',0,'.text.frogpad0','ax','progbits'),('t1',1,'.text.frogpad1','ax','progbits'),('ro',2,'.rodata.frogpad','a','progbits'),('rr',3,'.data.rel.ro.frogpad','aw','progbits'),('da',4,'.data.frogpad','aw','progbits'),('bs',5,'.bss.frogpad','aw','nobits'),('sb',6,'.sbss.frogpad','aw','nobits')]
def sec(k,n,s,f,t): v=P[k] if k else 0; return '.section %s,"%s",@%s; .globl frogpad%d; frogpad%d:\n%s'%(s,f,t,n,n,'\t.space %d\n'%v if v else '')
def asm(f,t):
    open(D+'/'+f+'.S','w').write(t); subprocess.run([X+'gcc','-c','-march=mips32','-mabi=32','-msoft-float','-mabicalls','-fPIC',D+'/'+f+'.S','-o',D+'/'+f+'.o'],check=True)
for it in range(16):
    asm('pad',''.join(sec(*x) for x in S)); asm('pad2',sec('t2',7,'.text.frogpad7','ax','progbits'))
    e=dict(os.environ,PLAYER_DEVICE_ONLY='1',PLAYER_OUT=OUT+'/pl-'+N,ORDER_FILE=D+'/c.order')
    r=subprocess.run(['sh','./build.sh','snes9x2005',D+'/c.a'],cwd=os.environ['FROG2000']+'/player',env=e,capture_output=True,text=True)
    if r.returncode: print(r.stdout[-800:],r.stderr[-1500:]); sys.exit(1)
    n=sy(OUT+'/pl-'+N+'/frog2000-snes9x2005.debug')
    d=[(k,(ref[s]-n[s])%8192) for k,s in K]
    b=[x for x in d if x[1]]
    if not b: print(N,'in place after',it+1,'links',P); break
    k,v=b[0]; P[k]=(P[k]+v)%8192
else: print(N,'NOT in place',d,P)
