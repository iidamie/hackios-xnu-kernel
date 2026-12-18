// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "input/TouchDiagnostics.h"
struct fault_bus {unsigned mode,calls,delays,n;};
static int transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
  struct fault_bus *f=ctx;f->calls++;
  for(size_t i=0;i<n;i++)assert(tx[i]==0xff);
  if(f->calls==1){
    assert(n==4);
    if(f->mode==Ace6ReadHeaderTransfer)return 0; // RX deliberately untouched
    rx[0]=f->mode==Ace6ReadMarker?0:0xa5;
    rx[1]=f->mode==Ace6ReadStatus?3:0x11;
    unsigned size=f->mode==Ace6ReadLength?513:f->n;
    rx[2]=(uint8_t)size;rx[3]=(uint8_t)(size>>8);return 1;
  }
  assert(f->calls==2&&n==f->n+3);
  if(f->mode==Ace6ReadBodyTransfer){rx[0]=0xee;return 0;}
  memset(rx,0,n);rx[0]=0xa5;rx[1]=f->mode==Ace6ReadPrefix?2:3;
  rx[n-1]=f->mode==Ace6ReadPadding?0:0x5a;return 1;
}
static void delay_us(void *ctx,uint32_t us){struct fault_bus *f=ctx;assert(us==200);f->delays++;}
int main(void){unsigned cases=0;
#define CHECK(c) do{assert(c);cases++;}while(0)
  struct ace6_tcm_packet p;struct ace6_tcm_wire wire;
  for(unsigned mode=0;mode<=Ace6ReadPadding;mode++){
    struct fault_bus f={.mode=mode,.n=5};struct ace6_tcm_bus b={&f,transfer,delay_us};
    memset(&p,0x6d,sizeof(p));memset(&wire,0xcc,sizeof(wire));
    CHECK((unsigned)ace6_tcm_read_detailed(&b,&p,&wire)==mode);
    CHECK(f.calls==(mode==0||mode>=Ace6ReadBodyTransfer?2u:1u));
    CHECK(f.delays==(f.calls==2?1u:0u));
    if(mode==Ace6ReadHeaderTransfer){struct ace6_tcm_wire zero={0};CHECK(!memcmp(&wire,&zero,sizeof(wire)));}
    else CHECK(wire.valid==(f.calls==2&&mode!=Ace6ReadBodyTransfer?3u:1u));
    if(mode)CHECK(p.n==0&&p.data[0]==0x6d);
    else CHECK(p.n==5&&p.code==0x11&&p.data[0]==0);
    if(mode==Ace6ReadBodyTransfer)CHECK(!wire.prefix[0]&&!wire.prefix[1]&&!wire.padding);
  }
  for(unsigned n=0;n<=512;n+=512){
    struct fault_bus f={.n=n};struct ace6_tcm_bus b={&f,transfer,delay_us};
    CHECK(ace6_tcm_read_detailed(&b,&p,&wire)==Ace6ReadOk&&p.n==n);
    CHECK(f.calls==(n?2u:1u));
  }
  struct ace6_tcm_info info={.slots=2,.x=12719,.y=27999};
  struct ace6_tcm_point points[10],saved[10];memset(points,0x5c,sizeof(points));memcpy(saved,points,sizeof(saved));
  unsigned index;
  p=(struct ace6_tcm_packet){.code=0x11,.n=10};p.data[0]=0x10;p.data[5]=1;
  p.n=9;CHECK(ace6_tcm_decode_detailed(&p,&info,points,&index)==Ace6DecodeLayout&&index==0xff);
  CHECK(!memcmp(points,saved,sizeof(points)));p.n=10;
  p.data[5]=2;CHECK(ace6_tcm_decode_detailed(&p,&info,points,&index)==Ace6DecodeSlot&&index==1);
  CHECK(!memcmp(points,saved,sizeof(points)));
  p.data[5]=0;CHECK(ace6_tcm_decode_detailed(&p,&info,points,&index)==Ace6DecodeDuplicate&&index==1);
  CHECK(!memcmp(points,saved,sizeof(points)));p.data[5]=1;
  p.data[1]=p.data[2]=0xff;CHECK(ace6_tcm_decode_detailed(&p,&info,points,&index)==Ace6DecodeCoordinate&&index==0);
  CHECK(!memcmp(points,saved,sizeof(points)));p.data[1]=p.data[2]=0;
  CHECK(ace6_tcm_decode_detailed(&p,&info,points,&index)==Ace6DecodeOk&&index==0xff&&points[0].active);
  struct ace6_touch_diagnostics d;memset(&d,0xff,sizeof(d));
  for(unsigned selector=0;selector<3;selector++){
    char out[58];memset(out,0x6d,sizeof(out));
    CHECK(ace6_touch_format(selector,&d,out,56));
    CHECK(strlen(out)<=55&&out[56]==0x6d&&out[57]==0x6d);
  }
  char tiny[55];memset(tiny,0x7a,sizeof(tiny));
  CHECK(!ace6_touch_format(0,&d,tiny,sizeof(tiny))&&tiny[0]==0x7a);
  CHECK(!ace6_touch_format(3,&d,tiny,sizeof(tiny)));
  printf("Touch diagnostics: %u fault/snapshot/atomic-decode/reply-bound cases PASS; ASan/UBSan.\n",cases);
  return 0;
}
