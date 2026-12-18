#!/usr/bin/env python3
"""Cross-compile K90 Adreno8, AnnibaleGPU and display against the Ace 6 common kernel."""
from pathlib import Path
import argparse, os, runpy, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from sources import kernel_source

HERE=Path(__file__).resolve().parent
REF=HERE.parents[4]/'references'
K90=REF/'k90-kernel/xnu/files'
B=runpy.run_path(str(HERE.parent/'build-native-client-ios26.py'))
arg=argparse.ArgumentParser(description=__doc__)
arg.add_argument('out',type=Path)
xnu_source = Path(os.environ.get('XNU_SRC', '/root/hakios26-ace6-xnu'))
host_tools = Path(os.environ.get('XNUDEPS', '/root/hakios26-xnudeps')) / 'host/bin'
arg.add_argument('--obj', type=Path, default=xnu_source / 'BUILD/obj/DEVELOPMENT_ARM64_BCM2837')
arg.add_argument('--full-performance', action='store_true', help='Build the combined Ace 6 performance candidate')
arg.add_argument('--trace-user-pac', action='store_true', help='Log a bounded number of user PAC exceptions')
arg.add_argument('--trace-malloc', action='store_true', help='Classify 23G90 malloc free-list traps from saved registers')
arg.add_argument('--trace-screenshot-ipc', action='store_true', help='Log 23G90 render server screenshot IPC status')
arg.add_argument('--wifi-source', type=Path, help='Pinned K90 Wi-Fi build prepared by wifi/prepare-k90.py')
args=arg.parse_args(); obj=args.obj.resolve(); out=args.out.resolve();src=out/'src'
out.mkdir(parents=True,exist_ok=True)
db=(obj/'compile_commands.json').read_text().splitlines()
recipes={'.cpp':B['recipe'](db,'/iokit/Kernel/BoardGPU.cpp'), '.c':B['recipe'](db,'/bsd/dev/board/ace6_gpu_inputs.c')}
for glob in ['bsd/dev/adreno8/*','bsd/sys/annibale*.h','bsd/dev/annibale/annibale_gpu_dispatch.c',
             'bsd/dev/annibale/annibale_rpmh.c','bsd/dev/annibale/annibale_image.c','bsd/dev/annibale/annibale_cpufreq.c',
             'iokit/Kernel/AnnibaleGPU*','iokit/Kernel/Mini*']:
    for path in K90.glob(glob):
        if not path.is_file():continue
        dest=src/path.relative_to(K90);dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,dest)
adreno=src/'bsd/dev/adreno8'
abi=HERE.parent/'ExactZapWindow.h'
if abi.read_bytes() != (obj.parents[2]/'osfmk/arm/pmap/ace6_zap_window_abi.h').read_bytes():
    raise ValueError('common ZAP window ABI changed')
shutil.copyfile(abi,adreno/abi.name)
subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',HERE/'ace6-zap.patch'],cwd=adreno,check=True)
units=sorted(adreno.glob('*.c'))
units += [src/'bsd/dev/annibale'/('annibale_'+name+'.c') for name in ('gpu_dispatch','rpmh','image','cpufreq')]
units += [src/'iokit/Kernel'/name for name in ('AnnibaleGPU.cpp','MiniIOSurface.cpp','MiniIOMobileFramebuffer.cpp','MiniM2Scaler.cpp','MiniAppleARMBacklight.cpp')]
board=B['PORT']/'drivers/board'
usb=HERE.parents[1]/'usb'
service = src/'ace6/usb_runtime_generated.inc'
service.parent.mkdir(parents=True, exist_ok=True)
for name in ('UsbIpaProtocol.h', 'UsbIpaMailbox26.inc'):
    shutil.copyfile(HERE.parents[1]/'ipa'/name, service.parent/name)
subprocess.run([sys.executable,usb/'GenerateRuntime26.py',service,'--console-snapshot'],check=True)
loader=src/'loader_return.c'
runtime=src/'ace6_usb.c'
shutil.copyfile(obj.parents[2]/'osfmk/arm64/loader_return.c',loader)
shutil.copyfile(board/'ace6_usb.c',runtime)
subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',usb/'RuntimeReturn26.patch'],cwd=src,check=True)

def edit(path, substitutions):
    data=path.read_text()
    for old,new in substitutions:
        if data.count(old)!=1: raise ValueError(f'{path}: expected exactly one {old}')
        data=data.replace(old,new)
    path.write_text(data)

edit(runtime, [('|| enabled != 1)', '|| (enabled != 1 && enabled != 2))'),
               ('	if (kernel_thread_start(xu_thread, NULL, &thread) == KERN_SUCCESS) {',
                '	os_atomic_store(&ipa_enabled, enabled == 2, release);\n'
                '	if (kernel_thread_start(xu_thread, NULL, &thread) == KERN_SUCCESS) {'),
               ('		Configured = FALSE;', '		ace6_ipa_receive_aborted();\n\t\tConfigured = FALSE;'),
               ('				Reply("FAIL", "receive aborted");',
                '				ace6_ipa_receive_aborted();\n\t\t\t\tReply("FAIL", "receive aborted");'),
               ('				Phase = Command;\n\t\t\t\tBlobValid = FALSE;\n\t\t\t\tReceive();',
                '				ace6_ipa_receive_aborted();\n\t\t\t\tPhase = Command;\n'
                '				BlobValid = FALSE;\n\t\t\t\tReceive();')])

# PLQ110's S3910 uses the same DRV2 TCS IRQ mask. Keep the upstream in-flight
# reservations and serialize each change of the mask with common's other drivers.
edit(src/'bsd/dev/annibale/annibale_rpmh.c',[
    ('static LCK_MTX_DECLARE(annibale_rpmh_lock, &annibale_rpmh_lck_grp);',
     'extern lck_mtx_t hakios_rsc_lock;\n#define annibale_rpmh_lock hakios_rsc_lock')])

# K90 BOs start at 4 GiB, unlike the older PLQ110 IOVA window. Use the
# same 64-bit complement as bo_word() for both ends of the TLBI range.
edit(adreno/'adreno8_smmu.c', [
    ('uint64_t start = va & ~SMMU_GRANULE_MASK;',
     'uint64_t start = va & ~(uint64_t)SMMU_GRANULE_MASK;'),
    ('uint64_t end = (va + size + SMMU_GRANULE - 1) & ~SMMU_GRANULE_MASK;',
     'uint64_t end = (va + size + SMMU_GRANULE - 1) & ~(uint64_t)SMMU_GRANULE_MASK;'),
])

# Diagnostic only. Pause between groups, never within a register protocol.
edit(src/'bsd/dev/adreno8/adreno8.c',[
    ('adreno8_step = number;', '''adreno8_step = number;
        uint32_t trace = 0;
        if (PE_parse_boot_argn("ace6_gpu_trace", &trace, sizeof(trace)) && trace &&
            (number == 1 || number == 7 || number == 11 || number == 14 || number >= 17)) {
            printf("direct: entering Adreno8 stage %u\\n", number);
            adreno8_sleep_ms(number >= 17 ? 550 : 450);
        }''')])
