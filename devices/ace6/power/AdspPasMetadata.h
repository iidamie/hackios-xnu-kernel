// SPDX-License-Identifier: MIT
// DTB metadata only: no AUTH_AND_RESET, ADSP execution, clocks or rail writes.
#ifndef ACE6_ADSP_PAS_METADATA_H
#define ACE6_ADSP_PAS_METADATA_H
#include "AdspMetadataWorkspace.h"
struct ap_reply {int64_t status;uint64_t value,context,flags;unsigned calls;};
struct ap_request {uint32_t function,arginfo;uint64_t first,second,third;};
struct ap_io {void *ctx;struct ap_reply (*call)(void *,struct ap_request);};
struct ap_result {uint32_t code,phase,calls,available,init_accepted,setup_accepted,shutdown_accepted,metadata_pinned;struct ap_reply last;};
/* The SCM PAS helpers return res.result[0] as a 32-bit int. */
static int ap_done(struct ap_reply r){return r.status==0&&(uint32_t)r.value==0;}
static int ap_uncertain(struct ap_reply r){return r.status>0;}
static struct ap_reply ap_call(struct ap_io *io,struct ap_result *r,struct ap_request q){r->last=io->call(io->ctx,q);r->calls+=r->last.calls;return r->last;}
static void ap_dtb_metadata(struct ap_io *io,uint64_t metadata,uint32_t bytes,uint64_t image,uint32_t memory,struct ap_result *r){
 memset(r,0,sizeof(*r));r->code=1;
 if(!io||!io->call||metadata!=AP_METADATA_BASE||!bytes||bytes>AP_METADATA_SLOT||image!=0x9ed80000||!memory||memory>0x80000)return;
 unsigned commands[3]={1,2,6};
 for(unsigned i=0;i<3;i++){
  r->phase=1;struct ap_reply a=ap_call(io,r,(struct ap_request){0x42000601,1,0x02000200u|commands[i],0,0});
  if(a.status||a.value!=1){r->code=2;return;}r->available|=1u<<i;
 }
 r->phase=2;struct ap_reply a=ap_call(io,r,(struct ap_request){0x42000207,1,0x24,0,0});
 if(a.status||a.value!=1){r->code=3;return;}
 r->phase=3;a=ap_call(io,r,(struct ap_request){0x42000201,0x82,0x24,metadata,0});
 if(!ap_done(a)){r->code=4;r->metadata_pinned=ap_uncertain(a);return;}
 r->init_accepted=1;r->metadata_pinned=1;
 r->phase=4;a=ap_call(io,r,(struct ap_request){0x42000202,3,0x24,image,memory});
 r->setup_accepted=ap_done(a);
 if(ap_uncertain(a)){r->code=5;return;}
 r->phase=5;a=ap_call(io,r,(struct ap_request){0x42000206,1,0x24,0,0});
 if(!ap_done(a)){r->code=6;return;}
 r->shutdown_accepted=1;r->metadata_pinned=0;r->phase=6;r->code=r->setup_accepted?0:7;
}
#endif
