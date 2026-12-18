// SPDX-License-Identifier: MIT
// Ace6 PMIC-GLINK read-only standard status messages. Transport not yet qualified.
#ifndef ACE6_CHARGER_READ_H
#define ACE6_CHARGER_READ_H
#include <stdint.h>
#include <stddef.h>
enum { AC_BATTERY_STATUS,AC_USB_ONLINE };
static void ac_put(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t ac_get(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int ac_request(unsigned property,uint8_t *out,size_t n){
 if(property>AC_USB_ONLINE||!out||n<24)return 0;
 ac_put(out,32778);ac_put(out+4,1);ac_put(out+8,property==AC_USB_ONLINE?0x32:0x30);
 ac_put(out+12,0);ac_put(out+16,0);ac_put(out+20,0);return 1;
}
static int ac_response(unsigned property,const uint8_t *data,size_t n,uint32_t *value){
 if(property>AC_USB_ONLINE||!data||!value||n!=24)return 0;
 if(ac_get(data)!=32778||ac_get(data+4)!=1||ac_get(data+8)!=(property==AC_USB_ONLINE?0x32u:0x30u)||ac_get(data+12)!=0||ac_get(data+20)!=0)return 0;
 uint32_t v=ac_get(data+16);if(v>(property==AC_USB_ONLINE?1u:4u))return 0;
 *value=v;return 1;
}
#endif
