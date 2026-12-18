// SPDX-License-Identifier: MIT
// Bounded Ace6 S3910 bring-up: acquire power, reset, read startup identity,
// restore GPIO/AVDD configuration. The AP ldob4 vote stays at 1.8V until reboot;
// its prior firmware vote cannot be inferred from a TCS command buffer.
#ifndef ACE6_TOUCH_IDENTIFY_H
#define ACE6_TOUCH_IDENTIFY_H
#include <TouchPower.h>
#include <S3910Identify.h>
struct ace6_touch_identify {
  struct ace6_touch_clock clock;
  struct ace6_touch_power power;
  struct ace6_s3910_identity identity;
  enum ace6_s3910_result protocol;
  uint32_t phase,passed,gpio_saved,gpio_restored,spi_bytes,irq_before;
  uint32_t cfg[6],out[6];
  uint8_t header[4],body[39];unsigned body_bytes;
};
struct ace6_touch_bitbang {
  struct ace6_touch_clock_io *io;
  struct ace6_touch_identify *result;
  unsigned transfers;
};
static const unsigned ati_pins[]={48,49,50,51,161,162};
static uint64_t ati_pin(unsigned n) {return UINT64_C(0xf100000)+0x1000*n;}
static void ati_output(struct ace6_touch_clock_io *io,unsigned pin,unsigned high) {
  atp_wr(io,ati_pin(pin)+4,high?2:0);
}
static int ati_cfg(struct ace6_touch_clock_io *io,unsigned pin,uint32_t lowbits) {
  uint64_t a=ati_pin(pin);uint32_t v=atp_rd(io,a);
  if(v==UINT32_MAX)return 0;
  atp_wr(io,a,(v&~0x3ffu)|lowbits);
  return (atp_rd(io,a)&0x3ff)==lowbits;
}
static int ati_save(struct ace6_touch_clock_io *io,struct ace6_touch_identify *r) {
  for(unsigned i=0;i<6;i++) {
    uint64_t a=ati_pin(ati_pins[i]);r->cfg[i]=atp_rd(io,a);r->out[i]=atp_rd(io,a+4);
    if(r->cfg[i]==UINT32_MAX||r->out[i]==UINT32_MAX||
       (r->cfg[i]&0x1800)||((r->cfg[i]>>2)&15)>1)return 0;
  }
  r->gpio_saved=1;return 1;
}
static int ati_gpio_init(struct ace6_touch_clock_io *io) {
  // Latch levels before enabling outputs. MISO/ATTN remain inputs.
  ati_output(io,51,1);ati_output(io,50,0);ati_output(io,49,1);ati_output(io,161,0);
  return ati_cfg(io,48,0x80)&&ati_cfg(io,49,0x240)&&ati_cfg(io,50,0x280)&&
    ati_cfg(io,51,0x240)&&ati_cfg(io,161,0x2c0)&&ati_cfg(io,162,0xc0);
}
static int ati_wire(struct ace6_touch_clock_io *io,const uint8_t *tx,uint8_t *rx,size_t n) {
  if(!tx||!rx||!n||n>515)return 0;
  ati_output(io,51,0);io->delay(io->ctx,10);
  for(size_t i=0;i<n;i++) {
    uint8_t value=0;
    for(int bit=7;bit>=0;bit--) {
      ati_output(io,49,(tx[i]>>bit)&1);io->delay(io->ctx,10);
      ati_output(io,50,1);io->delay(io->ctx,10);
      uint32_t in=atp_rd(io,ati_pin(48)+4);
      if(in==UINT32_MAX){ati_output(io,50,0);ati_output(io,51,1);return 0;}
      value=(uint8_t)((value<<1)|(in&1));ati_output(io,50,0);
    }
    rx[i]=value;
  }
  io->delay(io->ctx,10);ati_output(io,51,1);io->delay(io->ctx,200);
  return 1;
}
static int ati_transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
  struct ace6_touch_bitbang *b=ctx;struct ace6_touch_clock_io *io=b->io;
  struct ace6_touch_identify *r=b->result;
  if(!tx||!rx||n>39||!n||b->transfers>=2)return 0;
  for(size_t i=0;i<n;i++)if(tx[i]!=0xff)return 0;
  if(!ati_wire(io,tx,rx,n))return 0;
  if(!b->transfers&&n==4)for(unsigned i=0;i<4;i++)r->header[i]=rx[i];
  else {for(size_t i=0;i<n;i++)r->body[i]=rx[i];r->body_bytes=(unsigned)n;}
  b->transfers++;r->spi_bytes+=(uint32_t)n;return 1;
}
static void ati_restore(struct ace6_touch_clock_io *io,struct ace6_touch_identify *r) {
  int ok=1;
  // Disable GPIO output drivers before restoring latches and original mux.
  for(unsigned i=0;i<6;i++)ok=ati_cfg(io,ati_pins[i],r->cfg[i]&0x1ff)&&ok;
  for(unsigned i=0;i<6;i++)ati_output(io,ati_pins[i],(r->out[i]>>1)&1);
  for(unsigned i=0;i<6;i++) {
    ok=ati_cfg(io,ati_pins[i],r->cfg[i]&0x3ff)&&ok;
    ok=((atp_rd(io,ati_pin(ati_pins[i])+4)^r->out[i])&2)==0&&ok;
  }
  r->gpio_restored=ok;
}
static void ace6_touch_identify_stop(struct ace6_touch_clock_io *io,struct ace6_touch_identify *r) {
  ati_output(io,51,1);ati_output(io,50,0);ati_output(io,161,0);
  ace6_touch_avdd_restore(io,&r->power);ati_restore(io,r);
  r->passed=r->protocol==S3910IdentifyOk&&r->identity.mode==1&&r->gpio_restored&&
    r->power.avdd_restored&&r->power.rsc_restored;r->phase=r->passed?8:r->phase;
}
// The live variant owns GPIO/AVDD until its caller invokes stop. It is used
// only by the bounded contact service, never as an implicit persistent setup.
static int ace6_touch_identify_start(struct ace6_touch_clock_io *io,struct ace6_touch_identify *r) {
  *r=(struct ace6_touch_identify){0};r->protocol=S3910BusError;r->phase=1;
  ace6_touch_clock_probe(io,&r->clock);
  if(!r->clock.captured||!r->clock.restore_ok||
     ((r->clock.engine[0]>>8)&255)!=1||(r->clock.engine[1]&0x1001))return 0;
  r->phase=2;
  if(!ace6_touch_avdd_snapshot(io,&r->power))return 0;
  r->phase=3;if(!ati_save(io,r))return 0;
  r->phase=4;if(!ace6_touch_vddi(io,&r->power))return 0;
  r->phase=5;
  if(!ati_gpio_init(io))goto restore;
  io->delay(io->ctx,10000);
  if(!ace6_touch_avdd_on(io,&r->power))goto restore;
  io->delay(io->ctx,10000);
  ati_output(io,161,1);io->delay(io->ctx,200000);r->phase=6;
  r->irq_before=atp_rd(io,ati_pin(162)+4);
  struct ace6_touch_bitbang b={io,r,0};struct ace6_s3910_bus bus={&b,ati_transfer};
  r->protocol=ace6_s3910_read_startup(&bus,&r->identity);r->phase=7;
  if(r->protocol==S3910IdentifyOk&&r->identity.mode==1)return 1;
restore:
  ace6_touch_identify_stop(io,r);return 0;
}
static inline void ace6_touch_identify(struct ace6_touch_clock_io *io,struct ace6_touch_identify *r) {
  if(ace6_touch_identify_start(io,r))ace6_touch_identify_stop(io,r);
}
#endif
