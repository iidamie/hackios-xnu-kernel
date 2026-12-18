// SPDX-License-Identifier: MIT
// Split ELF32 plan and packed PAS metadata; no destination writes or SMCs.
#ifndef ACE6_ADSP_IMAGE_PLAN_H
#define ACE6_ADSP_IMAGE_PLAN_H
struct ai_segment {uint32_t source,bytes,memory,offset,index;};
struct ai_plan {uint32_t code,segments,metadata,metadata_bytes,link_base,memory_bytes,target,reservation;struct ai_segment segment[64];};
static uint32_t ai_u16(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8;}
static int ai_file(const uint8_t *p,size_t bytes,const char *name,uint32_t *off,uint32_t *length){
 if(!p||bytes<64||memcmp(p,"ACE6ADSP",8)||af_u64(p+24)!=bytes)return 0;
 uint32_t n=af_u32(p+12),data=af_u32(p+20);if(n>64||data<64+n*64||data>bytes)return 0;
 unsigned found=0;
 for(unsigned i=0;i<n;i++){
  const uint8_t *e=p+64+64*i;size_t k=0;while(k<16&&e[k])k++;if(k==16)return 0;
  uint64_t a=af_u64(e+16),b=af_u64(e+24);if(a<data||a>bytes||!b||b>bytes-a||a>UINT32_MAX||b>UINT32_MAX)return 0;
  if(strlen(name)==k&&!memcmp(e,name,k)){if(found++)return 0;*off=(uint32_t)a;*length=(uint32_t)b;}
 }return found==1;
}
static void ai_plan_make(const uint8_t *p,size_t bytes,unsigned dtb,struct ai_plan *r){
 memset(r,0,sizeof(*r));r->code=1;if(dtb>1)return;
 uint32_t a,n;if(!ai_file(p,bytes,dtb?"adsp_dtb.mdt":"adsp.mdt",&a,&n)||n<52||n>0x4000)return;
 const uint8_t *m=p+a;
 if(memcmp(m,"\177ELF\1\1\1",7)||ai_u16(m+16)!=2||ai_u16(m+18)!=(dtb?1u:164u)||ai_u16(m+40)!=52||ai_u16(m+42)!=32)return;
 uint32_t ph=af_u32(m+28),count=ai_u16(m+44);if(count<2||count>64||ph<52||ph>n||count>(n-ph)/32)return;
 const uint8_t *first=m+ph;uint32_t head=af_u32(first+16),hash=0,hashes=0,low=UINT32_MAX;uint64_t high=0;unsigned reloc=0;
 if(af_u32(first)==1||head!=ph+count*32)return;
 for(unsigned i=0;i<count;i++){
  const uint8_t *e=m+ph+32*i;uint32_t flags=af_u32(e+24),fs=af_u32(e+16),ms=af_u32(e+20),pa=af_u32(e+12);
  if(((flags>>24)&7)==2){hash=fs;hashes++;continue;}
  if(af_u32(e)!=1||!ms)continue;
  if(fs>ms||(uint64_t)pa+ms>UINT32_MAX)return;
  low=pa<low?pa:low;if((uint64_t)pa+ms>high)high=(uint64_t)pa+ms;reloc|=(flags>>27)&1;
 }
 if(hashes!=1||!hash||head>n||hash!=n-head||low==UINT32_MAX||!reloc||(low&4095))return;
 r->target=dtb?0x9ed80000u:0x9ee00000u;r->reservation=dtb?0x80000u:0x5080000u;
 high=(high+4095)&~4095ULL;if(high<=low||high-low>r->reservation)return;
 r->metadata=a;r->metadata_bytes=n;r->link_base=low;r->memory_bytes=(uint32_t)(high-low);r->code=2;
 for(unsigned i=0;i<count;i++){
  const uint8_t *e=m+ph+32*i;uint32_t flags=af_u32(e+24),fs=af_u32(e+16),ms=af_u32(e+20),pa=af_u32(e+12);
  if(af_u32(e)!=1||!ms||((flags>>24)&7)==2)continue;
  if(r->segments>=64||pa<low||pa-low>r->reservation||ms>r->reservation-(pa-low))return;
  uint32_t off=0,len=0;
  if(fs){char name[16]={0};const char *prefix=dtb?"adsp_dtb.b":"adsp.b";size_t k=strlen(prefix);memcpy(name,prefix,k);name[k]=(char)('0'+i/10);name[k+1]=(char)('0'+i%10);if(!ai_file(p,bytes,name,&off,&len)||len!=fs)return;}
  for(unsigned j=0;j<r->segments;j++){const struct ai_segment *s=&r->segment[j];if((uint64_t)(pa-low)<(uint64_t)s->offset+s->memory&&(uint64_t)s->offset<(uint64_t)(pa-low)+ms)return;}
  r->segment[r->segments++]=(struct ai_segment){off,fs,ms,pa-low,i};
 }
 if(!r->segments)return;r->code=0;
}
#endif
