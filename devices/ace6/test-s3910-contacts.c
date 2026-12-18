// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "input/S3910Contacts.h"
struct fake {unsigned calls,delays,kind;};
static int transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
  struct fake *f=ctx;f->calls++;memset(rx,0,n);
  if(f->calls==1){assert(n==3&&tx[0]==0x20);return 1;}
  for(size_t i=0;i<n;i++)assert(tx[i]==0xff);
  if(n==4){rx[0]=0xa5;rx[1]=f->kind==2?0x0f:f->kind==5?0:1;rx[2]=f->kind==1?0xff:(f->kind==3||f->kind==4)?4:0;rx[3]=f->kind==1?0xff:0;return 1;}
  assert(n==7);rx[0]=0xa5;rx[1]=f->kind==4?2:3;rx[6]=0x5a;return 1;
}
static void delay_us(void *ctx,uint32_t n){struct fake*f=ctx;assert(n==20000||n==200);f->delays++;}
int main(void) {
  struct fake f={0};struct ace6_tcm_bus b={&f,transfer,delay_us};struct ace6_tcm_packet p;
  assert(ace6_tcm_command(&b,0x20,NULL,0,&p)&&p.code==1&&f.calls==2);
  f=(struct fake){.kind=1};assert(!ace6_tcm_command(&b,0x20,NULL,0,&p)&&f.calls==2);
  f=(struct fake){.kind=2};assert(!ace6_tcm_command(&b,0x20,NULL,0,&p));
  f=(struct fake){.kind=3};assert(ace6_tcm_command(&b,0x20,NULL,0,&p)&&p.n==4&&f.calls==3);
  f=(struct fake){.kind=4};assert(!ace6_tcm_command(&b,0x20,NULL,0,&p));
  f=(struct fake){.kind=5};assert(!ace6_tcm_command(&b,0x20,NULL,0,&p)&&f.calls==26&&f.delays==25);
  uint8_t dc[]={0x11,2,0};assert(ace6_tcm_command_allowed(0x24,dc,3));
  assert(!ace6_tcm_command_allowed(0x28,NULL,0)&&!ace6_tcm_command_allowed(0x12,dc,3));
  dc[1]=1;assert(!ace6_tcm_command_allowed(0x24,dc,3));
  uint8_t cfg[128]={0};memcpy(cfg,ace6_tcm_layout,sizeof(ace6_tcm_layout));
  assert(ace6_tcm_command_allowed(0x26,cfg,sizeof(cfg)));cfg[100]=1;assert(!ace6_tcm_command_allowed(0x26,cfg,sizeof(cfg)));
  p=(struct ace6_tcm_packet){.code=1,.n=48};p.data[12]=128;p.data[14]=100;p.data[32]=0xaf;p.data[33]=0x31;p.data[34]=0x5f;p.data[35]=0x6d;p.data[36]=10;
  struct ace6_tcm_info info;assert(ace6_tcm_app_info(&p,&info)&&info.x==12719&&info.y==27999&&info.slots==10);
  p.data[14]=0;p.data[15]=4;assert(ace6_tcm_app_info(&p,&info)&&info.payload_bytes==1024);
  p.data[14]=100;p.data[15]=0;
  p.data[36]=11;assert(!ace6_tcm_app_info(&p,&info));p.data[36]=10;assert(ace6_tcm_app_info(&p,&info));
  p=(struct ace6_tcm_packet){.code=0x11,.n=50};for(unsigned i=0;i<10;i++)p.data[5*i]=(uint8_t)i;
  p.data[0]=0x10;p.data[1]=100;p.data[3]=200;struct ace6_tcm_point points[10];
  assert(ace6_tcm_decode(&p,&info,points)&&points[0].active&&points[0].x==100&&points[0].y==200&&!points[1].active);
  p.data[5]=0x21;p.data[6]=50;assert(ace6_tcm_decode(&p,&info,points)&&points[1].active);
  p.data[5]=0x20;assert(!ace6_tcm_decode(&p,&info,points));p.data[5]=1;
  p.data[1]=0xff;p.data[2]=0xff;assert(!ace6_tcm_decode(&p,&info,points));
  p.n=49;assert(!ace6_tcm_decode(&p,&info,points));
  puts("S3910 contacts: 19 command/bounds/report cases PASS; only volatile allowlisted commands; fixed ten-slot layout, duplicate/range/truncation rejection.");
  return 0;
}
