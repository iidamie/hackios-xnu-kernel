// SPDX-License-Identifier: MIT
// Device-owned TouchComm v1 startup identification, from pinned Synaptics source.
// Transport and power are supplied by the caller. No reset/firmware/flash command.
#ifndef ACE6_S3910_IDENTIFY_H
#define ACE6_S3910_IDENTIFY_H
#include <stddef.h>
#include <stdint.h>
enum ace6_s3910_result {
  S3910IdentifyOk, S3910BadHeader, S3910NotIdentify, S3910BadLength,
  S3910BadContinuation, S3910BadPadding, S3910UnsupportedIntegrity,
  S3910BadIdentity, S3910BusError
};
struct ace6_s3910_identity {
  uint8_t version,mode;
  char part[17];
  uint32_t build;
  uint16_t max_write,max_read;
};
static enum ace6_s3910_result ace6_s3910_decode_identify(
    const uint8_t *header,size_t hn,const uint8_t *continuation,size_t cn,
    struct ace6_s3910_identity *out) {
  struct ace6_s3910_identity id={0};
  if(!out)return S3910BadHeader;
  *out=id;
  if(!header||hn!=4||header[0]!=0xa5)return S3910BadHeader;
  if(header[1]!=0x10)return S3910NotIdentify;
  unsigned n=(unsigned)header[2]|((unsigned)header[3]<<8);
  // OnePlus copies MIN(sizeof(id_info), payload_length), not an exact struct
  // size. Ace6 reports 28 bytes; accept bounded partial extensions after the
  // complete 24-byte base. This still handles TouchComm v1 framing only.
  if(n<24||n>32)return S3910BadLength;
  if(!continuation||cn!=n+7)return S3910BadLength;
  if(continuation[0]!=0xa5||continuation[1]!=3)return S3910BadContinuation;
  const uint8_t *p=continuation+2;
  if(p[n]!=0x5a)return S3910BadPadding;
  // Probe four trailer bytes as OnePlus v1_detect does. Integrity extensions
  // require a dedicated verifier before this port can accept their payload.
  for(unsigned i=1;i<=4;i++)if(p[n+i]!=0x5a)return S3910UnsupportedIntegrity;
  id.version=p[0];id.mode=p[1];
  if(id.version!=1||id.mode==0||id.mode==0xff)return S3910BadIdentity;
  unsigned printable=0;
  for(unsigned i=0;i<16;i++) {
    if(p[2+i]>=0x20&&p[2+i]<=0x7e){id.part[i]=(char)p[2+i];printable++;}
    else if(p[2+i]==0)id.part[i]=0;
    else return S3910BadIdentity;
  }
  if(!printable)return S3910BadIdentity;
  id.build=(uint32_t)p[18]|((uint32_t)p[19]<<8)|((uint32_t)p[20]<<16)|((uint32_t)p[21]<<24);
  id.max_write=(uint16_t)(p[22]|((uint16_t)p[23]<<8));
  if(n>=26)id.max_read=(uint16_t)(p[24]|((uint16_t)p[25]<<8));
  if(id.max_write<3||id.max_write==UINT16_MAX)return S3910BadIdentity;
  *out=id;return S3910IdentifyOk;
}
// A transfer must clock exactly n bytes under one chip-select assertion,
// mode 0, MSB first. Pure reads transmit 0xff, matching hbp_spi.c.
struct ace6_s3910_bus {
  void *ctx;
  int (*transfer)(void *,const uint8_t *,uint8_t *,size_t);
};
static enum ace6_s3910_result ace6_s3910_read_startup(
    struct ace6_s3910_bus *bus,struct ace6_s3910_identity *out) {
  uint8_t tx[39],header[4],body[39];
  if(!out)return S3910BadHeader;
  *out=(struct ace6_s3910_identity){0};
  if(!bus||!bus->transfer)return S3910BusError;
  for(unsigned i=0;i<sizeof(tx);i++)tx[i]=0xff;
  if(!bus->transfer(bus->ctx,tx,header,sizeof(header)))return S3910BusError;
  if(header[0]!=0xa5)return S3910BadHeader;
  if(header[1]!=0x10)return S3910NotIdentify;
  unsigned n=(unsigned)header[2]|((unsigned)header[3]<<8);
  if(n<24||n>32)return S3910BadLength;
  if(!bus->transfer(bus->ctx,tx,body,n+7))return S3910BusError;
  return ace6_s3910_decode_identify(header,sizeof(header),body,n+7,out);
}
#endif
