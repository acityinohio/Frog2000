# SPDX-License-Identifier: MIT
"""bound.py SOURCE_DIR : test builds only.  S9xDoDMA takes a pointer to the area of the first source address and reads on past its
end: a random program whose source starts in the 8 KB at $6000 (or in a register area) and is longer reads the program's own
variables, which differ in every build (journal.py --seed 68 --over --full; 51 can crash).  Here such reads give 0, so that a
mutant is caught by what it draws and not by where its variables lie."""
import sys
p=sys.argv[1]+'/dma.c'; s=open(p).read()
a='''      if (!base)
         base = Memory.ROM;
'''; assert s.count(a)==1
s=s.replace(a,a+'''      if (Memory.Map [((((uint32_t) d->ABank << 16) + d->AAddress) >> MEMMAP_SHIFT) & MEMMAP_MASK] < (uint8_t*) MAP_LAST || base == S9xB2000 - 0x6000) /* test: nothing past the end of a register area or of bytes0x2000 */
      {
         static uint8_t bound [0x10000];
         int q, lo = base == Memory.FillRAM ? 0 : 0x6000;
         for (q = 0; q < 0x10000; q++) bound [q] = q >= lo && q < 0x8000 ? base [q] : 0;
         base = bound;
      }
''')
s=s.replace('void S9xDoDMA(uint8_t Channel)','extern uint8_t* S9xB2000;\nvoid S9xDoDMA(uint8_t Channel)',1); assert 'extern uint8_t* S9xB2000' in s
open(p,'w').write(s)
import re
p=sys.argv[1]+'/memmap.c'; s=open(p).read(); m=re.search(r'static uint8_t bytes0x2000 *\[0x2000\];\n',s); assert m
open(p,'w').write(s[:m.end()]+'uint8_t* S9xB2000 = bytes0x2000;\n'+s[m.end():])
