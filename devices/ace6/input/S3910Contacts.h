// SPDX-License-Identifier: MIT
// TouchComm v1/no-CRC session, negotiated from the verified startup identity.
// Only volatile report/DC commands are allowed; no NVM commit or firmware ops.
#ifndef ACE6_S3910_CONTACTS_H
#define ACE6_S3910_CONTACTS_H
#include <stddef.h>
#include <stdint.h>
#define ACE6_TCM_MAX 512
struct ace6_tcm_bus {
  void *ctx;
  int (*transfer)(void *,const uint8_t *,uint8_t *,size_t);
  void (*delay)(void *,uint32_t);
};
struct ace6_tcm_packet {uint8_t code;unsigned n;uint8_t data[ACE6_TCM_MAX];};
struct ace6_tcm_info {unsigned x,y,slots,config_bytes,payload_bytes;};
struct ace6_tcm_point {unsigned active,x,y;};
static const uint8_t ace6_tcm_layout[]={2,6,4,7,4,8,16,9,16,3,0};
static unsigned act_le(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
enum ace6_tcm_read_reason {
  Ace6ReadOk, Ace6ReadHeaderTransfer, Ace6ReadMarker, Ace6ReadLength,
  Ace6ReadStatus, Ace6ReadBodyTransfer, Ace6ReadPrefix, Ace6ReadPadding
};
// Valid bit 0: complete header; bit 1: complete continuation. Failed bus
// transfers expose no bytes, since a backend may leave its RX buffer unwritten.
struct ace6_tcm_wire {uint8_t header[4],prefix[2],padding,valid;unsigned bytes;};
static enum ace6_tcm_read_reason ace6_tcm_read_detailed(struct ace6_tcm_bus *b,
    struct ace6_tcm_packet *p,struct ace6_tcm_wire *wire) {
  uint8_t tx[ACE6_TCM_MAX+3],rx[ACE6_TCM_MAX+3],h[4];
  *wire=(struct ace6_tcm_wire){0};
  p->code=0xff;p->n=0;
  for(unsigned i=0;i<sizeof(tx);i++)tx[i]=0xff;
  if(!b->transfer(b->ctx,tx,h,4))return Ace6ReadHeaderTransfer;
  for(unsigned i=0;i<4;i++)wire->header[i]=h[i];
  wire->valid=1;wire->bytes=act_le(h+2);
  if(h[0]!=0xa5)return Ace6ReadMarker;
  unsigned n=wire->bytes;if(n>ACE6_TCM_MAX)return Ace6ReadLength;
  if(h[1]==3||h[1]==0xff)return Ace6ReadStatus;
  p->code=h[1];
  if(!n)return Ace6ReadOk;
  b->delay(b->ctx,200);
  if(!b->transfer(b->ctx,tx,rx,n+3))return Ace6ReadBodyTransfer;
  wire->valid=3;wire->prefix[0]=rx[0];wire->prefix[1]=rx[1];wire->padding=rx[n+2];
  if(rx[0]!=0xa5||rx[1]!=3)return Ace6ReadPrefix;
  if(rx[n+2]!=0x5a)return Ace6ReadPadding;
  for(unsigned i=0;i<n;i++)p->data[i]=rx[i+2];
  p->n=n;return Ace6ReadOk;
}
static int ace6_tcm_read(struct ace6_tcm_bus *b,struct ace6_tcm_packet *p) {
  struct ace6_tcm_wire wire;
  return ace6_tcm_read_detailed(b,p,&wire)==Ace6ReadOk;
}
static int ace6_tcm_command_allowed(uint8_t c,const uint8_t *p,unsigned n) {
  if(c==0x20||c==0x25)return n==0;
  if(c==5||c==6)return p&&n==1&&p[0]==0x11;
  if(c==0x24)return p&&n==3&&((p[0]==0x11&&p[1]==2)||(p[0]==1&&p[1]==1))&&p[2]==0;
  if(c==0x26) {
    if(!p||n<sizeof(ace6_tcm_layout)||n>ACE6_TCM_MAX)return 0;
    for(unsigned i=0;i<sizeof(ace6_tcm_layout);i++)if(p[i]!=ace6_tcm_layout[i])return 0;
    for(unsigned i=sizeof(ace6_tcm_layout);i<n;i++)if(p[i])return 0;
    return 1;
  }
  return 0;
}
static int ace6_tcm_command(struct ace6_tcm_bus *b,uint8_t cmd,const uint8_t *data,
    unsigned n,struct ace6_tcm_packet *response) {
  uint8_t tx[ACE6_TCM_MAX+3],rx[ACE6_TCM_MAX+3];
  if(!ace6_tcm_command_allowed(cmd,data,n))return 0;
  tx[0]=cmd;tx[1]=(uint8_t)n;tx[2]=(uint8_t)(n>>8);
  for(unsigned i=0;i<n;i++)tx[i+3]=data[i];
  if(!b->transfer(b->ctx,tx,rx,n+3))return 0;
  for(unsigned i=0;i<25;i++) {
    b->delay(b->ctx,20000);
    if(!ace6_tcm_read(b,response))return 0;
    if(response->code==1)return 1;
    if(response->code==0x10)return 0; // unexpected reset loses this session
    if(response->code<0x10&&response->code!=0&&response->code!=4)return 0;
  }
  return 0;
}
static int ace6_tcm_app_info(const struct ace6_tcm_packet *p,struct ace6_tcm_info *i) {
  *i=(struct ace6_tcm_info){0};
  if(p->code!=1||p->n<38||act_le(p->data+2))return 0;
  i->config_bytes=act_le(p->data+12);i->payload_bytes=act_le(p->data+14);
  i->x=act_le(p->data+32);i->y=act_le(p->data+34);i->slots=act_le(p->data+36);
  return i->config_bytes>=sizeof(ace6_tcm_layout)&&i->config_bytes<=ACE6_TCM_MAX&&
    i->slots>0&&i->slots<=10&&i->payload_bytes>=5*i->slots&&
    i->x>=1271&&i->y>=2799;
}
enum ace6_tcm_decode_reason {Ace6DecodeOk,Ace6DecodeLayout,Ace6DecodeSlot,
  Ace6DecodeDuplicate,Ace6DecodeCoordinate};
static enum ace6_tcm_decode_reason ace6_tcm_decode_detailed(const struct ace6_tcm_packet *p,
    const struct ace6_tcm_info *info,struct ace6_tcm_point points[10],unsigned *index) {
  *index=0xff;
  if(!info->slots||info->slots>10||p->code!=0x11||p->n!=5*info->slots)return Ace6DecodeLayout;
  struct ace6_tcm_point result[10]={{0}};unsigned seen=0;
  for(unsigned i=0;i<info->slots;i++) {
    const uint8_t *d=p->data+5*i;unsigned id=d[0]&15,status=d[0]>>4;
    *index=i;
    if(id>=info->slots)return Ace6DecodeSlot;
    if(seen&(1u<<id))return Ace6DecodeDuplicate;
    seen|=1u<<id;
    if(status==1||status==2) {
      unsigned x=act_le(d+1),y=act_le(d+3);
      if(x>info->x||y>info->y)return Ace6DecodeCoordinate;
      result[id]=(struct ace6_tcm_point){1,x,y};
    }
  }
  for(unsigned i=0;i<10;i++)points[i]=result[i];
  *index=0xff;return Ace6DecodeOk;
}
static int ace6_tcm_decode(const struct ace6_tcm_packet *p,const struct ace6_tcm_info *info,
    struct ace6_tcm_point points[10]) {
  unsigned index;return ace6_tcm_decode_detailed(p,info,points,&index)==Ace6DecodeOk;
}
#endif