# The first USB trace ended between steps 17 and 23. Preserve the ordering and
# failure checks of K90 CP init. Sample only after a complete synchronous operation.
edit(src/'bsd/dev/adreno8/adreno8_gpu.c', [
    ('if (!gpu_oob_get() || !gpu_register_config() ||', '''uint32_t trace_cp = 0;
    PE_parse_boot_argn("ace6_gpu_trace", &trace_cp, sizeof(trace_cp));
    if (!gpu_oob_get()) return false;
    if (trace_cp && adreno8_step == 17) {
        printf("direct: CP OOB complete\\n");
        adreno8_sleep_ms(550);
    }
    if (!gpu_register_config() ||'''),
    ('/* Separate delayed failure after setup from failure after publishing RAW. */', '''if (trace_cp && adreno8_step == 17) {
        printf("direct: CP register configuration and microcode base readback complete\\n");
        adreno8_sleep_ms(550);
    }
    /* Separate delayed failure after setup from failure after publishing RAW. */''')])
edit(loader,[('extern void hakios_adreno_quiesce(void);','extern bool direct_gpu_quiesce(void);'),
             ('extern void hakios_display_quiesce(void);','extern bool MiniIOMobileFramebufferQuiesce(void);'),
             ('hakios_display_quiesce();','if (!MiniIOMobileFramebufferQuiesce()) loader_reset_unquiesced();'),
             ('hakios_adreno_quiesce();','bool gpu_safe = direct_gpu_quiesce();'),
             ('hakios_thermal_quiesce();','if (!gpu_safe) loader_reset_unquiesced();\n\thakios_thermal_quiesce();'),
             ('if (quiescing) {\n\t\tloader_jump(0, 0);','if (quiescing) {\n\t\tloader_reset_unquiesced();'),
             ('extern void hakios_adreno_stop(void);','extern void direct_gpu_stop(void);'),
             ('hakios_adreno_stop();','direct_gpu_stop();'),
             ('hakios_adreno_minute();',''),
             ('if (hakios_ace6_gpu_probe_prepare_return()) {','{'),
             ('if (!hakios_ace6_gpu_probe_prepare_return()) {\n\t\t\tloader_reset_unquiesced();',
              'if (!hakios_ace6_gpu_probe_prepare_return() || !direct_gpu_quiesce()) {\n\t\t\tloader_reset_unquiesced();')])
# K90 surfaces support usage accounting but have no volatile-surface counters.
data=loader.read_text()
start=data.index('static void\nmemory_volatile_surfaces(')
end=data.index('static void\nmemory_report(',start)
loader.write_text(data[:start]+data[end:].replace('memory_volatile_surfaces("");','')
                  .replace('memory_volatile_surfaces(" (memory short)");',''))
with loader.open('ab') as f: f.write(b'\n'+(usb/'RuntimeLog26.inc').read_bytes())
shutil.copyfile(HERE/'DirectRamLog.inc', src/'DirectRamLog.inc')
edit(loader, [
    ('static void\nloader_reset_unquiesced(void)',
     '#include "DirectRamLog.inc"\n\nstatic void\nloader_reset_unquiesced(void)'),
    ('static bool quiescing;', 'static bool quiescing;\n\tdirect_ramlog_capture();'),
    ('if (!hakios_ace6_usb_quiesce()) {',
     'direct_usb_exit(direct_packet.text, os_atomic_load(&direct_exit_bytes, acquire));\n'
     '\tif (!hakios_ace6_usb_quiesce()) {'),
])
# The exit reader uses only existing transfer buffers. Never touch a frame
# lock or schedule a stop request with the other processors offline.
shutil.copyfile(HERE/'DirectUsbExit.inc', src/'DirectUsbExit.inc')
edit(service, [
    ('STATIC BOOLEAN RuntimeStopReplyPending;', '''STATIC BOOLEAN RuntimeStopReplyPending;
static const char *DirectExitText;
static uint32_t DirectExitLength;
extern bool ace6_ufs_log_received(void);'''),
    ('Cmd[Bytes]=0;UINT64 Requested;', '''Cmd[Bytes]=0;UINT64 Requested;
  if (DirectExitText && AsciiStrCmp(Cmd, "oem log-tail") && AsciiStrCmp(Cmd, "upload") &&
      AsciiStrCmp(Cmd, "getvar:ram-crc32") && AsciiStrCmp(Cmd, "getvar:ram-bytes") &&
      AsciiStrCmp(Cmd, "getvar:gpu-batch-stage")) {
      Reply("FAIL", "exit log only");
      return;
  }
  if (AsciiStrCmp(Cmd, "oem ufs-log-received") == 0) {
      Reply(ace6_ufs_log_received() ? "OKAY" : "FAIL", "");
      return;
  }'''),
    ('BlobBytes = frames ?', '''if (DirectExitText) {
            BlobBytes = DirectExitLength;
            CopyMem(RuntimeLog, DirectExitText, BlobBytes);
        } else BlobBytes = frames ?'''),
])
edit(runtime, [
    ('void\nhakios_ace6_usb_stop(void)\n{\n\tlck_mtx_lock(&xu_lock);', '''static bool xu_poll(void);
#include "DirectUsbExit.inc"

void
hakios_ace6_usb_stop(void)
{
    lck_mtx_lock(&xu_lock);
    if (xu_started && !xu_cleaned && !direct_usb_resume()) {
        lck_mtx_unlock(&xu_lock);
        return;
    }'''),
    ('\t\tlck_mtx_unlock(&xu_lock);\n\t\tassert_wait_timeout',
     '\t\t__atomic_store_n(&direct_usb_owner, USB_IDLE, __ATOMIC_RELEASE);\n'
     '\t\tlck_mtx_unlock(&xu_lock);\n\t\tassert_wait_timeout'),
    ('\t\tlck_mtx_lock(&xu_lock);\n\t}\n\txu_cleanup();', '''        lck_mtx_lock(&xu_lock);
        if (!xu_stop_requested && !direct_usb_resume()) {
            lck_mtx_unlock(&xu_lock);
            thread_terminate(current_thread());
            return;
        }
    }
    xu_cleanup();'''),
    ('delay_for_interval((uint32_t)us, NSEC_PER_USEC);', '''if (DirectExitText) {
        uint64_t deadline;
        clock_interval_to_deadline((uint32_t)us, NSEC_PER_USEC, &deadline);
        while (mach_absolute_time() < deadline) __builtin_arm_yield();
    } else {
        delay_for_interval((uint32_t)us, NSEC_PER_USEC);
    }'''),
    ('hakios_say("ace6-usb: %s", text);', 'if (!DirectExitText) hakios_say("ace6-usb: %s", text);'),
])
# K90 provides the governor and battery hysteresis. Use PLQ110's cluster
# ceiling, sustained limits and CPU trips, including when battery data is absent.
plq = REF/'plq110-direct/devices/ace6/xnu26'
cpu = src/'bsd/dev/annibale/annibale_cpufreq.c'
plq_cpu = (plq/'k90-gpu/bsd/dev/annibale/annibale_cpufreq.c').read_text()
def cpu_policy(source):
    names = ('CEILING_MHZ', 'HOT_TENTHS', 'RELEASE_TENTHS', 'CUT_TENTHS')
    lines = [next(line for line in source.splitlines() if line.startswith('#define ' + name + ' '))
             for name in names]
    start = source.index('\n\tceiling = ', source.index('\nperf_describe('))
    return lines + [source[start:source.index('\n\tindexing = ', start)]]

