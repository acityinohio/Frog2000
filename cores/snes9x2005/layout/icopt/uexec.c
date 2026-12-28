/* SPDX-License-Identifier: MIT */
/* uexec UNITS TRACE... : prints idx and executed-instruction count of every executed unit */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
typedef struct { uint32_t a, s; } Un; static Un U[65536]; static int NU; static double cnt[65536];
static int ufind(uint32_t pc){int lo=0,hi=NU-1;while(lo<=hi){int m=(lo+hi)/2;if(U[m].a<=pc)lo=m+1;else hi=m-1;}return(hi>=0&&pc<U[hi].a+U[hi].s)?hi:-1;}
int main(int argc,char**argv){FILE*f=fopen(argv[1],"r");char l[512];while(fgets(l,512,f)){int i;unsigned a,s;if(sscanf(l,"%d %x %x",&i,&a,&s)==3){U[NU].a=a;U[NU].s=s;NU++;}}
for(int k=2;k<argc;k++){FILE*t=fopen(argv[k],"rb");uint32_t b[2];int last=-1;uint32_t lpc=1;while(fread(b,4,2,t)==2){if(b[0]!=lpc){lpc=b[0];last=ufind(b[0]);}if(last>=0)cnt[last]+=b[1];}fclose(t);}
for(int u=0;u<NU;u++)if(cnt[u]>0)printf("%d %.0f\n",u,cnt[u]);return 0;}
