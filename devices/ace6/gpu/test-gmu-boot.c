/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "GmuBoot.h"
static struct {Ace6GmuBootLease lease;uint32_t at[128],value[128],count,op,fail,effective,armed,quiesced,asleep,stuck,ready_reads,hfi_reads;uint64_t us;} b;
static int tick(void){return ++b.op==b.fail;}
static uint32_t *reg(uint32_t at){for(unsigned n=0;n<b.count;++n)if(b.at[n]==at)return &b.value[n];assert(b.count<128);b.at[b.count]=at;return &b.value[b.count++];}
static int cold(void *p){(void)p;return !tick()&&*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))==1;}
static int read32(void *p,uint32_t at,uint32_t *v)
{
 (void)p;assert(Ace6GmuBootReadAllowed(at));if(tick())return -1;
 if(at==A6GB_REG(A8XX_GMUCX_CM3_FW_INIT_RESULT)&&!*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))&&b.stuck!=1&&++b.ready_reads>=3)*reg(at)=0x100;
 if(at==A6GB_REG(A8XX_GMUCX_HFI_CTRL_STATUS)&&*reg(A6GB_REG(A8XX_GMUCX_HFI_CTRL_INIT))&&b.stuck!=2&&++b.hfi_reads>=3)*reg(at)=1;
 *v=*reg(at);return 0;
}
static int write32(void *p,uint32_t at,uint32_t v)
{
 (void)p;assert(Ace6GmuBootWriteAllowed(&b.lease,at,v));assert(!Ace6GmuBootCanReturn(&b.lease)&&!Ace6GmuBootPrepareReturn(&b.lease));
 int fail=tick();if(fail&&!b.effective)return -1;*reg(at)=v;
 if(at==A6GB_REG(A8XX_GBIF_HALT)&&v==2)assert(((*reg(0x3d50010)&0x10000)||b.lease.gx_enabled)&&!(*reg(A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ))&3u));
 if(at==A6GB_REG(A8XX_GBIF_HALT))*reg(A6GB_REG(A8XX_GBIF_HALT_ACK))=b.stuck==3?0:(b.stuck==8?UINT32_MAX:v);
 if(at==A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ)){
  if(v&2){*reg(A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK))=2;*reg(0x3d50010)=0;}
  if(v&1){assert(!(*reg(A6GB_REG(A8XX_GBIF_HALT))&2));*reg(0x3d50010)=(b.stuck==4||b.stuck==11)?0:(b.stuck==10?UINT32_MAX:0x10000);if(b.stuck==11)*reg(0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(8))=0;}
 }return fail?-1:0;
}
static uint64_t now(void *p){(void)p;return b.us;}
static int wait_us(void *p,uint32_t us){(void)p;b.us+=us;return tick()?-1:0;}
static unsigned protocol_called,protocol_fail;
static int memory(void *p,unsigned op)
{
 (void)p;if(tick())return -1;if(op==1){assert(!b.armed);b.armed=1;return 0;}
 if(op==3){assert(b.lease.protocol_enabled&&b.lease.step==26&&b.lease.hfi_done&&b.lease.init_done&&!*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET)));protocol_called++;return protocol_fail?-1:0;}
 assert(op==2);if(!b.armed)return -1;assert(*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))==1&&(*reg(A6GB_REG(A8XX_GBIF_HALT_ACK))&2)&&(*reg(0x3d50010)&0x10000));b.quiesced=1;return 0;
}
static const Ace6GmuBootOps ops={NULL,cold,read32,write32,now,wait_us,memory};
static void setup(unsigned asleep,unsigned stuck)
{
 memset(&b,0,sizeof b);b.asleep=asleep;b.stuck=stuck;*reg(A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))=1;*reg(0x3d50010)=asleep?0x10000:0;
 for(unsigned n=0;n<10;++n)*reg(0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(n))=stuck==5&&n==8?0:(stuck==9&&n==8?UINT32_MAX:1);
 *reg(0x3d50404)=stuck==6?1:0;*reg(0x3d68024)=stuck==7?0x80000000u:0;
}
static void finish(void)
{assert(Ace6GmuBootStopped(&b.lease)&&!Ace6GmuBootCanReturn(&b.lease));assert(!Ace6GmuBootFinish(&ops,&b.lease));assert(!Ace6GmuBootCanReturn(&b.lease));__atomic_store_n(&b.lease.phase,0,__ATOMIC_RELEASE);assert(Ace6GmuBootCanReturn(&b.lease));}
int main(void)
{
 unsigned retained=0,clean=0,total=0,observational=0;
 for(unsigned asleep=0;asleep<2;++asleep){setup(asleep,0);assert(!Ace6GmuBootRun(&ops,&b.lease));
  assert(b.lease.init_done&&b.lease.hfi_done&&b.lease.configs==22&&b.lease.release_attempted&&b.quiesced&&b.lease.tcs_idle==1023&&b.lease.reset==1);
  unsigned count=b.op;finish();
  for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){setup(asleep,0);b.fail=n;b.effective=effect;int rc=Ace6GmuBootRun(&ops,&b.lease);if(!rc&&!b.lease.code&&!b.lease.stop_code){assert(b.lease.rscc_diag_valid!=3);observational++;}total++;
   assert(!b.lease.armed);if(b.lease.phase==4){retained++;assert(!Ace6GmuBootCanReturn(&b.lease)&&!Ace6GmuBootPrepareReturn(&b.lease));}
   else if(Ace6GmuBootStopped(&b.lease)){clean++;b.fail=0;finish();assert(!b.armed||b.quiesced);}
   else {clean++;assert(!b.lease.writes&&Ace6GmuBootCanReturn(&b.lease));}
  }
 }
 for(unsigned stuck=1;stuck<=10;++stuck){setup(0,stuck);assert(Ace6GmuBootRun(&ops,&b.lease)!=0);
  if(stuck<=2){assert(Ace6GmuBootStopped(&b.lease));finish();}else assert(b.lease.phase==4&&!Ace6GmuBootCanReturn(&b.lease));
 }
 setup(0,0);b.lease.phase=2;assert(Ace6GmuBootRun(&ops,&b.lease)!=0&&!b.op);
 setup(0,0);b.lease.phase=1;b.lease.armed=1;b.lease.step=20;b.lease.offset=A6GB_REG(A8XX_GMUCX_CM3_SYSRESET);
 assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,0));b.lease.configs=22;b.lease.memory_armed=1;assert(Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,0));
 assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1)&&!Ace6GmuBootWriteAllowed(&b.lease,0x3d8e000,0));
 setup(0,4);assert(Ace6GmuBootRun(&ops,&b.lease)!=0&&b.lease.phase==4&&b.lease.rscc_diag_valid==63);
 assert(b.lease.request_echo==1&&b.lease.request_after==1&&b.lease.last_offset==0x3d50010&&b.lease.last_value==0&&b.lease.rscc_us>=100000&&!b.quiesced);
 assert(b.lease.platform_valid==65535&&b.lease.tcs_after_idle==1023);
 for(unsigned n=0;n<10;++n)assert(b.lease.platform_after[n]==1);
 const unsigned post_total=b.op;
 for(unsigned n=0;n<16;++n){setup(0,4);b.fail=post_total-15+n;assert(Ace6GmuBootRun(&ops,&b.lease)!=0&&b.lease.phase==4&&!b.quiesced);
  assert(b.lease.platform_valid==(65535u&~(1u<<n))&&b.lease.last_offset==0x3d50010&&b.lease.last_value==0);
 }
 setup(0,11);assert(Ace6GmuBootRun(&ops,&b.lease)!=0&&b.lease.phase==4&&b.lease.platform_valid==65535&&b.lease.tcs_after_idle==0x2ff&&!b.quiesced);
 puts("PASS: all 16 post-timeout platform read failures retain resources; late TCS busy state captured without authorizing cleanup");
 for(unsigned failure=0;failure<2;++failure){setup(0,0);protocol_called=0;protocol_fail=failure;b.lease.protocol_enabled=1;int rc=Ace6GmuBootRun(&ops,&b.lease);
  assert(protocol_called==1&&!!rc==failure&&b.lease.protocol_done==!failure&&Ace6GmuBootStopped(&b.lease));finish();}
 setup(0,0);protocol_called=0;protocol_fail=0;b.lease.protocol_enabled=1;b.stuck=4;assert(Ace6GmuBootRun(&ops,&b.lease)&&protocol_called==1&&b.lease.protocol_done&&!b.quiesced&&!Ace6GmuBootCanReturn(&b.lease));
 setup(0,0);b.lease.phase=1;b.lease.step=26;b.lease.offset=A6GB_REG(A8XX_GMUCX_HOST2GMU_INTR_SET);b.lease.value=1;b.lease.armed=1;
 assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1));b.lease.protocol_enabled=1;assert(Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,1));
 b.lease.offset=A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_CLR);b.lease.value=5;assert(Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,5));b.lease.value=8;assert(!Ace6GmuBootWriteAllowed(&b.lease,b.lease.offset,8));
 puts("PASS: protocol runs only after firmware/control ready; protocol failure still requires strict stop; successful ACKs cannot bypass RSCC quarantine; exact mode9 doorbell/clear gates");
 printf("PASS: GMU cold/RSCC-wake boot and HFI handshake; strict reset/halt/TCS/RSCC stop; %u operation faults (%u retained, %u clean); ten stuck/all-ones states, exact write gates and return closure; observational=%u; RSCC timeout telemetry retains original failure and all resources\n",total,retained,clean,observational);
 return 0;
}
