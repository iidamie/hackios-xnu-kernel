/* SPDX-License-Identifier: MIT */
#ifndef ACE6_RUNTIME_SUBMISSION_PLAN_H
#define ACE6_RUNTIME_SUBMISSION_PLAN_H
#ifndef NATIVE_ADRENO_ABI_H
#include "NativeAdrenoABI.h"
#endif
#include "NativeVmGeometry.h"
#ifndef ADRENO_PM4_H
#include "AdrenoPM4.h"
#endif
#include "generated/A8xxRuntimePolicy.h"
#include <string.h>
#ifndef KERNEL
#include <new>
#endif
struct Ace6RuntimeBo {uint64_t handle,iova,bytes;uint32_t permissions,roles;bool imported=false;};
enum Ace6RuntimeOwnerMissKind : uint32_t {
 Ace6RuntimeOwnerMissNone=0,
 Ace6RuntimeOwnerMissBeforeFirst=1,
 Ace6RuntimeOwnerMissGap=2,
 Ace6RuntimeOwnerMissAfterLast=3,
 Ace6RuntimeOwnerMissCrossesTail=4
};
struct Ace6RuntimeOwnerMiss {
 uint32_t kind=Ace6RuntimeOwnerMissNone,previous_index=UINT32_MAX,next_index=UINT32_MAX;
 uint64_t va=0,bytes=0;
 Ace6RuntimeBo previous{},next{};
};
/* Runtime grammar for a bounded A8xx submission subset. Hardware
 * metadata defines register kinds; no captured command, address, shader or
 * pixel oracle participates. This is not shader-ISA validation or a complete
 * Vulkan command interpreter. Persistent/heap storage only. */
