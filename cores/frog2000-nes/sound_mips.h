/* SPDX-License-Identifier: MIT
 *
 * sound_mips.h: what sound_fast.c and sound_mips.S both have to know: the places in struct ears, and some numbers.
 * sound_fast.c checks all of them.
 */
#define E_AT		0
#define E_END		20
#define E_LAST		24
#define E_LEVEL		28
#define E_SUM		32
#define E_PULSES	36
#define E_PULSE_SUM	40
#define E_FLAGS		44
#define E_CLOCKS	48
#define E_REST		52
#define E_SHARE		56
#define E_GONE		60
#define E_OUT		64
#define E_LIMIT		68
#define E_RATE		72
#define E_MOST		76
#define E_LESSER	80
#define E_OVER		84
#define E_WINDOWS	92
#define E_JUMP		96
#define E_WAIT		104
#define E_BOTH		112
#define E_SPAN		120
#define E_TRIANGLE	140
#define E_SLOPE		144
#define E_NOISE		148
#define E_NOISE_WEIGHT	152
#define E_TAP		156
#define E_STEPPED	160
#define E_RESTED	164
#define E_SHIFT		168
#define E_BITS		169
#define E_SILENT	170
#define E_FULL		171
#define E_BUFFER	172
#define E_VOLUME	173
#define E_DONE		176
#define E_RUNS		184
#define E_BY		192
#define E_FILTER	200
#define E_LATER		208
#define E_FROM		244
#define E_TO		248
#define E_LESS		252
#define E_PULSE_CURVE	256
#define E_OTHER_CURVE	320
#define E_ONES		448
#define E_FLUSH		576
#define E_STILL		580
#define E_OVER_C	584

#define E_LONG		32		/* LONG */
#define E_CLOCK		64000		/* WINDOWS: the parts of a clock */
#define E_SAMPLES	326		/* LEVEL_SAMPLES */
#define E_LOUD		256		/* LOUD, FADE, BASS */
#define E_FADE		7215
#define E_BASS		287
#define E_SPLIT_PULSES	1		/* flags */
#define E_NOISE_RUNS	2
#define E_TRIANGLE_RUNS	4