edit(cpu, zip(cpu_policy(cpu.read_text()), cpu_policy(plq_cpu), strict=True))
shutil.copyfile(HERE/'DirectCpu.inc', cpu.parent/'DirectCpu.inc')
subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',HERE/'cpu-governor.patch'],cwd=cpu.parent,check=True)
edit(cpu, [('\tif (!cap || cap > CEILING_MHZ) cap = CEILING_MHZ;', '''\tuint32_t ace6_perf = 0;
\tPE_parse_boot_argn("ace6_perf", &ace6_perf, sizeof(ace6_perf));
\t/* Select firmware-reported levels within the PLQ110 sustained
\t * limit. The Ace 6 temperature limits still apply to every level. */
\tuint32_t max_mhz = ace6_perf == 2 ? 3500 : CEILING_MHZ;
\tif (!cap || cap > max_mhz) cap = max_mhz;''')])
edit(loader, [('extern void direct_gpu_stop(void);',
               'extern void direct_gpu_stop(void);\nextern void direct_cpu_stop(void);'),
              ('hakios_ace6_usb_stop();', 'direct_cpu_stop();\n\t\thakios_ace6_usb_stop();')])
# Keep the reference driver and SB registration messages in the live USB log.
threads=(K90/'bsd/dev/annibale/annibale_threads.c').read_text()
say=threads[threads.index('#define ANNIBALE_SAY_PER_SECOND'):threads.index('extern void halt_all_cpus')]
if 'SYSCTL_PROC(_kern_annibale, OID_AUTO, say,' not in say: raise ValueError('K90 log interface changed')
platform=src/'DirectPlatform.c'
platform.write_text((HERE/'DirectPlatform.c').read_text()+'\n#include <sys/proc.h>\n'+say)
units.extend([platform,loader,runtime])
replaced=(B['REPLACED']-{'drivers.o'}) | {'BoardGPU.cpo','adreno.o'}
overlays={}
def common_unit(relative, name):
    target=src/relative
    target.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(obj.parents[2]/relative,target)
    overlays[target]=relative
    units.append(target)
    replaced.add(name)
    return target

# K90 separates installed apps from system binaries at exec, including on
# boots that reuse the Data volume without staging the installer again.
common_unit('bsd/kern/kern_minimac.c', 'kern_minimac.o')
common_unit('libkern/amfi/miniamfi_entitlements.cpp', 'miniamfi_entitlements.cpo')
subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i',
                HERE.parents[1] / 'ipa/installed-app-policy.patch'], cwd=src, check=True)

# Keep exec's arm64/arm64e ABI selection consistent across faults and EL0 returns.
common_unit('osfmk/arm64/locore.s', 'locore.o')
common_unit('osfmk/vm/vm_shared_region.c', 'vm_shared_region.o')
common_unit('osfmk/vm/vm_dyld_pager.c', 'vm_dyld_pager.o')
subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i',
                HERE.parents[1] / 'ipa/arm64-abi.patch'], cwd=src, check=True)

# PLQ110 osios16: WFE with IRQs masked can strand all SPMI clients.
# Import the three polling routines from the pinned board source verbatim.
buttons = common_unit('bsd/dev/board/ace6_buttons.c', 'ace6_buttons.o')
touch = common_unit('bsd/dev/board/ace6_s3910.c', 'ace6_s3910.o')
shutil.copyfile(HERE.parents[1]/'input/ScreenshotChord.h', buttons.parent/'ScreenshotChord.h')
edit(buttons, [('#include "log.h"', '#include "log.h"\n#include "ScreenshotChord.h"'),
               ('static boolean_t ab_irq_previous;', '''static boolean_t ab_irq_previous;
static struct ace6_screenshot_chord ab_screenshot;
static unsigned ab_held;'''),
               ('void hakios_ace6_buttons_stop(void){', '''static void ab_cancel_keys(void)
{
    ace6_chord_cancel(&ab_screenshot, ab_post);
    ace6_buttons_release(&ab_filter);
    ab_held = 0;
}

void hakios_ace6_buttons_stop(void){'''),
               ('if(valid){ab_fail_run=0;ab_post(down,1);ab_post(up,0);}', '''if (valid) {
       uint64_t ns;
       ab_fail_run = 0;
       ab_held = (ab_held | down) & ~up;
       absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
       if (ace6_chord_update(&ab_screenshot, ab_held, ns / NSEC_PER_MSEC, ab_post)) {
           hakios_touch_post(HAKIOS_BUTTON_DOWN, ACE6_BUTTON_SNAPSHOT, 0, 0);
           hakios_touch_post(HAKIOS_BUTTON_UP, ACE6_BUTTON_SNAPSHOT, 0, 0);
           hakios_say(ab_screenshot.pending & ACE6_KEY_VOLUME_UP ?
               "ace6-buttons: snapshot chord power+volume-up\\n" :
               "ace6-buttons: snapshot chord power+volume-down\\n");
       }
   }''')])
source = buttons.read_text()
release = 'ab_post(ace6_buttons_release(&ab_filter),0);'
if source.count(release) != 2:
    raise ValueError('Ace 6 button shutdown and read-failure paths changed')
buttons.write_text(source.replace(release, 'ab_cancel_keys();'))
def board_function(path, signature):
    data = path.read_text()
    if data.count(signature) != 1:
        raise ValueError(f'{path}: expected one {signature}')
    start = data.index(signature)
    return data[start:data.index('\n}', start) + 2]

for target, signature in ((buttons, 'static int ace6_buttons_read('), (touch, 'static int ace6_touch_spmi(')):
    edit(target, [(board_function(target, signature), board_function(plq/'plq110-input.c', signature))])
edit(touch, [('static void ace6_delay(void *ctx,uint32_t us) {(void)ctx;delay_for_interval(us,NSEC_PER_USEC);}',
              board_function(plq/'plq110-s3910-runtime.inc', 'static void ace6_delay('))])

