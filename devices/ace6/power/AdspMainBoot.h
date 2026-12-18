// SPDX-License-Identifier: MIT
// Main firmware startup/ready/stop/shutdown probe; no GLINK client messages.
#ifndef ACE6_ADSP_MAIN_BOOT_H
#define ACE6_ADSP_MAIN_BOOT_H
struct ab_io {struct ap_io scm;void *ctx;int (*prepare)(void *);int (*dtb_load)(void *);int (*main_load)(void *);int (*smem)(void *);int (*ready)(void *);int (*stop)(void *);int (*finish)(void *);};
struct ab_state {unsigned code,phase,calls,prepared,dtb_init,dtb_setup,dtb_loaded,dtb_auth,main_init,main_setup,main_loaded,shared,main_auth,ready,stop_ack,main_shutdown,dtb_shutdown,pinned,finished;struct ap_reply last;};
static struct ap_reply ab_call(struct ab_io *io,struct ab_state *r,struct ap_request q){r->last=io->scm.call(io->scm.ctx,q);r->calls+=r->last.calls;return r->last;}
static void ab_run(struct ab_io *io,struct ab_state *r){
 memset(r,0,sizeof(*r));r->code=1;if(!io||!io->scm.call||!io->prepare||!io->dtb_load||!io->main_load||!io->smem||!io->ready||!io->stop||!io->finish)return;
 unsigned commands[]={1,2,5,6};r->phase=1;for(unsigned i=0;i<4;i++){struct ap_reply a=ab_call(io,r,(struct ap_request){0x42000601,1,0x02000200u|commands[i],0,0});if(a.status||a.value!=1){r->code=2;return;}}
 r->phase=2;for(unsigned i=0;i<2;i++){struct ap_reply a=ab_call(io,r,(struct ap_request){0x42000207,1,i?1:0x24,0,0});if(a.status||a.value!=1){r->code=3;return;}}
 r->phase=3;if(!io->prepare(io->ctx)){r->code=4;r->finished=io->finish(io->ctx);return;}r->prepared=1;
 r->phase=4;struct ap_reply a=ab_call(io,r,(struct ap_request){0x42000201,0x82,0x24,AP_METADATA_BASE,0});if(!ap_done(a)){r->code=5;r->pinned=ap_uncertain(a);if(!r->pinned)r->finished=io->finish(io->ctx);return;}r->dtb_init=1;r->pinned=1;
 r->phase=5;a=ab_call(io,r,(struct ap_request){0x42000202,3,0x24,0x9ed80000,0x27000});r->code=6;if(ap_uncertain(a))return;if(!ap_done(a))goto dtb_down;r->dtb_setup=1;
 r->phase=6;r->code=7;if(!io->dtb_load(io->ctx))goto dtb_down;r->dtb_loaded=1;
 r->phase=7;a=ab_call(io,r,(struct ap_request){0x42000205,1,0x24,0,0});r->code=8;if(ap_uncertain(a))return;if(!ap_done(a))goto dtb_down;r->dtb_auth=1;
 r->phase=8;a=ab_call(io,r,(struct ap_request){0x42000201,0x82,1,AP_METADATA_BASE+AP_METADATA_SLOT,0});r->code=9;if(ap_uncertain(a))return;if(!ap_done(a))goto dtb_down;r->main_init=1;
 r->phase=9;a=ab_call(io,r,(struct ap_request){0x42000202,3,1,0x9ee00000,0x5080000});r->code=10;if(ap_uncertain(a))return;if(!ap_done(a))goto main_down;r->main_setup=1;
 r->phase=10;r->code=11;if(!io->main_load(io->ctx))goto main_down;r->main_loaded=1;
 r->phase=11;r->code=12;if(!io->smem(io->ctx))goto main_down;r->shared=1;
 r->phase=12;a=ab_call(io,r,(struct ap_request){0x42000205,1,1,0,0});r->code=13;if(ap_uncertain(a))return;if(!ap_done(a))goto main_down;r->main_auth=1;
 r->phase=13;r->code=14;r->ready=io->ready(io->ctx);
 r->phase=14;r->stop_ack=io->stop(io->ctx);
main_down:
 r->phase=15;a=ab_call(io,r,(struct ap_request){0x42000206,1,1,0,0});if(!ap_done(a)){r->code=15;return;}r->main_shutdown=1;
dtb_down:
 r->phase=16;a=ab_call(io,r,(struct ap_request){0x42000206,1,0x24,0,0});if(!ap_done(a)){r->code=16;return;}r->dtb_shutdown=1;r->pinned=0;
 r->phase=17;r->finished=io->finish(io->ctx);if(!r->finished){r->code=17;return;}
 if(r->ready&&r->stop_ack&&r->main_shutdown){r->phase=18;r->code=0;}
}
#endif
