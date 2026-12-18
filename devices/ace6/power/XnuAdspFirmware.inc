// SPDX-License-Identifier: MIT
// Validate an immutable loader-reserved staging object. No PAS/QMP/ADSP MMIO.
#include <libkern/crypto/sha2.h>
static struct af_result af_observed;static unsigned af_enabled;
static void af_xnu_digest(const void *p,size_t bytes,uint8_t out[32]){SHA256_CTX c;SHA256_Init(&c);SHA256_Update(&c,p,bytes);SHA256_Final(out,&c);}
static void af_init(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_adsp_fw_validate",&enabled,sizeof(enabled));if(enabled!=1)return;
 af_enabled=1;static const uint8_t expected[32]=ACE6_ADSP_FW_SHA256_BYTES;
 const uint8_t *p=(const void *)ml_static_ptovirt((vm_offset_t)ACE6_ADSP_FW_BASE);
 af_validate(p,(size_t)ACE6_ADSP_FW_BYTES,expected,af_xnu_digest,&af_observed);
 hakios_tl("ace6-adsp-fw: code=%u files=%u verified=%u base=%llx bytes=%llx end=%llx\n",af_observed.code,af_observed.files,af_observed.verified,(unsigned long long)ACE6_ADSP_FW_BASE,(unsigned long long)af_observed.bytes,(unsigned long long)ACE6_ADSP_FW_END);
 if(!af_observed.code)hakios_tl("ACE6 ADSP FIRMWARE STAGING PASS; full SHA256 and all file digests verified; no firmware executed.\n");
}
static int xu_adsp_fw_getvar(CHAR8 *out,UINTN bytes){
 if(!af_enabled||bytes<56)return 0;int n=snprintf(out,bytes,"s=%x n=%x v=%x b=%llx",af_observed.code,af_observed.files,af_observed.verified,(unsigned long long)af_observed.bytes);
 return n>=0&&(UINTN)n<bytes;
}
