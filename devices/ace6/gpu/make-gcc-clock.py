"""Package an owned GCC vote hook and the pinned power helper using it."""
from pathlib import Path
import hashlib,json,difflib
p=Path(__file__).resolve().parents[1];w=p.parents[2];up=w/'references/UniXNU-Adreno830/platform/sm8750'
h=lambda f:hashlib.sha256(f.read_bytes()).hexdigest()
header=up/'Sm8750GpuPower.h';source=up/'Sm8750GpuPower.c'
original=source.read_text()
start=original.index('/* GCC_APCS_CLOCK_BRANCH_ENA_VOTE')
end=original.index('/* Read and compare:',start)
replacement='''/* Ace6 port: shared vote ownership is provided by the platform service.
 * No device header or boot argument is read by this generic power helper. */
extern Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *,uint32_t);
static Sm8750GpuPowerStatus gcc_gpll0_vote(Ctx *c,uint32_t value)
{
    return Sm8750GpuGpll0VoteOwned(c->io,c->trace,value);
}

'''
patched=original[:start]+replacement+original[end:]
assert patched.replace(replacement,original[start:end],1)==original
out=p/'drivers/gpu';records={}
target=out/'hakios.ace6_gpu_power.c'
scm_header=up/'Sm8750Scm.h';scm_source=up/'Sm8750Scm.c'
target.write_text(header.read_text()+'\n'+patched.replace('#include "Sm8750GpuPower.h"','/* Header inlined above. */')+'\n'+scm_header.read_text()+'\n'+scm_source.read_text().replace('#include "Sm8750Scm.h"','/* SCM header inlined above. */'))
records[target.name]=h(target)
kit=w/'references/UniXNU-A830-kitset/kits/ArmSmmu4K'
table_sources=[kit/'ArmSmmu4K.c',kit/'ArmSmmu4KContext.c']
table_headers=(kit/'ArmSmmu4K.h').read_text()+chr(10)+(kit/'ArmSmmu4KContext.h').read_text().replace('#include "ArmSmmu4K.h"','/* Native4K header inlined. */')+chr(10)
with target.open('a') as f:
 f.write(table_headers)
 for q in table_sources:f.write(chr(10)+q.read_text().replace('#include "ArmSmmu4K.h"','/* Native4K header inlined. */').replace('#include "ArmSmmu4KContext.h"','/* Context header inlined. */')+chr(10))