# Retain common's S3910 transport and shutdown. Use the same-device deadline
# and active/idle tiers around its existing report reader.
s3910 = (plq/'plq110-s3910-runtime.inc').read_text()
poll_policy = s3910[s3910.index('#define ACE6_ACTIVE_POLL_US'):s3910.index('static void ace6_thread(')]
edit(touch, [('static void ace6_thread(', poll_policy + '''static uint64_t
ace6_poll_clock_us(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / NSEC_PER_USEC;
}

static void ace6_thread('''),
    ('''  while(good&&!__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE)) {
    lck_mtx_lock(&ace6_touch_lock);
    if(!__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE))ace6_poll();
    lck_mtx_unlock(&ace6_touch_lock);
    // Sleep rather than busy-wait between looks, leaving the single boot CPU
    // available for launchd/backboardd/software composition.
    assert_wait_timeout((event_t)&ace6_stop_requested,THREAD_UNINT,20,NSEC_PER_MSEC);''',
     '''  uint32_t adaptive = 0;
  PE_parse_boot_argn("ace6_perf", &adaptive, sizeof(adaptive));
  if (adaptive) hakios_say("ace6-touch: adaptive 2/8 ms polling enabled\\n");
  uint64_t last_active = 0, next_deadline = 0;
  bool active = false;
  while (good && !__atomic_load_n(&ace6_stop_requested, __ATOMIC_ACQUIRE)) {
    uint64_t looked = adaptive ? ace6_poll_clock_us() : 0;
    lck_mtx_lock(&ace6_touch_lock);
    unsigned before = ace6_frames;
    if (!__atomic_load_n(&ace6_stop_requested, __ATOMIC_ACQUIRE)) ace6_poll();
    bool event = adaptive && ace6_frames != before;
    bool down = adaptive && ace6_any_down();
    lck_mtx_unlock(&ace6_touch_lock);
    uint32_t delay_us = adaptive ? ace6_poll_next_sleep_us(looked, ace6_poll_clock_us(),
        event, down, &last_active, &next_deadline, &active) : 20000;
    assert_wait_timeout((event_t)&ace6_stop_requested, THREAD_UNINT, delay_us, NSEC_PER_USEC);''')])
if args.full_performance:
    edit(touch, [('static uint64_t\nace6_poll_clock_us', '''static bool ace6_panel_off;
void ace6_s3910_display_power(bool on)
{
    os_atomic_store(&ace6_panel_off, !on, release);
    if (on) thread_wakeup((event_t)&ace6_stop_requested);
}

static uint64_t
ace6_poll_clock_us'''),
        ('    assert_wait_timeout((event_t)&ace6_stop_requested, THREAD_UNINT, delay_us, NSEC_PER_USEC);',
         '''    /* K90 f29b768: slow idle looks with the display off, and wake for power-on.
     * S3910's report transport and active contact timing stay board-specific. */
    bool panel_idle = adaptive && !active && os_atomic_load(&ace6_panel_off, acquire);
    if (panel_idle) delay_us = 30000;
    assert_wait_timeout((event_t)&ace6_stop_requested, THREAD_UNINT, delay_us, NSEC_PER_USEC);
    if (panel_idle && !os_atomic_load(&ace6_panel_off, acquire)) {
        clear_wait(current_thread(), THREAD_AWAKENED);
    }''')])

pe=common_unit('iokit/Kernel/GenericARMPE.cpp','GenericARMPE.cpo')
edit(pe,[('#include "MiniDrivers.h"','#include <MiniDrivers.h>')])
edit(pe,[('MiniIOMobileFramebufferStart(this);', '''extern void MiniM2ScalerStart(IOService *);
    extern void MiniAppleARMBacklightStart(IOService *);
    MiniM2ScalerStart(this);
    MiniIOMobileFramebufferStart(this);
    MiniAppleARMBacklightStart(this);''')])
# PLQ110 launchd_kernel.py stops the text console once the compositor owns the panel.
video=common_unit('osfmk/console/video_console.c','video_console.o')
edit(video,[('struct vc_info vinfo;', 'struct vc_info vinfo;\nextern uint32_t annibale_frames_shown;')])
data=video.read_text()
for fn in ('vc_clear_screen','vc_paint_char','vc_reverse_cursor','vc_scroll_down','vc_scroll_up'):
    start=data.index('\n'+fn+'(')
    guard='if (!vinfo.v_depth) {'
    i=data.index(guard,start,data.index('\n}',start))
    data=data[:i]+'if (!vinfo.v_depth || annibale_frames_shown != 0) {'+data[i+len(guard):]
video.write_text(data)
drivers=common_unit('bsd/dev/board/drivers.c','drivers.o')
ufs_dir = HERE.parents[1]/'ufs'
# Import the board driver's checked SPI lease helpers into the common GIC.
# Common keeps its redistributor, extended SPI and CPU sleep handling.
gic = common_unit('osfmk/arm64/gic_v3_irq.c', 'gic_v3_irq.o')
gic_board = HERE.parents[3]/'xnu/files/osfmk/arm64'
spi_source = (gic_board/'gic_v3_irq.c').read_text()
spi_decls = spi_source[spi_source.index('kern_return_t gic_v3_spi_snapshot('):
                       spi_source.index('kern_return_t gic_v3_spi_diagnostic_pend(')]
spi_start = spi_source.index('static bool\ngic_spi_valid(')
spi_end = spi_source.index('kern_return_t\ngic_v3_spi_diagnostic_pend(', spi_start)
spi_helpers = spi_source[spi_start:spi_end].replace('intid < GIC_INTID_SPURIOUS_MIN',
                                                   'intid < GIC_INTID_SPURIOUS_MIN && intid <= gic_intid_most')
shutil.copyfile(gic_board/'gic_v3_spi_state.h', gic.parent/'gic_v3_spi_state.h')
edit(gic, [
    ('#include <os/atomic_private.h>', '#include <os/atomic_private.h>\n#include "gic_v3_spi_state.h"'),
    ('void gic_v3_irq_cpu_shutdown(void);', spi_decls + 'void gic_v3_irq_cpu_shutdown(void);'),
    ('#define GICD_ICPENDR(n)', '#define GICD_ISPENDR(n)         (0x0200 + 4 * (n))\n#define GICD_ICPENDR(n)'),
    ('#define GICD_ICACTIVER(n)', '#define GICD_ISACTIVER(n)       (0x0300 + 4 * (n))\n#define GICD_ICACTIVER(n)'),
    ('static void\ngic_irq_handler(', spi_helpers + 'static void\ngic_irq_handler('),
])
apfs_rw = common_unit('bsd/miscfs/apfs/apfs_rw.c', 'apfs_rw.o')
subprocess.run(['patch', '--batch', '--fuzz=0', apfs_rw, '-i', ufs_dir/'apfs-return.patch'], check=True)
apfs_mount = common_unit('bsd/miscfs/apfs/apfs_vfsops.c', 'apfs_vfsops.o')
if args.full_performance:
    runpy.run_path(str(HERE/'integrate-performance.py'))['stage'](
        common_unit, edit, apfs_rw, apfs_mount, K90)
    edit(loader, [('#include <arm64/psci_smp.h>', '#include <arm64/psci_smp.h>\n'
                   'extern bool ace6_psci_idle_finish(void);'),
                  ('\tpsci_smp_stop_others();', '\tpsci_smp_stop_others();\n'
                   '\tif (!ace6_psci_idle_finish()) loader_reset_unquiesced();')])
