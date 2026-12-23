/* THROWAWAY SPIKE. Portable C host-side parser for the CCPA dongle's USB framing.
   stdin = raw bulk-IN bytes, argv[1] = simulated URB size; stdout = H.264 Annex-B. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAGIC 0x55aa55aau
#define MAXMSG (1u<<20)
static uint32_t le(const uint8_t*p){return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;}
static void put(uint8_t*p,uint32_t v){int i;for(i=0;i<4;i++)p[i]=v>>(8*i);}
static unsigned frames,audio,bad,prof,lvl,w,h;
static void msg(uint32_t t,const uint8_t*d,uint32_t n){
  uint32_t i;
  if(t==7){audio++;return;}
  if(t!=6||n<20)return;
  w=le(d);h=le(d+4);
  for(i=20;i+7<n&&!prof;i++)if(!d[i]&&!d[i+1]&&d[i+2]==1&&(d[i+3]&31)==7){prof=d[i+4];lvl=d[i+6];}
  frames++;fwrite(d+20,1,n-20,stdout);
}
int main(int c,char**v){
  static uint8_t b[MAXMSG+16];size_t have=0,urb=c>1?atoi(v[1]):16384,r;
  while((r=fread(b+have,1,urb<sizeof b-have?urb:sizeof b-have,stdin))>0){
    size_t o=0;have+=r;
    while(have-o>=16){
      uint32_t n=le(b+o+4),t=le(b+o+8);
      if(le(b+o)!=MAGIC||le(b+o+12)!=~t||n>MAXMSG-16){bad++;o++;continue;}
      if(have-o-16<n)break;
      msg(t,b+o+16,n);o+=16+n;
    }
    memmove(b,b+o,have-=o);
  }
  { uint8_t k[20];put(k,MAGIC);put(k+4,4);put(k+8,8);put(k+12,~8u);put(k+16,101);
    fprintf(stderr,"urb=%zu video=%u audio=%u %ux%u profile=%u level=%u resync_bytes=%u knob_right=",urb,frames,audio,w,h,prof,lvl,bad);
    for(r=0;r<20;r++)fprintf(stderr,"%02x",k[r]); fprintf(stderr,"\n"); }
  return 0;
}
