// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power/PowerSourceContract.h"
int main(void){unsigned cases=0;
#define CHECK(c) do{assert(c);cases++;}while(0)
 struct ace6_power_sample s={sizeof(s),20,3037,7691,0xfffb,0xc0,49,0};struct ace6_power_values v;
 CHECK(sizeof(s)==20);CHECK(ace6_power_decode(&s,sizeof(s),&v));
 CHECK(v.percent==49&&v.voltage_mv==7691&&v.current_ma==-5&&v.temperature_hundredths==3060&&v.sequence==20&&v.flags==0xc0);
 s.current=0x8000;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.current_ma==-32768);
 s.current=0x7fff;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.current_ma==32767);
 s.temperature=2331;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.temperature_hundredths==-4000);
 s.temperature=3731;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.temperature_hundredths==10000);
 s.soc=0;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.percent==0);
 s.soc=100;CHECK(ace6_power_decode(&s,sizeof(s),&v)&&v.percent==100);
 for(unsigned bad=0;bad<8;bad++){
  s=(struct ace6_power_sample){sizeof(s),20,3037,7691,0xfffb,0xc0,49,0};
  if(bad==0)s.size--;if(bad==1)s.sequence=0;if(bad==2)s.reserved=1;if(bad==3)s.soc=101;
  if(bad==4)s.temperature=2330;if(bad==5)s.temperature=3732;if(bad==6)s.voltage=3999;if(bad==7)s.voltage=10001;
  memset(&v,0x6d,sizeof(v));struct ace6_power_values saved=v;
  CHECK(!ace6_power_decode(&s,sizeof(s),&v)&&!memcmp(&v,&saved,sizeof(v)));
 }
 CHECK(!ace6_power_decode(NULL,sizeof(s),&v));CHECK(!ace6_power_decode(&s,sizeof(s),NULL));CHECK(!ace6_power_decode(&s,19,&v));
 printf("Power source: %u ABI/unit/sign/range/atomic-publication cases PASS.\n",cases);return 0;
}
