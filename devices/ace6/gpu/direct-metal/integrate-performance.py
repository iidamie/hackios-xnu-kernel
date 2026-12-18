"""Apply the K90 memory, idle and APFS changes to the Ace 6 common build."""
import subprocess
from sources import kernel_source


def section(source, start, end):
    start = source.index(start)
    return source[start:source.index(end, start)]


def unit_patch(path, patch):
    subprocess.run(['patch', '--batch', '--fuzz=0', path], input=patch, text=True, check=True)


def patch_from_k90(name):
    return kernel_source('xnu26/patches/' + name)


def port_memory(common_unit, edit):
    bsd = common_unit('bsd/kern/bsd_init.c', 'bsd_init.o')
    vnode_patch = patch_from_k90('08-bsd%kern%bsd_init.c.patch')
    sizing = ''.join(line[1:] + '\n' for line in
                     section(vnode_patch, '+\textern int desiredvnodes;', '\n \tbsd_init_kprintf("calling vfsinit').splitlines()
                     if line.startswith('+'))
    sizing = sizing.replace('Capacity tier upgrade for Annibale (SM8750 / 16 GiB RAM).',
                            'Use the SM8750 filesystem sizing rule for Ace 6.')
    edit(bsd, [('\tvfsinit();', sizing + '\tprintf("ace6-perf: early vnode target=%d\\n", desiredvnodes);\n\tvfsinit();')])
    for file, component, patch_name in (
        ('zalloc.c', 'kern', '60-osfmk%kern%zalloc.c.patch'),
        ('vm_compressor.c', 'vm', '62-osfmk%vm%vm_compressor.c.patch'),
    ):
        target = common_unit(f'osfmk/{component}/{file}', file.removesuffix('.c') + '.o')
        unit_patch(target, patch_from_k90(patch_name))
        if file == 'zalloc.c':
            edit(target, [('zone_set_map_sizes(void)\n{', 'zone_set_map_sizes(void)\n{\n'
                           '\tprintf("ace6-perf: zone_va=%llu phys_cap=%llu sane_size=%llu\\n",\n'
                           '\t    ZONE_MAP_VA_SIZE, ZONE_MAP_MAX, (unsigned long long)sane_size);')])


