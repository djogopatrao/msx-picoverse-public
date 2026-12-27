// Escritas gravadas do jogo (tempo porta valor, na entrada) pelo PSG do firmware, com a fila e em rajadas; compara com o tempo certo.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../pico/emu2149.c"
#include "../pico/psg_fila.h"
typedef struct {double t;int p,v;} W; static W w[200000]; static int nw; static psg_fila_t F;
static void novo(PSG*p){memset(p,0,sizeof*p);p->rate=22050;PSG_setVolumeMode(p,2);PSG_setClock(p,1789773);PSG_setQuality(p,1);PSG_reset(p);}
int main(void){ while(scanf("%lf %d %d",&w[nw].t,&w[nw].p,&w[nw].v)==3)nw++; double t0=w[0].t; int N=((int)((w[nw-1].t-t0)*22050)/256)*256; float*r=calloc(N+1024,4),*o=calloc(N+1024,4);
 int*inv=calloc(N/1024+2,4),reg=0,r7=0,v8=0; for(int i=0;i<nw;i++){if(!w[i].p)reg=w[i].v&15;else{if(reg==7)r7=w[i].v;if(reg==8){int j=(w[i].t-t0)*22050/1024;if((r7&9)==9&&w[i].v!=v8&&j<=N/1024)inv[j]++;v8=w[i].v;}}}
 PSG p; novo(&p); for(int i=0,k=0;i<N;i++){while(k<nw&&w[k].t-t0<=i/22050.){PSG_writeIO(&p,0xA0+w[k].p,w[k].v);k++;}r[i]=PSG_calc(&p);}
 int ruim=0; double fs[]={0.1,0.7,0.95},desv[]={0,0.001,-0.001};
 for(int z=0;z<3;z++)for(int d=0;d<3;d++){ novo(&p);memset(&F,0,sizeof F);int k=0,cheia=0; double base=4294.9; /* o relógio de 32 bits vira no meio */
  for(int i=0;i<N;i++){ double real=((i/256)*256+(i%256)*fs[z])/22050.*(1+desv[d])+((i/256)*7919%100)*2e-6; uint32_t agora=(uint32_t)(uint64_t)((real+base)*1e6);
   while(k<nw&&w[k].t-t0<=real){ if(psg_fila_cheia(&F)){cheia++;F.ini++;} psg_fila_poe(&F,(uint32_t)(uint64_t)((w[k].t-t0+base)*1e6)+(k*37)%45,0xA0+w[k].p,w[k].v);k++; }
   if(i%256==0)psg_fila_bloco(&F,agora,256*1000000/22050); const psg_escrita_t*e; while((e=psg_fila_tira(&F)))PSG_writeIO(&p,e->porta,e->valor); o[i]=PSG_calc(&p); psg_fila_anda(&F,22050); }
  double A=0,B=0,E=0;int n=0; for(int j=2;j<N/1024-2;j++)if(inv[j]>=8){ double melhor=1e30,mb=0,x=0; int c0=(int)((j*1024+256)/(1+desv[d]))-j*1024; for(int l=c0-24;l<=c0+24;l++){ if(j*1024+l<0||j*1024+l+1024>N)continue;double mr=0,mo=0,y=0,m=0;x=0;for(int i=0;i<1024;i++){mr+=r[j*1024+i];mo+=o[j*1024+i+l];}mr/=1024;mo/=1024;for(int i=0;i<1024;i++){double u=r[j*1024+i]-mr,s=o[j*1024+i+l]-mo;x+=u*u;y+=s*s;m+=(s-u)*(s-u);}if(m<melhor){melhor=m;mb=y;}}A+=x;B+=mb;E+=melhor;n++;}
  double err=100*sqrt(E/A); printf("rajada %2.0f%%, relógio %+.1f%%: nível %+.1f dB, erro %3.0f%%, %d janelas, fila cheia %d vezes\n",fs[z]*100,desv[d]*100,10*log10(B/A),err,n,cheia); ruim+=err>45||cheia||!n; }
 printf(ruim?"FALHOU\n":"certo\n"); return ruim!=0; }
