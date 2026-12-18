// SPDX-License-Identifier: MIT
// Ace6 only: AP RSC DRV2 active TCSes, ldob4/1.8V, SPMIv7 SID8 GPIO3.
// Register definitions follow the pinned OnePlus rpmh-rsc/spmi-pmic-arb sources.
#ifndef ACE6_TOUCH_POWER_H
#define ACE6_TOUCH_POWER_H
#include <TouchClock.h>
#ifndef ACE6_TOUCH_SPMI_LOCK
#define ACE6_TOUCH_SPMI_LOCK(ctx) ((void)(ctx))
#define ACE6_TOUCH_SPMI_UNLOCK(ctx) ((void)(ctx))
#endif
#ifndef ACE6_TOUCH_RSC_LOCK
#define ACE6_TOUCH_RSC_LOCK(ctx) ((void)(ctx))
#define ACE6_TOUCH_RSC_UNLOCK(ctx) ((void)(ctx))
#endif
enum ace6_touch_power_code {
  TouchPowerInitial,TouchPowerDatabase,TouchPowerRscVersion,TouchPowerRscBusy,
  TouchPowerRscTimeout,TouchPowerRscCompletion,TouchPowerSpmiVersion,
  TouchPowerSpmiMapping,TouchPowerSpmiTransfer,TouchPowerPmicIdentity,
  TouchPowerAvddConfig,TouchPowerReady,TouchPowerRestoreFailed
};
struct ace6_touch_power {
  enum ace6_touch_power_code code;
  uint32_t resource,rsc_id,rsc_config,tcs,tcs_status[2],rsc_restored,vddi_vote_retained;
  uint32_t arb_id,groups,apid,owner,matches,spmi_status;
  uint8_t type,subtype,pmic[7],changed,avdd_restored;
};
static uint32_t atp_rd(struct ace6_touch_clock_io *io,uint64_t a) {return io->read(io->ctx,a);}
static void atp_wr(struct ace6_touch_clock_io *io,uint64_t a,uint32_t v) {io->write(io->ctx,a,v);}
static int atp_sync(struct ace6_touch_clock_io *io,uint64_t a,uint32_t v) {
  atp_wr(io,a,v);return atp_rd(io,a)==v;
}
static uint32_t ace6_touch_resource(struct ace6_touch_clock_io *io) {
  const uint64_t base=UINT64_C(0x81c60000);
  if(atp_rd(io,base+4)!=UINT32_C(0x0c0330db))return 0;
  uint32_t found=0;
  for(unsigned s=0;s<8;s++) {
    uint32_t h=atp_rd(io,base+8+16*s),c=atp_rd(io,base+12+16*s);
    unsigned id=h&65535,off=h>>16,count=c>>16;
    if(!id)break;
    if(h==UINT32_MAX||c==UINT32_MAX||off>0x20000-144||count>(0x20000-144-off)/24)return 0;
    for(unsigned i=0;i<count;i++) {
      uint64_t e=base+144+off+24*i;
      if(atp_rd(io,e)==UINT32_C(0x626f646c)&&atp_rd(io,e+4)==0x34) {
        if(found)return 0;
        found=atp_rd(io,e+16);
      }
    }
  }
  return found==0x40800?found:0;
}
static int ace6_touch_vddi_locked(struct ace6_touch_clock_io *io,struct ace6_touch_power *r) {
  const uint64_t base=UINT64_C(0x16520000),tbase=base+0xd00;
  r->resource=ace6_touch_resource(io);
  if(!r->resource){r->code=TouchPowerDatabase;return 0;}
  r->rsc_id=atp_rd(io,base);r->rsc_config=atp_rd(io,base+12);
  unsigned major=(r->rsc_id>>16)&255;
  // Sun's pinned driver uses the v3 layout for major >=3. Bound this port to
  // v3/v4 rather than assuming an arbitrary future register layout.
  if((major!=3&&major!=4)||r->rsc_config==UINT32_MAX||
     ((r->rsc_config>>12)&63)<8||((r->rsc_config>>27)&31)<2) {
    r->code=TouchPowerRscVersion;return 0;
  }
  uint64_t t=0;unsigned slot;
  for(slot=0;slot<3;slot++) {
    uint64_t a=tbase+0x2a0*slot;
    uint32_t st=atp_rd(io,a+0x28),ctl=atp_rd(io,a+0x24);
    if(st!=UINT32_MAX&&st&&ctl!=UINT32_MAX&&!(ctl&0x1010000)&&
       !atp_rd(io,a+0x2c)&&!atp_rd(io,a+0x20)) {t=a;break;}
  }
  if(!t){r->code=TouchPowerRscBusy;return 0;}
  r->tcs=slot;
  const unsigned offsets[]={0x20,0x24,0x2c,0x34,0x38,0x3c,0x4c,0x50,0x54};
  uint32_t saved[9],irq=atp_rd(io,tbase);
  for(unsigned i=0;i<9;i++){saved[i]=atp_rd(io,t+offsets[i]);if(saved[i]==UINT32_MAX){r->code=TouchPowerRscBusy;return 0;}}
  if(irq==UINT32_MAX){r->code=TouchPowerRscBusy;return 0;}
  uint32_t mask=1u<<slot;
  // A pre-existing completion belongs to firmware, so do not consume it.
  if(atp_rd(io,tbase+4)&mask){r->code=TouchPowerRscBusy;return 0;}
  if(!atp_sync(io,t+0x24,0)||!atp_sync(io,t+0x34,0x10108)||
     !atp_sync(io,t+0x38,r->resource)||!atp_sync(io,t+0x3c,1800)||
     !atp_sync(io,t+0x4c,0x10108)||!atp_sync(io,t+0x50,r->resource+4)||
     !atp_sync(io,t+0x54,1)||!atp_sync(io,t+0x20,3)||
     !atp_sync(io,t+0x2c,3)||!atp_sync(io,tbase,irq|mask)||
     !atp_sync(io,t+0x24,0x10000)) {
    r->code=TouchPowerRscCompletion;goto restore;
  }
  r->vddi_vote_retained=1;atp_wr(io,t+0x24,0x1010000);
  for(unsigned i=0;i<10000;i++) {
    uint32_t v=atp_rd(io,tbase+4);
    if(v!=UINT32_MAX&&(v&mask))goto completed;
    io->delay(io->ctx,1);
  }
  // RSC has no generic cancel. Do not rewrite an in-flight TCS after timeout.
  r->code=TouchPowerRscTimeout;return 0;
completed:
  r->tcs_status[0]=atp_rd(io,t+0x40);r->tcs_status[1]=atp_rd(io,t+0x58);
  r->code=((r->tcs_status[0]&0x10100)==0x10100&&
           (r->tcs_status[1]&0x10100)==0x10100)?TouchPowerReady:TouchPowerRscCompletion;
restore:
  if(!atp_rd(io,t+0x28)||atp_rd(io,t+0x28)==UINT32_MAX){r->code=TouchPowerRscTimeout;return 0;}
  // Follow hardware ordering: trigger clear, AMC enable clear, then restore.
  uint32_t ctl=atp_rd(io,t+0x24);
  int ok=atp_sync(io,t+0x24,ctl&~0x1000000u);
  ok=atp_sync(io,t+0x24,ctl&~0x1010000u)&&ok;
  for(unsigned i=0;i<9;i++)ok=atp_sync(io,t+offsets[i],saved[i])&&ok;
  if(r->vddi_vote_retained)atp_wr(io,tbase+8,mask);
  ok=atp_sync(io,tbase,irq)&&ok;r->rsc_restored=ok;
  if(!ok)r->code=TouchPowerRestoreFailed;
  return ok&&r->code==TouchPowerReady;
}
static int ace6_touch_vddi(struct ace6_touch_clock_io *io,struct ace6_touch_power *r) {
  ACE6_TOUCH_RSC_LOCK(io->ctx);
  int ok=ace6_touch_vddi_locked(io,r);
  ACE6_TOUCH_RSC_UNLOCK(io->ctx);return ok;
}
static int ace6_touch_spmi(struct ace6_touch_clock_io *io,struct ace6_touch_power *r,
    unsigned reg,uint8_t *value,int write) {
  // Only the measured AVDD GPIO peripheral. No regulator/PON/other PMIC access.
  if(reg!=4&&reg!=5&&(reg<0x40||reg>0x46))return 0;
  if(write&&reg!=0x40&&reg!=0x42&&reg!=0x44&&reg!=0x45&&reg!=0x46)return 0;
  uint64_t a=(write?UINT64_C(0xc500000)+0x1000*r->apid:
                        UINT64_C(0xc440000)+0x20*r->apid);
  int ok=0;ACE6_TOUCH_SPMI_LOCK(io->ctx);
  if(write)atp_wr(io,a+0x10,*value);
  atp_wr(io,a,(write?0:UINT32_C(1)<<27)|(reg<<4));
  for(unsigned i=0;i<1000;i++) {
    r->spmi_status=atp_rd(io,a+8);
    if(r->spmi_status&1) {
      if(r->spmi_status&14)goto done;
      if(!write)*value=(uint8_t)atp_rd(io,a+0x18);
      ok=1;goto done;
    }
    io->delay(io->ctx,1);
  }
done:
  ACE6_TOUCH_SPMI_UNLOCK(io->ctx);return ok;
}
static int ace6_touch_avdd_snapshot(struct ace6_touch_clock_io *io,struct ace6_touch_power *r) {
  r->arb_id=atp_rd(io,0xc400000);r->groups=atp_rd(io,0xc400004)&2047;
  if(r->arb_id<0x70000000||r->arb_id>=0x80000000||!r->groups||r->groups>1024) {
    r->code=TouchPowerSpmiVersion;return 0;
  }
  for(unsigned i=0;i<r->groups;i++) {
    uint32_t v=atp_rd(io,0xc402000+4*i);
    if(v==UINT32_MAX){r->code=TouchPowerSpmiMapping;return 0;}
    if(v&&((v>>8)&4095)==0x88a) {
      uint32_t owner=atp_rd(io,0xc42d000+4*i);
      if(owner!=UINT32_MAX&&(owner&7)==0){r->apid=i;r->owner=owner;r->matches++;}
    }
  }
  if(r->matches!=1){r->code=TouchPowerSpmiMapping;return 0;}
  if(!ace6_touch_spmi(io,r,4,&r->type,0)||!ace6_touch_spmi(io,r,5,&r->subtype,0))goto io_failed;
  if(r->type!=0x10||r->subtype!=0x13){r->code=TouchPowerPmicIdentity;return 0;}
  for(unsigned i=0;i<7;i++)if(!ace6_touch_spmi(io,r,0x40+i,&r->pmic[i],0))goto io_failed;
  // The measured VIN1 and source's normal GPIO function must agree. Do not
  // select a different PMIC supply or a DTEST/alternate function.
  if(r->pmic[1]!=1||(r->pmic[4]&15)){r->code=TouchPowerPmicIdentity;return 0;}
  return 1;
io_failed:r->code=TouchPowerSpmiTransfer;return 0;
}
static int ace6_touch_pmic_change(struct ace6_touch_clock_io *io,struct ace6_touch_power *r,
    unsigned index,uint8_t mask,uint8_t bits) {
  uint8_t v=r->pmic[index],back;
  uint8_t next=(uint8_t)((v&~mask)|(bits&mask));
  if(next==v)return 1;
  r->changed|=(uint8_t)(1u<<index);
  return ace6_touch_spmi(io,r,0x40+index,&next,1)&&
    ace6_touch_spmi(io,r,0x40+index,&back,0)&&back==next;
}
static int ace6_touch_avdd_on(struct ace6_touch_clock_io *io,struct ace6_touch_power *r) {
  int ok=ace6_touch_pmic_change(io,r,4,0x8f,0x80)&&
    ace6_touch_pmic_change(io,r,5,0x33,2)&&ace6_touch_pmic_change(io,r,2,7,4)&&
    ace6_touch_pmic_change(io,r,0,3,1)&&ace6_touch_pmic_change(io,r,6,0x80,0x80);
  if(!ok)r->code=TouchPowerAvddConfig;
  return ok;
}
static void ace6_touch_avdd_restore(struct ace6_touch_clock_io *io,struct ace6_touch_power *r) {
  int ok=1;
  for(int i=6;i>=0;i--)if(r->changed&(1u<<i)) {
    uint8_t v=r->pmic[i],back=0;
    int done=ace6_touch_spmi(io,r,0x40+(unsigned)i,&v,1)&&
      ace6_touch_spmi(io,r,0x40+(unsigned)i,&back,0)&&back==v;
    ok=done&&ok;
  }
  r->avdd_restored=ok;if(!ok)r->code=TouchPowerRestoreFailed;
}
#endif
