static void prepareSecureMemory(){
 prepareExecutionMemory();assert(!hakios_ace6_gpu_cp_memory_secure_begin());
 assert(hakios_ace6_gpu_cp_memory_secure_begin());
 auto *p=static_cast<uint8_t *>(a6cp_backing.data().mapping());uint32_t packet[12]={};
 assert(!Ace6CpSecurePacket(packet));memcpy(p+0x24000,packet,sizeof packet);
 reinterpret_cast<uint32_t *>(p+0x2c000)[0]=12;
}
int main(int argc,char **argv){
 assert(!legacyExecMemoryMain(argc,argv));
 prepareSecureMemory();assert(hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 assert(hakios_ace6_gpu_cp_memory_secure_stopped(0,1)&&hakios_ace6_gpu_cp_memory_secure_stopped(1,0));
 assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&hakios_ace6_gpu_cp_memory_secure_stopped(1,1));
 assert(!hakios_ace6_gpu_cp_memory_execution_stopped(1,1)&&!hakios_ace6_gpu_cp_memory_release(1)&&
  a6cp_report.secure_armed&&a6cp_report.secure_completed&&a6cp_report.immutable_checked==225272&&a6cp_report.mutable_bytes==4104&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 for(unsigned off:{0x24028u,0x2402cu,0x24030u,0x2c000u,0x2c004u,0x31000u,0x34000u}){
  prepareSecureMemory();static_cast<uint8_t *>(a6cp_backing.data().mapping())[off]^=1;
  assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&!hakios_ace6_gpu_cp_memory_can_return());
 }
 prepareSecureMemory();assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4);resetService();
 puts("PASS: actual native16 secure-exit retirement service; exact 12-dword ring and BR shadow 12, immutable firmware/scratch/padding unchanged; seven secure command/pointer/padding corruptions and missing secure/stop proofs retain; prior no-start and 10-dword retirement preserved; no hardware");
 return 0;
}
