// SPDX-License-Identifier: MIT
#include "input/Ace6Buttons.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t version,groups,maps[12],owners[12],status,command,channel;
static unsigned writes,delays,begins,ends,locked,begin_denied;
static uint8_t pmic[2][256];
static uint32_t rd(void *ctx,uint64_t a){
 (void)ctx;if(a==0xc400000)return version;if(a==0xc400004)return groups;
 if(a>=0xc402000&&a<0xc402000+4*12)return maps[(a-0xc402000)/4];
 if(a>=0xc42d000&&a<0xc42d000+4*12)return owners[(a-0xc42d000)/4];
 assert(a>=0xc440000&&a<0xc440000+0x20*12&&locked);
 if((a-0xc440000)%0x20==8)return status;
 assert((a-0xc440000)%0x20==0x18);unsigned id=(maps[channel]>>8)&4095;
 assert(id==0x13||id==0x18d);return pmic[id==0x18d][(command>>4)&255];
}
static void wr(void *ctx,uint64_t a,uint32_t v){
 (void)ctx;assert(locked&&a>=0xc440000&&a<0xc440000+0x20*12&&(a-0xc440000)%0x20==0);
 assert((v&0xf800000fU)==(1U<<27));channel=(unsigned)((a-0xc440000)/0x20);command=v;writes++;
 unsigned p=((maps[channel]>>8)&4095)==0x18d;assert(ace6_buttons_reg_allowed(p,(v>>4)&255));
}
static void delay(void *ctx,uint32_t us){(void)ctx;assert(locked&&us==1);delays++;}
static int begin(void *ctx){(void)ctx;begins++;if(begin_denied)return 0;assert(!locked);locked=1;return 1;}
static void end(void *ctx){(void)ctx;assert(locked);locked=0;ends++;}
static struct ace6_buttons_io io={0,rd,wr,delay,begin,end};
static void reset(void){
 version=0x70020000;groups=10;memset(maps,0,sizeof(maps));memset(owners,0,sizeof(owners));memset(pmic,0,sizeof(pmic));
 maps[2]=0x13<<8;maps[5]=0x18d<<8;status=1;command=channel=writes=delays=begins=ends=locked=begin_denied=0;
 pmic[0][4]=1;pmic[0][5]=9;pmic[1][4]=0x10;pmic[1][5]=0x13;
 pmic[1][0x41]=1;pmic[1][0x42]=0;pmic[1][0x46]=0x80;pmic[1][0x10]=1;
}
int main(void){struct ace6_buttons_hw h;unsigned cases=0,mask,d,u;uint8_t out=0xaa;
#define SETUP(ok,expected_code) do{assert(ace6_buttons_setup(&io,&h)==(ok));assert(h.code==(expected_code));cases++;}while(0)
 reset();SETUP(1,Ace6ButtonsReady);assert(h.apid[0]==2&&h.apid[1]==5&&writes==13&&writes==begins&&begins==ends);
 assert(ace6_buttons_poll(&io,&h,&mask)&&mask==0);cases++;
 pmic[0][0x10]=0xc0;pmic[1][0x10]=0;assert(ace6_buttons_poll(&io,&h,&mask)&&mask==7);cases++;
 unsigned old=writes;assert(!ace6_buttons_read(&io,&h,0,0x40,&out)&&out==0xaa&&writes==old);cases++;
 assert(!ace6_buttons_read(&io,&h,2,4,&out)&&writes==old);cases++;
 reset();version=0x50020000;SETUP(0,Ace6ButtonsVersion);assert(!writes);
 reset();groups=0;SETUP(0,Ace6ButtonsVersion);
 reset();groups=2047;SETUP(0,Ace6ButtonsVersion);
 reset();maps[2]=0;SETUP(0,Ace6ButtonsMapping);assert(!writes);
 reset();maps[3]=maps[2];SETUP(0,Ace6ButtonsMapping);assert(!writes);
 reset();maps[3]=maps[2];owners[3]=2;SETUP(1,Ace6ButtonsReady);assert(h.apid[0]==2);
 reset();owners[2]=2;SETUP(1,Ace6ButtonsReady);assert(h.owner[0]==2);
 reset();maps[3]=maps[2];owners[2]=2;owners[3]=3;SETUP(0,Ace6ButtonsMapping);
 reset();maps[9]=UINT32_MAX;SETUP(0,Ace6ButtonsMapping);assert(!writes);
 reset();owners[2]=UINT32_MAX;SETUP(0,Ace6ButtonsMapping);assert(!writes);
 reset();pmic[0][5]=8;SETUP(0,Ace6ButtonsIdentity);
 reset();pmic[1][4]=0xff;SETUP(0,Ace6ButtonsIdentity);
 reset();pmic[1][0x40]=1;SETUP(0,Ace6ButtonsPinConfig);
 reset();pmic[1][0x41]=0;SETUP(0,Ace6ButtonsPinConfig);
 reset();pmic[1][0x42]=5;SETUP(0,Ace6ButtonsPinConfig);
 reset();pmic[1][0x44]=1;SETUP(0,Ace6ButtonsPinConfig);
 reset();pmic[1][0x46]=0;SETUP(0,Ace6ButtonsPinConfig);
 reset();status=5;SETUP(0,Ace6ButtonsTransfer);assert(begins==ends&&!locked&&delays==0);
 reset();status=0;SETUP(0,Ace6ButtonsTransfer);assert(delays==1000&&begins==ends&&!locked);
 reset();status=UINT32_MAX;SETUP(0,Ace6ButtonsTransfer);assert(!delays&&begins==ends);
 reset();begin_denied=1;SETUP(0,Ace6ButtonsTransfer);assert(!writes&&!ends);
 struct ace6_button_filter f={0};
 ace6_buttons_sample(&f,7,7,&d,&u);assert(!d&&!u);ace6_buttons_sample(&f,7,7,&d,&u);assert(!d&&!u);cases++;
 ace6_buttons_sample(&f,0,7,&d,&u);ace6_buttons_sample(&f,0,7,&d,&u);assert(!d&&!u);cases++;
 ace6_buttons_sample(&f,1,7,&d,&u);assert(!d&&!u);ace6_buttons_sample(&f,0,7,&d,&u);ace6_buttons_sample(&f,1,7,&d,&u);assert(!d);cases++;
 ace6_buttons_sample(&f,1,7,&d,&u);assert(d==1&&!u);ace6_buttons_sample(&f,1,7,&d,&u);assert(!d&&!u);cases++;
 ace6_buttons_sample(&f,7,7,&d,&u);ace6_buttons_sample(&f,7,7,&d,&u);assert(d==6&&!u);cases++;
 ace6_buttons_sample(&f,0,0,&d,&u);assert(!d&&!u);ace6_buttons_sample(&f,0,7,&d,&u);assert(!u);ace6_buttons_sample(&f,0,7,&d,&u);assert(u==7&&!d);cases++;
 ace6_buttons_sample(&f,7,7,&d,&u);ace6_buttons_sample(&f,7,7,&d,&u);assert(d==7);assert(ace6_buttons_release(&f)==7);assert(ace6_buttons_release(&f)==0);cases++;
 printf("Ace6 buttons: %u cases PASS; v7 channel gates, read-only observer stores, identities/config, bounded failures, polarity and debounce\n",cases);return 0;
}