def port_idle(common_unit, edit, k90):
    # Preserve common's loader trampoline, CPU hotplug, IRQ and return handling.
    source = (k90 / 'osfmk/arm64/psci_smp.c').read_text()
    psci = common_unit('osfmk/arm64/psci_smp.c', 'psci_smp.o')
    features = section(source, '#define PSCI_FEATURES', '#define PSCI_AFFINITY_OFF')
    state = section(source, 'static bool     psci_idle_enabled', 'static int64_t\npsci_call')
    state = '\n'.join(line.split('/*')[0].rstrip() for line in state.splitlines()) + '\n\n'
    state = (state.replace('psci_cl5_disabled;', 'psci_cl5_disabled[2];')
             .replace('psci_c1_lock;', 'psci_c1_lock[2];')
             .replace('psci_c1_idle_mask;', 'psci_c1_idle_mask[2];')
             .replace('psci_c1_pop[2];', 'psci_c1_pop[2][6];'))
    state += 'static uint32_t psci_cl5_medium;\n\n'
    init = section(source, '\twant_idle = PE_parse_boot_argn', '\n}\n\nstatic inline void')
    init = ('\tuint32_t combined = 0;\n'
            '\tPE_parse_boot_argn("ace6_full", &combined, sizeof(combined));\n'
            '\tPE_parse_boot_argn("ace6_cl5_medium", &psci_cl5_medium, sizeof(psci_cl5_medium));\n'
            '\tidle_arg = cl5_arg = combined != 0;\n'
            '\tPE_parse_boot_argn("psci_idle", &idle_arg, sizeof(idle_arg));\n'
            '\tPE_parse_boot_argn("psci_cl5", &cl5_arg, sizeof(cl5_arg));\n'
            '\twant_idle = idle_arg != 0;\n'
            '\twant_cl5 = want_idle && cl5_arg != 0;\n' + init[init.index('\n\tver ='):])
    idle = section(source, 'static inline void\npsci_c1_lock_acquire', '/* A processor other than the boot processor')
    idle = idle.replace('if (!os_atomic_load(&psci_idle_enabled, acquire) ||',
                        'if (os_atomic_load(&psci_smp_stopping, acquire) ||\n'
                        '\t    !os_atomic_load(&psci_idle_enabled, acquire) ||')
    # Both PLQ110 clusters list CL5 state 0x01000054 and 9144 us.
    # Default to K90's large-cluster path. Medium remains a separate opt-in.
    idle = (idle.replace('acquire(void)', 'acquire(unsigned cluster)')
            .replace('release(void)', 'release(unsigned cluster)')
            .replace('expected_mask(void)', 'expected_mask(unsigned cluster)')
            .replace('(c->cpu_phys_id & 0x10000u) != 0u', '((c->cpu_phys_id >> 16) & 1u) == cluster')
            .replace('& 1u);', '& 0xffu);', 1)
            .replace('unsigned sub = (cdp->cpu_phys_id >> 8) & 1u;', 'unsigned sub = (cdp->cpu_phys_id >> 8) & 0xffu;')
            .replace('if (cluster == 1u &&', 'if ((cluster == 1u || psci_cl5_medium) && sub < (cluster ? 2u : 6u) &&')
            .replace('b < 2u', 'b < (cluster ? 2u : 6u)')
            .replace('psci_c1_pop[', 'psci_c1_pop[cluster][')
            .replace('&psci_c1_lock,', '&psci_c1_lock[cluster],')
            .replace('&psci_cl5_disabled,', '&psci_cl5_disabled[cluster],')
            .replace('psci_c1_idle_mask ', 'psci_c1_idle_mask[cluster] ')
            .replace('psci_c1_lock_acquire();', 'psci_c1_lock_acquire(cluster);')
            .replace('psci_c1_lock_release();', 'psci_c1_lock_release(cluster);')
            .replace('psci_c1_expected_mask();', 'psci_c1_expected_mask(cluster);')
            .replace('cluster1 CL5', 'cluster CL5'))
    idle = idle.replace('mask |= 1u << ((c->cpu_phys_id >> 8) & 0xffu);',
                        'unsigned core = (c->cpu_phys_id >> 8) & 0xffu;\n'
                        '\t\t\tif (core < (cluster ? 2u : 6u)) mask |= 1u << core;')
    for counter in ('c4_count', 'c4_err_count', 'cl5_count', 'cl5_denied_count', 'cl5_err_count'):
        idle = idle.replace(f'psci_{counter}[cpu]++;', f'os_atomic_inc(&psci_{counter}[cpu], relaxed);')
    after_stop = '''
static void
ace6_psci_idle_report(bool final, int status)
{
    uint64_t c4 = 0, cl5 = 0, denied = 0, errors = 0, elapsed_ns;
    for (int cpu = 0; cpu < MAX_CPUS; ++cpu) {
        c4 += os_atomic_load(&psci_c4_count[cpu], relaxed);
        cl5 += os_atomic_load(&psci_cl5_count[cpu], relaxed);
        denied += os_atomic_load(&psci_cl5_denied_count[cpu], relaxed);
        errors += os_atomic_load(&psci_c4_err_count[cpu], relaxed) + os_atomic_load(&psci_cl5_err_count[cpu], relaxed);
    }
    uint64_t c4_ticks = 0;
    for (int cpu = 0; cpu < MAX_CPUS; ++cpu) c4_ticks += os_atomic_load(&psci_c4_ticks[cpu], relaxed);
    absolutetime_to_nanoseconds(c4_ticks, &elapsed_ns);
    extern void hakios_tl(const char *, ...);
    hakios_tl("ace6-psci: C4=%llu elapsed_ms=%llu CL5=%llu denied=%llu errors=%llu final=%u restore=%d\\n",
        c4, elapsed_ns / NSEC_PER_MSEC, cl5, denied, errors, (unsigned)final, status);
}

void
ace6_psci_idle_sample(void)
{
    if (os_atomic_load(&psci_idle_enabled, acquire)) ace6_psci_idle_report(false, 0);
}

bool
ace6_psci_idle_finish(void)
{
    int status = os_atomic_load(&psci_cl5_enabled, relaxed) ?
        (int32_t)psci_call(PSCI_SET_SUSPEND_MODE, 0, 0, 0) : 0;
    ace6_psci_idle_report(true, status);
    return status == 0;
}

'''
    # Common derives the conduit in psci_smp_init() once before starting APs.
    edit(psci, [('#define PSCI_CPU_OFF', '#define PSCI_VERSION 0x84000000u\n' + features + '#define PSCI_CPU_OFF'),
                ('static int64_t\npsci_call', state + 'static int64_t\npsci_call'),
                ('\n}\n\n/* A processor other than the boot processor',
                 '\n\tuint32_t idle_arg = 0, cl5_arg = 0;\n\tbool want_idle, want_cl5;\n\tint64_t ver, feat;\n' +
                 init + '\n}\n\n' + idle + after_stop + '/* A processor other than the boot processor')])
    cpu = common_unit('osfmk/arm64/cpu.c', 'cpu.o')
    edit(cpu, [('#include <arm64/proc_reg.h>', '#include <arm64/proc_reg.h>\n'
                '#if defined(GENERIC_PSCI_SMP)\nextern void psci_smp_cpu_idle(void);\n#endif'),
               ('\t\tarm64_retention_wfi();\n#else', '\t\tarm64_retention_wfi();\n'
                '#elif defined(GENERIC_PSCI_SMP)\n\t\tpsci_smp_cpu_idle();\n#else')])


