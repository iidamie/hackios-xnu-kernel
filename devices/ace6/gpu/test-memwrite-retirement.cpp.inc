static void prepareMemWrite(){
 preparePostMemory();assert(!hakios_ace6_gpu_cp_memory_post_commit(post_image,4096));
 assert(hakios_ace6_gpu_cp_memory_memwrite_begin(0,1)&&hakios_ace6_gpu_cp_memory_memwrite_begin(1,0));
 assert(!hakios_ace6_gpu_cp_memory_memwrite_begin(1,1)&&hakios_ace6_gpu_cp_memory_memwrite_begin(1,1));
 auto *p=static_cast<uint8_t *>(a6cp_backing.data().mapping());uint32_t expected[23]={};
 assert(!Ace6MemWriteExpected(expected));memcpy(p+0x24000,expected,sizeof expected);
 reinterpret_cast<uint32_t *>(p+0x2c000)[0]=23;reinterpret_cast<uint32_t *>(p+0x2c000)[1]=1;
 reinterpret_cast<uint32_t *>(p+0x34000)[0]=Ace6MemWriteValue;
}
static void completedMemWrite(){
 assert(!hakios_ace6_gpu_cp_memory_memwrite_stopped(1,23,1,1,3,3,1));
 assert(hakios_ace6_gpu_cp_memory_memwrite_stopped(1,23,1,1,3,3,1));stopPostMemory();
}
int main(int argc,char **argv){
 assert(!legacyPostMemoryMain(argc,argv));prepareMemWrite();
 assert(!hakios_ace6_gpu_cp_memory_secure_stopped(1,1)&&hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 assert(!hakios_ace6_gpu_cp_memory_memwrite_stopped(1,23,1,1,3,3,1)&&!hakios_ace6_gpu_cp_memory_execution_stopped(1,1));
 assert(!hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.mutable_bytes==16&&a6cp_report.immutable_checked==229360&&
  a6cp_report.post_retired&&a6cp_report.memwrite_fence==1&&a6cp_report.memwrite_scratch==Ace6MemWriteValue&&hakios_ace6_gpu_cp_memory_can_return());no_live();
 unsigned corruptions=0;
 for(unsigned off:{0u,111887u,0x1c000u,0x23000u,0x24000u,0x24030u,0x24058u,0x2405cu,0x2bfffu,0x2c00cu,0x2c010u,0x2ffffu,0x30000u,0x31000u,0x34004u,0x34fffu,0x37fffu}){
  prepareMemWrite();completedMemWrite();static_cast<uint8_t *>(a6cp_backing.data().mapping())[off]^=1;
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2&&!hakios_ace6_gpu_cp_memory_prepare_return());corruptions++;
 }
 for(unsigned which=0;which<8;++which){prepareMemWrite();
  assert(hakios_ace6_gpu_cp_memory_memwrite_stopped(which==0?0:1,which==1?22:23,which!=2,which==7?UINT32_MAX:(which==3?0:1),which==4?0:3,which==5?0:3,which!=6)&&a6cp_report.phase==4);
 }
 for(unsigned which=0;which<4;++which){prepareMemWrite();
  auto *p=static_cast<uint32_t *>(a6cp_backing.data().mapping());
  p[(which==0?0x2c000:which==1?0x2c004:which==2?0x2c008:0x34000)/4]=which==2?8192:0;
  assert(hakios_ace6_gpu_cp_memory_memwrite_stopped(1,23,1,1,3,3,1)&&a6cp_report.phase==4&&a6cp_report.active==2);
 }
 for(unsigned which=0;which<4;++which){prepareMemWrite();completedMemWrite();
  auto *p=static_cast<uint32_t *>(a6cp_backing.data().mapping());
  p[(which==0?0x2c000:which==1?0x2c004:which==2?0x2c008:0x34000)/4]=which==2?8192:0;
  assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2);
 }
 prepareMemWrite();assert(!hakios_ace6_gpu_cp_memory_prepare_return());
 assert(hakios_ace6_gpu_cp_memory_release(1)&&a6cp_report.phase==4&&a6cp_report.active==2);
 resetService();
 puts("PASS: native16 memory-write retirement; exact 23-word ring, scratch/fence/pointer observations, 229360 immutable bytes and 16 defined write bytes; missing completion/halt retains, firmware/ring/padding/power-up corruption retains; all prior profiles preserved; no device execution");
 printf("Immutable corruptions=%u\n",corruptions);return 0;
}
