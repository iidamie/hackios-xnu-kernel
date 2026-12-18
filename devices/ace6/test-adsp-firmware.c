// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <openssl/sha.h>
#include "power/AdspFirmwareRead.h"
#include "power/AdspFirmwarePlacement.h"
static unsigned checks;
#define CHECK(v) do {assert(v);checks++;}while(0)
static void digest(const void *p,size_t n,uint8_t out[32]){assert(SHA256(p,n,out));}
static void put64(uint8_t *p,uint64_t x){for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(x>>(8*i));}
int main(int argc,char **argv){
 CHECK(argc==2);FILE *f=fopen(argv[1],"rb");CHECK(f);uint8_t *p=malloc(ACE6_ADSP_FW_BYTES);CHECK(p);CHECK(fread(p,1,ACE6_ADSP_FW_BYTES,f)==ACE6_ADSP_FW_BYTES);fclose(f);
 static const uint8_t expected[32]=ACE6_ADSP_FW_SHA256_BYTES;struct af_result r;af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(!r.code&&r.files==58&&r.verified==58);
 CHECK(af_dt_address(0x908000000ULL,0x939fc000ULL,0x900000000ULL,0xa80000000ULL)==ACE6_ADSP_FW_END);
 CHECK(!af_dt_address(0x908000000ULL,0x939fc001ULL,0x900000000ULL,0xa80000000ULL));
 CHECK(!af_dt_address(0x908000000ULL,0x939fc000ULL,0x900001000ULL,0xa80000000ULL));
 CHECK(!af_dt_address(0x908000000ULL,0x939fc000ULL,0x900000000ULL,0x940000000ULL));
 for(unsigned n=0;n<64;n++){af_validate(p,n,expected,digest,&r);CHECK(r.code!=0);}
 af_validate(p,ACE6_ADSP_FW_BYTES-1,expected,digest,&r);CHECK(r.code!=0);
 af_validate(NULL,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code!=0);
 af_validate(p,ACE6_ADSP_FW_BYTES,NULL,digest,&r);CHECK(r.code!=0);
 af_validate(p,ACE6_ADSP_FW_BYTES,expected,NULL,&r);CHECK(r.code!=0);
 for(unsigned i=0;i<58;i++){
  uint8_t *e=p+64+i*64,save[64];memcpy(save,e,64);
  put64(e+16,UINT64_MAX);af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code==2);memcpy(e,save,64);
  put64(e+24,UINT64_MAX);af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code==2);memcpy(e,save,64);
  e[0]='/';af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code==2);memcpy(e,save,64);
  if(i){memcpy(e,p+64,16);af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code==2);memcpy(e,save,64);}
 }
 // Content tampering must fail the whole-container SHA, including padding.
 size_t spots[]={32,4096,ACE6_ADSP_FW_BYTES-1};
 for(unsigned i=0;i<3;i++){p[spots[i]]^=1;af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(r.code==3);p[spots[i]]^=1;}
 // A re-signed envelope still cannot hide a file-content/digest mismatch.
 uint8_t resign[32];p[4096]^=1;digest(p+64,ACE6_ADSP_FW_BYTES-64,p+32);digest(p,ACE6_ADSP_FW_BYTES,resign);
 af_validate(p,ACE6_ADSP_FW_BYTES,resign,digest,&r);CHECK(r.code==4);p[4096]^=1;
 digest(p+64,ACE6_ADSP_FW_BYTES-64,p+32);af_validate(p,ACE6_ADSP_FW_BYTES,expected,digest,&r);CHECK(!r.code);
 free(p);printf("%u firmware bounds/directory/SHA256/placement checks PASS; 58 real device files; ASan/UBSan\n",checks);return 0;
}
