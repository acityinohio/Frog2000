/* SPDX-License-Identifier: MIT */
/* host check: fr_op2 == fr_op on both halves (all field pairs in every position, random rest) */
#include <stdint.h>
#include <stdio.h>
#define INLINE inline
#define FR_AI __attribute__((always_inline)) inline
static uint16_t COLOR_ADD(uint16_t C1,uint16_t C2){int rb=(C1&0xF81F)+(C2&0xF81F);int rc=rb&0x10020;int g=(C1&0x7C0)+(C2&0x7C0);int s=(((g&0x800)|rc)>>5)*0x1f;uint16_t r=(rb&0xF81F)|(g&0x7C0)|s;r|=(r&0x400)>>5;return r;}
#define THIRD 0x1F
static uint16_t COLOR_SUB(uint16_t C1,uint16_t C2){int rb=((C1&0xF81F)|0x10020)-(C2&0xF81F);int rc=rb&0x10020;int g=((C1&0x7E0)|0x800)-(C2&0x7E0);int s=(((g&0x800)|rc)>>5)*0x1f;uint16_t r=((rb&0xF81F)|(g&0x7E0))&s;r|=(r&0x400)>>5;return r;}
#define COLOR_ADD1_2(a,b) (((((a)&0xF7DE)+((b)&0xF7DE))>>1)+((a)&(b)&0x0821))
#define COLOR_SUB1_2(a,b) 0
enum{FR_OP_ADD,FR_OP_ADD1_2,FR_OP_SUB,FR_OP_SUB1_2,FR_OP_NONE};
static uint32_t fr_pk(uint32_t a,uint32_t b){return a|b<<16;}
static uint16_t fr_op(uint32_t op,uint16_t a,uint16_t b){switch(op){case 0:return COLOR_ADD(a,b);case 1:return COLOR_ADD1_2(a,b);case 2:return COLOR_SUB(a,b);default:return a;}}
#include "op2.inc"
static uint32_t rs=1;static uint32_t rnd(void){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}
int main(void){uint64_t n=0,bad=0;for(int op=0;op<3;op++)for(int sh=0;sh<32;sh++){static const int ok[]={0,6,11,16,22,27};int f=0;for(int i=0;i<6;i++)f|=ok[i]==sh;if(!f)continue;
 for(uint32_t p=0;p<32;p++)for(uint32_t q=0;q<32;q++)for(int t=0;t<2000;t++){uint32_t a=(rnd()&0xFFDFFFDF&~(31u<<sh))|p<<sh,b=(rnd()&0xFFDFFFDF&~(31u<<sh))|q<<sh;uint32_t w=fr_pk(fr_op(op,a,b),fr_op(op,a>>16,b>>16));n++;if(fr_op2(op,a,b)!=w&&bad++<5)printf("op %d %08x %08x -> %08x want %08x\n",op,a,b,fr_op2(op,a,b),w);}}
 printf("pairops: %llu cases, %llu bad\n",(unsigned long long)n,(unsigned long long)bad);return bad!=0;}
