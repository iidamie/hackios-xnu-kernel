/* SPDX-License-Identifier: MIT */
/* Included after IOMobileFramebuffer. begin shares fLock with show, settle and
 * legacy Show. drawLayer joins every CPU helper before returning that lock.
 * A leased display drains later swaps while its CPU writers leave pixels
 * alone. Touch/USB and normal swap bookkeeping continue to run. */
static void Ace6DisplayLeasePublish(IOMobileFramebuffer *fb){
 uint32_t enabled=0;
 if(!PE_parse_boot_argn("ace6_gpu_scanout",&enabled,sizeof enabled)||enabled!=1||Ace6DisplayOwner)return;
 fb->retain();Ace6DisplayOwner=fb;Ace6DisplayEnabled=true;
}
static bool Ace6DisplayTranslations(uint64_t base,uint64_t bytes,uint64_t physical){
 uint64_t saved=0,par=0;bool valid=true;__asm__ volatile("mrs %0, par_el1":"=r"(saved));
 for(uint64_t at=0;at<bytes;at+=4096){const uint64_t va=base+at;
  __asm__ volatile("at s1e1r, %1\n isb\n mrs %0, par_el1":"=r"(par):"r"(va):"memory");
  if((par&1)||((par&0x0000fffffffff000ULL)|(va&4095))!=physical+at){valid=false;break;}
  __asm__ volatile("at s1e1w, %1\n isb\n mrs %0, par_el1":"=r"(par):"r"(va):"memory");
  if((par&1)||((par&0x0000fffffffff000ULL)|(va&4095))!=physical+at){valid=false;break;}
 }
 __asm__ volatile("msr par_el1, %0\n isb"::"r"(saved):"memory");return valid;
}
extern "C" int Ace6DisplayLeaseBegin(void *owner,Ace6DisplayLeaseInfo *out){
 if(!owner||!out||!Ace6DisplayEnabled||!Ace6DisplayOwner)return -1;
 auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);int result=-1;
 const uint64_t bytes=uint64_t(fb->fRowBytes)*fb->fPanelHeight,rounded=(bytes+16383)&~uint64_t(16383);
 /* Ace6 Android FDT splash_region@fc800000 is 0x2b00000 bytes. The checked
  * prefix includes 7680 final-page bytes but never the rest of the reservation.
  * The established live console mapping is used, without a cache alias. */
 const Ace6ScanoutLease::Mode mode={vinfo.v_physaddr,bytes,rounded,fb->fPanelWidth,fb->fPanelHeight,fb->fRowBytes};
 if(!fb->fGraphics||fb->fHelpersBusy||!fb->fBase||uint64_t(fb->fBase)!=vinfo.v_baseaddr||
  vinfo.v_physaddr!=0xfc800000ULL||vinfo.v_width!=fb->fPanelWidth||vinfo.v_height!=fb->fPanelHeight||
  vinfo.v_rowbytes!=fb->fRowBytes||vinfo.v_depth!=32||vinfo.v_rotate||rounded>0x2b00000ULL||
  Ace6DisplayBackup||Ace6DisplayMemory||!Ace6DisplayLease.cpuMayWrite()||
  !Ace6DisplayTranslations(vinfo.v_baseaddr,rounded,mode.physical))goto done;
 Ace6DisplayMemory=IODeviceMemory::withRange(mode.physical,mode.mapped_bytes);
 if(!Ace6DisplayMemory)goto done;
 Ace6DisplayBackup=static_cast<uint32_t *>(IOMalloc(size_t(rounded)));
 if(!Ace6DisplayBackup){Ace6DisplayMemory->release();Ace6DisplayMemory=nullptr;goto done;}
 {uint64_t sequence=0;
  if(!Ace6DisplayLease.begin(owner,mode,&sequence)){
   IOFree(Ace6DisplayBackup,size_t(rounded));Ace6DisplayBackup=nullptr;Ace6DisplayMemory->release();Ace6DisplayMemory=nullptr;goto done;
  }
  const auto *source=reinterpret_cast<const volatile uint32_t *>(fb->fBase);uint64_t hash=0xcbf29ce484222325ULL;
  for(size_t i=0;i<rounded/4;++i){const uint32_t value=source[i];Ace6DisplayBackup[i]=value;hash=(hash^value)*0x100000001b3ULL;}
  __asm__ volatile("dsb sy" ::: "memory");Ace6DisplayBorrower=owner;
  Ace6DisplayRecord={mode,sequence,hash,0,0,0,0,0};
  *out={sequence,mode,Ace6DisplayMemory};result=0;
  IOLog("ACE6 DISPLAY KERNEL BEGIN sequence=%llu physical=%llx width=%u height=%u stride=%u visible=%llu mapped=%llu backup-word-fnv=%llx cpu-writers=blocked\n",
   (unsigned long long)sequence,(unsigned long long)mode.physical,mode.width,mode.height,mode.stride,
   (unsigned long long)bytes,(unsigned long long)rounded,(unsigned long long)hash);
 }
