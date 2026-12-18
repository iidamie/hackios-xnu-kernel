/* SPDX-License-Identifier: MIT */
/* One synchronous, default-off probe. Both mappings are page-aligned and
 * released before returning. No worker or GPU-owned state survives it. */
static Sm8750CmdDb ace6_gpu_cmd_snapshot;
extern void loader_return(void);
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern int hakios_ace6_gpu_client_prepare_return(void);
extern int hakios_ace6_gpu_client_timed_return_ready(void);
#endif
#ifdef HAKIOS_ACE6_GPU_CLOCK
extern int hakios_ace6_gpu_clock_prepare_return(void);
#endif
#ifdef HAKIOS_ACE6_GPU_RPMH
extern int hakios_ace6_gpu_rpmh_prepare_return(void);
#endif
#ifdef HAKIOS_ACE6_GPU_IRQ
extern int hakios_ace6_gpu_irq_can_return(void);
#endif
static void ace6_gpu_input_return(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
    if (!hakios_ace6_gpu_client_prepare_return()) {
        hakios_tl("ACE6 GPU INPUT RETURN BLOCKED; native client worker retained.\n");
        return;
    }
#endif
#ifdef HAKIOS_ACE6_GPU_CLOCK
    if (!hakios_ace6_gpu_clock_prepare_return()) {
        hakios_tl("ACE6 GPU INPUT RETURN BLOCKED; GCC vote lease or quarantine retained.\n");
        return;
    }
#endif
#ifdef HAKIOS_ACE6_GPU_RPMH
    if (!hakios_ace6_gpu_rpmh_prepare_return()) {
        hakios_tl("ACE6 GPU INPUT RETURN BLOCKED; RPMh transaction or quarantine retained.\n");
        return;
    }
#endif
#ifdef HAKIOS_ACE6_GPU_IRQ
    if (!hakios_ace6_gpu_irq_can_return()) {
        hakios_tl("ACE6 GPU INPUT RETURN BLOCKED; SPI callback or state ownership retained.\n");
        return;
    }
#endif
    const Ace6GpuInputReturnOps ops = {hakios_ace6_adsp_can_return, hakios_ace6_usb_stop,
                                      hakios_ace6_buttons_stop, hakios_ace6_s3910_stop};
    hakios_tl("ace6-gpu-input: preparing thread-context peripheral cleanup before return.\n");
    int blocked = Ace6GpuInputPrepareReturn(&ops);
    if (blocked) {
        hakios_tl("ACE6 GPU INPUT RETURN BLOCKED phase=%d; system retained.\n", blocked);
        return;
    }
    loader_return();
}
static uintptr_t ace6_gpu_map(void *cookie, uint64_t pa, uint64_t bytes)
{
    (void)cookie;
    return ml_io_map_unmappable((vm_offset_t)pa, (vm_size_t)bytes, VM_WIMG_IO);
}
static void ace6_gpu_unmap(void *cookie, uintptr_t va, uint64_t bytes)
{
    (void)cookie;
    ml_io_unmap((vm_offset_t)va, (vm_size_t)bytes);
}
static int ace6_gpu_read(void *cookie, uintptr_t va, uint32_t *value)
{
    (void)cookie;
    __asm__ volatile("dsb sy" ::: "memory");
    *value = *(volatile const uint32_t *)va;
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}
static void ace6_gpu_phase(void *cookie, unsigned phase)
{
    (void)cookie;
    hakios_tl("ace6-gpu-input: phase=%u (1=cmd-db, 2=guarded-smem, 3=released)\n", phase);
}
void hakios_ace6_gpu_inputs_init(void);
void hakios_ace6_gpu_inputs_schedule_return(void);
int hakios_ace6_gpu_inputs_copy(void *,size_t,void *,size_t);
int hakios_ace6_gpu_inputs_copy(void *db,size_t db_bytes,void *report,size_t report_bytes)
{
    uint32_t adsp_observe=0;
    PE_parse_boot_argn("ace6_adsp_observe",&adsp_observe,sizeof(adsp_observe));
    if(!db || !report || db_bytes!=sizeof(Sm8750CmdDb) || report_bytes!=sizeof(Ace6GpuInputReport) || adsp_observe)return -1;
    const Ace6GpuInputOps ops={NULL,ace6_gpu_map,ace6_gpu_unmap,ace6_gpu_read,ace6_gpu_phase};
    Ace6GpuInputRun(&ops,(Sm8750CmdDb *)db,(Ace6GpuInputReport *)report);
    return ((Ace6GpuInputReport *)report)->passed?0:-2;
}
void hakios_ace6_gpu_inputs_init(void)
{
    uint32_t enabled = 0, adsp_observe = 0;
    PE_parse_boot_argn("ace6_gpu_inputs", &enabled, sizeof(enabled));
    if (enabled != 1) return;
    PE_parse_boot_argn("ace6_adsp_observe", &adsp_observe, sizeof(adsp_observe));
    /* V55's observer retains a write-combined SMEM alias. Do not mix that
     * attribute with this Device mapping. Consolidation is a later step. */
    if (adsp_observe) {
        hakios_tl("ACE6 GPU INPUT READ BLOCKED; SMEM alias policy requires ace6_adsp_observe=0.\n");
        return;
    }
    Ace6GpuInputReport r;
    const Ace6GpuInputOps ops = {NULL, ace6_gpu_map, ace6_gpu_unmap, ace6_gpu_read, ace6_gpu_phase};
    uint64_t start = mach_absolute_time(), elapsed = 0;
    Ace6GpuInputRun(&ops, &ace6_gpu_cmd_snapshot, &r);
    absolutetime_to_nanoseconds(mach_absolute_time() - start, &elapsed);
    hakios_tl("ace6-gpu-input: cmd-copy=%d resources=%d failed=%u ver=%u\n",
              r.copy_status, r.resources_status, r.resources.failed, r.resources.version);
    hakios_tl("ace6-gpu-input: arc gfx=%x/%u mx=%x/%u cx=%x/%u gmxc=%x/%u gbx=%x/%u\n",
              r.resources.gfx.addr, r.resources.gfx.count, r.resources.mx.addr, r.resources.mx.count,
              r.resources.cx.addr, r.resources.cx.count, r.resources.gmxc.addr, r.resources.gmxc.count,
              r.resources.gbx.addr, r.resources.gbx.count);
    hakios_tl("ace6-gpu-input: bcm sh0=%x mc0=%x acv=%x cn0=%x\n",
              r.resources.sh0.addr, r.resources.mc0.addr, r.resources.acv.addr, r.resources.cn0.addr);
    hakios_tl("ace6-gpu-input: soc-status=%u id=%u fmt=%x rev=%x code=%x feature=%x pcode=%x\n",
              (unsigned)r.soc_status, r.soc.id, r.soc.fmt, r.soc.revision, r.soc.soc_code,
              r.soc.feature_code, r.soc.pcode);
    hakios_tl("ace6-gpu-input: part=%x/%x item=%x/%x cacheline=%x soc-reads=%u last=%x\n",
              r.soc.partition_offset, r.soc.partition_bytes, r.soc.item_offset, r.soc.item_bytes,
              r.soc.cacheline, r.soc.reads, r.soc.last_offset);
    hakios_tl("ace6-gpu-input: maps=%u unmaps=%u reads=%u refused=%u io-failed=%u elapsed-us=%llu\n",
              r.maps, r.unmaps, r.reads, r.refused, r.io_failed, (unsigned long long)(elapsed / 1000));
    hakios_tl("ACE6 GPU INPUT READ %s; no GPU MMIO, writes, firmware or DMA.\n", r.passed ? "PASS" : "BLOCKED");
    bzero(&ace6_gpu_cmd_snapshot, sizeof(ace6_gpu_cmd_snapshot));
    hakios_ace6_gpu_inputs_schedule_return();
}
void hakios_ace6_gpu_inputs_schedule_return(void)
{
    static unsigned scheduled;
    if (__atomic_load_n(&scheduled, __ATOMIC_ACQUIRE)) return;
    uint32_t seconds = 0;
    PE_parse_boot_argn("ace6_gpu_return_after", &seconds, sizeof(seconds));
    if (seconds > 0 && seconds <= 300) {
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
        uint32_t client = 0;
        PE_parse_boot_argn("ace6_gpu_client", &client, sizeof(client));
        if (client && !hakios_ace6_gpu_client_timed_return_ready()) return;
#endif
        unsigned idle = 0;
        if (!__atomic_compare_exchange_n(&scheduled, &idle, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
        thread_call_t call = thread_call_allocate(ace6_gpu_input_return, NULL);
        if (!call) {
            __atomic_store_n(&scheduled, 0, __ATOMIC_RELEASE);
            hakios_tl("ACE6 GPU INPUT RETURN BLOCKED; timer allocation failed.\n");
            return;
        }
        uint64_t deadline;
        clock_interval_to_deadline(seconds, NSEC_PER_SEC, &deadline);
        thread_call_enter_delayed(call, deadline);
        hakios_tl("ace6-gpu-input: clean return scheduled seconds=%u.\n", seconds);
    }
}