class Ace6RuntimeSubmissionPlan final {
public:
 // Live BOs in the render server, independent of the ABI's 128 IB roots.
 enum:unsigned {MaxBuffers=16384,MaxNodes=8192,MaxEdges=32768,MaxPatches=32768,
                MaxTables=2048,MaxPrefetches=2048,MaxTypedDescriptors=262144};
private:
 static_assert(MaxBuffers<=UINT16_MAX&&MaxNodes<=UINT16_MAX&&MaxEdges<=UINT16_MAX&&MaxPatches<=UINT16_MAX);
 static_assert((MaxNodes&(MaxNodes-1))==0&&(MaxPatches&(MaxPatches-1))==0);
 static_assert(MaxTables<=UINT16_MAX&&MaxPrefetches<=UINT16_MAX);
 static_assert((MaxTables&(MaxTables-1))==0&&(MaxPrefetches&(MaxPrefetches-1))==0);
 struct Node {uint32_t offset,bytes;uint16_t head,indegree;};
 struct Patch {uint32_t offset,value;};
 struct Edge {uint16_t next,to;};
 struct Table {uint32_t va;uint16_t next;uint8_t slot;};
 struct Prefetch {uint32_t offset,units,where;uint8_t slot,kind;};
 /* Graph lookup slots and list heads use zero for empty and one-based indices
  * for entries. The buffer order stores zero-based indices into bos_. */
 struct Workspace {
  uint16_t buffer_order[MaxBuffers];
  uint32_t snapshot_offsets[MaxBuffers];
  Node nodes[MaxNodes];Patch patches[MaxPatches];Edge edges[MaxEdges];
  uint16_t node_index[MaxNodes*2],patch_index[MaxPatches*2],queue[MaxNodes];
  Table tables[MaxTables];Prefetch prefetches[MaxPrefetches];
  uint16_t table_index[MaxTables*2],prefetch_index[MaxPrefetches*2],table_heads[8];
 };
 static_assert(sizeof(Workspace)<1024*1024);
 Workspace *workspace_=nullptr;
 unsigned edge_count_=0,current_=UINT32_MAX;
 Ace6RuntimeBo *bos_=nullptr;unsigned bos_count_=0;const unsigned char *input_=nullptr;
 void (*freeze_)(void *,unsigned)=nullptr;
 void (*freeze_packed_)(void *,unsigned,uint32_t)=nullptr;
 void *freeze_context_=nullptr;
 uint32_t user_start_=UserStart,user_bytes_=UserBytes,private_start_=PrivateStart;
 uint32_t packed_capacity_=0,packed_used_=0;
 unsigned node_count_=0,patch_count_=0;uint32_t code_=0,where_=0,detail_=0;
 mutable Ace6RuntimeOwnerMiss owner_miss_{};
 bool rejected_texture_=false;
 static uint32_t mix(uint32_t x){x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);}
 /* CP copies of validated CPU-authored indirect counts must read the same
  * private snapshot as EXEC_CS_INDIRECT. Defer copy-source roles until all
  * nodes and descriptors have established their immutable/data roles. */
 struct CountRange {uint64_t va;};
 CountRange count_ranges_[512]{};unsigned count_ranges_count_=0;
 bool copySources(){
  /* Revisit already validated immutable streams instead of bounding an
   * unrelated number of data-copy operands with a relocation-array limit.
   * All nodes and descriptors have established their BO roles by now. */
  for(unsigned node=0;node<node_count_;++node){
   const auto &stream=workspace_->nodes[node];uint32_t at=0;
   while(at<stream.bytes){
    const uint32_t offset=stream.offset+at;
    uint32_t type=0,id=0,n=0;
    if(!decode(offset,stream.bytes-at,type,id,n))return fail(70,offset);
    if(type==7&&id==0x73){
     const uint32_t p=offset+4,bytes=word(p)&(1u<<29)?8:4;
     for(unsigned k=1;k<=(n-3)/2;++k){
      const uint32_t operand=p+4+k*8;
      const uint64_t va=(uint64_t(word(operand+4))<<32)|word(operand);
      const int ownerIndex=owner(va,bytes);
      if(ownerIndex<0)return fail(2,operand,uint32_t(va));
      bool frozen=false;
      if(bos_[ownerIndex].roles&1)for(unsigned j=0;j<count_ranges_count_;++j){
       const uint64_t start=count_ranges_[j].va;
       if(va>=start&&va-start<12&&bytes<=12-(va-start)){frozen=true;break;}
      }
      if(!reference(operand,va,bytes,frozen?1:2,frozen))return false;
     }
    }
    at+=(n+1)*4;
   }
  }return true;
 }
 unsigned table_count_=0,prefetch_count_=0;
 bool fail(unsigned code,uint32_t where,uint32_t detail=0){if(!code_){code_=code;where_=where;detail_=detail;}return false;}
 uint32_t word(uint32_t at)const{uint32_t v=0;memcpy(&v,input_+at,4);return v;}
 void sortBufferOrder(uint64_t Ace6RuntimeBo::*key){
  auto *order=workspace_->buffer_order;
  // Sort indices in place without moving records or allocating on the submit path.
  const auto sift=[&](unsigned root,unsigned end){
   const uint16_t record=order[root];
   for(unsigned child=2*root+1;child<end;child=2*root+1){
    if(child+1<end&&bos_[order[child]].*key<bos_[order[child+1]].*key)++child;
    if(bos_[record].*key>=bos_[order[child]].*key)break;
    order[root]=order[child];
    root=child;
   }
   order[root]=record;
  };
  for(unsigned n=bos_count_/2;n>0;--n)sift(n-1,bos_count_);
  for(unsigned end=bos_count_-1;end>0;--end){
   const uint16_t last=order[end];
   order[end]=order[0];
   order[0]=last;
   sift(0,end);
  }
 }
 bool indexBuffers(){
  auto *order=workspace_->buffer_order;
  for(unsigned n=0;n<bos_count_;++n)order[n]=uint16_t(n);
  sortBufferOrder(&Ace6RuntimeBo::handle);
  for(unsigned n=1;n<bos_count_;++n){
   const unsigned previous=order[n-1],current=order[n];
   if(bos_[previous].handle==bos_[current].handle)return fail(39,previous>current?previous:current);
  }
  sortBufferOrder(&Ace6RuntimeBo::iova);
  for(unsigned n=1;n<bos_count_;++n){
   const unsigned previous=order[n-1],current=order[n];
   if(bos_[previous].iova+bos_[previous].bytes>bos_[current].iova)
    return fail(39,previous>current?previous:current);
  }
  return true;
 }
 void rememberOwnerMiss(uint32_t kind,unsigned previous,unsigned next,uint64_t va,uint64_t bytes)const{
  if(owner_miss_.kind)return;
  owner_miss_.kind=kind;owner_miss_.va=va;owner_miss_.bytes=bytes;
  owner_miss_.previous_index=previous;owner_miss_.next_index=next;
  if(previous<bos_count_)owner_miss_.previous=bos_[previous];
  if(next<bos_count_)owner_miss_.next=bos_[next];
 }
 int owner(uint64_t va,uint64_t bytes)const{
  if(!bytes){rememberOwnerMiss(Ace6RuntimeOwnerMissBeforeFirst,UINT32_MAX,UINT32_MAX,va,bytes);return -1;}
  const auto *order=workspace_->buffer_order;
  unsigned first=0,end=bos_count_;
  while(first<end){
   const unsigned middle=first+(end-first)/2;
   if(bos_[order[middle]].iova<=va)first=middle+1;
   else end=middle;
  }
  const unsigned next=first<bos_count_?order[first]:UINT32_MAX;
  if(!first){rememberOwnerMiss(Ace6RuntimeOwnerMissBeforeFirst,UINT32_MAX,next,va,bytes);return -1;}
  const unsigned index=order[first-1];
  const auto &bo=bos_[index];
  const uint64_t offset=va-bo.iova;
  if(offset>=bo.bytes){
   const uint32_t kind=next<bos_count_&&va<bos_[next].iova?Ace6RuntimeOwnerMissGap:Ace6RuntimeOwnerMissAfterLast;
   rememberOwnerMiss(kind,index,next,va,bytes);return -1;
  }
  if(bytes>bo.bytes-offset){rememberOwnerMiss(Ace6RuntimeOwnerMissCrossesTail,index,next,va,bytes);return -1;}
  return int(index);
 }
 bool reference(uint32_t at,uint64_t va,uint64_t bytes,unsigned role,bool patch,unsigned tag=0,
                uint32_t *offset=nullptr,const Ace6RuntimeBo **resolved=nullptr){
  const int n=owner(va,bytes);if(n<0)return fail(2,at,uint32_t(va));auto &bo=bos_[n];
  /* Imported task pages are data only. There is no kernel snapshot to parse
   * and no imported command/shader/descriptor may reach the private image. */
  if(bo.imported&&(role&1))return fail(62,at,unsigned(n));
  if(!(bo.permissions&1)||((role&4)&&!(bo.permissions&2)))return fail(3,at,bo.permissions);
  const unsigned combined=bo.roles|role;
  /* Turnip packs shader code, state and constants into GPU-read-only
   * pipeline BOs. Code/state references use the immutable private image;
   * reads of data can still use the owned, GPU-read-only original mapping.
   * Writable or imported buffers may not mix these two roles. */
  if((combined&1)&&(combined&6)&&((combined&4)||bo.permissions!=1||bo.imported))
   return fail(4,at,unsigned(n)|(bo.roles<<8)|(role<<12)|(bo.permissions<<16));
  if((role&1)&&!(bo.roles&1)){
   if(freeze_packed_){
    // Preserve the low address bits used by page and packet alignment.
    const uint32_t start=(packed_used_+16383u)&~16383u;
    const uint32_t pos=start+uint32_t(bo.iova&16383u);
    if(pos>packed_capacity_||bo.bytes>packed_capacity_-pos)return fail(76,at,unsigned(n));
    workspace_->snapshot_offsets[n]=pos;
    packed_used_=pos+uint32_t(bo.bytes);
    freeze_packed_(freeze_context_,unsigned(n),pos);
   }else if(freeze_)freeze_(freeze_context_,unsigned(n));
  }
  bo.roles=combined;
  if(resolved)*resolved=&bo;
  if(!patch&&!offset)return true;
  const uint32_t pos=freeze_packed_?workspace_->snapshot_offsets[n]+uint32_t(va-bo.iova):uint32_t(va-user_start_);
  if(offset)*offset=pos;
  if(patch){const uint32_t value=(private_start_+pos)|tag;
   constexpr unsigned mask=MaxPatches*2-1;
   unsigned slot=mix(at>>2)&mask;
   for(;workspace_->patch_index[slot];slot=(slot+1)&mask){const auto &p=workspace_->patches[workspace_->patch_index[slot]-1];if(p.offset==at)return p.value==value||fail(5,at);}
   if(patch_count_==MaxPatches)return fail(6,at,MaxPatches);
   workspace_->patches[patch_count_++]={at,value};workspace_->patch_index[slot]=uint16_t(patch_count_);}
  return true;
 }
 bool codeReference(uint32_t at,uint64_t va,uint64_t bytes,bool visit,bool store=true,uint32_t *root_offset=nullptr){
  uint32_t offset=0;
  if((va|bytes)&3)return fail(7,at);if(!reference(at,va,bytes,1,store,0,&offset))return false;
  if(root_offset)*root_offset=offset;
  if(!visit)return true;if(!bytes||bytes>MaxStreamBytes)return fail(8,at,bytes);
  constexpr unsigned mask=MaxNodes*2-1;
  unsigned slot=mix((offset>>2)^mix(uint32_t(bytes)>>2))&mask,index;
  auto &s=*workspace_;
  for(;s.node_index[slot];slot=(slot+1)&mask){const auto &node=s.nodes[s.node_index[slot]-1];if(node.offset==offset&&node.bytes==bytes)break;}
  if(s.node_index[slot])index=s.node_index[slot]-1;
  else {
   if(node_count_==MaxNodes)return fail(9,at,MaxNodes);
   index=node_count_++;s.nodes[index]={offset,uint32_t(bytes),0,0};s.node_index[slot]=uint16_t(node_count_);
  }
  if(current_!=UINT32_MAX){
   if(edge_count_==MaxEdges)return fail(41,at,MaxEdges);
   auto &from=s.nodes[current_];
   s.edges[edge_count_++]={from.head,uint16_t(index)};from.head=uint16_t(edge_count_);
   ++s.nodes[index].indegree;
  }
  return true;
 }
 bool acyclic(){unsigned first=0,last=0;auto &s=*workspace_;
  for(unsigned n=0;n<node_count_;++n)if(!s.nodes[n].indegree)s.queue[last++]=uint16_t(n);
  while(first<last){for(unsigned e=s.nodes[s.queue[first++]].head;e;e=s.edges[e-1].next){const auto &edge=s.edges[e-1];if(!--s.nodes[edge.to].indegree)s.queue[last++]=edge.to;}}
  return last==node_count_||fail(42,0);
 }
 bool decode(uint32_t offset,uint32_t remaining,uint32_t &type,uint32_t &id,uint32_t &count)const{
  if(remaining<4)return false;const uint32_t h=word(offset);type=h>>28;uint32_t rebuilt=0;
  if(type==4){id=(h>>8)&0x3ffff;count=h&127;if(AdrenoPM4Type4(id,count,&rebuilt)!=AdrenoPM4Success)return false;}
  else if(type==7){id=(h>>16)&127;count=h&0x3fff;if(AdrenoPM4Type7(id,count,&rebuilt)!=AdrenoPM4Success)return false;}
  else return false;return rebuilt==h&&count<=(remaining-4)/4;
 }
 bool boundary(const Node &node,uint32_t target)const{if(target>node.bytes)return false;uint32_t at=0;while(at<target){uint32_t t=0,id=0,n=0;if(!decode(node.offset+at,node.bytes-at,t,id,n))return false;at+=(n+1)*4;}return at==target;}
 const Ace6RuntimeAddressRegister *addressRegister(uint32_t reg)const{
  size_t low=0,high=sizeof(Ace6RuntimeAddressRegisters)/sizeof(Ace6RuntimeAddressRegisters[0]);while(low<high){const size_t mid=(low+high)/2;if(Ace6RuntimeAddressRegisters[mid].reg<reg)low=mid+1;else high=mid;}
  return low<sizeof(Ace6RuntimeAddressRegisters)/sizeof(Ace6RuntimeAddressRegisters[0])&&Ace6RuntimeAddressRegisters[low].reg==reg?&Ace6RuntimeAddressRegisters[low]:nullptr;
 }
 bool scalar(uint32_t reg)const{return reg>=0x8000&&reg<0xc000&&(Ace6RuntimeScalarRegisters[(reg-0x8000)/32]&(1u<<((reg-0x8000)%32)));}
 bool sampler(uint32_t at)const{
  /* Nearest, normalized, no mip/anisotropy or external border-color table. */
  if((word(at)&~0x7fc3u)||(word(at+4)&~0x5c000000u)||(word(at+8)&~7u)||word(at+12))return false;
  for(unsigned n=4;n<16;++n)if(word(at+n*4))return false;return true;
 }
 bool storageBuffer(uint32_t at){
  /* A8XX_TEX_MEMOBJ DESC_BUFFER, emitted by fdl6_buffer_view_init.
   * The compiler may use the same descriptor for reads and writes. Require
   * both permissions and retain the whole encoded extent, not one texel.
   * Descriptors stay immutable; their data addresses stay in the user VA. */
  const uint32_t high=word(at+4),elements=word(at+8),format=word(at+12)&255;
  const unsigned bytes=format==0x05?1:format==0x18?2:format==0x4b?4:0;
  const uint64_t base=(uint64_t(high&0x1ffff)<<32)|word(at);
  if(!bytes||!base||(base&(bytes-1))||high>>20!=1||((high>>17)&7)!=4||
     !elements||elements>1048576||(word(at+12)&~0x3fffffu))return fail(64,at,format);
  for(unsigned n=4;n<16;++n)if(word(at+n*4))return fail(64,at,n);
  if(!reference(at,base,uint64_t(elements)*bytes,6,false))return false;
  ++storage_descriptors;return true;
 }
 bool texture(uint32_t at){
  rejected_texture_=!validateTexture(at);
  return !rejected_texture_;
 }
 bool validateTexture(uint32_t at){
  if(((word(at+4)>>17)&7)==4)return storageBuffer(at);
  const uint32_t lo=word(at),hi=word(at+4),dim=word(at+8),fmt=word(at+12),pitch=word(at+24);
  const uint32_t width=dim&0x7fff,height=(dim>>15)&0x7fff,tile=word(at+16)&3;
  const uint32_t pixel_bytes=(fmt&255)==0x30?4:(fmt&255)==0x62?8:0;
  /* A8xx GMEM descriptors contain an on-chip byte offset (zero is valid)
   * and a byte pitch. FDL sysmem descriptors encode their pitch in bits.
   * Neither the GMEM offset nor the texels are relocated into a BO. */
  const bool gmem=tile==2,tiled=tile==3;const uint32_t row=gmem?pitch&0xffffff:(pitch&0xffffff)/8;
  // Mesa fd6_view.cc encodes A8XX_TEX_MEMOBJ_5_MUTABLEEN in bit 31.
  constexpr uint32_t mutableEnable=1u<<31;
  const uint32_t viewFlags=word(at+20);
  const uint64_t base=(uint64_t(hi&0x1ffff)<<32)|lo;
  if((!gmem&&!base)||(lo&63)||((hi>>17)&7)!=1||(hi>>20)!=1||!width||!height||dim>>30||
    !pixel_bytes||(fmt&~0x3fffffu)||word(at+16)&~(gmem?2u:tiled?0x13u:0x10u)||
    (viewFlags&~(tiled?mutableEnable:0u))||
    pitch>>28||(pitch&7)||row<uint64_t(width)*pixel_bytes||word(at+28)&~0x7fffffu||word(at+32)||word(at+36))return fail(46,at,word(at+16));
  for(unsigned n=10;n<16;++n)if(word(at+n*4))return fail(46,at,n);
  if(gmem){
   if((row&63)||pitch&0xff000000u||word(at+28)||base>=Ace6RuntimeGmemBytes||
      uint64_t(row)*height>Ace6RuntimeGmemBytes-base)return fail(61,at,pitch);
   ++gmem_textures;
  }else if(tiled){
   /* Turnip fd6_view.cc adds fdl_surface_offset() to BASE before encoding
    * ARRAY_SLICE_OFFSET as the parent layer stride in 4 KiB units. For the
    * single-level, depth-one, uncompressed 2D views admitted above, fd6_layout.c
    * uses pitch times the full 16-row-aligned height at this mip. */
   const unsigned alignment=(pitch>>24)&15;
   const uint64_t levelBytes=uint64_t(row)*((uint64_t(height)+15)&~uint64_t(15));
   const uint64_t layerStride=uint64_t(word(at+28))<<12;
   if(alignment<2||(row&((1u<<(alignment+6))-1))||
      layerStride<levelBytes)return fail(63,at,pitch);
   const Ace6RuntimeBo *bo=nullptr;
   if(!reference(at,base,levelBytes,2,false,0,nullptr,&bo))return false;
   // The parent layer must fit in the same allocation. Its origin can precede BASE.
   if(layerStride>bo->bytes)return fail(63,at,word(at+28));
   if(layerStride>bo->bytes-(base-bo->iova))++tiled_tail_views;
   ++tiled_textures;
   if(viewFlags==mutableEnable && pixel_bytes==8)++mutable_rgba16_textures;
  }else if(!reference(at,base,uint64_t(row)*(height-1)+uint64_t(width)*pixel_bytes,2,false))return false;
  ++texture_descriptors;return true;
 }
 bool indirectTextures(uint32_t at,uint64_t va,uint64_t bytes){
  uint32_t base=0;
  if((va&63)||!bytes||(bytes&63)||bytes>4096||!reference(at,va,bytes,1,true,0,&base))return fail(59,at);
  for(uint32_t n=0;n<bytes;n+=64){const uint32_t pos=base+n;bool empty=true;for(unsigned k=0;k<16;++k)if(word(pos+k*4))empty=false;if(!empty&&!texture(pos))return false;}
  ++indirect_tables;return true;
 }
 static constexpr uint32_t BlitDescriptorBytes=56;
 bool blitDescriptors(uint32_t offset,uint32_t remaining,uint32_t payloadWords){
  /* A8xx Turnip blits load one sampler and one texture, each followed
   * by its base register. Both loads and both bases use the same frozen
   * allocation. The texture's data address remains in its owned mapping. */
  if(payloadWords!=3||remaining<BlitDescriptorBytes||word(offset+4)!=0x520000)
   return fail(71,offset);
  uint32_t type,id,count;
  if(!decode(offset+16,remaining-16,type,id,count)||type!=4||id!=0xa9e0||count!=2||
     !decode(offset+28,remaining-28,type,id,count)||type!=7||id!=0x34||count!=3||
     word(offset+32)!=0x524000||
     !decode(offset+44,remaining-44,type,id,count)||type!=4||id!=0xa9e4||count!=2)
   return fail(71,offset);
  const uint64_t samp=(uint64_t(word(offset+12))<<32)|word(offset+8);
  const uint64_t tex=(uint64_t(word(offset+40))<<32)|word(offset+36);
  if((tex&63)||samp<tex||samp-tex!=64||
     word(offset+20)!=word(offset+8)||word(offset+24)!=word(offset+12)||
     word(offset+48)!=word(offset+36)||word(offset+52)!=word(offset+40))
   return fail(71,offset);
  uint32_t texOffset=0;
  if(!reference(offset+36,tex,128,1,true,0,&texOffset))return false;
  const uint32_t sampOffset=texOffset+64;
  /* Turnip emits clamp-to-edge, no mipmapping, and unnormalized nearest
   * or linear filtering. A legacy A8xx sampler has four descriptor words. */
  const uint32_t filter=word(sampOffset);
  if((filter!=0x1242&&filter!=0x1256)||word(sampOffset+4)!=0x80000000||
     word(sampOffset+8)||word(sampOffset+12))return fail(72,sampOffset,filter);
  if(((word(texOffset+4)>>17)&7)!=1)return fail(46,texOffset);
  if(!texture(texOffset)||!reference(offset+8,samp,16,1,true)||
     !reference(offset+20,samp,16,1,true)||!reference(offset+48,tex,64,1,true))return false;
  ++sampler_descriptors;
  ++indirect_tables;
  return true;
 }
 bool descriptorTable(uint32_t lowAt,uint32_t highAt,uint32_t reg){
  const uint64_t raw=(uint64_t(word(highAt))<<32)|word(lowAt);if(!raw)return true;
  const uint64_t va=raw&~uint64_t(3);if((raw&3)!=3||(va&63))return fail(43,lowAt,reg);
  const bool gfx=reg>=0xab0a&&reg<0xab1a,compute=reg>=0xa9e8&&reg<0xa9f8;
  if(!gfx&&!compute)return fail(43,lowAt,reg);const unsigned slot=(reg-(gfx?0xab0a:0xa9e8))/2;
  if(!reference(lowAt,va,64,1,true,3))return false;
  /* reference() proved that the aligned base fits in this 32-bit client window. */
  auto &s=*workspace_;constexpr unsigned mask=MaxTables*2-1;
  unsigned k=mix((uint32_t(va)>>6)*8+slot)&mask;
  for(;s.table_index[k];k=(k+1)&mask){const auto &table=s.tables[s.table_index[k]-1];
   if(table.va==va&&table.slot==slot)return true;}
  if(table_count_==MaxTables)return fail(44,lowAt,MaxTables);
  s.tables[table_count_++]={uint32_t(va),s.table_heads[slot],uint8_t(slot)};
  s.table_index[k]=s.table_heads[slot]=uint16_t(table_count_);return true;
 }
 bool descriptorPrefetch(uint32_t offset,unsigned units,uint32_t where,unsigned slot,unsigned kind){
  auto &s=*workspace_;constexpr unsigned mask=MaxPrefetches*2-1;
  unsigned k=mix((offset>>4)^mix((units*8+slot)*4+kind))&mask;
  for(;s.prefetch_index[k];k=(k+1)&mask){const auto &p=s.prefetches[s.prefetch_index[k]-1];
   if(p.offset==offset&&p.units==units&&p.slot==slot&&p.kind==kind)return true;}
  if(prefetch_count_==MaxPrefetches)return fail(74,where,MaxPrefetches);
  s.prefetches[prefetch_count_++]={offset,units,where,uint8_t(slot),uint8_t(kind)};
  s.prefetch_index[k]=uint16_t(prefetch_count_);return true;
 }
 bool descriptors(){
  /* Turnip suballocates commands and descriptors in one BO. A base binding
   * does not type every byte of that BO. Validate the bounded typed ranges
   * explicitly loaded by the compiled pipeline. The entire source BO remains
   * immutable in the private snapshot; this is not shader-ISA validation. */
  const auto &s=*workspace_;
  for(unsigned n=0;n<prefetch_count_;++n){const auto &p=s.prefetches[n];
   if(!s.table_heads[p.slot])return fail(49,p.where,p.slot);
   for(unsigned j=s.table_heads[p.slot];j;j=s.tables[j-1].next){
    /* Keep the same set of typed ranges, with a cap on total work per submit. */
    if(p.units>MaxTypedDescriptors-typed_descriptors)return fail(75,p.where,MaxTypedDescriptors);
    const uint64_t table=s.tables[j-1].va,skip=uint64_t(p.offset)*4,bytes=uint64_t(p.units)*64;
    // Hardware adds the prefetch offset to the relocated table base; the
    // corresponding bytes must still be in that same backing allocation.
    if(freeze_packed_&&owner(table,skip+bytes)<0)return fail(77,p.where,uint32_t(table));
    uint32_t base=0;
    if(!reference(p.where,table+skip,bytes,1,false,0,&base))return false;
    for(unsigned k=0;k<p.units;++k){const uint32_t at=base+k*64;
     if(p.kind==0){if(!sampler(at))return fail(48,at);++sampler_descriptors;}
     else if(p.kind==3){if(!storageBuffer(at))return false;}
     else if(!texture(at))return false;
     ++typed_descriptors;
    }
   }
  }return true;
 }
 bool registerWrite(uint32_t reg,uint32_t lowAt,bool haveHigh,uint32_t highAt,bool &consumed){
  consumed=false;const auto *meta=addressRegister(reg);if(!meta)return scalar(reg)||fail(10,lowAt,reg);
  if(!haveHigh)return fail(11,lowAt,reg);consumed=true;const uint64_t va=(uint64_t(word(highAt))<<32)|word(lowAt);if(!va)return true;
  if(meta->role==5)return descriptorTable(lowAt,highAt,reg);
  if(meta->alignment&&(va%meta->alignment))return fail(12,lowAt,reg);
  /* Border-color entries are texel data in Turnip's shared global BO,
   * alongside GPU-written compute driver parameters. They are not command,
   * descriptor or shader bytes. Keep the address in the owned live window;
   * the sampler grammar still excludes external border-table lookups. */
  if(reg==0xb180||reg==0xb302)return reference(lowAt,va,128,2,false);
  if(meta->role==4){if(reg==0xa9e4)return indirectTextures(lowAt,va,64);return fail(13,lowAt,reg);}return reference(lowAt,va,meta->role==1?32:4,meta->role==1?1:meta->role==3?4:2,meta->role==1);
 }
 bool parse(const Node &node){
  for(uint32_t at=0;at<node.bytes;){const uint32_t offset=node.offset+at;uint32_t type=0,id=0,n=0;if(!decode(offset,node.bytes-at,type,id,n))return fail(14,offset);const uint32_t p=offset+4;
   if(type==4){for(unsigned k=0;k<n;++k){bool consumed=false;if(!registerWrite(id+k,p+k*4,k+1<n,p+(k+1)*4,consumed))return false;if(consumed)++k;}}
   else {switch(id){
    case 0x10:break; /* CP_NOP: opaque payload, no execution or memory operand. */
    case 0x12:case 0x13:{
     if(n)return fail(52,offset);
     break;}
    case 0x59:{
     if(n!=1||word(p)!=1)return fail(58,offset);
     ++query_barriers;break;}
    case 0x5c:{
     if(n%2)return fail(15,offset);
     for(unsigned k=0;k<n;k+=2){const uint32_t reg=word(p+k*4);const bool high=k+3<n&&word(p+(k+2)*4)==reg+1;bool consumed=false;if(!registerWrite(reg,p+(k+1)*4,high,p+(k+3)*4,consumed))return false;if(consumed)k+=2;}
     break;}
    case 0x43:{
     if(n%3)return fail(16,offset);
     for(unsigned k=0;k<n;k+=3){const uint32_t flags=word(p+k*4),count=flags&0xffff;const uint64_t va=(uint64_t(word(p+(k+2)*4))<<32)|word(p+(k+1)*4);if(va){if(!codeReference(p+(k+1)*4,va,count?count*4:4,count!=0))return false;}else if(count)return fail(17,offset);}
     break;}
    case 0x3f:case 0x37:case 0x57:case 0x55:{if(n!=3)return fail(18,offset);const uint64_t va=(uint64_t(word(p+4))<<32)|word(p);const uint32_t control=word(p+8),count=id==0x55?control&0xfffff:control;
     if(id==0x55&&((control>>22)||((control>>20)&3)==3))return fail(19,offset);if(!count){if(va)return fail(20,offset);}else if(!codeReference(p,va,count*uint64_t(4),true))return false;break;}
    case 0x32:case 0x34:case 0x36:{if(n<3)return fail(21,offset);const uint32_t control=word(p),kind=(control>>14)&3,source=(control>>16)&3,block=(control>>18)&15,units=control>>22;
     if(id==0x34&&source==2&&kind==0&&block==4){
      if(!blitDescriptors(offset,node.bytes-at,n))return false;
      at+=BlitDescriptorBytes;
      packets+=4;
      continue;
     }
     if(source==2&&kind==1&&block==4){const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);if(n!=3||(units&1)||!indirectTextures(p+4,va,uint64_t(units)*32))return fail(60,offset,control);break;}
     if(source==1){const uint32_t spec=word(p+4),slot=spec>>28,start=spec&0xfffffff;
      const bool computeStorage=kind==3&&block==13&&id==0x34;
      if(n!=3||(!computeStorage&&(kind>1||block>5))||!units||slot>7||word(p+8)||(start&15))return fail(47,offset,control);
      if(!descriptorPrefetch(start,units,offset,slot,kind))return false;break;}
     /* Turnip may load indirect-dispatch driver constants from the same
      * argument BO. Freeze this typed constant range with the commands;
      * it must never alias GPU-writable storage or imported task pages. */
     if(source==2&&kind==1&&block==13&&id==0x34){
      const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
      if(n!=3||!units||units>64||(control&0x3fff)+units>1024||(va&15)||
         !reference(p+4,va,uint64_t(units)*16,1,true))return fail(66,offset);
      break;
     }
     if(source!=0||word(p+4)||word(p+8)||block<8||block>13||!units)return fail(22,offset,control);
     if(kind==1){if(n!=3+units*4)return fail(23,offset);}
     else if(kind==2){if(units>64||n!=3+units*2)return fail(24,offset);for(unsigned k=0;k<units;++k){const uint32_t lo=p+(3+k*2)*4,hi=word(lo+4),vec4s=hi>>16;const uint64_t va=(uint64_t(hi&0xffff)<<32)|word(lo);if(!va&&!vec4s)continue;/* Compute UBO descriptors name data, including GPU-written driver
       * parameter scratch. The descriptor is immutable; the target stays
       * in its owned data window. Graphics UBO handling is unchanged. */
      const bool computeData=id==0x34&&block==13;
      if(!vec4s||(computeData&&(va&15))||
         !reference(lo,va,uint64_t(vec4s)*16,computeData?2:1,!computeData))return fail(25,lo);}}
     else return fail(26,offset,control);break;}
    case 0x47:{if(n!=2)return fail(27,offset);const unsigned mode=word(p)>>28;if(mode!=1&&mode!=3&&mode!=5)return fail(28,offset);const uint32_t skip=word(p+4)&0xffffff;if(!boundary(node,at+(n+1)*4+uint64_t(skip)*4))return fail(29,offset);break;}
    case 0x46:if(n==1){if(word(p)>127)return fail(30,offset);}else if(n!=4||word(p)!=0x09040001||word(p+4)>15||word(p+8)||word(p+12))return fail(31,offset);break;
    case 0x26:if(n)return fail(32,offset);break;
    /* A7xx/A8xx CCHE invalidation has no payload or address operand.
     * Turnip orders it after WAIT_FOR_IDLE for compute dependencies. */
    case 0x3a:if(n)return fail(32,offset);break;
    case 0x39:if(n!=3||word(p)!=0x82000000)return fail(33,offset);break;
    case 0x38:{
     if(n!=3&&n!=7)return fail(34,offset,n);
     const uint32_t control=word(p),instances=word(p+4),count=word(p+8);
     const unsigned source=(control>>6)&3;
     if(!instances||!count||instances>1048576||count>1048576)
      return fail(34,offset,control);
     if(n==3){
      if(source!=2)return fail(34,offset,control);
      break;
     }
     /* CP_DRAW_INDX_OFFSET DMA form. MAX_INDICES limits hardware reads
      * relative to INDX_BASE and is expressed in elements, not bytes. */
     const unsigned primitive=control&63,indexSize=(control>>10)&3;
     const uint32_t first=word(p+12),maxIndices=word(p+24);
     const uint64_t base=(uint64_t(word(p+20))<<32)|word(p+16);
     const uint32_t dmaDrawFields=0x3f|(1u<<8)|(3u<<10);
     if((control&~dmaDrawFields)||indexSize>2||
        ((primitive<2||primitive>6)&&primitive!=9)||
        first>maxIndices||count>maxIndices-first)
      return fail(34,offset,control);
     const unsigned indexBytes=1u<<indexSize;
     if(base&(indexBytes-1))return fail(34,offset,control);
     if(!reference(p+16,base,uint64_t(maxIndices)*indexBytes,2,false))return false;
     break;
    }
    case 0x33:{
     /* Direct Turnip dispatch only; no indirect address or opaque flags.
      * Bound the product in 64 bits before allowing the dispatch. */
     if(n!=4||word(p))return fail(65,offset);
     const uint32_t x=word(p+4),y=word(p+8),z=word(p+12);
     if(!x||!y||!z||x>65535||y>65535||z>65535||uint64_t(x)*y*z>1048576)return fail(65,offset);
     ++compute_dispatches;break;}
    case 0x41:{
     /* CPU-authored VkDispatchIndirectCommand only. Bounds are checked in
      * the immutable snapshot, and the packet points to that private copy.
      * A GPU write to this BO conflicts with its command role and is refused. */
     if(n!=4||word(p)||(word(p+12)&3))return fail(67,offset);
     const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
     uint32_t args=0;
     if((va&3)||!reference(p+4,va,12,1,true,0,&args))return fail(67,offset);
     const uint32_t x=word(args),y=word(args+4),z=word(args+8),local=word(p+12);
     const uint32_t lx=((local>>2)&1023)+1,ly=((local>>12)&1023)+1,lz=(local>>22)+1;
     if(!x||!y||!z||x>65535||y>65535||z>65535||
        uint64_t(x)*y*z>1048576||uint64_t(lx)*ly*lz>1024)return fail(67,offset);
     if(count_ranges_count_==512)return fail(68,offset);
     count_ranges_[count_ranges_count_++]={va};
     ++compute_indirect_dispatches;break;}
    case 0x2c:if(n!=1||word(p)>3)return fail(35,offset);break;
    case 0x3d:{
     if(n<3)return fail(50,offset);const uint64_t va=(uint64_t(word(p+4))<<32)|word(p);
     if((va&3)||!reference(p,va,uint64_t(n-2)*4,4,false))return fail(51,offset);
     ++memory_writes;break;}
    case 0x3e:{
     if(n!=3||word(p)!=(Ace6RuntimeTimestampRegister|(2u<<18)|(1u<<30)))return fail(53,offset);
     const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
     if((va&7)||!reference(p+4,va,8,4,false))return fail(54,offset);
     ++timestamp_reads;break;}
    case 0x73:{
     if(n!=5&&n!=7&&n!=9)return fail(55,offset);const uint32_t flags=word(p),sources=(n-3)/2;
     if((flags&~0x60000007u)||(flags&7)>=(1u<<sources))return fail(56,offset);
     const unsigned bytes=flags&(1u<<29)?8:4;
     for(unsigned k=0;k<=sources;++k){const uint32_t at=p+4+k*8;const uint64_t va=(uint64_t(word(at+4))<<32)|word(at);if((va&(bytes-1))||!reference(at,va,bytes,k?0:4,false))return fail(57,offset);}
     ++memory_copies;break;}
    case 0x17:case 0x65:case 0x1d:case 0x64:case 0x63:if(n!=1)return fail(35,offset);break;
    case 0x1b:if(n!=2)return fail(36,offset);break;
    default:return fail(37,offset,id);
   }}
   ++packets;at+=(n+1)*4;
  }return true;
 }
