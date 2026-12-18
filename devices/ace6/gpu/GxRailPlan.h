/* SPDX-License-Identifier: MIT */
#pragma once
/* Include Sm8750Rpmh.h first. Pure diagnostic request preparation only.
 * Shared effective HLOS votes have no readable prior state. Choose table
 * maxima, memory first, and retain until reset, as Ace6HostRailRun does for
 * MX/CX. The caller sends only via the common mutex/journal bridge and holds
 * background admission and mappings on any uncertain transaction. No off
 * request or guessed inherited vote exists in this interface.
 */
static inline int Ace6GxRailPlan(const Sm8750RpmhResources *res,Sm8750RpmhRequest *out)
{
 if(!out)return Sm8750RpmhArgument;memset(out,0,sizeof *out);
 if(!res)return Sm8750RpmhArgument;
 const Sm8750RpmhArc *gfx=&res->gfx,*gmxc=&res->gmxc;
 uint32_t g=0,m=0;int rc=Sm8750RpmhArcTop(gfx,&g);if(rc)return rc;
 if(!gfx->addr||gfx->addr==res->mx.addr||gfx->addr==res->cx.addr||
  gfx->vlvl[g]<Sm8750RpmhLowSvs)return Sm8750RpmhCorrupt;
 if(gmxc->present&&gmxc->count>Sm8750RpmhArcMaxLevels)return Sm8750RpmhCorrupt;
 unsigned has_memory=0;
 if(gmxc->present)for(unsigned n=0;n<gmxc->count;++n)if(gmxc->vlvl[n])has_memory=1;
 /* A present all-zero dummy ARC is not a rail request. */
 if(has_memory){
  rc=Sm8750RpmhArcTop(gmxc,&m);if(rc)return rc;
  if(!gmxc->vlvl[m])has_memory=0;
 }
 if(has_memory){
  if(!gmxc->addr||gmxc->addr==gfx->addr||gmxc->addr==res->mx.addr||gmxc->addr==res->cx.addr||
   gmxc->vlvl[m]<Sm8750RpmhLowSvs)return Sm8750RpmhCorrupt;
  out->cmd[0]=(Sm8750RpmhCmd){gmxc->addr,m};out->count=1;
 }
 out->cmd[out->count++]=(Sm8750RpmhCmd){gfx->addr,g};out->wait_mask=(1u<<out->count)-1;
 return Sm8750RpmhOk;
}
