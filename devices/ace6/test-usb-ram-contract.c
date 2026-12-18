// SPDX-License-Identifier: MIT
#define ACE6_USB_GATE_HOST 1
#include "uefi/files/ace6UsbPkg/Include/UsbRamContract.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    usb_u64 n=0;
    assert(ace6_usb_download((const unsigned char *)"download:00000001",17,&n)&&n==1);
    assert(ace6_usb_download((const unsigned char *)"download:C0000000",17,&n)&&n==ACE6_USB_MAX_DOWNLOAD);
    const char *bad[]={"download:00000000","download:c0000001","download:ffffffff","download:0000000g","download:000000001","flash:boot","erase:userdata","set_active:b"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)assert(!ace6_usb_download((const unsigned char *)bad[i],strlen(bad[i]),&n));
    assert(ace6_usb_chunk(0,4096,4096));assert(!ace6_usb_chunk(4096,1,4096));
    assert(!ace6_usb_chunk(UINT64_MAX,1,4096));assert(!ace6_usb_chunk(0,0,4096));
    usb_u32 table[256];ace6_usb_crc_table(table);
    assert(~ace6_usb_crc(0xffffffffU,(const unsigned char *)"123456789",9,table)==0xcbf43926U);
    usb_u32 c=ace6_usb_crc(0xffffffffU,(const unsigned char *)"abc",3,table);
    assert(~c==0x352441c2U);assert(~ace6_usb_crc(c,(const unsigned char *)"",0,table)==0x352441c2U);
    puts("USB RAM contract: bounds, denied persistent commands and CRC32 vectors PASS");return 0;
}
