// SPDX-License-Identifier: MIT
#ifndef ACE6_POWER_SOURCE_CONTRACT_H
#define ACE6_POWER_SOURCE_CONTRACT_H
#include <stdint.h>
struct ace6_power_sample {
 uint32_t size,sequence;
 uint16_t temperature,voltage,current,flags,soc,reserved;
};
struct ace6_power_values {
 uint32_t sequence,percent,voltage_mv,flags;
 int32_t current_ma,temperature_hundredths;
};
static int ace6_power_decode(const struct ace6_power_sample *s,unsigned size,struct ace6_power_values *out){
 if(!s||!out||size!=sizeof(*s)||s->size!=sizeof(*s)||!s->sequence||s->reserved||
    s->temperature<2331||s->temperature>3731||s->voltage<4000||s->voltage>10000||s->soc>100)return 0;
 struct ace6_power_values v={s->sequence,s->soc,s->voltage,s->flags,
  s->current>=32768?(int32_t)s->current-65536:(int32_t)s->current,((int32_t)s->temperature-2731)*10};
 *out=v;return 1;
}
#endif
