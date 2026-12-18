/* SPDX-License-Identifier: MIT */
#include "SmmuReadSurvey.h"
#include <assert.h>
#include <stdio.h>
static uint32_t regs[0x40000/4];
static unsigned reads,fail_at;static Ace6SmmuReadReport report;
static int read32(void *p,uint32_t off,uint32_t *v)
{(void)p;assert(!(off&3)&&off<sizeof regs&&Ace6SmmuReadAllowed(&report,off));if(++reads==fail_at)return -1;*v=regs[off/4];return 0;}
static const Ace6SmmuReadOps ops={NULL,sizeof regs,read32};
static void reset(unsigned groups,unsigned banks)
{
 memset(regs,0,sizeof regs);reads=fail_at=0;
 regs[0x20/4]=0x4c017e00|groups;regs[0x24/4]=0x40000000|banks;regs[0x28/4]=0x5511;
 regs[0]=0x2e0406;regs[0x10/4]=1;regs[0x48/4]=0xffffffff;
 for(unsigned n=0;n<groups;++n){regs[(0x800+4*n)/4]=0;regs[(0xc00+4*n)/4]=0x03000018;}
 for(unsigned n=0;n<banks;++n){
  uint32_t base=(32+n)*4096;for(unsigned k=0;k<Ace6SmmuCbWords;++k)regs[(base+Ace6SmmuCbRegs[k])/4]=0xf0000000u+n*256+k;
  regs[(0x1000+4*n)/4]=0x1f300;regs[(0x1800+4*n)/4]=1;
 }
}
int main(void)
{
 unsigned profiles=0,faults=0;
 for(unsigned g=0;g<3;++g)for(unsigned b=0;b<2;++b){
  const unsigned groups=(unsigned[]){24,132,255}[g],banks=b?32:21;reset(groups,banks);
  regs[(0x800+4*2)/4]=0x80000000u;regs[(0xc00+4*2)/4]=0;
  regs[(0x800+4*(groups-1))/4]=0x80010004u;regs[(0xc00+4*(groups-1))/4]=2;
  assert(!Ace6SmmuReadRun(&ops,&report)&&report.groups_read==groups&&report.banks_read==banks&&report.reads==6+2*groups+13*banks);
  assert(report.valid_streams==2&&report.sid_matches[0]==1&&report.sid_matches[1]==0&&report.sid_matches[2]==1&&report.bank_matches[0]==1&&report.bank_matches[1]==1);
  assert(report.gfsr==UINT32_MAX&&report.cb[banks-1].words[0]==0xf0000000u+(banks-1)*256);
  ++profiles;
 }
 reset(24,21);assert(!Ace6SmmuReadRun(&ops,&report));const unsigned total=report.reads;
 for(unsigned n=1;n<=total;++n){reset(24,21);fail_at=n;assert(Ace6SmmuReadRun(&ops,&report)==Ace6SmmuReadIo&&reads==n);++faults;}
 for(unsigned bad=0;bad<5;++bad){
  reset(24,21);if(bad==0)regs[0x20/4]&=~0x40000000u;if(bad==1)regs[0x24/4]|=0x80000000u;
  if(bad==2)regs[0x28/4]=0;if(bad==3)regs[0x24/4]=0x40000021;if(bad==4)regs[0x20/4]&=~255u;
  assert(Ace6SmmuReadRun(&ops,&report)==Ace6SmmuReadLayout&&reads==3);
 }
 reset(24,21);assert(!Ace6SmmuReadRun(&ops,&report));
 uint32_t v;assert(Ace6SmmuReadWord(&ops,&report,0x40000,&v)==Ace6SmmuReadArgument);
 assert(!Ace6SmmuReadAllowed(&report,0x4c)&&!Ace6SmmuReadAllowed(&report,3)&&!Ace6SmmuReadAllowed(&report,0x10000));
 printf("PASS: %u complete 24/132/255-group and 21/32-bank surveys; all %u read failures; five bounded ID/layout refusals; masked SID matching; raw fault/state observations; no write interface\n",profiles,faults);
}
