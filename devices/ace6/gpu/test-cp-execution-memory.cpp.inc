/* The real memory service/native16 backend is included above. */
static void prepareExecutionMemory(){
 resetService();Ace6SmmuBacking b={};
 assert(!hakios_ace6_gpu_cp_memory_enable()&&!hakios_ace6_gpu_cp_memory_prepare(&b,36));
 assert(ace6_test_cp_tables(reinterpret_cast<uint64_t *>(b.tables),b.table_physical,b.data_physical));
 assert(!hakios_ace6_gpu_cp_memory_publish()&&!hakios_ace6_gpu_cp_memory_execution_begin());
 assert(hakios_ace6_gpu_cp_memory_execution_begin());
 auto *p=static_cast<uint8_t *>(a6cp_backing.data().mapping());uint32_t words[10]={};
 assert(!Ace6CpExecutionPacket(words));memcpy(p+0x24000,words,sizeof words);
 reinterpret_cast<uint32_t *>(p+0x2c000)[0]=10;reinterpret_cast<uint32_t *>(p+0x2c000)[2]=7;
 memset(p+0x30000,0x5a,4096);
}
int main(int argc,char **argv){
 assert(!legacyMemoryMain(argc,argv));
 prepareExecutionMemory();
 assert(hakios_ace6_gpu_cp_memory_release(0)&&!a6cp_report.execution_stopped);
 assert(hakios_ace6_gpu_cp_memory_execution_stopped(0,1)&&hakios_ace6_gpu_cp_memory_execution_stopped(1,0));
 assert(!hakios_ace6_gpu_cp_memory_execution_stopped(1,1)&&hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.checked==225272&&a6cp_report.mutable_bytes==4104&&a6cp_report.immutable_checked==225272&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 for(unsigned offset:{0u,111887u,111888u,0x1c000u,0x222f8u,0x23000u,0x24000u,0x24028u,0x2c004u,0x2c00cu,0x2cfffU,0x31000u,0x34000u,0x37fffU}){
  prepareExecutionMemory();static_cast<uint8_t *>(a6cp_backing.data().mapping())[offset]^=1;
  assert(!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_prepare_return());
 }
 prepareExecutionMemory();assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2);
 for(unsigned which:{0u,1u}){
  prepareExecutionMemory();auto *p=static_cast<uint8_t *>(a6cp_backing.data().mapping());
  reinterpret_cast<uint32_t *>(p+0x2c000)[which?2:0]=which?8192:9;
  assert(!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2);
 }
 prepareExecutionMemory();assert(!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));fixture.complete_fail=true;
 assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&!hakios_ace6_gpu_cp_memory_can_return());
 resetService();
 puts("PASS: actual execution retirement service and native16 backend; exact 10-word ring, immutable firmware/padding/scratch and bounded pointer shadows; 225272 immutable bytes, 4104 defined mutable bytes; 14 immutable corruptions, missing completion/halt, two bad shadows and descriptor-completion failure retain; pre-execution behavior preserved; no hardware");
 return 0;
}
