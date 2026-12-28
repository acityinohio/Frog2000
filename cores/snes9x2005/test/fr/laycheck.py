#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# test/fr/laycheck.py REFBIN NEWBIN [N]: for every symbol in both binaries (fr_* excepted), is
# the address equal mod 8192 (one way of the 16 KiB 2-way L1 I/D caches), and the size of
# code equal?  Prints the counts and up to N (6) offenders per symbol type.
import os, sys, subprocess, collections
FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))))
X=os.environ.get('X', FROG2000 + '/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-')
def syms(b):
    d={}
    for l in subprocess.run([X+'nm','-S',b],capture_output=True,text=True).stdout.split('\n'):
        p=l.split()
        if len(p)==4: d.setdefault((p[3],p[2].lower()),[]).append((int(p[0],16),int(p[1],16)))
    return d
A=syms(sys.argv[1]); B=syms(sys.argv[2])
bad=collections.Counter(); ok=collections.Counter(); ex={}
for k,v in A.items():
    if k[0].startswith('fr_') or k not in B or len(v)!=1 or len(B[k])!=1: continue
    (a,sa),(b,sb)=v[0],B[k][0]
    if (a-b)%8192==0 and (k[1] not in 'tw' or sa==sb): ok[k[1]]+=1
    else:
        bad[k[1]]+=1; ex.setdefault(k[1],[]).append((a,k[0],b-a,sa,sb))
print('laycheck: ok',dict(ok),'bad',dict(bad))
for t,l in ex.items():
    l.sort()
    for a,n,d,sa,sb in l[:int(sys.argv[3]) if len(sys.argv)>3 else 6]: print('  %s %-32s %08x shift %+d size %d->%d'%(t,n,a,d,sa,sb))