edit(apfs_mount, [('static void\napfs_pool_start(void)',
                   'extern bool ace6_ufs_cluster_reads(dev_t);\n\nstatic void\napfs_pool_start(void)'),
    ('\t\tam->am_nx.cheap_requests = true;', '''\t\tbool grouped = ace6_ufs_cluster_reads(rdev);
\t\tam->am_nx.cheap_requests = !grouped;
\t\tif (grouped && am->am_nx.meta_cluster == 0) {
\t\t\tam->am_nx.meta_cluster = 8;
\t\t}'''),
    ('\t\tprintf("apfs: device %d,%d: requests to it %s\\n", major(rdev), minor(rdev),',
     '''\t\tif (grouped) {
\t\t\textern void hakios_tl(const char *, ...);
\t\t\thakios_tl("ace6-ufs: APFS device %d,%d metadata cluster=%u cheap=%u\\n",
\t\t\t    major(rdev), minor(rdev), am->am_nx.meta_cluster, (unsigned)am->am_nx.cheap_requests);
\t\t}
\t\tprintf("apfs: device %d,%d: requests to it %s\\n", major(rdev), minor(rdev),''')])
units.append(runpy.run_path(str(ufs_dir/'prepare_ufs.py'))['stage'](plq, src/'ace6/ufs'))
nvram = common_unit('iokit/Kernel/IONVRAM.cpp', 'IONVRAM.cpo')
chrp = nvram.with_name('IONVRAMCHRPHandler.cpp')
shutil.copyfile(obj.parents[2]/'iokit/Kernel'/chrp.name, chrp)
nvram_controller = src/'ace6/ufs/Ace6NvramController.cpp'
shutil.copyfile(ufs_dir/nvram_controller.name, nvram_controller)
units.append(nvram_controller)
edit(nvram, [('#include "IONVRAMCHRPHandler.cpp"', '''#include "../../ace6/ufs/Ace6Nvram.h"
bool ace6_nvram_is_controller(const IONVRAMController *controller);
bool ace6_nvram_proxy_installed(void);
static bool ace6_nvram_chosen;

bool ace6_nvram_proxy_installed(void) { return ace6_nvram_chosen; }

#include "IONVRAMCHRPHandler.cpp"'''),
    ('\timage = (const uint8_t *)data->getBytesNoCopy();', '''\tif (size == ACE6_NVRAM_BANK_SIZE && data->getLength() == size) {
		const uint8_t *stored = nullptr;
		uint32_t bank = 0;
		uint32_t count = ACE6_NVRAM_BANK_COUNT;
		if (ace6_nvram_proxy(&stored, &bank)) {
			auto proxy = stored ? OSData::withBytes(stored, size) : OSSharedPtr<OSData>(data, OSRetain);
			ace6_nvram_chosen = proxy && entry->setProperty(proxyDataKey, proxy.get()) &&
			    entry->setProperty("nvram-current-bank", &bank, sizeof(bank)) &&
			    entry->setProperty("nvram-bank-count", &count, sizeof(count));
			if (ace6_nvram_chosen) prop = proxy;
		}
	}
	image = (const uint8_t *)OSDynamicCast(OSData, prop.get())->getBytesNoCopy();''')])
edit(chrp, [('controllerBank = findCurrentBank(&controllerGen);', '''controllerBank = ace6_nvram_is_controller(_nvramController) ?
	    ace6_nvram_position(&controllerGen) : findCurrentBank(&controllerGen);'''),
    ('\t_nvramController->sync();', '''\tif (ret != kIOReturnSuccess && ace6_nvram_is_controller(_nvramController)) {
		_currentBank = ace6_nvram_position(&_generation);
		IODeleteData(nvramImage, uint8_t, _bankSize);
		goto exit;
	}
	_nvramController->sync();''')])
edit(drivers, [('extern void hakios_ace6_gpu_inputs_init(void);',
                'extern void hakios_ace6_gpu_inputs_init(void);\nextern void ace6_ufs_init(void);'),
               ('if (CONFIG_QCOM_UFS) {', 'if (CONFIG_QCOM_UFS && !hakios_board_has(HAKIOS_HAS_GPU_A830)) {'),
               ('hakios_ace6_gpu_inputs_init();', 'ace6_ufs_init();\n\t\thakios_ace6_gpu_inputs_init();')])
edit(loader, [('extern void hakios_ufs_close(void);',
               'extern void hakios_ufs_close(void);\nextern bool ace6_ufs_finish(void);\n'
               'extern void ace6_ufs_end_run(bool host_requested);'),
              ('\t\thakios_ace6_usb_stop();\n', ''),
              ('\t\thakios_wifi_stop();', '\t\tace6_ufs_end_run(host_requested);\n'
               '\t\thakios_ace6_usb_stop();\n\t\thakios_wifi_stop();'),
              ('hakios_ufs_close();', 'if (!ace6_ufs_finish()) loader_reset_unquiesced();\n\thakios_ufs_close();'),
              ('|| !direct_gpu_quiesce())', '|| !ace6_ufs_finish() || !direct_gpu_quiesce())')])
edit(loader, [('	LOADER_EXIT_HOST,', '	LOADER_EXIT_HOST,\n\tLOADER_EXIT_TOUCH,'),
              ('reason == LOADER_EXIT_HOST ? "host-requested" : "timed"',
               'reason == LOADER_EXIT_TOUCH ? "touch-requested" :\n'
               '	    (reason == LOADER_EXIT_HOST ? "host-requested" : "timed")'),
              ('static uint32_t loader_orderly_return_started;', '''static uint32_t loader_orderly_return_started;
/* The USB hold and the timer worker race to claim an armed timer. */
enum { RETURN_TIMER_ARMED, RETURN_TIMER_HELD, RETURN_TIMER_EXPIRED };
static uint32_t loader_timer_state;

bool hakios_ace6_hold_timed_return(void);
bool
hakios_ace6_hold_timed_return(void)
{
	return os_atomic_cmpxchg(&loader_timer_state, RETURN_TIMER_ARMED, RETURN_TIMER_HELD, acq_rel) ||
	    os_atomic_load(&loader_timer_state, acquire) == RETURN_TIMER_HELD;
}'''),
              ('loader_return_orderly(bool host_requested)\n{', '''loader_return_orderly(enum loader_exit_reason reason)
{
	const bool host_requested = reason == LOADER_EXIT_HOST || reason == LOADER_EXIT_TOUCH;'''),
              ('	if (host_requested) {\n\t\tloader_log_line(',
               '	if (reason == LOADER_EXIT_TOUCH) {\n'
               '		loader_log_line("\\n--- 5 fingers held on the screen for 1500 ms: back to the loader ---\\n");\n'
               '	} else if (host_requested) {\n\t\tloader_log_line('),
              ('	enum loader_exit_reason reason = host_requested ? LOADER_EXIT_HOST :\n'
               '	    (as_panic ? LOADER_EXIT_PANIC : LOADER_EXIT_TIMER);',
               '	if (as_panic) reason = LOADER_EXIT_PANIC;'),
              ('	loader_return_orderly(false);', '''	if (os_atomic_cmpxchg(&loader_timer_state, RETURN_TIMER_ARMED, RETURN_TIMER_EXPIRED, acq_rel)) {
		loader_return_orderly(LOADER_EXIT_TIMER);
	}'''),
              ('	os_atomic_store(&loader_live.stop, 1, release);', '''	os_atomic_cmpxchg(&loader_live.stop, 0, 1, acq_rel);
}

void hakios_ace6_touch_request_return(void);
void
hakios_ace6_touch_request_return(void)
{
	os_atomic_cmpxchg(&loader_live.stop, 0, 2, acq_rel);'''),
              ('	if (os_atomic_load(&loader_live.stop, acquire)) {',
               '	uint32_t stop = os_atomic_load(&loader_live.stop, acquire);\n\tif (stop) {'),
              ('			loader_return_orderly(true);',
               '			loader_return_orderly(stop == 2 ? LOADER_EXIT_TOUCH : LOADER_EXIT_HOST);')])
