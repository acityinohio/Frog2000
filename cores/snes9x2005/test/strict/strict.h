/* SPDX-License-Identifier: MIT
 * strict.h: the hooks of the checker in strict.c (Frog2000, test/strict/strict.sh). */
#ifndef STRICT_H
#define STRICT_H
#include <stdint.h>

void strict_reset(int hard);
void strict_insn(void);                                  /* before each instruction of the main CPU */
void strict_read(uint32_t a);                            /* one byte read by the main CPU */
void strict_write(uint32_t a, uint8_t v);                /* one byte written by the main CPU */
uint8_t strict_dsp_read(uint32_t a, uint8_t v);          /* after the read; may answer "busy" */
void strict_dsp_write(uint32_t a);                       /* before the write */
void strict_ppu(uint32_t a, int write, uint8_t v);       /* $21xx by the main CPU or HDMA */
void strict_line(void);                                  /* before a line is drawn */
void strict_dma(int ch, int count, int inc);             /* a general DMA begins */
void strict_dma_end(void);
void strict_hdma(int ch, const uint8_t *p, int n);       /* a channel sends n bytes from p */
void strict_sa1_insn(void);
void strict_sa1_read(uint32_t a);
void strict_sa1_write(uint32_t a, uint8_t v);
void strict_gsu_begin(uint32_t op);                      /* before each instruction of the Super FX */
void strict_gsu_end(void);
void strict_gsu_fetch(void);                             /* after each byte of its program */
void strict_gsu_dots(const uint8_t *a, uint8_t bit, int planes);
extern int strict_gsu_ops;                               /* its instructions in one line of the picture */
#endif
