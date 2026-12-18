// SPDX-License-Identifier: MIT
// Read-only inherited SMEM metadata; never starts, resets or speaks to the ADSP.
static vm_offset_t ag_mapping;static unsigned ag_enabled;static struct ag_result ag_observed;
static int ag_xnu_read(void *context,uint32_t offset,void *out,uint32_t bytes){
 (void)context;if(!ag_mapping||!xu_io_allowed()||offset>ACE6_ADSP_SMEM_BYTES||bytes>ACE6_ADSP_SMEM_BYTES-offset)return 0;
 xu_fence();for(uint32_t i=0;i<bytes;i++)((uint8_t *)out)[i]=*(volatile uint8_t *)(ag_mapping+offset+i);xu_fence();return 1;
}
static void ag_init(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_adsp_observe",&enabled,sizeof(enabled));if(enabled!=1)return;
 ag_mapping=ml_io_map_unmappable((vm_offset_t)ACE6_ADSP_SMEM_BASE,ACE6_ADSP_SMEM_BYTES,VM_WIMG_WCOMB);if(!ag_mapping)return;
 ag_enabled=1;struct ag_io io={NULL,ag_xnu_read,ACE6_ADSP_SMEM_BYTES,0};ag_probe(&io,&ag_observed);
 const struct ag_result *r=&ag_observed;
 hakios_tl("ace6-adsp-observe: code=%u base=%llx part=%x size=%x uncached=%x cached=%x cacheline=%x entries=%u mask=%x reads=%u\n",r->code,(unsigned long long)ACE6_ADSP_SMEM_BASE,r->partition,r->size,r->uncached,r->cached,r->cacheline,r->entries,r->mask,r->reads);
 for(unsigned i=0;i<5;i++)hakios_tl("ace6-adsp-observe: item=%u offset=%x size=%x\n",i,r->item[i].offset,r->item[i].size);
 for(unsigned i=0;i<2;i++)hakios_tl("ace6-adsp-observe: smp=%u valid=%u version=%u features=%x entries=%u flags=%x kernel_present=%u kernel_value=%x\n",i,r->smp[i].valid,r->smp[i].version,r->smp[i].features,r->smp[i].entries,r->smp[i].flags,r->smp[i].kernel_present,r->smp[i].kernel_value);
 hakios_tl("ace6-adsp-observe: queue_valid=%u tx_tail=%x tx_head=%x rx_tail=%x rx_head=%x\n",r->queue_valid,r->queue[0],r->queue[1],r->queue[2],r->queue[3]);
 hakios_tl("ACE6 ADSP OBSERVATION COMPLETE; no ADSP start, SMEM write or charger request.\n");
}
static int xu_adsp_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(!ag_enabled||bytes<56)return 0;const struct ag_result *r=&ag_observed;int n;
 if(AsciiStrCmp(name,"adsp-state")==0)n=snprintf(out,bytes,"s=%x p=%x m=%x n=%x r=%x",r->code,r->partition,r->mask,r->entries,r->reads);
 else if(AsciiStrCmp(name,"adsp-queues")==0)n=snprintf(out,bytes,"v=%x t=%x/%x r=%x/%x",r->queue_valid,r->queue[0],r->queue[1],r->queue[2],r->queue[3]);
 else if(AsciiStrCmp(name,"adsp-smp2p")==0)n=snprintf(out,bytes,"v=%x/%x k=%x/%x f=%x/%x",r->smp[0].valid,r->smp[1].valid,r->smp[0].kernel_value,r->smp[1].kernel_value,r->smp[0].flags,r->smp[1].flags);
 else return 0;return n>=0&&(UINTN)n<bytes;
}
