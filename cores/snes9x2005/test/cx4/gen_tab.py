# SPDX-License-Identifier: MIT
# gen_tab.py [c4prog.h]: the tables of c4prog.h from their formulas; with a file, checks that it contains them
# tables of the Cx4's data ROM that the commands need, from the formulas; the sum over the whole ROM must be 0x054336 (the chip's own checksum)
import math, sys, re
P=math.pi
rom=[0xffffff]+[0x800000//i for i in range(1,256)]
rom+=[math.isqrt(i<<40)&0xffffff for i in range(256)]
fl=lambda v:int(math.floor(v+1e-7))
rom+=[fl(math.sin(i*P/256)*0x1000000) for i in range(128)]
rom+=[fl(math.asin(i/128)*0x1000000/P) for i in range(128)]
rom+=[fl(math.tan(i*P/256)*0x10000)&0xffffff for i in range(128)]
rom+=[min(0xffffff,fl(math.cos(i*P/256)*0x1000000)) for i in range(128)]
s=sum((v&255)+(v>>8&255)+(v>>16) for v in rom); assert s==0x054336,hex(s)
assert all(rom[0x380+i]==rom[0x280-i] for i in range(1,128))
def arr(t,n,v,f,k): return 'static const %s %s[%d] =\n{\n'%(t,n,len(v))+''.join('   '+' '.join((f%x)+',' for x in v[i:i+k])+'\n' for i in range(0,len(v),k))+'};\n'
out=[]
print_=print
def print(x,end='\n'): out.append(x+end)
print('/* sin(i * 90 / 128 degrees) * 2^24: entries 0x200..0x27f of the data ROM; cosines are the same numbers from the other end */')
print(arr('uint32_t','c4_sin',rom[0x200:0x280],'0x%06x',8))
print('/* tan(i * 90 / 128 degrees) * 2^16: entries 0x300..0x37f */')
print(arr('uint32_t','c4_tan',rom[0x300:0x380],'0x%06x',8))
print('/* bits 16-23 of all 1024 entries (reciprocals, roots, sine, arc sine at 0x280, tangent, cosine): the angle command looks up there */')
print(arr('uint8_t','c4_rom16',[v>>16 for v in rom],'%3d',16),end='')

if len(sys.argv)>1:
    n=lambda t,k:[int(x,0) for x in re.findall(r'0x[0-9a-f]+|\d+',re.search(k+r'\[\d+\] =\n\{(.*?)\};',t,re.S).group(1))]
    a=open(sys.argv[1]).read(); b=''.join(out); assert all(n(a,k)==n(b,k) for k in ('c4_sin','c4_tan','c4_rom16')),'tables differ'
    print_('tables: as computed; data ROM sum 054336')
else: print_(''.join(out),end='')
