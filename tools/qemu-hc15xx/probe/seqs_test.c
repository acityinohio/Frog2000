#include <stdio.h>
#include <stdint.h>
uint32_t be16_bytes_asm(const uint8_t *), swap16_asm(uint32_t), bswap32_asm(uint32_t), ror8_asm(uint32_t), rorv_asm(uint32_t, uint32_t);
int32_t sext8_asm(uint32_t), sext16_asm(uint32_t);
int main(void)
{
	uint32_t x = 0x12345678, bad = 0;
	uint8_t b[5] = { 0xAB, 0xCD, 0xEF, 0x01, 0x23 };
	for (int i = 0; i < 4; i++) bad += be16_bytes_asm(b + i) != (uint32_t)(b[i] << 8 | b[i + 1]);
	for (uint32_t v = 0; v < 0x10000; v += 257) bad += swap16_asm(v) != ((v >> 8) | ((v & 0xff) << 8));
	for (int k = 0; k < 100000; k++) {
		x = x * 1664525 + 1013904223;
		bad += bswap32_asm(x) != __builtin_bswap32(x);
		bad += ror8_asm(x) != ((x >> 8) | (x << 24));
		for (uint32_t n = 0; n < 70; n += 7) bad += rorv_asm(x, n) != ((x >> (n & 31)) | (x << ((32 - (n & 31)) & 31)));
		bad += sext8_asm(x) != (int8_t)x;
		bad += sext16_asm(x) != (int16_t)x;
	}
	printf("sequence mismatches: %u\n", bad);
	return bad != 0;
}