records[target.name]=h(target)
inputs=[header,source,scm_header,p/'gpu/GccVoteLease.h',p/'gpu/GccVoteQuery.h',p/'gpu/IoMapWindow.h',p/'gpu/CxDomainLease.h',p/'gpu/ClockTreeLease.h',p/'gpu/ScmGate.h',p/'gpu/SmmuReadSurvey.h',p/'gpu/GmuStage.h',p/'gpu/SmmuContextMemory.h',p/'gpu/SmmuContextLease.h',p/'gpu/SmmuStreamLease.h',p/'gpu/XnuGccVote.inc',p/'gpu/XnuGccProbe.inc',p/'gpu/XnuCxProbe.inc',p/'gpu/XnuSecurityProbe.inc',p/'gpu/XnuGmuStageProbe.inc',p/'gpu/XnuSmmuStreamProbe.inc',p/'gpu/XnuSmmuContextProbe.inc',p/'gpu/XnuTreeProbe.inc']
regs=w/'references/UniXNU-Adreno830/A830Regs.h'
pos=inputs.index(p/'gpu/XnuGccVote.inc');inputs[pos:pos]=[regs,p/'gpu/GxPowerLease.h',p/'gpu/GmuBoot.h',p/'gpu/GmuLiveMemory.h']
inputs.insert(inputs.index(p/'gpu/XnuSmmuStreamProbe.inc'),p/'gpu/XnuGmuBootProbe.inc')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/GpuDiagnosticQuery.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/NativeVmService.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/FixedNopRuntime.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/HfiProtocol.h')
inputs.append(p/'gpu/XnuDiagnosticQuery.inc')
inputs.append(p/'gpu/XnuGxPowerProbe.inc')
inputs.append(p/'gpu/XnuNativeVmPlatform.inc')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/ExactZapWindow.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/ZapMapProbe.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/ZapService.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpBufferLayout.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpMemoryService.h')
inputs.insert(inputs.index(p/'gpu/CpMemoryService.h'),p/'gpu/CoherenceService.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpInitWords.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpPostWords.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpPostLease.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpExecutionMemory.h')
inputs.insert(inputs.index(p/'gpu/CpExecutionMemory.h'),w/'references/UniXNU-A830-kitset/kits/AdrenoPM4/AdrenoPM4.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/MemWriteContract.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CoherenceReadPlan.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CoherenceCommands.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpInitLease.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CpInitService.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),p/'gpu/CoherenceDiagnostics.h')
inputs.insert(inputs.index(p/'gpu/XnuGccVote.inc'),up/'Sm8750Scm.h')
inputs.insert(-1,p/'gpu/XnuZapProbe.inc')
inputs.insert(-1,p/'gpu/XnuCpInitProbe.inc')
inputs.insert(inputs.index(p/'gpu/SmmuContextLease.h'),p/'gpu/NativeVmGeometry.h')
inputs.insert(inputs.index(p/'gpu/SmmuContextLease.h'),p/'gpu/NativeClientBoot.h')
text='#include <libkern/libkern.h>\n'+header.read_text()+'\n'+table_headers
for f in [q for q in inputs[2:-1] if q.name not in ['XnuZapProbe.inc','XnuCpInitProbe.inc','XnuNativeVmPlatform.inc','XnuGxPowerProbe.inc']]:text+=f.read_text().replace('#pragma once','').replace('static inline ','static __attribute__((unused)) inline ').replace('#include "SmmuReadSurvey.h"','/* Survey inlined. */').replace('#include "SmmuContextMemory.h"','/* Memory ABI inlined. */').replace('#include "ArmSmmu4KContext.h"','/* Context header inlined. */').replace('#include "SmmuContextLease.h"','/* Context lease inlined. */')+'\n'
text=text.replace('#include "XnuGxPowerProbe.inc"',(p/'gpu/XnuGxPowerProbe.inc').read_text())
text=text.replace('#include "XnuCpInitProbe.inc"',(p/'gpu/XnuCpInitProbe.inc').read_text())
text=text.replace('#include "XnuNativeVmPlatform.inc"',(p/'gpu/XnuNativeVmPlatform.inc').read_text())
text=text.replace('#include "NativeVmService.h"','/* Native VM service ABI inlined. */')
text=text.replace('#include "AdrenoPM4.h"','/* Pinned PM4 declarations inlined. */')
text=text.replace('#include "MemWriteContract.h"','/* Memory-write contract inlined. */').replace('#include "CpExecutionMemory.h"','/* Packet contract inlined. */')
text=text.replace('#include "CpPostWords.h"','/* Post transcript inlined. */').replace('#include "CpPostLease.h"','/* Post ownership inlined. */')
text=text.replace('#include "CpInitLease.h"','/* CP init lease inlined above. */').replace('#include "CpInitWords.h"','/* CP init words inlined above. */')
text=text.replace('#include "XnuZapProbe.inc"',(p/'gpu/XnuZapProbe.inc').read_text())
text=text.replace('#include "CpMemoryService.h"','/* Private CP memory ABI inlined above. */')
text=text.replace('#include "CoherenceService.h"','/* Coherence private ABI inlined above. */')
text=text.replace('#include "CoherenceReadPlan.h"','/* Coherence packet contract inlined above. */')
text=text.replace('#include "CoherenceCommands.h"','/* Coherence execution journal inlined above. */')
text=text.replace('#include "CoherenceDiagnostics.h"','/* Coherence saved observations inlined above. */')
text=text.replace('#include "ArmSmmu4K.h"','/* Native4K header inlined above. */')
text=text.replace('#include "CpBufferLayout.h"','/* CP layout inlined above. */')
text=text.replace('#include "ExactZapWindow.h"','/* Fixed window ABI inlined above. */')
text=text.replace('#include "ZapMapProbe.h"','/* Translation probe ABI inlined above. */')
text=text.replace('#include "Sm8750Scm.h"','/* SCM header inlined above. */')
text=text.replace('#include "A830Regs.h"','/* Pinned registers inlined above. */').replace('#include "GmuStage.h"','/* GMU view inlined above. */')
text=text.replace('#include "NativeVmGeometry.h"','/* Native VA geometry inlined. */').replace('#include "NativeClientBoot.h"','/* Client profile ABI inlined. */')
target=out/'hakios.ace6_gpu_clock.c';target.write_text(text);records[target.name]=h(target)
patch=p/'gpu/patches/a830-ace6-gcc-vote-lease.patch'
patch.write_text(''.join(difflib.unified_diff(original.splitlines(keepends=True),patched.splitlines(keepends=True),fromfile='a/platform/sm8750/Sm8750GpuPower.c',tofile='b/platform/sm8750/Sm8750GpuPower.c')))
report={'outputs':records,'inputs':{str(f.relative_to(w)):h(f) for f in inputs},
        'upstream_revision':'1a1321056ffc5428ae925f4680093718b46ca7c2','upstream_remaining_body_unchanged':True,
        'patch':str(patch.relative_to(w)),'patch_sha256':h(patch),
        'clock_vote_mask':0x18000,'clock_vote_offset':0x52000,'power_helper_hook':'Sm8750GpuGpll0VoteOwned',
        'physical_probe_invokes_power_on_or_off':True,'gpu_gmu_smmu_windows_mapped':True,
        'cx_domain_request_cycle_mode':2,'gpucc_configuration_window_mapped':True,
        'cx_write_offset':0x9080,'cx_write_mask':0xfff807,'reset_pll_rcg_branch_writes':False,
        'cx_owned_lease_in_both_return_guards':True,'clock_tree_cycle_mode':3,
        'tree_reset_writes':False,'tree_pll_rcg_branch_writes':True,'tree_owned_lease_in_both_return_guards':True,
        'critical_requests_retained_until_reset':True,'root_park_required_before_source_stop':True,
        'cold_visible_rcg_source_required':'XO','borrowed_branches_preserved':True,
        'scm_source':str(scm_source.relative_to(w)),'scm_source_sha256':h(scm_source),
        'scm_body_unchanged':True,'security_mode':4,'gpu_init_request':9,'scm_waitq_policy':'polled, one isolated GPU client; unresolved request retains clocks',
        'gpu_smmu_survey_read_only':True,'gpu_smmu_write_callback':False,'scm_gate_in_both_return_guards':True,
        'gpu_core_mmio_mapped':False,'gmu_execution_window_mapped':True,
        'gmu_staging_mode':7,'gmu_tcm_physical':0x3d6d000,'gmu_tcm_bytes':0x8000,
        'gmu_reset_writes':False,'gmu_firmware_executed':False,'gmu_staging_guard_in_both_returns':True,
        'smmu_context_mode':5,'smmu_context_banks':[0,2],'smmu_stream_writes':True,
        'smmu_stream_mode':6,'smmu_stream_sids':[0,1,5],'smmu_stream_banks':[0,0,2],
        'smmu_stream_reserved_slot':2,'smmu_stream_guard_in_both_returns':True,
        'smmu_stream_detach_restores_invalid_smr':True,'smmu_stream_retains_fault_until_reset':True,
        'smmu_master_control_reads':[0x3d7e000,0x3d68024],'smmu_master_control_writes':False,
        'smmu_fault_clears':False,'smmu_context_guard_in_both_returns':True,
        'smmu_walk_coherency_qualified':False,'smmu_walk_cache':'outer-NC, PoC-cleaned',
        'smmu_table_sources':{str(q.relative_to(w)):h(q) for q in table_sources+[kit/'ArmSmmu4K.h',kit/'ArmSmmu4KContext.h']}}
report.update(cp_memwrite_mode=23,cp_memwrite_dwords=23,cp_memwrite_polled=True,cp_memwrite_no_irq_attach=True,cp_memwrite_mutable_bytes=16,cp_memwrite_return_guard=True,cp_post_mode=22,cp_post_ops=228,cp_post_samples=186,cp_post_image_bytes=1744,cp_post_page_bytes=4096,cp_post_immutable_bytes=229368,cp_post_mutable_bytes=8,cp_post_no_hwcg=True,cp_secure_mode=21,cp_secure_total_dwords=12,cp_secure_only_set_secure_mode=True,cp_secure_zap_retained_until_halt=True,cp_secure_no_gmem_patch=True,cp_meinit_mode=20,cp_meinit_fixed_dwords=10,cp_meinit_max_wptr_writes=200,cp_meinit_no_secure_exit=True,cp_meinit_stop_before_detach=True,cp_meinit_mutable_bytes=4104,cp_setup_only_mode=19,cp_setup_ordered_writes=11,cp_setup_no_sqe_start=True,cp_setup_no_wptr=True,cp_setup_guard_in_both_returns=True,cp_hwinit_only_mode=18,cp_hwinit_exact_ordered_writes=193,cp_hwinit_holds_oob=True,cp_hwinit_no_sqe_start=True,cp_hwinit_guard_in_both_returns=True,cp_cold_backing_mode=17,cp_mmio_writes=False,cp_sqe_started=False,cp_ranges=6,cp_data_bytes=0x38000,cp_guard_in_both_returns=True,zap_auth_exact_mode=16,zap_auth_region_uses_exact_window=True,zap_auth_unmap_before_shutdown=True,zap_exact_translation_only_mode=15,zap_exact_physical_page=0x9b09a000,zap_exact_guard_pages=3,zap_translation_only_mode=14,zap_translation_probe_ram_access=False,zap_translation_probe_pas=False,zap_auth_mode=13,zap_pas_id=13,zap_reserved_phys=0x9b09a000,zap_load_bytes=4096,zap_metadata_native_bytes=16384,zap_shutdown_before_gx_off=True,zap_guard_in_both_returns=True,gx_oob_mode=12,gx_gdscr_logical_bytes=8,gx_shared_votes_retained_until_reset=True,gx_lease_guard_in_both_returns=True,hfi_initial_vote_mode=11,hfi_initial_vote_from_board_table=True,hfi_initial_vote_expected_acks=6,hfi_initial_vote_oob_requests=False,rscc_cycle_mode=10,rscc_cycle_final_state="asleep",rscc_busy_zero_gate="wake only in mode10",rscc_sleep_done_required=True,rscc_sequencer_writes=False,gmu_hfi_protocol_mode=9,gmu_hfi_pinned_transport=True,gmu_hfi_five_acks=True,gmu_hfi_write_combined=True,gmu_hfi_guard_in_both_returns=True,gmu_hfi_owner_thread_only=True,gmu_boot_mode=8,gmu_boot_reset_writes=True,gmu_boot_interrupts_masked=True,
 gmu_boot_oob_requests=False,gmu_boot_hfi_messages=True,gmu_boot_gx_votes=False,
 gmu_boot_guard_in_both_returns=True,gmu_boot_requires_reset_halt_tcs_sleep_before_release=True,
 gmu_boot_firmware_execution_permitted=True,gmu_boot_register_source=str(regs.relative_to(w)),
 gmu_boot_register_sha256=h(regs))
(out/'gcc-clock-source-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
print('Generated owned GCC vote service and CX request-cycle mode; no reset/PLL/RCG/branch writer in the CX profile')