inputs = common_unit('bsd/dev/board/input.c', 'input.o')
edit(inputs, [('static void\nexit_hold_elapsed',
               'extern void hakios_ace6_touch_request_return(void);\n\nstatic void\nexit_hold_elapsed'),
              ('	printf("\\n--- %d fingers held on the screen for %d ms: back to the loader ---\\n", EXIT_FINGERS, EXIT_HOLD_MS);\n'
               '	hakios_adreno_stop();\n\tloader_return();',
               '	hakios_ace6_touch_request_return();')])
# Bring over the K90 frame start/update/finish ABI. Common already supplies
# the type-only getter and a CoreAudio fallback for these three operations.
def interval_additions(name):
    patch = kernel_source('xnu26/patches/' + name + '.patch')
    return '\n'.join(line[1:] for line in patch.splitlines()
                     if line.startswith('+') and not line.startswith('+++'))

sys_wi = common_unit('bsd/kern/sys_work_interval.c', 'sys_work_interval.o')
wi = common_unit('osfmk/kern/work_interval.c', 'work_interval.o')
declarations, cases = interval_additions('14-bsd%kern%sys_work_interval.c').split('\n\tcase 6:')
lookup = interval_additions('58-osfmk%kern%work_interval.c')
prototype = interval_additions('59-osfmk%kern%work_interval.h').split('extern kern_return_t')[-1]
prototype = 'extern kern_return_t' + prototype
wi_source = wi.read_text()
start = wi_source.index('uint32_t\nkern_work_interval_type_of_thread(')
end = wi_source.index('\n}', start) + 2
edit(wi, [(wi_source[start:end], prototype + '\n' + lookup[lookup.index('kern_return_t\n'):])])
sys_source = sys_wi.read_text()
start = sys_source.index('\tcase 6:')
end = sys_source.index('\n\tdefault:', start)
edit(sys_wi, [('#include <libkern/libkern.h>', '#include <libkern/libkern.h>\n' + prototype + '\n' + declarations),
              (sys_source[start:end], '\tcase 6:' + cases)])
scheduler = common_unit('osfmk/kern/sched_prim.c', 'sched_prim.o')
shutil.copyfile(HERE/'DirectSchedule.inc', scheduler.parent/'DirectSchedule.inc')
edit(scheduler, [
    ('#else /* !CONFIG_SCHED_SMT */\n/*\n *\tchoose_processor:',
     '#else /* !CONFIG_SCHED_SMT */\n#include "DirectSchedule.inc"\n/*\n *\tchoose_processor:'),
    ('uint64_t preferred_idle_map = idle_map & pset->perfcontrol_cpu_preferred_bitmask;',
     'uint64_t preferred_idle_map = ace6_preferred_idle(pset, thread, idle_map);'),
    ('uint64_t non_avoided_idle_map = idle_map & ~pset->perfcontrol_cpu_migration_bitmask;\n\t\t\t\t\t/*',
     '''uint64_t non_avoided_idle_map = idle_map & ~pset->perfcontrol_cpu_migration_bitmask;
                    if (thread->sched_pri < BASEPRI_RTQUEUES && !pset->perfcontrol_cpu_preferred_bitmask) {
                        uint64_t preferred = ace6_preferred_idle(pset, thread, idle_map);
                        if (preferred && !bit_test(preferred, processor->cpu_id)) {
                            processor = PROCESSOR_NULL;
                            break;
                        }
                    }
                    /*'''),
])
edit(inputs, [('extern void hakios_cpufreq_hint(void);         /* board/cpufreq.c */',
               'extern void annibale_cpufreq_touch(void);'),
              ('hakios_cpufreq_hint();          /* (the interface is about to move: board/cpufreq.c GOV_HINT_MS) */',
               'if (type <= HAKIOS_TOUCH_UP) annibale_cpufreq_touch();')])
# Only the Direct Metal overlay owns the CPUCP channel in this image.
edit(drivers, [('if (CONFIG_QCOM_SCMI_PERF) {', 'if (CONFIG_QCOM_SCMI_PERF && !hakios_board_has(HAKIOS_HAS_GPU_A830)) {'),
               ('if (CONFIG_QCOM_CPUFREQ) {', 'if (CONFIG_QCOM_CPUFREQ && !hakios_board_has(HAKIOS_HAS_GPU_A830)) {')])
edit(drivers,[('"ace6_gpu_cp"','"adreno8"'),('(ace6_cp_mode == 3 || ace6_cp_mode == 4)','ace6_cp_mode == 23')])

# K90 marks reads and writes with the same fence. Export it as a reference only,
# never as a proven Metal write. DPU-scaled scanout uses different pixel geometry.
display=src/'iokit/Kernel/MiniIOMobileFramebuffer.cpp'
# gpuWait drops gGPULock while sleeping. A waiter that wakes after a
# deliberate BO shutdown must not start fault recovery on the stopped GPU.
edit(display.parent/'AnnibaleGPU.cpp', [
    ('static bool gGPUReported;', 'static bool gGPUReported;\nstatic bool gGPUStopping;'),
    ('\tannibale_gpu_stop();', '\tgGPUStopping = true;\n\tannibale_gpu_stop();'),
])
edit(display.parent/'AnnibaleGPUWait.inc', [
    ('\t\tuint32_t seen = annibale_gpu_irqs();', '''        if (gGPUStopping) {
            return false;
        }
        uint32_t seen = annibale_gpu_irqs();'''),
])
# The PLQ110 hypervisor can give a scanout slot Device attributes. Only
# replace clears of panel memory, leaving kernel buffers on normal bzero.
shutil.copyfile(HERE/'DirectPanelClear.inc', display.parent/'DirectPanelClear.inc')
edit(display, [('#include "MiniFramebufferFlip.inc"',
                'static TUNABLE(uint32_t, gDirectDelivery, "ace6_fb_delivery", 0);\n'
                '#include "DirectPanelClear.inc"\n#include "MiniFramebufferFlip.inc"')])
