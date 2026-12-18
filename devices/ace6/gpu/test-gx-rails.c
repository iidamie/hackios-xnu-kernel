/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "Sm8750Rpmh.h"
#include "GxRailPlan.h"
static Sm8750RpmhResources res;
static void arc(Sm8750RpmhArc *a,uint32_t addr)
{memset(a,0,sizeof *a);a->present=1;a->addr=addr;a->count=4;a->vlvl[0]=0;a->vlvl[1]=0x30;a->vlvl[2]=0x80;a->vlvl[3]=0x100;}
static void setup(void){memset(&res,0,sizeof res);arc(&res.gfx,0x30020);arc(&res.gmxc,0x30060);arc(&res.mx,0x30010);arc(&res.cx,0x30000);}
int main(void)
{
 Sm8750RpmhRequest q;
 setup();assert(!Ace6GxRailPlan(&res,&q)&&q.count==2&&q.wait_mask==3&&q.cmd[0].addr==res.gmxc.addr&&q.cmd[1].addr==res.gfx.addr&&q.cmd[0].data==3&&q.cmd[1].data==3);
 setup();res.gmxc.present=0;assert(!Ace6GxRailPlan(&res,&q)&&q.count==1&&q.cmd[0].addr==res.gfx.addr&&q.wait_mask==1);
 setup();memset(res.gmxc.vlvl,0,sizeof res.gmxc.vlvl);assert(!Ace6GxRailPlan(&res,&q)&&q.count==1);
 for(unsigned n=0;n<13;++n){
  setup();switch(n){
   case 0:res.gfx.present=0;break;case 1:res.gfx.count=0;break;
   case 2:res.gfx.count=Sm8750RpmhArcMaxLevels+1;break;
   case 3:res.gmxc.count=Sm8750RpmhArcMaxLevels+1;break;
   case 4:res.gfx.addr=0;break;case 5:res.gmxc.addr=0;break;
   case 6:res.gmxc.addr=res.gfx.addr;break;case 7:res.gfx.addr=res.mx.addr;break;
   case 8:res.gfx.addr=res.cx.addr;break;case 9:res.gmxc.addr=res.mx.addr;break;
   case 10:res.gmxc.addr=res.cx.addr;break;
   case 11:res.gfx.vlvl[1]=res.gfx.vlvl[2]=res.gfx.vlvl[3]=1;break;
   case 12:res.gmxc.vlvl[1]=res.gmxc.vlvl[2]=res.gmxc.vlvl[3]=1;break;
  }
  assert(Ace6GxRailPlan(&res,&q)&&!q.count&&!q.wait_mask);
 }
 assert(Ace6GxRailPlan(0,&q)&&!q.count&&Ace6GxRailPlan(&res,0));
 puts("PASS: retained GX rail request plan, top levels and memory-before-gfx; absent/dummy gmxc; 13 malformed/alias/low-table controls and null inputs; pure plan only");return 0;
}
