/* SPDX-License-Identifier: MIT */
#define main legacy_boot_main
#include "test-gmu-boot.c"
#undef main
static unsigned cycle_stuck;
static int cycle_write(void *p,uint32_t at,uint32_t value)
{
 const int rc=write32(p,at,value);if(rc&&!b.effective)return rc;
 if(b.lease.cycle_enabled&&at==A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ)){
  if(value&1){*reg(0x3d50404)=cycle_stuck==8?UINT32_MAX:1;
   if(b.lease.step==49&&cycle_stuck==3)*reg(0x3d50010)=0;
   if(b.lease.step==49&&cycle_stuck==4)*reg(0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(8))=0;
   if(b.lease.step==49&&cycle_stuck==5)*reg(0x3d68024)=0x80000000u;
   if(b.lease.step==49&&cycle_stuck==6)*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))=0;
  }
  if(value&2){*reg(A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK))=cycle_stuck==1?0:(cycle_stuck==9?UINT32_MAX:2);*reg(0x3d50404)=cycle_stuck==2?1:0;}
 }return rc;
}
static int cycle_read(void *p,uint32_t at,uint32_t *value)
{if(cycle_stuck==7&&b.lease.step==47&&at==0x3d50010)*reg(at)=0;return read32(p,at,value);}
static const Ace6GmuBootOps cycle_ops={NULL,cold,cycle_read,cycle_write,now,wait_us,memory};
static void cycle_setup(unsigned asleep,unsigned stuck)
{setup(asleep,0);cycle_stuck=stuck;protocol_called=protocol_fail=0;b.lease.protocol_enabled=b.lease.cycle_enabled=1;*reg(0x3d50404)=asleep?1:0;}
int main(void)
{
 (void)legacy_boot_main();unsigned total=0,retained=0,clean=0;
 for(unsigned asleep=0;asleep<2;++asleep){cycle_setup(asleep,0);assert(!Ace6GmuBootRun(&cycle_ops,&b.lease));
  assert(b.lease.cycle_completed&&b.lease.cycle_phase==5&&b.lease.cycle_first_seq==1&&b.lease.cycle_awake_seq==0&&b.lease.cycle_final_seq==1&&b.lease.seq_busy==1);
  assert((b.lease.cycle_resleep_status&0x10000)&&(b.lease.cycle_final_status&0x10000)&&b.lease.cycle_reset==1&&b.lease.tcs_idle==1023&&b.quiesced&&protocol_called==1);
  unsigned count=b.op;finish();
  for(unsigned effective=0;effective<2;++effective)for(unsigned fault=1;fault<=count;++fault){cycle_setup(asleep,0);b.fail=fault;b.effective=effective;(void)Ace6GmuBootRun(&cycle_ops,&b.lease);total++;
   assert(!b.lease.armed);if(b.lease.phase==4){retained++;assert(!Ace6GmuBootCanReturn(&b.lease)&&!Ace6GmuBootPrepareReturn(&b.lease));}
   else if(Ace6GmuBootStopped(&b.lease)){clean++;assert(b.lease.cycle_completed);b.fail=0;finish();assert(!b.armed||b.quiesced);}
   else {clean++;assert(!b.lease.writes&&Ace6GmuBootCanReturn(&b.lease));}
  }
 }
 for(unsigned n=1;n<=9;++n){cycle_setup(0,n);assert(Ace6GmuBootRun(&cycle_ops,&b.lease)&&b.lease.phase==4&&!b.quiesced&&!Ace6GmuBootCanReturn(&b.lease));}
 cycle_setup(0,0);b.lease.protocol_enabled=0;assert(Ace6GmuBootRun(&cycle_ops,&b.lease)&&!b.op&&b.lease.cycle_denied==1);
 cycle_setup(0,0);b.lease.phase=1;b.lease.armed=1;b.lease.step=48;b.lease.offset=A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ);b.lease.value=2;assert(Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,2));
 b.lease.value=1;assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1));b.lease.step=49;assert(Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1));
 b.lease.cycle_enabled=0;assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1));
 printf("PASS: state-specific RSCC sleep/wake/sleep 1/0/1 audit; %u operation faults (%u retained, %u clean); nine stuck/all-ones states; final reset/TCS/GX/sleep proof, exact request allowlist, no sequencer/PDC writes\n",total,retained,clean);return 0;
}
