/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FROZEN_TURNIP_FILL_H
#define ACE6_FROZEN_TURNIP_FILL_H
#include "TurnipSubmitCapture.h"
#include "TurnipTransferContracts.h"
#include "AutomaticSubmission.h"
struct Ace6FillProofs {void *cookie;int (*owner)(void *);int (*stopped)(void *);};
/* Observed exact fill/copy/render contracts. All executable code and shader data
 * are private and immutable; only the declared data BO addresses stay in the
 * task's mapping. This class never receives a wire physical address. */
class Ace6FrozenTurnipFill final {
 Ace6AutomaticSubmission auto_;bool automatic_=false;
 void syncAuto(){submits=auto_.submits;waits=auto_.waits;timed_waits=auto_.timed_waits;held=auto_.held;retired=auto_.retired;fence=auto_.fence;}
 NativeAdrenoMemory memory_;NativeAdrenoVm *vm_=nullptr;Ace6FillProofs proofs_{};
 NativeAdrenoMemory *owners_[NativeAdrenoClientMinObjects]{};uint64_t jobs_[NativeAdrenoClientMinObjects]{},candidates_[NativeAdrenoClientMinObjects]{};uint64_t handle_=0;
 unsigned phase_=0,code_=0;bool staged_=false,verified_=false,copy_=false,render_=false;
 const Ace6TransferContract &contract()const{return Ace6TransferContractFor(copy_,render_);}
 uint32_t mismatch_[3]{};
 bool content(unsigned index,bool after,uint64_t *hash){const auto &c=contract();const auto *p=static_cast<const volatile uint32_t *>(owners_[index]->mapping());uint64_t h=UINT64_C(0xcbf29ce484222325);
  for(unsigned n=0;n<c.bo_bytes[index]/4;++n){uint32_t want=0;if(c.copy&&index==c.input_index&&n>=c.input_offset/4&&n<(c.input_offset+c.transfer_bytes)/4)want=Ace6TransferCopyPattern(n-c.input_offset/4);else if(after&&index==c.output_index&&n>=c.target_offset/4&&n<(c.target_offset+c.transfer_bytes)/4)want=c.render?((((n-c.target_offset/4)%64)^((n-c.target_offset/4)/64))&8?0xff00ff00u:0xff0000ffu):c.copy?Ace6TransferCopyPattern(n-c.target_offset/4):0x6ace0120;const uint32_t v=p[n];if(v!=want){mismatch_[0]=n*4;mismatch_[1]=v;mismatch_[2]=want;return false;}if(hash)for(unsigned j=0;j<4;++j)h=(h^((v>>(j*8))&255))*UINT64_C(0x100000001b3);}
  if(hash)*hash=h;return true;
 }uint32_t *diagnostic_=nullptr;
 void note(unsigned stage,unsigned reason=0,uint64_t a=0,uint64_t b=0,uint64_t c=0){if(!diagnostic_)return;const uint32_t v[]={stage,reason,(uint32_t)a,(uint32_t)(a>>32),(uint32_t)b,(uint32_t)(b>>32),(uint32_t)c,(uint32_t)(c>>32),submits,fence,held,retired,waits,timed_waits,code_,verified_?1u:0u};for(unsigned n=0;n<16;++n)__atomic_store_n(diagnostic_+n,v[n],__ATOMIC_RELEASE);}
 IOReturn reject(unsigned reason,uint64_t a=0,uint64_t b=0,uint64_t c=0){note(200,reason,a,b,c);return kIOReturnBadArgument;}
 IOReturn bad(unsigned code){if(!code_)code_=code;if(diagnostic_){__atomic_store_n(diagnostic_,0xffffu,__ATOMIC_RELEASE);__atomic_store_n(diagnostic_+14,code_,__ATOMIC_RELEASE);}return kIOReturnNotReady;}
 bool owner()const{return proofs_.owner&&proofs_.owner(proofs_.cookie)==1;}
 bool image(bool staged)const{
  if(!memory_.mapping())return false;const auto *p=static_cast<const volatile uint32_t *>(memory_.mapping());
  if(contract().render){const auto &c=contract();size_t input=0,relocation=0;for(unsigned n=0;n<memory_.backingBytes()/4;++n){uint32_t want=0;if(staged){if(input<c.sparse_count&&c.sparse_input[input].index==n)want=c.sparse_input[input++].value;if(relocation<c.relocation_count&&c.relocations[relocation].index==n)want=c.relocations[relocation++].value;}if(p[n]!=want)return false;}return true;}
  for(unsigned n=0;n<memory_.backingBytes()/4;++n){const uint32_t want=staged&&n<contract().private_count?contract().private_words[n]:0;if(p[n]!=want)return false;}return true;
 }
public:
 enum:uint64_t {Iova=0xff0000,CommandBytes=812};
 unsigned submits=0,waits=0,timed_waits=0,held=0,retired=0;uint32_t fence=0;uint64_t output_fnv=0,source_fnv=0;
 bool automaticMode()const{return automatic_;}const Ace6AutomaticSubmission &automatic()const{return auto_;}
 void noteDesktopRetirement(bool from_submit){
  if(from_submit)++auto_.desktop_submit_retired;else ++auto_.desktop_worker_retired;
 }
 IOReturn bindScanoutTarget(NativeAdrenoMemory *m,void *p,int (*owned)(void *,const NativeAdrenoMemory *)){
  return automatic_?auto_.bindScanoutTarget(m,p,owned):kIOReturnUnsupported;
 }
 IOReturn unbindScanoutTarget(NativeAdrenoMemory *m,int (*idle)(void *),void *p){
  return automatic_?auto_.unbindScanoutTarget(m,idle,p):kIOReturnUnsupported;
 }
 void watch(uint32_t *p){if(automatic_){auto_.watch(p);return;}diagnostic_=p;note(0);}
 bool renderMode()const{return render_;}uint64_t commandIova()const{return automatic_?auto_.commandIova():contract().private_iova+contract().root_offset;}unsigned privateBytes()const{return automatic_?auto_.privateBytes():contract().private_bytes;}
 bool copyMode()const{return copy_;}unsigned boCount()const{return automatic_?auto_.boCount():contract().bo_count;}size_t commandBytes()const{return automatic_?auto_.commandBytes():contract().root_bytes;}
 unsigned code()const{return automatic_?auto_.code():code_;}bool verified()const{return automatic_?auto_.verified():verified_;}bool outstanding()const{return automatic_?auto_.outstanding():held!=retired;}
 bool canReturn()const{if(automatic_)return auto_.canReturn();return !code_&&!outstanding()&&(phase_==0||phase_==3)&&!memory_.backed();}
 bool ready(NativeAdrenoVm *vm)const{
  if(automatic_)return auto_.ready(vm);
  uint64_t va=0;size_t bytes=0;unsigned perm=0;
  return phase_==2&&!code_&&owner()&&vm==vm_&&!vm_->poisoned()&&handle_&&memory_.backed()&&!memory_.imported()&&memory_.writeCombined()&&
   !vm_->describe(handle_,&va,&bytes,&perm)&&va==contract().private_iova&&bytes==contract().private_bytes&&perm==1;
 }
 bool matches(NativeAdrenoVm *vm,uint64_t va,size_t bytes)const{if(automatic_)return auto_.matches(vm,va,bytes);return ready(vm)&&staged_&&va==commandIova()&&bytes==contract().root_bytes&&image(true);}
 uint64_t handle()const{if(automatic_)return auto_.handle();return phase_==2&&!code_?handle_:0;}
 int prepare(NativeAdrenoVm *vm,const Ace6FillProofs &proofs,bool copy=false,bool render=false,bool automatic=false,bool wide=false){
  if(automatic){if(phase_||automatic_||copy||render)return -1;automatic_=true;return auto_.prepare(vm,proofs.cookie,proofs.owner,proofs.stopped,wide);}
  if(phase_||!vm||!proofs.owner||!proofs.stopped||proofs.owner(proofs.cookie)!=1||proofs.stopped(proofs.cookie)!=1)return -1;
  copy_=copy;render_=render;const auto &c=contract();if(!c.bo_count||c.bo_count>NativeAdrenoClientMinObjects||c.private_count*4>c.private_bytes||c.output_index>=c.bo_count||!c.private_bytes||(c.private_bytes&4095)||c.root_offset>c.private_bytes||c.root_bytes>c.private_bytes-c.root_offset)return -1;
  phase_=1;vm_=vm;proofs_=proofs;
  if(memory_.allocate(c.private_bytes,36,true,c.private_bytes)||memory_.makeWriteCombined()||!image(false)||vm_->mapClient(&memory_,c.private_iova,1,0,2,&handle_)||!handle_){bad(1);return -1;}
  phase_=2;return 0;
 }
 IOReturn submit(NativeAdrenoUserClient &core,const Ace6CaptureMapping *maps,const NativeAdrenoAbiSubmit &in,NativeAdrenoSubmit &submit,uint32_t *out,int (*idle)(void *)=nullptr,void *idle_cookie=nullptr){
  if(automatic_){const auto status=auto_.submit(core,maps,in,submit,out,idle,idle_cookie);syncAuto();return status;}
  const auto &c=contract();
  if(!out||!maps||!ready(vm_)||staged_||in.buffer_count!=1||in.reserved||in.queue||in.wait_fence||in.wait_timeout_ns)return reject(1,in.buffer_count,in.queue,in.wait_fence);
  note(1);
  unsigned found=0;uint64_t *handles=candidates_;memset(handles,0,c.bo_count*sizeof(*handles));
  for(unsigned n=0;n<NativeAdrenoClientMinObjects;++n){const auto &b=maps[n];if(!b.handle)continue;unsigned index=0;while(index<c.bo_count&&c.bo_va[index]!=b.iova)++index;
   if(index==c.bo_count||b.bytes!=c.bo_bytes[index]||handles[index]||core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle))return reject(2,b.iova,b.bytes,index);
   auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned perm=0;const uint64_t job=vm_->handleAt(b.iova);
   const auto described=vm_->describe(job,&va,&bytes,&perm);
   if(diagnostic_&&index<8){const uint32_t v[]={uint32_t(b.iova),uint32_t(m?m->bytes():0),uint32_t(m?m->backingBytes():0),perm};for(unsigned k=0;k<4;++k)__atomic_store_n(diagnostic_+20+index*4+k,v[k],__ATOMIC_RELEASE);}
   if(!m||m->imported()||!m->writeCombined()||!m->mapping()||m->bytes()!=b.bytes||m->backingBytes()!=b.bytes||
    described||va!=b.iova||bytes!=b.bytes||(perm!=1&&perm!=3)||(((c.writable_mask?c.writable_mask:(1u<<c.output_index))&(1u<<index))&&perm!=3))return reject(3,index,m?m->bytes():0,m?m->backingBytes():0);
   handles[index]=b.handle;owners_[index]=m;jobs_[index]=job;++found;
  }
  const unsigned root_index=c.root_index==UINT32_MAX?c.bo_count-1:c.root_index;
  const auto &wire=in.buffers[0];if(found!=c.bo_count||wire.handle!=handles[root_index]||wire.iova!=c.bo_va[root_index]||wire.bytes!=c.root_bytes)return reject(4,wire.iova,wire.bytes,found);
  if(c.render){size_t next=0;for(unsigned index=0;index<c.bo_count;++index){const auto *p=static_cast<const volatile uint32_t *>(owners_[index]->mapping());for(unsigned n=0;n<c.bo_bytes[index]/4;++n){const unsigned word=c.bo_offsets[index]/4+n;uint32_t expected=0;if(next<c.sparse_count&&c.sparse_input[next].index==word)expected=c.sparse_input[next++].value;if(p[n]!=expected)return reject(11,c.bo_offsets[index]+n*4,p[n],expected);}}if(next!=c.sparse_count)return reject(12,next,c.sparse_count);}
  else{
  const auto *root=static_cast<const volatile uint32_t *>(owners_[c.bo_count-1]->mapping());for(unsigned n=0;n<c.root_bytes/4;++n)if(root[n]!=c.original[n])return reject(5,n*4,root[n],c.original[n]);
  const auto *amble=static_cast<const volatile uint32_t *>(owners_[2]->mapping());
  for(unsigned n=0;n<c.code_bytes[1]/4;++n)if(amble[n]!=contract().private_words[c.code_offsets[1]/4+n])return reject(6,n*4,amble[n],contract().private_words[c.code_offsets[1]/4+n]);
  for(unsigned n=0;n<c.code_bytes[2]/4;++n)if(amble[c.code_bytes[1]/4+n]!=contract().private_words[c.code_offsets[2]/4+n])return reject(7,n*4,amble[c.code_bytes[1]/4+n],contract().private_words[c.code_offsets[2]/4+n]);
  }
  if(!content(c.output_index,false,nullptr))return reject(8,mismatch_[0],mismatch_[1],mismatch_[2]);
  if(c.copy&&!content(c.input_index,false,nullptr))return reject(10,mismatch_[0],mismatch_[1],mismatch_[2]);
  auto *p=static_cast<uint32_t *>(memory_.mapping());if(c.render){for(size_t n=0;n<c.sparse_count;++n)p[c.sparse_input[n].index]=c.sparse_input[n].value;for(size_t n=0;n<c.relocation_count;++n)p[c.relocations[n].index]=c.relocations[n].value;}else for(unsigned n=0;n<contract().private_count;++n)p[n]=contract().private_words[n];staged_=true;note(7);
  for(unsigned n=0;n<contract().bo_count;++n){note(8,0,n);if(vm_->holdJob(jobs_[n]))return bad(2);++held;
   if(owners_[n]->publishForDevice(0,owners_[n]->bytes(),((c.writable_mask?c.writable_mask:(1u<<c.output_index))&(1u<<n))!=0,false))return bad(3);}
  if(memory_.publishForDevice(0,c.private_bytes,false,false)||!matches(vm_,commandIova(),c.root_bytes))return bad(4);
  const NativeAdrenoSubmitBuffer ib{handle_,commandIova(),c.root_bytes};uint32_t next=0;
  note(10);const auto submitted=submit.submit(&ib,1,0,&next);if(submitted||!next){note(10,(uint32_t)submitted);return bad(5);}fence=next;++submits;note(11);
  for(unsigned n=0;n<contract().bo_count;++n)if(vm_->noteUse(jobs_[n],fence))return bad(6);
  *out=fence;return 0;
 }
 IOReturn wait(NativeAdrenoSubmit &submit,uint64_t requested,uint64_t ns,const NativeAdrenoRingClock &clock,int (*completed)(void *),void *cookie){
  if(automatic_){const auto status=auto_.wait(submit,requested,ns,clock,completed,cookie);syncAuto();return status;}
  if(code_||!owner()||!fence||requested!=fence||ns>100000000||!completed)return kIOReturnBadArgument;
  const auto &c=contract();
  ++waits;if(ns)++timed_waits;note(12,0,ns);if(verified_)return 0;
  const IOReturn status=submit.wait(fence,&clock,(uint32_t)((ns+999)/1000));if(status){note(13,(uint32_t)status,ns);return status;}
  if(!matches(vm_,commandIova(),c.root_bytes)||!owners_[c.output_index]||owners_[c.output_index]->acquireDeviceWrites(0,c.bo_bytes[c.output_index]))return bad(7);
  if(!content(c.output_index,true,&output_fnv)){note(14,8,mismatch_[0],mismatch_[1],mismatch_[2]);return bad(8);}
  if(c.copy){if(!owners_[c.input_index]||owners_[c.input_index]->acquireDeviceWrites(0,c.bo_bytes[c.input_index]))return bad(7);if(!content(c.input_index,true,&source_fnv)){note(14,13,mismatch_[0],mismatch_[1],mismatch_[2]);return bad(8);}}
  note(15,0,output_fnv,source_fnv);if(completed(cookie))return bad(9);
  for(unsigned n=0;n<contract().bo_count;++n){if(vm_->retireJobAfterCompletion(jobs_[n]))return bad(10);++retired;owners_[n]=nullptr;jobs_[n]=0;}
  verified_=true;note(16);return 0;
 }
 IOReturn closeReady(NativeAdrenoSubmit &submit,const NativeAdrenoRingClock &clock,int (*completed)(void *),void *cookie){
  if(automatic_){const auto status=auto_.closeReady(submit,clock,completed,cookie);syncAuto();return status;}
  if(code_)return kIOReturnNotReady;if(!staged_)return 0;if(!fence)return kIOReturnNotReady;return wait(submit,fence,0,clock,completed,cookie);
 }
 int retire(){
  if(automatic_)return auto_.retire();
  if(!ready(vm_)||proofs_.stopped(proofs_.cookie)!=1||outstanding()||!vm_->idle(handle_)||!image(staged_))return -1;
  if(vm_->unmap(handle_)){bad(11);return -1;}handle_=0;
  if(memory_.deviceReferences()||memory_.release()){bad(12);return -1;}phase_=3;return 0;
 }
};
#endif
