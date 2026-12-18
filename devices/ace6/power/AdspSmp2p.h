// SPDX-License-Identifier: MIT
// APPS->ADSP item 429 only. Allocation caller owns hardware lock 3.
#ifndef ACE6_ADSP_SMP2P_H
#define ACE6_ADSP_SMP2P_H
struct av_io {void *ctx;uint32_t (*read)(void *,uint32_t);int (*write)(void *,uint32_t,uint32_t);void (*barrier)(void *);void (*ring)(void *);};
struct av_state {unsigned code,allocating,published,features,ready,stop_requested,stop_ack;uint32_t partition,entry,item,after,remote,state,remote_flags,polls;};
static int av_read(void *ctx,uint32_t at,void *out,uint32_t n){struct av_io *io=ctx;if((at&3)||(n&3)||at>0x200000||n>0x200000-at)return 0;for(unsigned i=0;i<n;i+=4){uint32_t v=io->read(io->ctx,at+i);for(unsigned k=0;k<4;k++)((uint8_t *)out)[i+k]=(uint8_t)(v>>(8*k));}return 1;}
static int av_put(struct av_io *io,uint32_t at,uint32_t v){if(!io->write(io->ctx,at,v))return 0;io->barrier(io->ctx);return io->read(io->ctx,at)==v;}
static void av_allocate(struct av_io *io,struct av_state *r){
 memset(r,0,sizeof(*r));r->code=1;struct ag_io read={io,av_read,0x200000,0};struct ag_result before;ag_probe(&read,&before);
 if(before.code||before.mask!=12||before.entries!=2||before.cached-before.uncached<360)return;
 r->partition=before.partition;r->entry=before.partition+before.uncached;r->item=r->entry+16;r->after=before.uncached+360;r->allocating=1;r->code=2;
 int ok=1;for(unsigned i=0;i<360&&ok;i+=4)ok=av_put(io,r->entry+i,0);
 ok=ok&&av_put(io,r->entry,0xa5a5|(429u<<16))&&av_put(io,r->entry+4,344)&&av_put(io,r->entry+8,4)&&av_put(io,r->entry+12,0);
 ok=ok&&av_put(io,r->item,0x504d5324)&&av_put(io,r->item+8,0x20000)&&av_put(io,r->item+12,0x10010);
 static const uint8_t name[16]="master-kernel";for(unsigned i=0;i<4&&ok;i++)ok=av_put(io,r->item+20+4*i,af_u32(name+4*i));
 ok=ok&&av_put(io,r->item+4,0x101);if(!ok){r->allocating=0;return;}
 io->barrier(io->ctx);if(!av_put(io,r->partition+12,r->after)){r->allocating=0;return;}
 r->published=1;r->allocating=0;ag_probe(&read,&before);if(before.code||!(before.mask&1)||before.item[0].offset!=r->item||before.item[0].size!=340||!before.smp[0].valid||!before.smp[0].kernel_present)return;
 r->code=0;io->ring(io->ctx);
}
static int av_sync(struct av_io *io,struct av_state *r){
 if(r->code||!r->published)return 0;r->polls++;struct ag_io read={io,av_read,0x200000,0};struct ag_result s;ag_probe(&read,&s);
 if(s.code||!(s.mask&2)||!s.smp[1].valid||!s.smp[1].kernel_present||s.item[0].offset!=r->item)return 0;
 r->remote=s.item[1].offset;r->state=s.smp[1].kernel_value;r->remote_flags=s.smp[1].flags;
 unsigned feature=s.smp[1].features&1;uint32_t version=1|(feature<<8);
 if(io->read(io->ctx,r->item+4)!=version){if(!av_put(io,r->item+4,version))return 0;io->ring(io->ctx);}r->features=feature;
 uint32_t flags=io->read(io->ctx,r->item+16),want=(flags&~2u)|((r->remote_flags&1)?2u:0);
 if(feature&&flags!=want){if(!av_put(io,r->item+16,want))return 0;io->ring(io->ctx);}
 r->ready=(r->state&2)&&!(r->state&1);r->stop_ack=(r->state&8)!=0;return 1;
}
static int av_stop(struct av_io *io,struct av_state *r){
 if(!av_sync(io,r)||!r->ready||r->stop_ack)return 0;
 uint32_t value=io->read(io->ctx,r->item+36);if(!av_put(io,r->item+36,value|1))return 0;r->stop_requested=1;io->ring(io->ctx);return 1;
}
static void av_stop_clear(struct av_io *io,struct av_state *r){
 if(!r->stop_requested)return;uint32_t value=io->read(io->ctx,r->item+36);(void)av_put(io,r->item+36,value&~1u);io->ring(io->ctx);
}
#endif