public:
 Ace6RuntimeSubmissionPlan()=default;
 ~Ace6RuntimeSubmissionPlan(){delete workspace_;}
 Ace6RuntimeSubmissionPlan(const Ace6RuntimeSubmissionPlan &)=delete;
 Ace6RuntimeSubmissionPlan &operator=(const Ace6RuntimeSubmissionPlan &)=delete;
 /* CP_INDIRECT_BUFFER.IB_SIZE is 20 bits in dwords, matching the owned
  * NativeAdrenoSubmit layer. BO ownership/extent and graph limits still apply. */
 enum:uint32_t {UserStart=0x800000,UserBytes=0x400000,PrivateStart=0xc00000,Delta=0x400000,MaxStreamBytes=0xfffffu*4u};
 /* Kernel-selected client windows. The VM owner must reserve both ranges
  * before publication; this configures parsing/relocation, not a mapping.
  * Distinct clients need distinct owned windows and serialized submission. */
 bool configureWindow(uint32_t start,uint32_t bytes,uint32_t private_start,uint32_t packed_bytes=0){
  if(node_count_||root_count||!Ace6ClientCommandWindowValid({start,bytes,private_start},packed_bytes))return false;
  user_start_=start;user_bytes_=bytes;private_start_=private_start;packed_capacity_=packed_bytes;return true;
 }
 bool configureWide(){return configureWindow(Ace6WideClientStart,Ace6FullMirrorBytes,Ace6WidePrivateStart);}
 bool configurePackedWindow(uint32_t start,uint32_t bytes,uint32_t private_start,uint32_t capacity){
  return capacity&&configureWindow(start,bytes,private_start,capacity);
 }
 uint32_t userStart()const{return user_start_;}uint32_t userBytes()const{return user_bytes_;}uint32_t privateStart()const{return private_start_;}
 uint32_t snapshotCapacity()const{return packed_capacity_?packed_capacity_:user_bytes_;}
 uint32_t snapshotOffset(unsigned index)const{return packed_capacity_?workspace_->snapshot_offsets[index]:uint32_t(bos_[index].iova-user_start_);}
 uint32_t roots[NativeAdrenoAbiMaxBuffers]{},root_bytes[NativeAdrenoAbiMaxBuffers]{},root_count=0,packets=0,texture_descriptors=0,sampler_descriptors=0,memory_writes=0,timestamp_reads=0,memory_copies=0,query_barriers=0,indirect_tables=0,gmem_textures=0,tiled_textures=0,typed_descriptors=0,storage_descriptors=0,compute_dispatches=0,compute_indirect_dispatches=0;
 unsigned descriptorTables()const{return table_count_;}
 uint32_t mutable_rgba16_textures=0,tiled_tail_views=0;
 bool rejectedTexture()const{return rejected_texture_||code_==46;}
 unsigned code()const{return code_;}uint32_t where()const{return where_;}uint32_t detail()const{return detail_;}const Ace6RuntimeOwnerMiss &ownerMiss()const{return owner_miss_;}unsigned nodes()const{return node_count_;}unsigned relocations()const{return patch_count_;}
 // Optional lazy snapshots must copy the entire buffer before the planner
 // reads it. No data-only or imported buffer is used as planner input.
 bool build(Ace6RuntimeBo *bos,unsigned count,const void *snapshot,const NativeAdrenoAbiSubmit &request,
            void (*freeze)(void *,unsigned)=nullptr,void *freeze_context=nullptr,
            void (*freeze_packed)(void *,unsigned,uint32_t)=nullptr){
  node_count_=patch_count_=edge_count_=code_=where_=detail_=root_count=packets=0;current_=UINT32_MAX;owner_miss_={};bos_=bos;bos_count_=count;input_=static_cast<const unsigned char *>(snapshot);
  freeze_=freeze;freeze_context_=freeze_context;freeze_packed_=freeze_packed;packed_used_=0;
  table_count_=prefetch_count_=texture_descriptors=sampler_descriptors=memory_writes=timestamp_reads=memory_copies=query_barriers=indirect_tables=gmem_textures=tiled_textures=typed_descriptors=0;
  storage_descriptors=compute_dispatches=compute_indirect_dispatches=0;
  mutable_rgba16_textures=tiled_tail_views=0;
  rejected_texture_=false;
  count_ranges_count_=0;
  if(!bos||!snapshot||!count||count>MaxBuffers||!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue||request.wait_fence||request.wait_timeout_ns||
     bool(freeze_packed)!=bool(packed_capacity_)||(freeze_packed&&freeze))return fail(1,0);
  for(unsigned n=0;n<count;++n){auto &b=bos[n];b.roles=0;if(!b.handle||!b.bytes||((b.iova|b.bytes)&4095)||b.iova<user_start_||b.iova-user_start_>=user_bytes_||b.bytes>user_bytes_-(b.iova-user_start_))return fail(38,n);}
  /* Allocate only when a queue actually submits commands. Keeping these
   * arrays out of statically initialized queues preserves loader headroom. */
  if(!workspace_){
#ifdef KERNEL
   workspace_=new Workspace;
#else
   workspace_=new(std::nothrow) Workspace;
#endif
   if(!workspace_)return fail(73,0,sizeof(Workspace));
  }
  if(!indexBuffers())return false;
  memset(workspace_->node_index,0,sizeof(workspace_->node_index));
  memset(workspace_->patch_index,0,sizeof(workspace_->patch_index));
  memset(workspace_->table_index,0,sizeof(workspace_->table_index));
  memset(workspace_->prefetch_index,0,sizeof(workspace_->prefetch_index));
  memset(workspace_->table_heads,0,sizeof(workspace_->table_heads));
  for(unsigned n=0;n<request.buffer_count;++n){const auto &root=request.buffers[n];
   if(!root.bytes)return fail(40,n,1);
   if(root.bytes>MaxStreamBytes)return fail(40,n,2);
   const int b=owner(root.iova,root.bytes);
   if(b<0)return fail(40,n,3);
   if(bos[b].handle!=root.handle)return fail(40,n,4);
   uint32_t offset=0;
   if(!codeReference(uint32_t(root.iova-user_start_),root.iova,root.bytes,true,false,&offset))return false;
   roots[root_count]=private_start_+offset;root_bytes[root_count++]=uint32_t(root.bytes);}
  for(unsigned n=0;n<node_count_;++n){current_=n;if(!parse(workspace_->nodes[n]))return false;}current_=UINT32_MAX;return acyclic()&&descriptors()&&copySources();
 }
 void apply(void *snapshot)const{auto *bytes=static_cast<unsigned char *>(snapshot);for(unsigned n=0;n<patch_count_;++n){const auto &p=workspace_->patches[n];memcpy(bytes+p.offset,&p.value,4);}}
};
#endif
