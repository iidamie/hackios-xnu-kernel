/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <string.h>
/* Register/layout facts: pinned A830Regs.h / A830Smmu.cpp. Observations only;
 * no write, fault clear, stream claim, bank reset or translation exists here. */
enum {Ace6SmmuReadMax=256};
enum {Ace6SmmuReadOk,Ace6SmmuReadArgument,Ace6SmmuReadLayout,Ace6SmmuReadIo};
static const uint32_t Ace6SmmuCbRegs[]={0,4,0x10,0x20,0x24,0x28,0x2c,0x30,0x38,0x3c,0x58};
enum {Ace6SmmuCbWords=sizeof Ace6SmmuCbRegs/sizeof Ace6SmmuCbRegs[0]};
typedef struct {uint32_t words[Ace6SmmuCbWords],cbar,cba2r;} Ace6SmmuBankRead;
typedef struct {
 uint32_t idr0,idr1,idr2,scr0,sacr,gfsr,groups,banks,global_pages,output_bits,layout;
 uint32_t reads,groups_read,banks_read,valid_streams,sid_matches[3],bank_matches[2],last_offset,code;
 uint32_t smr[Ace6SmmuReadMax],s2cr[Ace6SmmuReadMax];Ace6SmmuBankRead cb[Ace6SmmuReadMax];
} Ace6SmmuReadReport;
typedef struct {void *cookie;uint32_t bytes;int (*read)(void *,uint32_t,uint32_t *);} Ace6SmmuReadOps;
static inline int Ace6SmmuReadAllowed(const Ace6SmmuReadReport *r,uint32_t off)
{
 if(off&3)return 0;
 if(off==0x20||off==0x24||off==0x28)return 1;
 if(!r->layout)return 0;
 if(off==0||off==0x10||off==0x48)return 1;
 if(off>=0x800&&off<0x800+4*r->groups)return 1;
 if(off>=0xc00&&off<0xc00+4*r->groups)return 1;
 if(off>=0x1000&&off<0x1000+4*r->banks)return 1;
 if(off>=0x1800&&off<0x1800+4*r->banks)return 1;
 const uint32_t base=r->global_pages<<12;
 if(off<base||(off-base)/4096>=r->banks)return 0;
 const uint32_t reg=(off-base)&4095;
 for(unsigned n=0;n<Ace6SmmuCbWords;++n)if(reg==Ace6SmmuCbRegs[n])return 1;
 return 0;
}
static inline int Ace6SmmuReadWord(const Ace6SmmuReadOps *o,Ace6SmmuReadReport *r,uint32_t off,uint32_t *v)
{
 r->last_offset=off;
 if(off>o->bytes||o->bytes-off<4||!Ace6SmmuReadAllowed(r,off))return Ace6SmmuReadArgument;
 r->reads++;return o->read(o->cookie,off,v)?Ace6SmmuReadIo:0;
}
static inline int Ace6SmmuReadRun(const Ace6SmmuReadOps *o,Ace6SmmuReadReport *r)
{
 if(!o||!o->read||!r||o->bytes<0x2000)return Ace6SmmuReadArgument;
 memset(r,0,sizeof *r);int rc=0;
 if((rc=Ace6SmmuReadWord(o,r,0x20,&r->idr0))||(rc=Ace6SmmuReadWord(o,r,0x24,&r->idr1))||(rc=Ace6SmmuReadWord(o,r,0x28,&r->idr2)))goto done;
 r->groups=r->idr0&255;r->banks=r->idr1&255;r->global_pages=2u<<((r->idr1>>28)&7);
 const uint32_t oas=(r->idr2>>4)&15;
 if((r->idr0&0x48000000u)!=0x48000000u||(r->idr1&0x80000000u)||!(r->idr2&0x1000)||oas<1||oas>5||
    !r->groups||!r->banks||r->banks>r->global_pages||(uint64_t)(r->global_pages+r->banks)*4096>o->bytes){rc=Ace6SmmuReadLayout;goto done;}
 r->output_bits=(uint32_t[]){32,36,40,42,44,48}[oas];r->layout=1;
 if((rc=Ace6SmmuReadWord(o,r,0,&r->scr0))||(rc=Ace6SmmuReadWord(o,r,0x10,&r->sacr))||(rc=Ace6SmmuReadWord(o,r,0x48,&r->gfsr)))goto done;
 for(unsigned n=0;n<r->groups;++n){
  if((rc=Ace6SmmuReadWord(o,r,0x800+4*n,&r->smr[n]))||(rc=Ace6SmmuReadWord(o,r,0xc00+4*n,&r->s2cr[n])))goto done;
  r->groups_read++;if(!(r->smr[n]&0x80000000u))continue;r->valid_streams++;
  const uint32_t sid=r->smr[n]&0x7fff,mask=(r->smr[n]>>16)&0x7fff;
  const uint32_t targets[3]={0,1,5};
  for(unsigned k=0;k<3;++k)if(!((sid^targets[k])&~mask))r->sid_matches[k]++;
  if(((r->s2cr[n]>>16)&3)==0){if((r->s2cr[n]&255)==0)r->bank_matches[0]++;if((r->s2cr[n]&255)==2)r->bank_matches[1]++;}
 }
 for(unsigned n=0;n<r->banks;++n){
  const uint32_t base=(r->global_pages+n)*4096;
  for(unsigned k=0;k<Ace6SmmuCbWords;++k)if((rc=Ace6SmmuReadWord(o,r,base+Ace6SmmuCbRegs[k],&r->cb[n].words[k])))goto done;
  if((rc=Ace6SmmuReadWord(o,r,0x1000+4*n,&r->cb[n].cbar))||(rc=Ace6SmmuReadWord(o,r,0x1800+4*n,&r->cb[n].cba2r)))goto done;
  r->banks_read++;
 }
done:
 r->code=rc;return rc;
}
