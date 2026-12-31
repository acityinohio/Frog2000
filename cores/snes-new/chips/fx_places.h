/* SPDX-License-Identifier: MIT
 *
 * chips/fx_places.h: where the assembly in fx_mips.S finds what in the state of fx.c, and in what fx_mips.h puts behind it.
 * fx_mips.h has the compiler check all of it.
 */
#define FX_ROMBR	47
#define FX_LAST		68
#define FX_CBR		70
#define FX_LINES	72
#define FX_COLR		51
#define FX_POR		52
#define FX_BUFFER	56
#define FX_DRAWN	57
#define FX_WHERE	58
#define FX_DOTS		60
#define FX_CACHE	76

#define X		1024
#define X_T		(X + 0)
#define X_E		(X + 4)
#define X_RAM_AT	(X + 8)
#define X_S		(X + 12)
#define X_Z		(X + 16)
#define X_C		(X + 20)
#define X_V		(X + 24)
#define X_TO		(X + 28)
#define X_KEY		(X + 32)
#define X_CBR		(X + 40)
#define X_ABLE		(X + 44)
#define X_MEM		(X + 48)
#define X_ROM_AT	(X + 52)
#define X_MEM_MASK	(X + 56)
#define X_BYTE		(X + 60)
#define X_WORD		(X + 64)
#define X_LINE		(X + 68)
#define X_EARLY		(X + 72)
#define X_DATA		(X + 76)
#define X_DATA_MASK	(X + 80)
#define X_BACK		(X + 84)
#define X_GOT		(X + 88)
#define X_NAME_IN	(X + 92)
#define X_NAME_OUT	(X + 96)
#define X_PROGRAM	(X + 100)
#define X_PROGRAM_MASK	(X + 104)
#define X_STRANGE	(X + 108)
#define X_NO_ROM	(X + 112)
#define X_DITHER	(X + 124)
#define X_SOLID		(X + 128)
#define X_DEEP		(X + 132)
#define X_SPREAD	(X + 136)
#define X_ONES		(X + 140)
#define X_DEPTH		(X + 144)
#define X_SHAPE		(X + 148)
#define X_SCREEN	(X + 152)
#define X_RAM		(X + 156)
#define X_RAM_MASK	(X + 160)
#define X_MULT		(X + 164)
#define X_FMULT		(X + 168)
#define X_IN_C		(X + 172)
#define X_BANKS		(X + 176)
#define X_SITES		(X + 180)
#define X_SITE_AT	(X + 184)
#define X_RESUME	(X + 188)
#define X_RESUME_TOOK	(X + 192)
#define X_KEEP		(X + 196)
#define X_NEAR		(X + 212)
#define NEAR		256
