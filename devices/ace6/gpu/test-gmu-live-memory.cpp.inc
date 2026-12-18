#include "GmuLiveMemory.h"
#include "A830Regs.h"
#include "A830GmuFirmware.h"
#include "NativeAdrenoFirmware.h"
#include "gmu-image.inc"
#include "XnuGmuImage.cpp.inc"
#include "XnuSmmuContextMemory.cpp.inc"
int main()
{
 policy();fixture={};attributes.clear();attr_calls=0;assert(!hakios_ace6_gpu_gmu_memory_enable());Ace6SmmuBacking b{};
 assert(!hakios_ace6_gpu_smmu_memory_prepare(1,36,&b)&&!hakios_ace6_gpu_smmu_memory_publish(1));
 auto *data=reinterpret_cast<uint8_t *>(b.data);assert(!hakios_ace6_gpu_gmu_memory_boot(1));
 uint32_t *h=reinterpret_cast<uint32_t *>(data+0x7e000);assert(h[1]==A830_HFI_QTBL_SIZE_BYTES&&h[2]==A830_HFI_QTBL_HDR_DWORDS&&h[3]==A830_HFI_QHDR_DWORDS&&h[4]==3&&h[5]==3);
 for(unsigned n=0;n<3;++n){auto *q=h+6+12*n;assert(q[0]==1&&q[1]==A830_GMU_VA_HFI+A830_HFI_QUEUE_OFFSET(n)&&q[2]==A830_HFI_QUEUE_TYPE(A830_HFI_QUEUE_PRIORITY,n)&&q[3]==1024&&q[10]==0&&q[11]==0);}
 assert(hakios_ace6_gpu_smmu_memory_release(1)!=0&&a6ct_data[1].backed());
 data[0]^=1;data[0x7a004]=2;h[6+11]=4;
 assert(!hakios_ace6_gpu_gmu_memory_boot(2));const auto *m=hakios_ace6_gpu_gmu_memory_live();assert(m->armed&&m->quiesced&&m->padding_checked==8192&&m->changed==0x61);
 data[0x83fff]=1;assert(hakios_ace6_gpu_smmu_memory_release(1)!=0&&a6ct_data[1].backed());data[0x83fff]=0;
 assert(!hakios_ace6_gpu_smmu_memory_release(1)&&!hakios_ace6_gpu_smmu_memory_active());no_live();
 std::puts("PASS: actual native16 GMU live memory; pinned HFI layout, PoC publication, release blocked until quiescence, mutable firmware/log/queue and 8192-byte unmapped padding guard");
}
