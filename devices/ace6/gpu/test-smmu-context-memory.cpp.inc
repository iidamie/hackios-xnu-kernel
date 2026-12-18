#include "XnuSmmuContextMemory.cpp.inc"
int main()
{
 policy();fixture={};attributes.clear();attr_calls=0;Ace6SmmuBacking b[2]{};
 for(unsigned n=0;n<2;++n){assert(!hakios_ace6_gpu_smmu_memory_prepare(n,36,&b[n]));assert(b[n].table_bytes==16384&&b[n].data_bytes==16384);assert(!hakios_ace6_gpu_smmu_memory_publish(n));}
 assert(hakios_ace6_gpu_smmu_memory_active()==4);
 assert(a6ct_tables[0].release()==kIOReturnBusy&&a6ct_data[0].release()==kIOReturnBusy);
 for(unsigned n=0;n<2;++n)assert(!hakios_ace6_gpu_smmu_memory_release(n));
 assert(!hakios_ace6_gpu_smmu_memory_active());no_live();
 fixture={};assert(!hakios_ace6_gpu_smmu_memory_prepare(0,36,&b[0]));assert(!hakios_ace6_gpu_smmu_memory_publish(0));
 auto *p=reinterpret_cast<uint8_t *>(b[0].data);p[17]^=1;
 assert(hakios_ace6_gpu_smmu_memory_release(0)!=0&&hakios_ace6_gpu_smmu_memory_active()==2&&a6ct_held[0]==3);
 p[17]^=1;assert(!hakios_ace6_gpu_smmu_memory_release(0));no_live();
 fixture={};assert(!hakios_ace6_gpu_smmu_memory_prepare(0,36,&b[0]));fixture.cache_fail_call=fixture.cache_calls+1;
 assert(hakios_ace6_gpu_smmu_memory_publish(0)!=0&&!a6ct_held[0]);assert(!hakios_ace6_gpu_smmu_memory_release(0));no_live();
 fixture={};assert(!hakios_ace6_gpu_smmu_memory_prepare(0,36,&b[0]));assert(!hakios_ace6_gpu_smmu_memory_publish(0));fixture.complete_fail=true;
 assert(hakios_ace6_gpu_smmu_memory_release(0)!=0&&hakios_ace6_gpu_smmu_memory_active()==2&&a6ct_data[0].quarantined());
 for(auto *d:std::vector<IOBufferMemoryDescriptor *>(fixture.live))d->release();
 for(void *q:std::vector<void *>(fixture.metadata))fixtureMetadataFree(q);
 std::puts("PASS: native16 context backing; four disjoint allocations, PoC publication, pinned ownership, unchanged data, cache failure and release quarantine");
}