# Keep K90's long-stall handling and shorten only the idle observation poll.
edit(display.parent/'MiniFramebufferPacing.inc', [
    ('clock_interval_to_deadline(FLIP_WATCH_MS, kMillisecondScale, &watch);',
     '''uint32_t poll_ms = gDirectDelivery == 2 ? 4 : gDirectDelivery == 1 ? 8 : FLIP_WATCH_MS;
                    clock_interval_to_deadline(poll_ms, kMillisecondScale, &watch);'''),
])
for unit, expected in (('Rows', 4), ('Yuv', 2), ('Flip', 5), ('DpuScale', 2)):
    path = display.parent / f'MiniFramebuffer{unit}.inc'
    data = path.read_text()
    for prefix in ('fBase + ', 'flip.va[', '(void *) vinfo.v_baseaddr'):
        data = data.replace('bzero(' + prefix, 'direct_panel_clear(' + prefix)
    if data.count('direct_panel_clear(') != expected:
        raise ValueError(f'{path}: scanout clears changed')
    path.write_text(data)
# Common's live ring gets timeline lines directly. IOLog summaries may otherwise
# appear only in the final message buffer, unavailable after an A830 cold reset.
timeline_decl = 'extern "C" void annibale_tl(const char * format, ...) __printflike(1, 2);'
for driver in (display, display.parent/'AnnibaleGPU.cpp'):
    edit(driver, [(timeline_decl, timeline_decl + '\n' + timeline_decl.replace('annibale_tl', 'direct_stats'))])
for path, prefixes in (
    (display, ('MiniIOMobileFramebuffer: display ', 'MiniIOMobileFramebuffer: %u frames in ')),
    (display.parent/'AnnibaleGPUSubmit.inc', ('AnnibaleGPU: %u submissions in ',
                                            'AnnibaleGPU: the GPU worked ', 'AnnibaleGPU: GPU at ')),
):
    edit(path, [('IOLog("'+prefix, 'direct_stats("'+prefix) for prefix in prefixes])
shutil.copyfile(HERE.parent/'DesktopFrameCapture26.inc',display.parent/'DesktopFrameCapture26.inc')
edit(display,[('fLock = IOLockAlloc();','''fLock = IOLockAlloc();
    if (gDirectCapture) __atomic_store_n(&desktopCaptureLock, IOLockAlloc(), __ATOMIC_RELEASE);'''),
    ('#include "MiniFramebufferPacing.inc"','''#include "MiniFramebufferPacing.inc"
static TUNABLE(uint32_t, gDirectCapture, "ace6_direct_capture", 0);
static uint64_t directCaptureAtUs;
struct DesktopSurfaceStamp { uint64_t generation, token; uint32_t pid; };
#include "DesktopFrameCapture26.inc"'''),
    ('flip_present(swap_id);','''flip_present(swap_id);
    auto capture = [&] {
        if (!gDirectCapture || !drew_panel || dpuScale.active) return;
        const uint64_t nowUs = micros(mach_absolute_time());
        if (gDirectDelivery && directCaptureAtUs && nowUs - directCaptureAtUs < 100000) return;
        directCaptureAtUs = nowUs;
        DesktopSurfaceStamp stamps[SWAP_LAYERS] = {};
        for (unsigned i = 0; i < SWAP_LAYERS; i++) {
            if (surfaces[i]) stamps[i].token = surfaces[i]->drawn;
        }
        captureDesktopFrame(fBase, fPanelWidth, fPanelHeight, fRowBytes, swap_id,
            layers, 0, 4u | (cleared_black ? 1u : 0u) | (flip.ready ? 2u : 0u),
            0, (uint32_t)flip.late, surfaces, stamps);
    };
    if (gDirectDelivery != 2) capture();'''),
    ('finishSwapLocked();\n\tIOLockUnlock(fSwapLock);\n\tfSwapsShown++;',
     '''finishSwapLocked();
    IOLockUnlock(fSwapLock);
    // The just-presented pixels are still stable under fLock. Let
    // SwapEnd enqueue the next frame before the diagnostic scanout reads.
    if (gDirectDelivery == 2) capture();
    fSwapsShown++;''')])
for key in ('PRIVATE_RAMFS_BACKING','ALLOCATION_DIAGNOSTICS','PAGING_DIAGNOSTICS'):
    for path,name in B[key].items():
        dest=src/path;dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(obj.parents[2]/path,dest)
        overlays[dest]=path;units.append(dest);replaced.add(name)
    patch=HERE.parent/'patches'/('desktop-ios26-'+key.lower().replace('_','-')+'.patch')
    subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',patch],cwd=src,check=True)

if args.trace_malloc:
    # 23G90 libsystem_malloc: two allocation paths share the same fatal slow path.
    # Report only comparisons, without copying heap contents or logging cookies.
    marker = '\tfp = get_saved_state_fp(ss);'
    edit(loader, [(marker, r'''if (get_saved_state_esr(ss) == 0xf2000001 &&
        HK_USER_ADDR(get_saved_state_pc(ss)) - task->task_shared_region_slide == 0x18ec761c0ULL) {
        bool local = get_saved_state_reg(ss, 0) == 0;
        bool large = !local && get_saved_state_reg(ss, 6) == 0x3ff800;
        uint64_t link = get_saved_state_reg(ss, local || large ? 10 : 11);
        uint64_t other = get_saved_state_reg(ss, local || large ? 11 : 10);
        bool cookie_ok = get_saved_state_reg(ss, 12) == get_saved_state_reg(ss, large ? 11 : 13);
        snprintf(line, sizeof(line), "ace6-malloc: pid=%d path=%s pair_eq=%d link_zero=%d upper=%d adjacent_eq=%d\n",
            pid, local ? "thread" : (large ? "large" : "small"),
            link == other, link == 0, (link >> 37) != 0, cookie_ok);
        loader_log_line(line);
    }
    ''' + marker)])

if args.trace_user_pac:
    sleh = src / 'osfmk/arm64/sleh.c'
    shutil.copyfile(HERE / 'UserPacTrace.inc', sleh.parent / 'UserPacTrace.inc')
    edit(sleh, [('#include <kern/task.h>', '#include <kern/task.h>\n#include <kdp/kdp_dyld.h>'),
                ('static void\nhandle_pac_fail(', '#include "UserPacTrace.inc"\n\nstatic void\nhandle_pac_fail('),
                ('\t\tpanic_with_thread_kernel_state(msg, state);\n\t}\n\n\tcodes[1] = instr;',
                 '\t\tpanic_with_thread_kernel_state(msg, state);\n\t}\n\n'
                 '\tace6_trace_user_pac(state, esr, instr);\n\tcodes[1] = instr;')])

