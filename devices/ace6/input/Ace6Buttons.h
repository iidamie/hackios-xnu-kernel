// SPDX-License-Identifier: MIT
// Ace6 FDT + Android key events: PON SID0/1300 power, RESIN volume-up;
// PM8550 SID1 GPIO6 (8d00), active-low, volume-down. SPMI arbiter v7.
// PMIC transactions are READ ONLY: only observer READ command words are written.
#ifndef ACE6_BUTTONS_H
#define ACE6_BUTTONS_H
#include <stdint.h>
struct ace6_buttons_io {
 void *ctx;uint32_t (*read)(void *,uint64_t);
 void (*write)(void *,uint64_t,uint32_t);void (*delay)(void *,uint32_t);
 int (*begin)(void *);void (*end)(void *);
};
enum ace6_buttons_code {Ace6ButtonsReady,Ace6ButtonsVersion,Ace6ButtonsMapping,
 Ace6ButtonsTransfer,Ace6ButtonsIdentity,Ace6ButtonsPinConfig};
struct ace6_buttons_hw {
 uint32_t code,phase,arb_id,groups,apid[2],owner[2],matches[2],preferred[2];
 uint32_t bound,last_status,reads,failed;
 uint8_t type[2],subtype[2],gpio[7],pon_status,gpio_status;
};
static int ace6_buttons_reg_allowed(unsigned p,unsigned reg) {
 return p<2&&(reg==4||reg==5||reg==0x10||(p==1&&reg>=0x40&&reg<=0x46));
}
static int ace6_buttons_read(struct ace6_buttons_io *io,struct ace6_buttons_hw *h,
 unsigned p,unsigned reg,uint8_t *out) {
 if(!io||!h||!out||!h->bound||!ace6_buttons_reg_allowed(p,reg)||h->apid[p]>=h->groups||!io->begin||!io->end)return 0;
 if(!io->begin(io->ctx))return 0;
 uint64_t a=UINT64_C(0xc440000)+0x20*h->apid[p];int ok=0;h->reads++;
 io->write(io->ctx,a,(UINT32_C(1)<<27)|(reg<<4));
 for(unsigned n=0;n<1000;n++){
  h->last_status=io->read(io->ctx,a+8);
  if(h->last_status==UINT32_MAX)break;
  if(h->last_status&1){
   if(!(h->last_status&14)){uint32_t value=io->read(io->ctx,a+0x18);if(value!=UINT32_MAX){*out=(uint8_t)value;ok=1;}}
   break;
  }
  io->delay(io->ctx,1);
 }
 io->end(io->ctx);if(!ok)h->failed++;return ok;
}
static int ace6_buttons_poll(struct ace6_buttons_io *io,struct ace6_buttons_hw *h,unsigned *mask){
 if(!ace6_buttons_read(io,h,0,0x10,&h->pon_status)||!ace6_buttons_read(io,h,1,0x10,&h->gpio_status))return 0;
 *mask=((h->pon_status&0x80)?1U:0U)|((h->pon_status&0x40)?2U:0U)|((h->gpio_status&1)?0U:4U);return 1;
}
static int ace6_buttons_setup(struct ace6_buttons_io *io,struct ace6_buttons_hw *h){
 *h=(struct ace6_buttons_hw){0};h->phase=1;
 h->arb_id=io->read(io->ctx,0xc400000);h->groups=io->read(io->ctx,0xc400004)&2047;
 if(h->arb_id<0x70000000U||h->arb_id>=0x80000000U||!h->groups||h->groups>1024){h->code=Ace6ButtonsVersion;return 0;}
 h->phase=2;
 for(unsigned i=0;i<h->groups;i++){
  uint32_t map=io->read(io->ctx,UINT64_C(0xc402000)+4*i);
  if(map==UINT32_MAX){h->code=Ace6ButtonsMapping;return 0;}
  if(!map)continue;unsigned id=(map>>8)&4095,p;
  if(id==0x013)p=0;else if(id==0x18d)p=1;else continue;
  uint32_t owner=io->read(io->ctx,UINT64_C(0xc42d000)+4*i);
  if(owner==UINT32_MAX){h->code=Ace6ButtonsMapping;return 0;}
  if(!h->matches[p]++){h->apid[p]=i;h->owner[p]=owner;}
  if(!(owner&7)){h->preferred[p]++;h->apid[p]=i;h->owner[p]=owner;}
 }
 for(unsigned p=0;p<2;p++)if(h->preferred[p]>1||(!h->preferred[p]&&h->matches[p]!=1)){h->code=Ace6ButtonsMapping;return 0;}
 h->bound=1;h->phase=3;
 for(unsigned p=0;p<2;p++)if(!ace6_buttons_read(io,h,p,4,&h->type[p])||!ace6_buttons_read(io,h,p,5,&h->subtype[p]))goto transfer_failed;
 if(h->type[0]!=1||h->subtype[0]!=9||h->type[1]!=0x10||h->subtype[1]<0x10||h->subtype[1]>0x13){h->code=Ace6ButtonsIdentity;return 0;}
 h->phase=4;
 for(unsigned i=0;i<7;i++)if(!ace6_buttons_read(io,h,1,0x40+i,&h->gpio[i]))goto transfer_failed;
 if((h->gpio[0]&3)!=0||(h->gpio[1]&7)!=1||(h->gpio[2]&7)>3||(h->gpio[4]&15)!=0||!(h->gpio[6]&0x80)){h->code=Ace6ButtonsPinConfig;return 0;}
 unsigned mask;h->phase=5;if(!ace6_buttons_poll(io,h,&mask))goto transfer_failed;
 h->code=Ace6ButtonsReady;return 1;
transfer_failed:h->code=Ace6ButtonsTransfer;return 0;
}
struct ace6_button_key {uint8_t last,valid,stable,armed,down;};
struct ace6_button_filter {struct ace6_button_key keys[3];};
// Require two equal samples and a released state before believing a press.
static void ace6_buttons_sample(struct ace6_button_filter *f,unsigned raw,unsigned valid,unsigned *down,unsigned *up){
 *down=*up=0;
 for(unsigned i=0;i<3;i++){struct ace6_button_key *k=&f->keys[i];unsigned b=1U<<i;uint8_t p=(raw&b)!=0;
  if(!(valid&b)){k->valid=k->stable=0;continue;}
  if(!k->valid||k->last!=p){k->valid=1;k->last=p;k->stable=1;continue;}
  if(k->stable<2)k->stable++;
  if(!k->armed){if(!p)k->armed=1;continue;}
  if(k->down!=p){k->down=p;if(p)*down|=b;else *up|=b;}
 }
}
static unsigned ace6_buttons_release(struct ace6_button_filter *f){
 unsigned up=0;for(unsigned i=0;i<3;i++){if(f->keys[i].down)up|=1U<<i;f->keys[i]=(struct ace6_button_key){0};}return up;
}
#endif