def port_apfs(edit, rw, mount):
    # K90 840f063. Common has separate writable and read-only implementations.
    edit(mount, [
        ('\twhile (len > 0) {\n\t\tbuf_t bp', '\tint error = vnode_get(dc->dc_devvp);\n'
         '\tif (error != 0) return error;\n\twhile (len > 0) {\n\t\tbuf_t bp'),
        ('\t\tint error = (int)buf_meta_bread', '\t\terror = (int)buf_meta_bread'),
        ('\t\t\treturn error;\n\t\t}\n\t\tmemcpy(out', '\t\t\tbreak;\n\t\t}\n\t\tmemcpy(out'),
        ('\treturn 0;\n}\n\n/*\n * A file\'s contents', '\tvnode_put(dc->dc_devvp);\n\treturn error;\n}\n\n/*\n * A file\'s contents'),
        ('\twhile (len > 0) {\n\t\tsize_t n = len < APFS_DATA_MAX', '\tint error = vnode_get(dc->dc_devvp);\n'
         '\tif (error != 0) return error;\n\twhile (len > 0) {\n\t\tsize_t n = len < APFS_DATA_MAX'),
        ('\t\tint error;\n\n\t\tif (bp == NULL) {\n\t\t\treturn ENOMEM;', '\n\t\tif (bp == NULL) {\n\t\t\terror = ENOMEM;\n\t\t\tbreak;'),
        ('\t\tbuf_free(bp);\n\t\tif (error) {\n\t\t\treturn error;\n\t\t}\n\t\tout += n;\n\t\toff += n;\n\t\tlen -= n;\n\t}\n\treturn 0;',
         '\t\tbuf_free(bp);\n\t\tif (error) break;\n\t\tout += n;\n\t\toff += n;\n\t\tlen -= n;\n\t}\n'
         '\tvnode_put(dc->dc_devvp);\n\treturn error;'),
        ('the device\'s iocount goes with it', 'the writable mount consumes the lookup reference'),
        ('\tif (error == 0) {\n\t\tbool shared = false;', '\tif (error == 0) error = vnode_ref(vp);\n'
         '\tif (error == 0) {\n\t\tbool shared = false;'),
        ('The iocount from the lookup is kept for as long as the volume is\n\t\t\t * mounted; apfs_unmount() closes and drops it.',
         'The mount keeps a usecount. Drop the lookup iocount after setup.'),
        ('\t\t\t} else if (!shared) {\n\t\t\t\t(void)VNOP_CLOSE(vp, FREAD, ctx);\n\t\t\t}\n\t\t}\n'
         '\t\tif (error != 0) {\n\t\t\tvnode_put(vp);\n\t\t}',
         '\t\t\t} else {\n\t\t\t\tvnode_rele(vp);\n\t\t\t\tif (!shared) (void)VNOP_CLOSE(vp, FREAD, ctx);\n\t\t\t}\n'
         '\t\t} else {\n\t\t\tvnode_rele(vp);\n\t\t}\n\t\tvnode_put(vp);'),
        ('\tif (am->am_owns_devvp && am->am_devvp != NULLVP) {',
         '\tif (am->am_owns_devvp && am->am_devvp != NULLVP) {\n\t\tvnode_getalways(am->am_devvp);\n\t\tvnode_rele(am->am_devvp);'),
    ])
    edit(rw, [
        ('\twhile (len > 0) {\n\t\tsize_t n = len < APFS_RW_IO_MAX', '\tint error = vnode_get(rm->rm_devvp);\n'
         '\tif (error != 0) return error;\n\twhile (len > 0) {\n\t\tsize_t n = len < APFS_RW_IO_MAX'),
        ('\t\tint error;\n\n\t\tif (bp == NULL) {\n\t\t\treturn ENOMEM;', '\n\t\tif (bp == NULL) {\n\t\t\terror = ENOMEM;\n\t\t\tbreak;'),
        ('\t\t\treturn error;\n\t\t}\n\t\tp += n;\n\t\toff += n;\n\t\tlen -= n;\n\t}\n\treturn 0;',
         '\t\t\tbreak;\n\t\t}\n\t\tp += n;\n\t\toff += n;\n\t\tlen -= n;\n\t}\n\tvnode_put(rm->rm_devvp);\n\treturn error;'),
        ('\tint error = VNOP_IOCTL(rm->rm_devvp, DKIOCSYNCHRONIZE, NULL, FWRITE, vfs_context_kernel());',
         '\tint error = vnode_get(rm->rm_devvp);\n\tif (error != 0) return error;\n'
         '\terror = VNOP_IOCTL(rm->rm_devvp, DKIOCSYNCHRONIZE, NULL, FWRITE, vfs_context_kernel());\n\tvnode_put(rm->rm_devvp);'),
        ('\tint error = buf_strategy(node->n_mount->rm_devvp, ap);', '\tvnode_t devvp = node->n_mount->rm_devvp;\n'
         '\tint error = vnode_get(devvp);\n\tif (error != 0) {\n\t\tbuf_seterror(ap->a_bp, error);\n'
         '\t\tbuf_biodone(ap->a_bp);\n\t\treturn error;\n\t}\n'
         '\terror = buf_strategy(devvp, ap);\n\tvnode_put(devvp);'),
        ("DEVVP (opened here, its iocount ours from now on: dropped at unmount, or on a failure)",
         'DEVVP (opened here, with a usecount kept until unmount)'),
        ('\tif ((error = VNOP_OPEN(devvp, FREAD | FWRITE, ctx)) != 0) {', '\terror = vnode_ref(devvp);\n'
         '\tif (error != 0) {\n\t\tvnode_put(devvp);\n\t\treturn error;\n\t}\n'
         '\tif ((error = VNOP_OPEN(devvp, FREAD | FWRITE, ctx)) != 0) {\n\t\tvnode_rele(devvp);'),
        ('\t    4096 % devblock != 0) {\n\t\t(void)VNOP_CLOSE', '\t    4096 % devblock != 0) {\n\t\tvnode_rele(devvp);\n\t\t(void)VNOP_CLOSE'),
        ('\t\trw_free(rm);\n\t\t(void)VNOP_CLOSE', '\t\trw_free(rm);\n\t\tvnode_rele(devvp);\n\t\t(void)VNOP_CLOSE'),
        ('\tvfs_setfsprivate(mp, rm);', '\tvnode_put(devvp);\n\tvfs_setfsprivate(mp, rm);'),
        ('\t(void)VNOP_CLOSE(rm->rm_devvp, FREAD | FWRITE, ctx);', '\tvnode_getalways(rm->rm_devvp);\n'
         '\tvnode_rele(rm->rm_devvp);\n\t(void)VNOP_CLOSE(rm->rm_devvp, FREAD | FWRITE, ctx);'),
    ])


def stage(common_unit, edit, apfs_rw, apfs_mount, k90):
    port_memory(common_unit, edit)
    port_idle(common_unit, edit, k90)
    port_apfs(edit, apfs_rw, apfs_mount)
