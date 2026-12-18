// SPDX-License-Identifier: MIT
// Caller serializes AOP mailbox access. Only fixed ADSP load_state messages.
#ifndef ACE6_ADSP_QMP_H
#define ACE6_ADSP_QMP_H
struct aq_state {unsigned code,link_owned,channel_owned,on_sent,off_sent,pending,closed;uint32_t box,size;};
static void aq_ring(struct ax_io *io){io->write(io->ctx,0x40600c,0);}
static int aq_wait(struct ax_io *io,unsigned off,uint32_t value){for(unsigned i=0;i<10000;i++){if(ax_rd(io,0xc300000+off)==value)return 1;io->delay(io->ctx,100);}return 0;}
static int aq_close(struct ax_io *io,struct aq_state *r){
 if(r->pending||(r->box&&ax_rd(io,0xc300000+r->box)))return 0;
 if(r->channel_owned){io->write(io->ctx,0xc30002c,0xffff0000);aq_ring(io);if(!aq_wait(io,0x30,0xffff0000))return 0;}
 if(r->link_owned){io->write(io->ctx,0xc300024,0xffff0000);aq_ring(io);if(!aq_wait(io,0x28,0xffff0000))return 0;}
 r->closed=1;return 1;
}
static int aq_open(struct ax_io *io,struct aq_state *r){
 memset(r,0,sizeof(*r));r->code=1;
 if(ax_rd(io,0xc300000)!=0x4d41494c||ax_rd(io,0xc300004)!=1)return 0;
 r->box=ax_rd(io,0xc300038);r->size=ax_rd(io,0xc300034);
 if(r->box<0x3c||(r->box&3)||r->box>=0x400||r->size<68||r->size>0x400-r->box)return 0;
 uint32_t peer=ax_rd(io,0xc300020),peer_size=ax_rd(io,0xc30001c);
 if(peer_size&&(peer<0x3c||peer>=0x400||peer_size>0x400-peer||((uint64_t)peer<r->box+r->size&&(uint64_t)r->box<peer+peer_size)))return 0;
 r->code=2;if(ax_rd(io,0xc300000+r->box))return 0;
 uint32_t remote=ax_rd(io,0xc30000c);if(remote!=0xffff)return 0;
 if(ax_rd(io,0xc300024)!=0xffff){r->link_owned=1;io->write(io->ctx,0xc300010,remote);io->write(io->ctx,0xc300024,0xffff);aq_ring(io);}
 if(!aq_wait(io,0x28,0xffff))return 0;
 if(ax_rd(io,0xc30002c)!=0xffff){r->channel_owned=1;io->write(io->ctx,0xc30002c,0xffff);aq_ring(io);}
 if(!aq_wait(io,0x14,0xffff))return 0;
 io->write(io->ctx,0xc300018,0xffff);aq_ring(io);
 if(!aq_wait(io,0x30,0xffff))return 0;r->code=0;return 1;
}
static int aq_send(struct ax_io *io,struct aq_state *r,unsigned on){
 if(r->code||r->pending||on>1||r->box<0x3c||r->box>0x400-68)return 0;
 if(ax_rd(io,0xc300000+r->box))return 0;
 uint8_t text[64]={0};const char *s=on?"{class: image, res: load_state, name: adsp, val: on}":"{class: image, res: load_state, name: adsp, val: off}";memcpy(text,s,strlen(s));
 for(unsigned i=0;i<16;i++)io->write(io->ctx,0xc300000+r->box+4+4*i,af_u32(text+4*i));
 r->pending=1;io->write(io->ctx,0xc300000+r->box,64);(void)ax_rd(io,0xc300000+r->box);aq_ring(io);
 if(!aq_wait(io,r->box,0)){r->code=3;return 0;}r->pending=0;if(on)r->on_sent=1;else r->off_sent=1;return 1;
}
#endif
