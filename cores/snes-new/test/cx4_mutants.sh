#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cx4_mutants.sh [WORD]: small mistakes in a copy of chips/; test/cx4.sh must find each of them.  Those named mips-...
# are in the translation for the console's processor and need the toolchain and qemu; without them they are left out.
# WORD: only mistakes with this in their name.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
ONLY=${1:-}; P=$(nproc); n=0; all=0
one() {		# NAME SED-COMMAND
	d=$T/$1 file=cx4.c part=host cases=30; mkdir -p "$d/test"
	case $1 in mips-*) file=cx4_mips.h part=mips cases=100 ;; mipsc-*) part=mips cases=100 ;; esac
	cp "$HERE"/*.h "$d"; cp -r "$HERE/chips" "$d"; cp "$HERE/test/cx4.c" "$d/test"
	sed -i "$2" "$d/chips/$file"
	ok=0
	WERROR="" NEWCORE=$d OUT=$d PART=$part JOBS=1 CFLAGS="-O1 -w" timeout 25 sh "$HERE/test/cx4.sh" $cases > "$d/log" 2>&1 || ok=$?
	if [ -z "$2" ]; then
		[ $ok != 0 ] || return 0
		cat "$d/log"; echo "without a mistake there is one already"; exit 1
	fi
	if cmp -s "$d/chips/$file" "$HERE/chips/$file"; then echo "$1: the mistake was not made"; return 1; fi
	if grep -q "error:" "$d/log"; then echo "$1: does not build"; return 1; fi
	if [ $ok = 0 ]; then echo "$1: NOT FOUND"; return 1; fi
	echo "$1: found ($( (grep -m 1 WRONG "$d/log" || echo "it stops with $ok") | sed 's/^WRONG: //' | cut -c1-90))"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	case $1 in mips*) [ -x "$QEMU" ] || { echo "$1: left out, no qemu"; return 0; } ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
one none ""

try table-45-degrees 's/(tan(i \* degree) \* 0x10000 + 1e-6)/(tan(i * degree) * 0x10000)/'
try table-one-by-zero 's/i ? 0x800000u \/ (unsigned)i : M24/i ? 0x800000u \/ (unsigned)i : 0/'
try table-cosine-of-0 's/(uint32_t)(cos(i \* degree) \* 0x1000000 + 1e-6) : M24/(uint32_t)(cos(i * degree) * 0x1000000 + 1e-6) : 0/'
try table-arcs 's/asin(i \/ 128.0)/asin(i \/ 127.0)/'
try table-10-bits 's/case 0x1c: me.rom = table\[y & 0x3ff\]/case 0x1c: me.rom = y < 1024 ? table[y] : 0/'
try constant 's/0x008000, 0x007fff, 0xff7fff/0x008000, 0x007fff, 0xffff7f/'
try outside-lower-half 's/return a & 0x8000 && !(a & 0x400000);/return !(a \& 0x400000);/'
try outside-bank-70 's/return a & 0x8000 && !(a & 0x400000);/return a \& 0x8000 || a \& 0x400000;/'
try wait-states 's/WAIT\] >> 4 & 7/WAIT] \& 7/'
try wait-states-one-less 's/return 1 + (me.port\[WAIT\]/return (me.port[WAIT]/'
try add-carry 's/me.carry = (uint8_t)(sum >> 24);/me.carry = !(sum >> 24);/'
try add-over 's/((x ^ sum) & (y ^ sum))/((x ^ sum) | (y ^ sum))/'
try sub-carry 's/me.carry = x >= y;/me.carry = x > y;/'
try sub-over 's/((x ^ y) & (x ^ (x - y)))/((x ^ y) \& (y ^ (x - y)))/'
try sub-the-other-way 's/case 0x22: case 0x23: me.a = sub(y, x)/case 0x22: case 0x23: me.a = sub(x, y)/'
try compare-the-other-way 's/case 0x12: case 0x13: sub(y, x)/case 0x12: case 0x13: sub(x, y)/'
try compare-changes-a 's/case 0x14: case 0x15: sub(x, y)/case 0x14: case 0x15: me.a = sub(x, y)/'
try times-2-is-times-1 's/me.a << (k == 3 ? 16 : k == 2 ? 8 : k)/me.a << (k == 3 ? 16 : k == 2 ? 8 : 0)/'
try times-256 's/me.a << (k == 3 ? 16 : k == 2 ? 8 : k)/me.a << (k == 3 ? 16 : k == 2 ? 7 : k)/'
try numbers-have-a-sign 's/y = kind & 1 ? o : get(o);/y = kind \& 1 ? sext(o, 8) \& M24 : get(o);/'
try sign-of-8-bits 's/k == 1 ? 0xff : 0xffff), k \* 8/k == 1 ? 0xff : 0xffff), 16/'
try product-without-a-sign 's/(int32_t)sext(y, 24);/(int32_t)y;/'
try product-lower-half 's/me.low = (uint32_t)p & M24;/me.low = (uint32_t)(p >> 8) \& M24;/'
try product-upper-half 's/me.high = (uint32_t)(p >> 24) & M24;/me.high = (uint32_t)(p >> 24) \& 0x7fffff;/'
try xnor 's/me.a = result(~(x ^ y))/me.a = result(~(x | y))/'
try shift-by-24-is-0 's/(by & 31) > 24 ? 0/(by \& 31) > 23 ? 0/'
try shift-by-25 's/(by & 31) > 24 ? 0 : by & 31/(by \& 31) > 24 ? 24 : by \& 31/'
try shift-without-a-sign 's/me.a = result((uint32_t)((int32_t)sext(x, 24) >> shift(y)))/me.a = result(x >> shift(y))/'
try shift-around-the-other-way 's/x >> shift(y) | x << (24 - shift(y))/x << shift(y) | x >> (24 - shift(y))/'
try logic-leaves-the-flags 's/case 0x2c: case 0x2d: me.a = result(x & y)/case 0x2c: case 0x2d: me.a = x \& y/'
try move-sets-flags 's/^\t\t\t\tme.a = y;$/\t\t\t\tme.a = result(y);/'
try xchg-one-way 's/case 0x3c: put(o, me.a); me.a = y; break;/case 0x3c: put(o, me.a); break;/'
try put-ext 's/case 0x38: put(o, k ? me.ext : me.a)/case 0x38: put(o, me.a)/'
try page-has-15-bits 's/case 0x28: me.next = v & 0x7fff; return;/case 0x28: me.next = (uint16_t)v; return;/'
try page-lower-half 's/(me.next & 0x7f00) | (y & 0xff)/(y \& 0xff)/'
try page-upper-half 's/(me.next & 0xff) | (y & 0x7f) << 8/(me.next \& 0xff) | (y \& 0xff) << 8/'
try address-goes-on 's/case 0x10: me.from = (me.from + 1) & M24/case 0x10: me.from = (me.from + 2) \& M24/'
try memory-other-byte 's/me.ram = (me.ram & ~(0xffu << k \* 8))/me.ram = (me.ram \& ~(0xffffu << k * 8))/'
try memory-behind-it 's/return a < sizeof(me.mem) ? me.mem + a : &none;/return me.mem + a % sizeof(me.mem);/'
try memory-nobody-remembers 's/^\tnone = 0;/\t;/'
try memory-write-other-byte 's/(uint8_t)(me.ram >> k \* 8)/(uint8_t)me.ram/'
try jump-if-carry 's/case 0x04: jump = me.carry;/case 0x04: jump = !me.carry;/'
try jump-if-over 's/case 0x06: jump = me.over;/case 0x06: jump = me.nz >> 23;/'
try call-if-zero 's/case 0x0b: jump = call = !me.nz;/case 0x0b: jump = call = !(me.nz >> 23);/'
try skip-the-other-way 's/me.nz >> 23) == (o & 1)) {/me.nz >> 23) != (o \& 1)) {/'
try skip-flags 's/(k == 0 ? me.over : k == 1 ? me.carry/(k == 1 ? me.over : k == 0 ? me.carry/'
try return-to-the-call 's/me.stack\[me.depth\] = ((uint32_t)page << 8) + pc;/me.stack[me.depth] = ((uint32_t)page << 8) + pc - 1;/'
try stack-of-4 's/me.depth = (me.depth + 1) & 7;/me.depth = (me.depth + 1) \& 3;/; s/me.depth = (me.depth - 1) & 7;/me.depth = (me.depth - 1) \& 3;/'
try stack-of-9 's/uint32_t stack\[8\];/uint32_t stack[9];/; s/me.depth = (me.depth + 1) & 7;/me.depth = (me.depth + 1) % 9;/; s/me.depth = (me.depth - 1) & 7;/me.depth = (me.depth + 8) % 9;/'
try far-jump-is-near 's/^\t\t\tif (op & 0x200)$/\t\t\tif (0)/'
try page-end-goes-around 's/^\t\t\tpage++;/\t\t\t;/'
try page-end-never-ends 's/^\t\t\tif (me.now)$/\t\t\tif (0)/'
try unknown-is-nothing 's/^\t\tif (!known(op)) {/\t\tif (0) {/'
try time-of-a-jump 's/^\t\t\tn += 2;$/\t\t\tn += 1;/'
try time-of-a-skip 's/^\t\t\t\tn++;$/\t\t\t\t;/'
try time-of-a-byte 's/ready = n - 1 + byte_cycles();/ready = n + byte_cycles();/'
try time-is-not-waited 's/case 0x07: n = n > ready ? n : ready; break;/case 0x07: break;/'
try time-of-a-page 's/return 512 \* byte_cycles();/return 256 * byte_cycles();/'
try page-one-place 's/^\tif (me.held\[me.now ^ 1\] == file) {/\tif (0) {/'
try page-same-place 's/n += turn(begins(page), me.now ^ 1u);/n += turn(begins(page), me.now);/'
try page-lock-of-the-other 's/me.port\[LOCK\] >> into & 1/me.port[LOCK] >> (into ^ 1) \& 1/'
try page-locks-are-nothing 's/if (me.port\[LOCK\] >> into & 1)/if (0)/'
try base-9-bits 's/(in_file(number(BASE, 3)) & ~511u)/in_file(number(BASE, 3))/'
try base-is-fixed 's/(in_file(number(BASE, 3)) & ~511u)/0x10000/'
try clock-of-europe 's/cart.pal ? 2128137 : 2147727/2147727/'
try clock-is-its-own 's/cart.pal ? 2128137 : 2147727/2000000/'
try clock-part-is-lost 's/^\tme.part = (uint32_t)(n % 2000000);/\tme.part = 0;/'
try clock-from-now 's/^\tme.until += (uint32_t)(n \/ 2000000);/\tme.until = sn.clock + (uint32_t)(n \/ 2000000);/'
try never-ends 's/^\t\t\tlasts(go(SLICE));/\t\t\tme.busy = 0;/'
try ready-at-once 's/^\t\tlasts(go(SLICE));/\t\tgo(SLICE);/'
try copy-takes-no-time 's/^\tbegin(n \* byte_cycles());/\tbegin(0);/'
try copy-out-of-the-memory 's/ && (to & 0xfff) + part <= sizeof(me.mem) && in_rom(from))/ \&\& in_rom(from))/'
try copy-to-anywhere 's/^\t\t\t\tif (((to + i) & 0xe000) == 0x6000)/\t\t\t\tif (1)/'
try copy-over-the-bank 's/uint32_t part = 0x8000 - (from & 0x7fff);/uint32_t part = n;/'
try hold-the-other 's/me.held\[v & 1\] = begins/me.held[~v \& 1] = begins/'
try memory-while-it-runs 's/return me.busy ? 0xff : (o & 0xfff)/return (o \& 0xfff)/'
try busy-is-bit-7 's/return me.busy << 6;/return me.busy << 7;/'
try busy-only-at-7f5e 's/if (o >= 0x13 && o < 0x20)/if (o >= 0x1e \&\& o < 0x20)/'
try registers-high-byte-first 's/me.r\[o \/ 3\] >> o % 3 \* 8)/me.r[o \/ 3] >> (2 - o % 3) * 8)/'
try starts-while-it-runs 's/^\tif (me.busy)\t\t\t\/\*/\tif (0)\t\t\t\/*/'
try bank-70-is-memory 's/^\tif ((a >> 16 & 0x7f) >= 0x70)$/\tif (0)/'
try place-in-bank-40 's/bank < 0x40 && (a & 0xe000)/bank < 0x80 \&\& (a \& 0xe000)/'
try vectors-always 's/return me.busy ? me.port\[0x20/return 1 ? me.port[0x20/'
try silent-too-long 's/return me.busy && me.until - sn.clock < clocks ? me.until - sn.clock : clocks;/return clocks;/'
try silent-does-not-look 's/^\t\tif (from_bus(these\[n\].a) != these\[n\].is)/\t\tif (0)/'
try reset-clears-the-memory 's/memset(&me, 0, offsetof(cx4_t, mem));/memset(\&me, 0, sizeof(me));/'
try no-pages-at-first 's/me.held\[0\] = me.held\[1\] = ~0u;/;/'
try state-depth 's/return c->depth < 8 && /return /'
try state-page 's/ && !(c->page >> 15)//'
try state-end-of-the-file 's/ && !(c->open && c->held\[c->now\] & 511)//'

try mips-carry-of-a-sum 's/^\t\top_r(SLTU, C, t, p);/\t\top_r(SLTU, C, p, t);/'
try mips-over 's/op_r(XOR, X3, p, minus ? q : t);/op_r(XOR, X3, p, t);/'
try mips-large-number 's/(asked & IN_C && minus && number > 0x7fff)/0/; s/number > (minus ? 0x8000 : 0x7fff)/number > 0x8000/'
try mips-sum-into-itself 's/ && (d == p || d == q))/ \&\& 0)/'
try mips-compare-with-0 's/^\t\t\tmove(C, 0);/\t\t\tmove(C, S);/'
try mips-shift-by-24 's/way == 1 && n == 24 ? 31 : n + 8/n + 8/'
try mips-shift-by-25 's/^\top_r(MOVZ, X1, 0, X2);/\t;/'
try mips-shift-lower-bits 's/^\tins(d, 0, 0, 8);/\t;/'
try mips-around-by-0 's/if (!n || (n == 24 \&\& way == 2))/if (!n)/'
try mips-product-low-put 's/op_r(MFHI, X1, 0, 0); op_r(MTLO, 0, v, 0); op_r(MTHI, 0, X1, 0);/op_r(MFHI, X1, 0, 0); op_r(MTHI, 0, X1, 0);/'
try mips-a-stays-where-it-was 's/^\tif (back)$/\tif (0)/'
try mips-flags-stay-where-they-were 's/^\tif ((z == r || (back && z == A)) && z != NZ && keep & IN_NZ)/\tif (0)/'
try mips-flags-under-a 's/(z == A && a != A)/0/'
try mips-new-a-over-a-target 's/== 0xe060 && !(mark\[\*pc + 1\] & ENTRY)/== 0xe060/'
try mips-new-a-takes-no-time 's/^\t\ttook++;$/\t\t;/'
try mips-somebody-asks 's/v = known(op) ? (v & ~sets(op)) | asks(op) : ALL;/v = (v \& ~sets(op)) | asks(op);/'
try mips-nobody-asks-at-a-target 's/return op & 0x200 || (op & 0xff) <= pc ? ALL : alive\[op & 0xff\];/return 0;/'
try mips-skip-and-jump 's/ && !(mark\[pc + 1\] & ENTRY); }/; }/'
try mips-skip-the-other-way 's/after(jump_if(k, o & 1), NEAR_BY, pc + 2);/after(jump_if(k, !(o \& 1)), NEAR_BY, pc + 2);/'
try mips-time-of-a-skip 's/(unsigned)-(took + 1));/(unsigned)-took);/'
try mips-time-of-a-jump 's/(unsigned)-(took + 2));/(unsigned)-(took + 3));/'
try mips-looks-at-no-clock 's/^\t\tafter(branch(BGTZ, LEFT, 0), NEAR_BY, o);/\t\tafter(branch(BEQ, 0, 0), NEAR_BY, o);/'
try mips-looks-too-late 's/over = branch(BLEZ, LEFT, 0);/over = branch(BLTZ_, LEFT, 0);/'
try mips-return-depth 's/op_i(ADDIU, X0, X0, (unsigned)-1);/op_i(ADDIU, X0, X0, (unsigned)-2);/'
try mips-call-place 's/load(X2, (name << 8) + pc + 1);/load(X2, (name << 8) + pc + 2);/'
try mips-call-depth 's/^\top_i(ANDI, X0, X0, 7);$/\t;/'
try mips-wrong-page 's/^\top_i(SB, X3, S, OF(now));/\top_i(SB, 0, S, OF(now));/'
try mips-page-number-twice 's/p && p->at && p->number != me.page ? p->number : ~0u/p \&\& p->at ? p->number : ~0u/'
try mips-byte-bank 's/^\t\t\tafter(branch(BNE, X2, X3), GIVE_UP, pc);/\t\t\tbranch(BNE, X2, X3);/'
try mips-byte-time 's/comes = took - 1 + (int)byte_took;/comes = took + (int)byte_took;/'
try mips-byte-over-a-target 's/if (mark\[pc\] & ENTRY || kind == 0x09/if (kind == 0x09/'
try mips-byte-and-base 's/ || (text\[pc\] & 0xfcff) == 0xe01c)/)/'
try mips-byte-and-page-end 's/kind == 0x09 || left_out(pc) ||/kind == 0x09 ||/'
try mips-wait-states-change 's/^\tif (byte_took != byte_cycles()) {/\tif (!byte_took) {/'
try mips-base-too-high 's/^\t\tafter(branch(BEQ, X1, 0), GIVE_UP, pc + 1);/\t\t;/'
try mips-base-too-high-at-first 's/if (!room || (me.base & 0xfff) > 0xb00)/if (!room)/'
try mips-write-behind-the-memory 's/no = branch(BEQ, X1, 0);/no = branch(BNE, 0, 0);/'
try mips-ram-byte 's/ins(RAM, X0, k \* 8, 8);/ins(RAM, X0, 0, 8);/'
try mips-page-by-halves 's/ins(X0, X1, k \* 8, k ? 7 : 8);/ins(X0, X1, k * 8, 8);/'
try mips-xchg 's/^\t\tfree_reg(A);$/\t\t;/'
try mips-times-256 's/k == 1 ? 1 : k == 2 ? 8 : 16);$/k == 1 ? 1 : k == 2 ? 9 : 16);/'
try mips-end-of-a-page 's/(pc == 255 && kind != 0x02/(0 \&\& kind != 0x02/'
try mips-stop-where 's/^\t\tload(X1, (pc + 1) & 0xff);/\t\tload(X1, pc);/'
try mips-room 's/^\t\tif (out + laters \* 16 > end)$/\t\tif (0)/; s/ROOM = 0x10000/ROOM = 0x3000/; s/^\t\tif (out + (laters - i) \* 16 > end + 1000)$/\t\tif (0)/'
try mipsc-looks-for-a-byte 's/fast = n < ready ? NULL : compiled(look);/fast = compiled(look);/'
try mipsc-far-away-no-time 's/^\t\t\t\tn += turn(begins(me.page), me.now ^ 1u);/\t\t\t\tturn(begins(me.page), me.now ^ 1u);/'
wait
[ ! -e "$T/bad" ] || { echo "not all were found"; exit 1; }
echo "all $all mistakes were found"