if args.trace_screenshot_ipc:
    mach_msg = common_unit('osfmk/ipc/mach_msg.c', 'mach_msg.o')
    shutil.copyfile(HERE / 'ScreenshotIPCTrace.inc', mach_msg.parent / 'ScreenshotIPCTrace.inc')
    edit(mach_msg, [
        ('#include <sys/proc_ro.h>', '#include <sys/proc_ro.h>\n#include "ScreenshotIPCTrace.inc"'),
        ('\t/* Save destination port context for the trailer before copyout */',
         '\tconst mach_msg_id_t render_id = ikm_header(kmsg)->msgh_id;\n'
         '\t/* Save destination port context for the trailer before copyout */'),
        ('\t/* kmsg freed */\n\nout:',
         '\t/* kmsg freed */\n\tace6_trace_screenshot_ipc(render_id, &recv_bufs, msgr.msgr_msg_size, mr);\n\nout:'),
    ])
    surface_client = src / 'iokit/Kernel/MiniIOSurfaceUserClient.inc'
    edit(surface_client, [
        ('IOReturn\nIOSurfaceRootUserClient::methodLookupFromPort(',
         'extern "C" bool ace6_screenshot_lookup_active(void);\n'
         'extern "C" void loader_log_line(const char *);\n\n'
         'IOReturn\nIOSurfaceRootUserClient::methodLookupFromPort('),
        ('\tif (right->surface->traced) {\n\t\tchar procname[32] = "?";\n\t\tuint32_t format = right->surface->info.pixelFormat, nonzero',
         '''\tif (ret == kIOReturnSuccess && ace6_screenshot_lookup_active()) {
		const auto &info = right->surface->info;
		char line[160];
		snprintf(line, sizeof(line), "ace6-screenshot: target %u %ux%u format=%#x stride=%u planes=%u bytes=%u\\n",
		    info.sid, info.width, info.height, info.pixelFormat, info.bytesPerRow, info.planeCount, info.allocSize);
		loader_log_line(line);
	}
	if (right->surface->traced) {
		char procname[32] = "?";
		uint32_t format = right->surface->info.pixelFormat, nonzero'''),
        ('\tcase kSurfaceMethodLookupFromPort:\n\t\treturn methodLookupFromPort(args);',
         '''\tcase kSurfaceMethodLookupFromPort: {
		const bool trace = ace6_screenshot_lookup_active();
		// Report what the driver found without logging port names or pixel contents.
		const IOReturn status = methodLookupFromPort(args);
		if (trace) {
			char line[112];
			snprintf(line, sizeof(line), "ace6-screenshot: backboardd IOSurface port lookup status=%#x\\n",
			    (unsigned) status);
			loader_log_line(line);
		}
		return status;
	}'''),
    ])

if args.wifi_source:
    # Keep the desktop settings when the boot line also carries Wi-Fi DMA and identity.
    edit(adreno / 'adreno8.c', [('adreno8_pause_ms = 2200, adreno8_fine, adreno8_watch_seconds = 20;',
                               'adreno8_pause_ms = 0, adreno8_fine, adreno8_watch_seconds = 0;')])
    edit(display.parent / 'MiniFramebufferFlip.inc', [('gFBIdleProbe, "fb_idle_probe", 0',
                                                       'gFBIdleProbe, "fb_idle_probe", 3')])
    wifi = runpy.run_path(str(HERE.parents[1] / 'wifi/kernel.py'))
    wifi_units = wifi['stage_wifi'](args.wifi_source.resolve(), src, edit, drivers, loader, gic)
    units.extend(wifi_units)
    replaced.add('BoardWLAN.cpo')
    common_net = common_unit('bsd/dev/board/net.c', 'net.o')
    edit(common_net, [('extern void HakiosWLANStart(', 'extern void AnnibaleWLANStart('),
                      ('\t\tHakiosWLANStart(', '\t\tAnnibaleWLANStart(')])


def compile_unit(path):
    if path in overlays:
        cmd, cwd = B['recipe'](db, '/' + overlays[path])
        flags = ['-iquote', str((obj.parents[2] / overlays[path]).parent)]
        if path == pe:
            flags.append('-I' + str(obj.parents[2] / 'iokit/Kernel'))
    else:
        cmd, cwd, flags = board_recipe(path)
    log=out/(path.name+'.log');target=out/(path.name+'.o')
    with log.open('w') as f:
        result=subprocess.run([*cmd,*flags,str(path),'-o',str(target)],cwd=cwd,stdout=f,stderr=f)
    if result.returncode:
        print(path.name,next((l for l in log.read_text().splitlines() if 'error:' in l),'failed'))
        return None
    return target

def board_recipe(path):
    cmd,cwd=recipes[path.suffix]
    flags=['-I'+str(src/'bsd'),'-I'+str(src/'iokit/Kernel'),'-I'+str(obj.parents[2]/'iokit/Kernel'),'-I'+str(obj.parents[2]/'bsd/dev/board')]
    if path.suffix=='.c': flags+=['-include','vm/vm_kern_xnu.h']
    flags+=['-Dannibale_tl=hakios_tl','-Dannibale_battery_temperature=hakios_battery_temperature']
    if path.name=='adreno8_hfi.c': flags+=['-Dannibale_cpufreq_touched=ace6_gpu_touch_last']
    if path==loader:
        cmd,cwd=B['recipe'](db,'/osfmk/arm64/loader_return.c'); flags=[]
    if path==runtime:
        cmd,cwd=B['recipe'](db,'/bsd/dev/board/ace6_usb.c')
        flags=['-iquote',str(board),'-I'+str(obj.parents[2]/'bsd/dev/board'),'-Dhakios_ace6_gpu_batch_stage=adreno8_step']
    if path == platform and args.full_performance:
        flags.append('-DACE6_FULL_PERFORMANCE')
    if args.wifi_source and path in wifi_units:
        flags.extend(['-include', str(HERE.parents[1] / 'wifi/K90Namespace.h')])
    return cmd, cwd, flags

with ThreadPoolExecutor(6) as workers: objects=list(workers.map(compile_unit,units))
print('compiled',sum(bool(p) for p in objects),'of',len(objects))
objects=[o for o in objects if o]
missing=B['symbols'](objects,'-u')-B['symbols'](objects,'-U')-B['symbols']([obj/B['KERNEL']],'-U') if objects else set()
print('missing',sorted(missing))
if len(objects)!=len(units):sys.exit(1)
if args.wifi_source:
    objects.append(args.wifi_source.resolve() / 'xnu-deps/build/ath12k/out/ath12k.o')
print(B['link'](obj,out,objects,host_tools,replaced))
