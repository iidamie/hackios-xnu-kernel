// SPDX-License-Identifier: MIT
// Fixed PAS 0x24 authentication; no main-image/PAS 1 execution.
#ifndef ACE6_ADSP_DTB_AUTH_H
#define ACE6_ADSP_DTB_AUTH_H
struct ad_io {struct ap_io scm;int (*prepare)(void *);int (*load)(void *);int (*finish)(void *);void *ctx;};
struct ad_result {unsigned code,phase,calls,available,prepared,init,setup,loaded,authenticated,shutdown,pinned,finished;struct ap_reply last;};
static struct ap_reply ad_call(struct ad_io *io,struct ad_result *r,struct ap_request q){r->last=io->scm.call(io->scm.ctx,q);r->calls+=r->last.calls;return r->last;}
static void ad_dtb_run(struct ad_io *io,uint32_t image_bytes,struct ad_result *r){
 memset(r,0,sizeof(*r));r->code=1;if(!io||!io->scm.call||!io->prepare||!io->load||!io->finish||!image_bytes||image_bytes>0x80000)return;
 unsigned commands[4]={1,2,5,6};
 r->phase=1;for(unsigned i=0;i<4;i++){struct ap_reply a=ad_call(io,r,(struct ap_request){0x42000601,1,0x02000200u|commands[i],0,0});if(a.status||a.value!=1){r->code=2;return;}r->available|=1u<<i;}
 r->phase=2;struct ap_reply a=ad_call(io,r,(struct ap_request){0x42000207,1,0x24,0,0});if(a.status||a.value!=1){r->code=3;return;}
 r->phase=3;if(!io->prepare(io->ctx)){r->code=4;r->finished=io->finish(io->ctx);return;}r->prepared=1;
 r->phase=4;a=ad_call(io,r,(struct ap_request){0x42000201,0x82,0x24,AP_METADATA_BASE,0});if(!ap_done(a)){r->code=5;r->pinned=ap_uncertain(a);if(!r->pinned)r->finished=io->finish(io->ctx);return;}r->init=1;r->pinned=1;
 r->phase=5;a=ad_call(io,r,(struct ap_request){0x42000202,3,0x24,0x9ed80000,image_bytes});if(ap_uncertain(a)){r->code=6;return;}r->setup=ap_done(a);r->code=6;
 if(r->setup){r->phase=6;r->loaded=io->load(io->ctx);r->code=7;}
 if(r->loaded){r->phase=7;a=ad_call(io,r,(struct ap_request){0x42000205,1,0x24,0,0});if(ap_uncertain(a)){r->code=8;return;}r->authenticated=ap_done(a);r->code=8;}
 r->phase=8;a=ad_call(io,r,(struct ap_request){0x42000206,1,0x24,0,0});if(!ap_done(a)){r->code=9;return;}r->shutdown=1;r->pinned=0;
 r->phase=9;r->finished=io->finish(io->ctx);if(!r->finished){r->code=10;return;}
 if(r->authenticated){r->phase=10;r->code=0;}
}
#endif
