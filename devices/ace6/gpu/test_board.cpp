// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Ace6GpuBoard.h"
#include "NativeAdrenoFirmware.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::abort();}} while(0)
static std::vector<uint8_t> read(const char *dir,const char *name)
{
    const std::string path=std::string(dir)+"/"+name;
    std::ifstream file(path,std::ios::binary);CHECK(bool(file));
    return {(std::istreambuf_iterator<char>(file)),{}};
}
int main(int argc,char **argv)
{
    CHECK(argc==2);
    std::vector<uint8_t> blobs[]={read(argv[1],"gen80000_gmu.bin"),read(argv[1],"gen80000_sqe.fw"),
        read(argv[1],"gen80000_aqe.fw"),read(argv[1],"gen80000_zap.mbn")};
    Ace6GpuFirmwareSet fw={{blobs[0].data(),blobs[0].size()},{blobs[1].data(),blobs[1].size()},
        {blobs[2].data(),blobs[2].size()},{blobs[3].data(),blobs[3].size()}};
    Adreno830Board b={};
    const Ace6GpuPolicy policy={128,0x303}; // host-only candidate, not measured on Ace6
    CHECK(Ace6GpuFillBoard(&b,fw,policy));
    CHECK(b.magic==Adreno830BoardMagic && b.version==Adreno830BoardVersion && b.knobs.stop==0);
    CHECK(b.gpu.phys==0x3d00000 && b.smmu.phys==0x3da0000 && b.irq_gpu==332 && b.irq_hfi==336);
    CHECK(b.sid_gpu==0 && b.sid_lpac==1 && b.sid_gmu==5 && b.soc_id==618);
    CHECK(b.pool_mib==128 && b.knobs.actlr==0x303 && b.common_level_count==11);
    for(unsigned i=0;i<Adreno830BinCount;++i) {
        CHECK(b.level_count[i]>=b.common_level_count && b.level_count[i]<=Adreno830LevelMax);
        for(unsigned j=1;j<b.level_count[i];++j) {
            CHECK(b.levels[i][j-1].khz<=b.levels[i][j].khz);
            // The live FDT deliberately repeats some top levels. Preserve the
            // DT indices used by initial_level; require equal rows on a repeat.
            if(b.levels[i][j-1].khz==b.levels[i][j].khz)
                CHECK(!std::memcmp(&b.levels[i][j-1],&b.levels[i][j],sizeof(Adreno830Level)));
        }
    }
    const Adreno830Firmware images[]={b.gmu_fw,b.sqe_fw,b.aqe_fw,b.zap_fw};
    for(unsigned i=0;i<4;++i) {
        NativeAdrenoFirmwareRules rules={images[i].length,{}};
        std::memcpy(rules.sha256,images[i].sha256,32);
        NativeAdrenoFirmwareView view={};
        CHECK(NativeAdrenoFirmware::validate(images[i].bytes,images[i].length,&rules,&view)==kIOReturnSuccess);
        CHECK(view.bytes==blobs[i].data());
        blobs[i].back()^=1;
        CHECK(NativeAdrenoFirmware::validate(images[i].bytes,images[i].length,&rules,&view)==kIOReturnIOError);
        CHECK(!view.bytes);blobs[i].back()^=1;
        CHECK(NativeAdrenoFirmware::validate(images[i].bytes,images[i].length-1,&rules,&view)==kIOReturnBadArgument);
    }
    CHECK(!Ace6GpuFillBoard(nullptr,fw,policy));
    --fw.zap.length;CHECK(!Ace6GpuFillBoard(&b,fw,policy) && b.magic==0);++fw.zap.length;
    CHECK(!Ace6GpuFillBoard(&b,fw,{0,0x303}) && b.magic==0);
    CHECK(!Ace6GpuFillBoard(&b,fw,{128,0}) && b.magic==0);
    std::puts("PASS: Ace6 board mapping and bins; four actual firmware hashes; corruption, truncation and policy refusals; no hardware execution");
}
