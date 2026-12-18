// SPDX-License-Identifier: MIT
// Device-owned, fixed-address read-word protocol. No data/control writes,
// unseal, manufacturer-access, authentication, calibration or charger commands.
#ifndef ACE6_SN28_READ_H
#define ACE6_SN28_READ_H
#include <stdint.h>
enum xg_result {XgOk,XgIo,XgConfig,XgBusy,XgNack,XgArbitration,XgClock,XgRestore,XgData,XgRegister};
enum {XgSda,XgScl};
struct xg_bus {void *ctx;int (*low)(void *,unsigned,unsigned);int (*sample)(void *,unsigned);void (*delay)(void *,unsigned);};
static int xg_register_allowed(unsigned r){return r==6||r==8||r==10||r==12||r==44;}
static enum xg_result xg_clock_high(struct xg_bus *b){
 if(!b->low(b->ctx,XgScl,0))return XgIo;
 for(unsigned n=0;n<1000;n++){int v=b->sample(b->ctx,XgScl);if(v<0)return XgIo;if(v)return XgOk;b->delay(b->ctx,1);}return XgClock;
}
static enum xg_result xg_start(struct xg_bus *b){
 if(!b->low(b->ctx,XgSda,0))return XgIo;enum xg_result r=xg_clock_high(b);if(r)return r;
 int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;if(!v)return XgBusy;
 b->delay(b->ctx,5);if(!b->low(b->ctx,XgSda,1))return XgIo;b->delay(b->ctx,5);
 return b->low(b->ctx,XgScl,1)?XgOk:XgIo;
}
static enum xg_result xg_stop(struct xg_bus *b){
 if(!b->low(b->ctx,XgSda,1))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;b->delay(b->ctx,5);
 if(!b->low(b->ctx,XgSda,0))return XgIo;b->delay(b->ctx,5);
 int v=b->sample(b->ctx,XgSda);return v<0?XgIo:v?XgOk:XgBusy;
}
static enum xg_result xg_send(struct xg_bus *b,unsigned byte){
 for(int bit=7;bit>=0;bit--){unsigned one=(byte>>bit)&1;
  if(!b->low(b->ctx,XgSda,!one))return XgIo;b->delay(b->ctx,5);
  enum xg_result r=xg_clock_high(b);if(r)return r;
  if(one){int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;if(!v)return XgArbitration;}
  b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1))return XgIo;
 }
 if(!b->low(b->ctx,XgSda,0))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;int ack=b->sample(b->ctx,XgSda);
 b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1)||ack<0)return XgIo;
 return ack?XgNack:XgOk;
}
static enum xg_result xg_receive(struct xg_bus *b,unsigned nack,uint8_t *out){
 unsigned value=0;if(!b->low(b->ctx,XgSda,0))return XgIo;
 for(unsigned bit=0;bit<8;bit++){
  b->delay(b->ctx,5);enum xg_result r=xg_clock_high(b);if(r)return r;
  int v=b->sample(b->ctx,XgSda);if(v<0)return XgIo;value=(value<<1)|(unsigned)v;
  b->delay(b->ctx,5);if(!b->low(b->ctx,XgScl,1))return XgIo;
 }
 if(!b->low(b->ctx,XgSda,!nack))return XgIo;b->delay(b->ctx,5);
 enum xg_result r=xg_clock_high(b);if(r)return r;b->delay(b->ctx,5);
 if(!b->low(b->ctx,XgScl,1)||!b->low(b->ctx,XgSda,0))return XgIo;
 *out=(uint8_t)value;return XgOk;
}
static enum xg_result xg_read_word(struct xg_bus *b,unsigned reg,uint16_t *out){
 if(!b||!out||!b->low||!b->sample||!b->delay)return XgIo;
 if(!xg_register_allowed(reg))return XgRegister;
 enum xg_result r=xg_start(b);if(r)return r;
 uint8_t lo=0,hi=0;
 if(!(r=xg_send(b,0xaa))&&!(r=xg_send(b,reg))&&!(r=xg_start(b))&&
    !(r=xg_send(b,0xab))&&!(r=xg_receive(b,0,&lo)))r=xg_receive(b,1,&hi);
 // Never generate STOP after losing arbitration to another master.
 if(r!=XgArbitration&&r!=XgBusy){enum xg_result stop=xg_stop(b);if(!r)r=stop;}
 if(!r)*out=(uint16_t)(lo|((uint16_t)hi<<8));return r;
}
struct xg_raw {uint16_t temperature,voltage,flags,current,soc;};
static int xg_raw_valid(const struct xg_raw *r){
 return r->temperature>=2331&&r->temperature<=3731&&r->voltage>=4000&&r->voltage<=10000&&r->soc<=100;
}
#endif