done:IOLockUnlock(fb->fLock);return result;
}
extern "C" int Ace6DisplayLeaseImport(void *owner,uint64_t sequence,uint64_t offset,uint64_t bytes){
 if(!Ace6DisplayOwner)return -1;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);
 const bool ok=Ace6DisplayLease.import(owner,sequence,offset,bytes);
 if(ok){
  if(!Ace6DisplayRecord.import_successes){
   Ace6DisplayRecord.import_sequence=sequence;Ace6DisplayRecord.import_offset=offset;
   Ace6DisplayRecord.import_bytes=bytes;Ace6DisplayRecord.first_imports=Ace6DisplayLease.imports();
  }
  if(Ace6DisplayRecord.import_successes!=UINT32_MAX)++Ace6DisplayRecord.import_successes;
 }
 IOLog("ACE6 DISPLAY KERNEL IMPORT sequence=%llu bytes=%llu status=%d imports=%u\n",(unsigned long long)sequence,(unsigned long long)bytes,ok?0:-1,Ace6DisplayLease.imports());
 IOLockUnlock(fb->fLock);return ok?0:-1;
}
extern "C" int Ace6DisplayLeaseSubmit(void *owner,uint64_t sequence,uint64_t fence){
 if(!Ace6DisplayOwner)return -1;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);
 const bool ok=Ace6DisplayLease.submit(owner,sequence,fence);
 IOLog("ACE6 DISPLAY KERNEL SUBMIT sequence=%llu fence=%llu status=%d\n",(unsigned long long)sequence,(unsigned long long)fence,ok?0:-1);
 IOLockUnlock(fb->fLock);return ok?0:-1;
}
extern "C" int Ace6DisplayLeaseComplete(void *owner,uint64_t sequence,uint64_t fence,int device_idle){
 if(!Ace6DisplayOwner)return -1;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);
 const bool ok=Ace6DisplayLease.complete(owner,sequence,fence,device_idle==1);
 IOLog("ACE6 DISPLAY KERNEL COMPLETE sequence=%llu fence=%llu idle=%d status=%d\n",(unsigned long long)sequence,(unsigned long long)fence,device_idle,ok?0:-1);
 IOLockUnlock(fb->fLock);return ok?0:-1;
}
extern "C" int Ace6DisplayLeaseUnimport(void *owner,uint64_t sequence,int tlb_retired){
 if(!Ace6DisplayOwner)return -1;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);
 const bool ok=Ace6DisplayLease.unimport(owner,sequence,tlb_retired==1);
 IOLog("ACE6 DISPLAY KERNEL UNIMPORT sequence=%llu tlb-retired=%d status=%d imports=%u\n",(unsigned long long)sequence,tlb_retired,ok?0:-1,Ace6DisplayLease.imports());
 IOLockUnlock(fb->fLock);return ok?0:-1;
}
extern "C" int Ace6DisplayLeaseOwned(void *owner,uint64_t sequence){
 if(!Ace6DisplayOwner)return 0;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);
 const auto phase=Ace6DisplayLease.phase();const bool ok=Ace6DisplayBorrower==owner&&owner&&
  sequence==Ace6DisplayLease.sequence()&&(phase==Ace6ScanoutLease::Owned||phase==Ace6ScanoutLease::InFlight||phase==Ace6ScanoutLease::Complete);
 IOLockUnlock(fb->fLock);return ok?1:0;
}
extern "C" int Ace6DisplayLeaseEnd(void *owner,uint64_t sequence,int mappings_revoked,int device_idle){
 if(!Ace6DisplayOwner)return -1;auto *fb=Ace6DisplayOwner;IOLockLock(fb->fLock);int result=-1;
 if(Ace6DisplayBorrower!=owner||!owner||!Ace6DisplayBackup||!Ace6DisplayMemory||
  !Ace6DisplayLease.retire(owner,sequence,mappings_revoked==1,device_idle==1))goto done;
 {const size_t bytes=size_t(Ace6DisplayLease.mode().mapped_bytes);auto *target=reinterpret_cast<volatile uint32_t *>(fb->fBase);
  for(size_t i=0;i<bytes/4;++i)target[i]=Ace6DisplayBackup[i];
  __asm__ volatile("dsb sy" ::: "memory");bool matched=true;uint64_t hash=0xcbf29ce484222325ULL;
  for(size_t i=0;i<bytes/4;++i){const uint32_t value=target[i];if(value!=Ace6DisplayBackup[i]){matched=false;break;}hash=(hash^value)*0x100000001b3ULL;}
  if(!matched){(void)Ace6DisplayLease.quarantine(owner,sequence);goto done;}
  if(!Ace6DisplayLease.restored(owner,sequence,true))goto done;
  /* Emit facts captured at successful begin/import, rather than reconstructing
   * them from the restored framebuffer. Preserve the original event logs too. */
  const auto &record=Ace6DisplayRecord;
  IOLog("ACE6 DISPLAY KERNEL SAVED BEGIN sequence=%llu physical=%llx width=%u height=%u stride=%u visible=%llu mapped=%llu backup-word-fnv=%llx cpu-writers=blocked\n",
   (unsigned long long)record.sequence,(unsigned long long)record.mode.physical,record.mode.width,record.mode.height,record.mode.stride,
   (unsigned long long)record.mode.bytes,(unsigned long long)record.mode.mapped_bytes,(unsigned long long)record.backup_hash);
  IOLog("ACE6 DISPLAY KERNEL SAVED IMPORT sequence=%llu bytes=%llu status=%d imports=%u offset=%llu successes=%u\n",
   (unsigned long long)record.import_sequence,(unsigned long long)record.import_bytes,record.import_successes?0:-1,record.first_imports,
   (unsigned long long)record.import_offset,record.import_successes);
  IOFree(Ace6DisplayBackup,bytes);Ace6DisplayBackup=nullptr;Ace6DisplayMemory->release();Ace6DisplayMemory=nullptr;Ace6DisplayBorrower=nullptr;result=0;
  IOLog("ACE6 DISPLAY KERNEL RESTORED sequence=%llu bytes=%llu word-fnv=%llx maps-revoked=%d idle=%d imports=0 cpu-writers=released\n",
   (unsigned long long)sequence,(unsigned long long)bytes,(unsigned long long)hash,mappings_revoked,device_idle);
 }
done:
 if(result)IOLog("ACE6 DISPLAY KERNEL END BLOCKED sequence=%llu phase=%u imports=%u\n",(unsigned long long)sequence,unsigned(Ace6DisplayLease.phase()),Ace6DisplayLease.imports());
 IOLockUnlock(fb->fLock);return result;
}
