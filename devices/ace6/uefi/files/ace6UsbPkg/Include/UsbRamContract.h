// SPDX-License-Identifier: MIT
#ifndef ACE6_USB_RAM_CONTRACT_H
#define ACE6_USB_RAM_CONTRACT_H
#include "UsbGate.h"
#define ACE6_USB_RAM_BASE 0x900000000ULL
#define ACE6_USB_RAM_BYTES 0x180000000ULL
#define ACE6_USB_DATA_BASE (ACE6_USB_RAM_BASE+0x08000000ULL)
#define ACE6_USB_MAX_DOWNLOAD 0xC0000000ULL
static inline int ace6_usb_download(const unsigned char *cmd,usb_u64 length,usb_u64 *bytes) {
    static const char prefix[]="download:";usb_u64 value=0;
    if(length!=17)return 0;
    for(unsigned i=0;i<9;i++)if(cmd[i]!=(unsigned char)prefix[i])return 0;
    for(unsigned i=9;i<17;i++){unsigned c=cmd[i],digit;
        if(c>='0'&&c<='9')digit=c-'0';else if(c>='a'&&c<='f')digit=c-'a'+10;else if(c>='A'&&c<='F')digit=c-'A'+10;else return 0;
        value=(value<<4)|digit;
    }
    if(!value||value>ACE6_USB_MAX_DOWNLOAD)return 0;
    *bytes=value;return 1;
}
static inline int ace6_usb_chunk(usb_u64 received,usb_u64 bytes,usb_u64 total) {
    return bytes&&total<=ACE6_USB_MAX_DOWNLOAD&&received<=total&&bytes<=total-received;
}
static inline void ace6_usb_crc_table(usb_u32 table[256]) {
    for(usb_u32 i=0;i<256;i++){usb_u32 c=i;for(unsigned k=0;k<8;k++)c=(c>>1)^((c&1)?0xedb88320U:0);table[i]=c;}
}
static inline usb_u32 ace6_usb_crc(usb_u32 crc,const unsigned char *p,usb_u64 bytes,const usb_u32 table[256]) {
    for(usb_u64 i=0;i<bytes;i++)crc=(crc>>8)^table[(crc^p[i])&255];
    return crc;
}
#endif
