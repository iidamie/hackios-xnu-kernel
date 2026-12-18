// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <TouchIdentify.h>
struct fake {
  uint32_t vote,cfg[6],out[6],rsc[1024],pmic[256],obs_cmd,wr_data;
  uint8_t header[4],body[39];
  unsigned selected,transactions,bit,triggered,gpio_writes,pmic_writes;
  unsigned db_bad,rsc_bad,rsc_busy,rsc_timeout,spmi_bad,duplicate,denied,vin_bad,gpio_deny,pmic_deny,restore_deny;
};
static int pin_index(uint64_t a) {
  for(unsigned i=0;i<6;i++)if(a==ati_pin(ati_pins[i])||a==ati_pin(ati_pins[i])+4)return (int)i;
  return -1;
}
static uint32_t rd(void *ctx,uint64_t a) {
  struct fake *f=ctx;int p=pin_index(a);
  if(p>=0) {
    if(a==ati_pin(ati_pins[p]))return f->cfg[p];
    uint32_t in=0;
    if(p==0&&f->selected) {
      assert(f->out[2]==2&&f->out[1]==2); // mode-0 rising-edge sample, MOSI=1
      unsigned i=f->bit/8,shift=7-f->bit%8;
      assert(f->transactions==1||f->transactions==2);
      assert(i<(f->transactions==1?4u:39u));
      in=((f->transactions==1?f->header[i]:f->body[i])>>shift)&1;f->bit++;
    }
    return f->out[p]|in;
  }
  if(a==ACE6_TOUCH_VOTE)return f->vote;
  if(a==0x1183cc)return f->vote&ACE6_TOUCH_SE_MASK?0x08004000:0x88004000;
  if(a==0x123140||a==0x123144)return 0x08000000;
  if(a>=0x1183dc&&a<=0x1183ec)return 0;
  if(a>=ACE6_TOUCH_ENGINE&&a<ACE6_TOUCH_ENGINE+0x4000) {
    assert(f->vote&ACE6_TOUCH_SE_MASK);
    return a==ACE6_TOUCH_ENGINE+0x68?0x102:a==ACE6_TOUCH_ENGINE+0x64?1:0;
  }
  if(a==0x81c60004)return f->db_bad?0:0x0c0330db;
  if(a==0x81c60008)return 4;
  if(a==0x81c6000c)return 0x10018;
  if(a==0x81c60090)return 0x626f646c;
  if(a==0x81c60094)return 0x34;
  if(a==0x81c600a0)return 0x40800;
  if(a>=0x81c60000&&a<0x81c80000)return 0;
  if(a==0x16520000)return f->rsc_bad?0x20000:0x30000;
  if(a==0x1652000c)return (8u<<12)|(4u<<27);
  if(a>=0x16520d00&&a<0x16521d00) {
    unsigned off=(unsigned)(a-0x16520d00),local=off%0x2a0;
    if(local==0x28)return f->rsc_timeout&&f->triggered?0:1;
    if(local==0x2c&&f->rsc_busy)return 1;
    return f->rsc[off/4];
  }
  if(a==0xc400000)return f->spmi_bad?0x50000000:0x70000000;
  if(a==0xc400004)return 12;
  if(a>=0xc402000&&a<0xc402030)return (a==0xc40201c||(f->duplicate&&a==0xc402020))?0x88a00:0;
  if(a>=0xc42d000&&a<0xc42d030)return 0;
  if(a==0xc4400e8||a==0xc507008)return f->denied?5:1;
  if(a==0xc4400f8) {
    unsigned reg=(f->obs_cmd>>4)&255;
    if(reg==4)return 0x10;
    if(reg==5)return 0x13;
    if(reg==0x41&&f->vin_bad)return 0;
    return f->pmic[reg];
  }
  fprintf(stderr,"Unexpected read %llx\n",(unsigned long long)a);assert(0);return 0;
}
static void wr(void *ctx,uint64_t a,uint32_t v) {
  struct fake *f=ctx;int p=pin_index(a);
  if(p>=0) {
    f->gpio_writes++;
    if(a==ati_pin(ati_pins[p])){if(!f->gpio_deny)f->cfg[p]=v;return;}
    assert(v==0||v==2);f->out[p]=v;
    if(p==3&&(f->cfg[p]&0x200)&&v==0&&!f->selected){f->selected=1;f->transactions++;f->bit=0;}
    if(p==3&&v==2)f->selected=0;
    return;
  }
  if(a==ACE6_TOUCH_VOTE){assert(((f->vote^v)&~ACE6_TOUCH_MASK)==0);f->vote=v;return;}
  if(a>=0x16520d00&&a<0x16521d00) {
    unsigned off=(unsigned)(a-0x16520d00);f->rsc[off/4]=v;
    if(off==8){f->rsc[1]&=~v;return;}
    if(off%0x2a0==0x24&&(v&0x1000000)) {
      f->triggered++;
      assert(f->rsc[0x38/4]==0x40800&&f->rsc[0x3c/4]==1800);
      assert(f->rsc[0x50/4]==0x40804&&f->rsc[0x54/4]==1);
      if(!f->rsc_timeout){f->rsc[1]|=1;f->rsc[0x40/4]=0x10100;f->rsc[0x58/4]=0x10100;}
    }
    return;
  }
  if(a==0xc4400e0){assert((v>>27)==1);f->obs_cmd=v;return;}
  if(a==0xc507010){f->wr_data=v;return;}
  if(a==0xc507000) {
    unsigned reg=(v>>4)&255;
    assert(!(v>>27));assert(reg==0x40||reg==0x42||reg==0x44||reg==0x45||reg==0x46);
    f->pmic_writes++;
    if(!f->pmic_deny&&!(f->restore_deny&&!f->wr_data&&f->pmic[reg]))f->pmic[reg]=f->wr_data;
    return;
  }
  fprintf(stderr,"Unexpected write %llx=%x\n",(unsigned long long)a,v);assert(0);
}
static void delay_us(void *ctx,uint32_t us) {(void)ctx;assert(us<=200000);}
static struct fake fresh(void) {
  struct fake f={.vote=0x423c0b80,.header={0xa5,0x10,28,0}};
  for(unsigned i=0;i<6;i++)f.cfg[i]=1;
  f.pmic[0x41]=1;memset(f.body,0x5a,sizeof(f.body));f.body[0]=0xa5;f.body[1]=3;
  uint8_t *p=f.body+2;memset(p,0,28);p[0]=1;p[1]=1;memcpy(p+2,"S3910",5);p[18]=42;p[23]=1;p[25]=2;
  return f;
}
static struct ace6_touch_identify run(struct fake *f) {
  struct ace6_touch_clock_io io={f,rd,wr,delay_us};struct ace6_touch_identify r;
  ace6_touch_identify(&io,&r);assert(f->vote==0x423c0b80);
  if(r.gpio_restored)for(unsigned i=0;i<6;i++)assert(f->cfg[i]==1&&f->out[i]==0);
  if(r.power.avdd_restored) {
    assert(f->pmic[0x40]==0&&f->pmic[0x41]==1&&f->pmic[0x42]==0&&f->pmic[0x44]==0&&f->pmic[0x45]==0&&f->pmic[0x46]==0);
  }
  return r;
}
int main(void) {
  struct fake f=fresh();struct ace6_touch_identify r=run(&f);
  assert(r.passed&&r.phase==8&&r.spi_bytes==39&&r.identity.build==42&&f.transactions==2&&r.power.vddi_vote_retained);
  f=fresh();f.db_bad=1;r=run(&f);assert(!r.passed&&r.power.code==TouchPowerDatabase&&!f.triggered&&!f.gpio_writes);
  f=fresh();f.rsc_bad=1;r=run(&f);assert(r.power.code==TouchPowerRscVersion&&!f.triggered&&!f.gpio_writes);
  f=fresh();f.rsc_busy=1;r=run(&f);assert(r.power.code==TouchPowerRscBusy&&!f.triggered&&!f.gpio_writes);
  f=fresh();f.rsc_timeout=1;r=run(&f);assert(r.power.code==TouchPowerRscTimeout&&!r.power.rsc_restored&&!f.gpio_writes&&!f.pmic_writes);
  f=fresh();f.spmi_bad=1;r=run(&f);assert(r.power.code==TouchPowerSpmiVersion&&!f.triggered&&!f.pmic_writes);
  f=fresh();f.duplicate=1;r=run(&f);assert(r.power.code==TouchPowerSpmiMapping&&!f.triggered&&!f.pmic_writes);
  f=fresh();f.denied=1;r=run(&f);assert(r.power.code==TouchPowerSpmiTransfer&&!f.triggered&&!f.pmic_writes);
  f=fresh();f.vin_bad=1;r=run(&f);assert(r.power.code==TouchPowerPmicIdentity&&!f.triggered&&!f.pmic_writes);
  f=fresh();f.header[0]=0xff;r=run(&f);assert(!r.passed&&r.protocol==S3910BadHeader&&r.gpio_restored&&r.power.avdd_restored&&f.transactions==1);
  f=fresh();f.body[31]=0;r=run(&f);assert(!r.passed&&r.protocol==S3910UnsupportedIntegrity&&r.gpio_restored&&r.power.avdd_restored);
  f=fresh();f.gpio_deny=1;r=run(&f);assert(!r.passed&&r.phase==5&&r.gpio_restored&&!f.transactions&&!f.pmic_writes);
  f=fresh();f.pmic_deny=1;r=run(&f);assert(!r.passed&&r.phase==5&&r.gpio_restored&&!f.transactions&&r.power.avdd_restored);
  f=fresh();f.restore_deny=1;r=run(&f);assert(!r.passed&&r.power.code==TouchPowerRestoreFailed&&!r.power.avdd_restored&&r.gpio_restored);
  f=fresh();f.body[3]=0x0b;r=run(&f);assert(!r.passed&&r.protocol==S3910IdentifyOk&&r.identity.mode==0x0b);
  assert(ace6_touch_clock_name(r.clock.code)!=NULL);
  puts("Ace6 touch bring-up: 15 native fault/wire cases PASS; scoped PMIC writes, bounded RSC/SPMI, GPIO/AVDD cleanup, mode-0 startup SPI waveform.");
  return 0;
}
