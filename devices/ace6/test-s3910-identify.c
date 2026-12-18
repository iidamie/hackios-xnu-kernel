// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "input/S3910Identify.h"
struct fake {
  uint8_t header[4],body[39];unsigned calls,fail;
};
static int transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
  struct fake *f=ctx;f->calls++;
  assert(f->calls<=2);for(size_t i=0;i<n;i++)assert(tx[i]==0xff);
  if(f->calls==f->fail)return 0;
  assert(n==(f->calls==1?4u:(unsigned)f->header[2]+7u));
  memcpy(rx,f->calls==1?f->header:f->body,n);return 1;
}
static struct fake valid(unsigned n) {
  struct fake f={.header={0xa5,0x10,(uint8_t)n,0}};
  memset(f.body,0x5a,sizeof(f.body));f.body[0]=0xa5;f.body[1]=3;
  uint8_t *p=f.body+2;memset(p,0,n);p[0]=1;p[1]=1;
  memcpy(p+2,"S3910",5);p[18]=0x78;p[19]=0x56;p[20]=0x34;p[21]=0x12;
  p[22]=0;p[23]=1;if(n>=26){p[24]=0;p[25]=2;}return f;
}
static enum ace6_s3910_result probe(struct fake *f,struct ace6_s3910_identity *id) {
  struct ace6_s3910_bus b={f,transfer};return ace6_s3910_read_startup(&b,id);
}
int main(void) {
  struct fake f=valid(24);struct ace6_s3910_identity id;
  assert(probe(&f,&id)==S3910IdentifyOk&&id.build==0x12345678&&id.max_write==256&&id.max_read==0&&!strcmp(id.part,"S3910"));
  f=valid(32);assert(probe(&f,&id)==S3910IdentifyOk&&id.max_read==512);
  f=valid(24);f.header[0]=0xff;assert(probe(&f,&id)==S3910BadHeader&&f.calls==1);
  f=valid(24);f.header[1]=4;assert(probe(&f,&id)==S3910NotIdentify&&f.calls==1);
  f=valid(24);f.header[2]=255;f.header[3]=255;assert(probe(&f,&id)==S3910BadLength&&f.calls==1);
  f=valid(24);f.body[1]=0x10;assert(probe(&f,&id)==S3910BadContinuation);
  f=valid(24);f.body[26]=0;assert(probe(&f,&id)==S3910BadPadding);
  f=valid(24);f.body[27]=0;assert(probe(&f,&id)==S3910UnsupportedIntegrity);
  f=valid(24);f.body[2]=2;assert(probe(&f,&id)==S3910BadIdentity);
  f=valid(24);f.body[4]=0xff;assert(probe(&f,&id)==S3910BadIdentity);
  f=valid(24);f.body[24]=0;f.body[25]=0;assert(probe(&f,&id)==S3910BadIdentity);
  f=valid(24);f.fail=1;assert(probe(&f,&id)==S3910BusError&&f.calls==1);
  f=valid(24);f.fail=2;assert(probe(&f,&id)==S3910BusError&&id.build==0);
  f=valid(24);id.build=123;assert(ace6_s3910_decode_identify(f.header,4,f.body,30,&id)==S3910BadLength&&id.build==0);
  for(unsigned n=24;n<=32;n++) {
    f=valid(n);assert(probe(&f,&id)==S3910IdentifyOk&&id.max_read==(n>=26?512:0));
  }
  f=valid(24);f.header[2]=23;assert(probe(&f,&id)==S3910BadLength&&f.calls==1);
  f=valid(24);f.header[2]=33;assert(probe(&f,&id)==S3910BadLength&&f.calls==1);
  puts("S3910 startup identity: 25 cases PASS; actual 28-byte and bounded partial extensions, 0xff fill, malformed/CRC-extension fail-closed.");
  return 0;
}
