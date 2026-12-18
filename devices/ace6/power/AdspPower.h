// SPDX-License-Identifier: MIT
// Sun-specific active-set votes through measured TCS0. Caller holds hakios_rsc_lock.
#ifndef ACE6_ADSP_POWER_H
#define ACE6_ADSP_POWER_H
struct ax_io {void *ctx;uint32_t (*read)(void *,uint64_t);void (*write)(void *,uint64_t,uint32_t);void (*delay)(void *,unsigned);};
static uint32_t ax_rd(struct ax_io *io,uint64_t a){return io->read(io->ctx,a);}
static int ax_wr(struct ax_io *io,uint64_t a,uint32_t v){io->write(io->ctx,a,v);return ax_rd(io,a)==v;}
#ifndef ACE6_ADSP_RUNTIME
struct ax_power {unsigned code,tcs,triggered,restored;uint32_t version,config,address[3],position[3],status[3];};
static int ax_database(struct ax_io *io,struct ax_power *r){
 const uint64_t b=0x81c60000;const char names[3][8]={"lcx.lvl","lmx.lvl","xo.lvl"};const uint32_t expected[3]={0x30030,0x30040,0x300e0};
 static const uint16_t levels[3][16]={{0,16,56,64,128,192,256,384},{0,16,192,256,384},{0,32,80,128}};unsigned mask=0;
 if(ax_rd(io,b+4)!=0x0c0330db)return 0;
 for(unsigned s=0;s<8;s++){
  uint32_t h=ax_rd(io,b+8+16*s),c=ax_rd(io,b+12+16*s),d=ax_rd(io,b+16+16*s);
  unsigned id=h&65535,off=h>>16,count=c>>16,data=c&65535;if(!id)continue;
  if(h==UINT32_MAX||c==UINT32_MAX||d==UINT32_MAX||off>0x20000-144||count>(0x20000-144-off)/24||data>0x20000-144)return 0;
  for(unsigned i=0;i<count;i++){
   uint64_t e=b+144+off+24*i;uint32_t a=ax_rd(io,e),z=ax_rd(io,e+4);
   for(unsigned n=0;n<3;n++)if(a==af_u32((const uint8_t *)names[n])&&z==af_u32((const uint8_t *)names[n]+4)){
    if(mask&(1u<<n))return 0;uint32_t addr=ax_rd(io,e+16),aux=ax_rd(io,e+20);unsigned len=aux&65535,at=aux>>16;
    if(addr!=expected[n]||len!=32||at>0x20000-144-data||len>0x20000-144-data-at)return 0;
    for(unsigned j=0;j<16;j++){unsigned x=144+data+at+2*j;uint32_t v=ax_rd(io,b+(x&~3u));if(v==UINT32_MAX||((v>>((x&2)*8))&65535)!=levels[n][j])return 0;}
    r->address[n]=addr;r->position[n]=n==0?7:n==1?4:3;mask|=1u<<n;
   }
  }
 }return mask==7;
}
static void ax_vote(struct ax_io *io,struct ax_power *r){
 memset(r,0,sizeof(*r));r->code=1;if(!ax_database(io,r))return;
 const uint64_t b=0x16520000,tb=b+0xd00;r->version=ax_rd(io,b);r->config=ax_rd(io,b+12);unsigned major=(r->version>>16)&255;
 r->code=2;if((major!=3&&major!=4)||r->config==UINT32_MAX||((r->config>>12)&63)<3||((r->config>>27)&31)<1)return;
 uint64_t t=0;unsigned slot;r->code=3;
 for(slot=0;slot<1;slot++){uint64_t a=tb+slot*0x2a0;uint32_t status=ax_rd(io,a+0x28),ctl=ax_rd(io,a+0x24);if(status&&status!=UINT32_MAX&&ctl!=UINT32_MAX&&!(ctl&0x1010000)&&!ax_rd(io,a+0x20)&&!ax_rd(io,a+0x2c)&&!(ax_rd(io,tb+4)&(1u<<slot))){t=a;break;}}
 if(!t)return;r->tcs=slot;uint32_t mask=1u<<slot,irq=ax_rd(io,tb),saved[12];const unsigned offsets[12]={0x20,0x24,0x2c,0x34,0x38,0x3c,0x4c,0x50,0x54,0x64,0x68,0x6c};
 if(irq==UINT32_MAX)return;for(unsigned i=0;i<12;i++){saved[i]=ax_rd(io,t+offsets[i]);if(saved[i]==UINT32_MAX)return;}
 int ok=ax_wr(io,t+0x24,0);
 for(unsigned i=0;i<3&&ok;i++){ok=ax_wr(io,t+0x34+24*i,0x10108)&&ax_wr(io,t+0x38+24*i,r->address[i])&&ax_wr(io,t+0x3c+24*i,r->position[i]);}
 ok=ok&&ax_wr(io,t+0x20,7)&&ax_wr(io,t+0x2c,7)&&ax_wr(io,tb,irq|mask)&&ax_wr(io,t+0x24,0x10000);
 r->code=4;if(!ok)goto restore;
 r->triggered=1;io->write(io->ctx,t+0x24,0x1010000);
 for(unsigned i=0;i<100000;i++){uint32_t v=ax_rd(io,tb+4);if(v!=UINT32_MAX&&(v&mask))goto completed;io->delay(io->ctx,1);}
 r->code=5;return; // No cancel and no register rewrite while completion is unknown.
completed:
 r->code=0;for(unsigned i=0;i<3;i++){r->status[i]=ax_rd(io,t+0x40+24*i);if((r->status[i]&0x10100)!=0x10100)r->code=6;}
restore:
 if(!ax_rd(io,t+0x28)||ax_rd(io,t+0x28)==UINT32_MAX){r->code=5;return;}
 uint32_t ctl=ax_rd(io,t+0x24);ok=ax_wr(io,t+0x24,ctl&~0x1000000u);ok=ax_wr(io,t+0x24,ctl&~0x1010000u)&&ok;
 for(unsigned i=0;i<12;i++)ok=ax_wr(io,t+offsets[i],saved[i])&&ok;
 if(r->triggered)io->write(io->ctx,tb+8,mask);ok=ax_wr(io,tb,irq)&&ok;r->restored=ok;if(!ok)r->code=7;
 // The operating votes remain held until reset; this restores TCS registers only.
}
#endif
#endif
