static uint8_t post_image[4096];
static void preparePostMemory(){
 prepareSecureMemory();assert(hakios_ace6_gpu_cp_memory_post_begin(0));
 assert(!hakios_ace6_gpu_cp_memory_post_begin(1)&&hakios_ace6_gpu_cp_memory_post_begin(1));
 for(unsigned n=0;n<4096;++n)post_image[n]=(uint8_t)((n*131u)^(n>>4));
 memcpy(static_cast<uint8_t *>(a6cp_backing.data().mapping())+0x30000,post_image,4096);
}
static void stopPostMemory(){
 assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
}
int main(int argc,char **argv){
 assert(!legacySecureMemoryMain(argc,argv));
 preparePostMemory();assert(hakios_ace6_gpu_cp_memory_post_commit(post_image,4095));
 assert(!hakios_ace6_gpu_cp_memory_post_commit(post_image,4096)&&a6cp_report.post_checked==4096&&a6cp_report.post_committed);
 assert(hakios_ace6_gpu_cp_memory_post_commit(post_image,4096));const uint32_t hash=a6cp_report.post_hash;
 stopPostMemory();assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.post_retired&&
  a6cp_report.post_retire_hash==hash&&a6cp_report.immutable_checked==229368&&a6cp_report.mutable_bytes==8&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 for(unsigned off:{0u,12u,16u,1743u,1744u,4095u}){
  preparePostMemory();assert(!hakios_ace6_gpu_cp_memory_post_commit(post_image,4096));stopPostMemory();
  static_cast<uint8_t *>(a6cp_backing.data().mapping())[0x30000+off]^=1;
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_can_return());
 }
 preparePostMemory();post_image[12]^=1;assert(hakios_ace6_gpu_cp_memory_post_commit(post_image,4096)&&a6cp_report.phase==4&&!hakios_ace6_gpu_cp_memory_can_return());
 preparePostMemory();assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&!hakios_ace6_gpu_cp_memory_can_return());resetService();
 puts("PASS: actual native16 committed power-up retirement; 4096-byte independent commit and post-quiescence comparison, 229368 immutable bytes and eight pointer bytes; six late page corruptions, commit mismatch and missing commit retain; legacy secure/ME_INIT/cold retirement preserved; no hardware");return 0;
}
