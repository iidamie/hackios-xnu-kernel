# Device: Qualcomm Technologies, Inc. Sun MTP,ktm-g_ti (ace6)

## iOS 26.6.2 (23G90)

The current RAM candidate uses [Direct Metal](gpu/direct-metal/README.md).
See the [porting record](../../docs/porting/ace6-ios26.md) for the paired
System volume, offline checks and the distinction between the last hardware
run and this untested build. V66 remains available for rollback.

## Historical bring-up status (2026-11-10)

Earlier GPU work followed the UniXNU AdrenoMetal / metal2vulkan /
Turnip / Adreno830 route. Ace 6 live-FDT inputs and four local firmware hashes
are captured; the ZAP load plan is cross-checked against the upstream parser.
The backend's 50 source files and the new board adapter compile as real
ARM64/iOS16.5 objects. V67/V68 now qualify read-only command DB and SMEM input
reads plus mapping release on eight cores. No GPU register access, GPU firmware
execution or replacement of the V66 rollback has occurred.
Turnip and an unpublished iOS16 Metal bundle now also link. The original
20F66 `_MTLDevice` metadata proves a 528-byte base; the compiled frontend
retains that profile's size gate. The original accelerator's 136-byte instance,
constructors and vtable are statically verified; rebasing/runtime lifecycle
and active GPU shutdown still require qualification. V68 also corrects the
diagnostic timer's peripheral cleanup and confirms USB DMA pages return to
zero. See `gpu/README.md` for evidence and sequencing.

V70 also qualifies the backend's CPU memory adapter on the actual layout:
16 KiB native VM pages over 4 KiB CPU conversion leaves. Logical 4/20/64 KiB
buffers retain exact GPU span bounds while owning 16/32/64 KiB of VM backing;
zeroing, CPU pattern readback, full-page WC/default attributes and release
pass on hardware. V69's overly strict layout refusal is retained. GPU IRQs,
power, SMMU/GMU and device DMA coherency remain unqualified; no accelerator
or Metal plugin is published.

V59 r2 qualified main ADSP startup, SMP2P READY/STOP_ACK, confirmed main and
DTB shutdown, metadata zeroing and normal USB log return. Android, Root,
original slot a, stock ADSP and PMIC driver binding were verified afterward.
Operating votes were retained until hardware reset. Charging-state GLINK
integration remains deferred; the user's next priority is XNU multi-core
support. V60's two-core desktop run exposed old UP-only peripheral init guards.
V62/V63 qualified secondary startup, both timers, SGIs and confirmed CPU_OFF.
V64 removed the peripheral CPU-count guards and passed two-core desktop,
touch, battery, complete physical-key and USB-return regression. Android,
Root, stock ADSP/PMIC binding and slot a were checked afterward. V65 then
qualified all eight CPU identities, SGIs and secondary shutdown. V66 passed
the full eight-core desktop/input/power/thermal/USB regression, with actual
timer/SGI activity on every core and seven confirmed firmware-OFF states.
Android, Root and slot a were verified after reset. Quantitative performance,
long-runtime stability, DVFS/idle policy and combined eight-core/ADSP operation
are not qualified by this run. See `power/adsp-charger.md` and `smp/README.md`.

V34 established persistent minimal RAM-root boot. V39 connected the matching
20F66 userland to USB RAM delivery and the user reported an iOS desktop,
with scrolling console text and flicker. V40 removes -v and requests graphics
mode; the user confirmed a visible desktop without that text or flicker.
These are short visual observations without a photo or raw kernel/process log.
V45 connected the S3910 touch path to XNU; the user confirmed desktop swipes,
opening Settings and correct tap positions. V46 removes the test timeout;
the user confirmed the desktop and touch still worked after at least four
minutes, with no automatic exit or console scroll. GPU acceleration, SMP,
audio, radio, persistent UFS and long-runtime stability remain separate work.
V47 also passes the short desktop/input regression and five-finger exit. The
post-XNU USB service re-enumerates and exports the raw returned kernel log,
including measured touch counters and GPIO/AVDD/RSC cleanup flags.
V48 adds device-owned physical power and volume buttons. The user confirmed
both volume actions and display lock/wake; raw returned logs verify balanced
button events without SPMI read failures, plus the touch/USB recovery regression.
V50 adds a bounded USB2 debug data channel while XNU is running. A 64 KiB
download and complete SHA256 readback pass before the user confirms desktop,
touch, volume keys and display lock/wake. Normal exit halts DMA, releases the
private pool allocations and restores UEFI USB log export. One touch read/decode
rejection is recorded separately; broad USB-stack and long-run coverage remain open.

V51 preserves the V50/V48 boot images and adds separate read/decode/stop-time
touch failure counters with bounded framing snapshots and nonblocking read-only
live USB queries. Normal touch stop now waits for the in-flight locked
transaction before setting the stop flag. The short hardware run passed desktop
touch, five-finger return, 64 KiB USB SHA/CRC readback, DMA/pool cleanup and UEFI
log export. Twenty live counter samples were valid; final counters were 494
decoded frames, 55 balanced down/up events, and zero read/decode/stop-time
failures. This does not establish the historical V50 rejection's cause or
long-run reliability. The user clarified that the V51 key sequence was
incomplete; its raw counters show one power press/release and no volume events,
so V50 remains the complete physical-key baseline. Native ASan/UBSan tests pass
243 cases (137 USB, 19 existing contacts, 62 new diagnostic cases and 25 identity
cases). Actual linked kernel calls to the diagnostic getter and existing USB
lifecycle hooks were checked. See `input/diagnostics.md` and the private
`build-env/artifacts/v51/hardware-result.json` / `return-capture.json` evidence.

The user deferred dedicated investigation of the historical V50 touch rejection:
retain its logs and investigate if it reproduces during normal project work.
It is not a gate for the next hardware feature.

V52 starts the battery milestone. Android sysfs binding and the runtime FDT
identify an SN28Z729 at address 0x55 on I2C-5 / 0x984000, GPIO66/67. A bounded
open-drain read-word probe reads only five allowlisted standard registers and
restores the original GPIO mux/latches after every sample. Twenty live samples
succeeded without errors; the final raw values were SOC=49, temperature=3037,
voltage=7691, current=0 and flags=0xc0. Temperature conversion from the pinned
vendor header gives 30.6 C. Eleven live USB snapshots were collected; GPIO
restoration and normal return without retained GPIO ownership were verified.
The user confirmed desktop touch and five-finger return. This first prototype
runs in the USB worker with `ace6_gauge=1`; it does not yet publish an
IOPMPowerSource or implement charger control. See `power/README.md` and private
`build-env/artifacts/v52/hardware-result.json`. Native ASan/UBSan tests pass 543
cases, including 296 gauge protocol/allowlist/GPIO restoration cases.

V53 adds the device-owned `ACE6_POWER_SOURCE` IOKit driver, bringing this
profile to four drivers. Its `HakiosBattery` service is an IOPMPowerSource,
so the existing userland can use Darwin's battery path. It publishes measured
capacity (0..100), pack voltage, signed current and temperature. Charger and
external-power properties are omitted because that state has not been proven.
No charger control or userland image change is involved. The C/C++ value
contract is size/range checked; USB readback checks the actual IORegistry
properties against the gauge rather than a publication counter alone.
V53 hardware recorded 24 successful samples and 24 publications, zero failures,
and 14 valid live registry/gauge comparisons. The user reported 48% on the UI,
matching every captured percentage. Desktop touch, USB readback and five-finger
return passed; touch had 328 accepted frames and 27 balanced down/up events
without rejection. A changing SOC/UI response, charger icon, hotplug, independent
worker failure handling and long-run behavior remain unqualified. See the
private `build-env/artifacts/v53/hardware-result.json`; 565 ASan/UBSan native
cases pass and linked calls to `Ace6PowerReport` are verified.

V54 adds an Ace6-specific read-only SoC temperature monitor. The current FDT
and pinned matching Linux driver resolve four TSENS banks with 15/7/16/9
channels (47 total), rather than the reference phone's two-bank map. Eight
additional pages (32 KiB) use the general kernel_map mapping API. The observer
has no register-write callback and changes no calibration, thresholds, clocks,
interrupt configuration or thermal policy. It exports readonly thermal sysctls
and USB diagnostic snapshots. Its worker stops in order after draining a bounded
in-flight gauge/thermal/USB poll.
The hardware test completed 95 snapshots; all 26 captured live snapshots had
47 valid channels across all four banks. Their hottest readings ranged from
40.5 to 42.8 C. Final per-bank maxima were 40.9/38.6/37.8/37.2 C, with full
valid masks and zero final errors. Gauge/power publication succeeded 38 times
without failure. The user confirmed desktop, battery display, touch and
five-finger return. USB SHA/CRC readback and normal DMA/touch/log recovery passed;
the thermal monitor is not a tested throttling/overheat-stop system. See
`power/thermal.md` and private `build-env/artifacts/v54/hardware-result.json`.
Native ASan/UBSan coverage totals 645 cases.

V55 observes the inherited APPS/ADSP SMEM partition without starting the DSP or
writing shared-memory/doorbell registers. Its 1 KiB bounded read parses the
384 KiB private partition at SMEM offset 0x19f000. Only descriptors (478) and
the APPS transmit FIFO (479) exist; SMP2P (429/443) and the remote FIFO (480)
are absent. This does not qualify a live GLINK transport or charger query.
Both private device firmware images fit their FDT reservations, and a GET-only
charger-message validator is host-tested. No firmware is packaged or started.
The user confirmed desktop, touch and battery display; the missing charging
indicator is expected because charging properties remain unpublished. The
returned log records 476 touch frames, zero rejects, 25 balanced down/up events,
normal return and clean USB DMA/log recovery. See `power/adsp-charger.md` and
private `build-env/artifacts/v55/hardware-result.json`. ASan/UBSan checks
include 20,000 malformed SMEM fixtures. ADSP startup and charger responses are
the next dependency, independent of full audio playback support.

V56 supplies the phone's private ADSP firmware as a separate RAM-staged object,
outside the low source-payload/DMA area and after the unchanged system APFS
extent. The loader moves DT/boot_args after it, reserving the 40,321,024-byte
range below topOfKernelData. Full host RAM readback matches the container's
SHA256; XNU's SHA256 checks pass for the container, body and all 58 files.
The desktop/touch/battery regression, five-finger return and USB DMA/log
recovery pass. This establishes staging, not ADSP authentication/execution or
charging support. See `power/adsp-charger.md` and private
`build-env/artifacts/v56/hardware-result.json`.

V57 completes the DTB secure metadata lifecycle using a separate non-cacheable
32 KiB workspace after USB DMA. The completed V57 retest verifies the exact
seven-request sequence: three availability queries, PAS support, INIT_IMAGE,
MEM_SETUP and SHUTDOWN. Eleven SMC invocations complete successfully, including
four interrupted-call continuations during INIT_IMAGE. The released workspace
is zeroed and read back. Desktop, touch and battery display are user-confirmed;
169 touch frames have zero rejects and balanced down/up events. USB SHA/CRC,
DMA cleanup and normal five-finger return/log export pass. This does not call
AUTH_AND_RESET, copy firmware into ADSP's target memory, or qualify live GLINK
and charging state. See `power/adsp-charger.md` and private
`build-env/artifacts/v57-r2/hardware-result.json`.

V58 verifies Sun RSC operating-vote acknowledgements, QMP ADSP load-state
on/off, and signed DTB destination SHA256/authentication/shutdown. Its nine
secure requests complete in 13 SMC invocations. The TCS configuration is
restored and the released metadata workspace is zero-verified. The prototype
retains the three normal operating votes until the hardware-key restart;
restoration of prior power votes is unqualified. The user confirms the
desktop/touch/battery regression; 193 touch frames have no rejects, and USB
readback plus normal five-finger return/log recovery pass. Main ADSP execution,
SMP2P/GLINK and charger state remain pending. See `power/adsp-charger.md` and
private `build-env/artifacts/v58/hardware-result.json`.

The V34 root is a compact, self-contained APFS image with a static
init and child executable built from project source, requiring no dyld or
Apple userland files. ABI-v1/v2/v3 diagnostic loaders accept only a small
Mach-O as their RAM disk. The separate ABI-v4 profile below adds the exact
APFS root while preserving ownership/fit checks and requests a live console.
The default Darwin system image described in userland/build.sh is about
2.5 GB and exceeded the initial 1 GiB window; V33 has since covered the
6 GiB sampled boot path, without qualifying a full Darwin system.
Matching 20F66 runtime has now been downloaded and extracted in the private
Linux build tree. Reference userland images have now been built and checked:
system.apfs is 2,476,720,128 bytes and the auxiliary root.apfs is 4 MiB. Both
passed apfsck and complete kernel-reader comparisons (62,261 system entries
and 457 auxiliary-root entries). The source-provided prebuilt helpers,
REST=1, WIFID=0, SHARE=1 and CHECK=1 were used; a GPU renderer was not built.
V39/V40 later produced the user-observed desktop. Individual daemon coverage
and process-1 identity have not been checked through runtime telemetry.

A 4 MiB compact APFS candidate has now been built locally from
userland/boot-init.c, the project's child helper and libmini. Its init checks
a root-file marker, forks/execs the separate helper and reaps exit code 42,
then stays alive with five-second heartbeats. V34 hardware results are
recorded below. Both ARM64 executables pass static-linkage/entry checks;
apfsck reports clean and the kernel apfs_lib host reader matched all ten
filesystem entries to the source tree. The candidate is not an Android boot
image on its own; V34 embeds it in the tested RAM-boot image. The ABI-v1/v2/v3 diagnostic loader's
small-executable contract remains unchanged and rejects this APFS image.

V33 prepares a separate ABI-v3 6 GiB candidate at
[0x900000000, 0xa80000000). It crosses two adjacent FDT RAM banks; staging
requires continuous coverage without gaps, checks every reservation and
Android resource, and retains the previous ABI-v1/v2 geometry. The same
kernel needs 15 of 20 reserved bootstrap-table pages for this candidate.
The single combined hardware attempt first claims the full window while
low-RAM assets remain held, checks read/write translations and two words
on both edge pages of each 2 MiB block with two patterns, then runs the known
PID1 three-sleep test. It samples 6144 pages and 24576 word comparisons;
it is not a full memory test. Separate map-only, allocation-only and
intermediate-checkpoint reboots are omitted at the user's request. Hardware
results were confirmed by the user: the exact expanded-RAM PRECHECK PASS,
PID1 TIMER PASS and window=900000000 bytes=180000000 summary all appeared.
No photograph, raw log or elapsed_us was supplied. The user restored Android
and ADB verified PLQ110. This qualifies the combined sampled boot path, not
an exhaustive 6 GiB memory test or long-runtime stability.

V34 is the separate ABI-v4 APFS RAM-root boot candidate. It embeds the
exact 4 MiB host-validated root (SHA256 before packaging, a fixed size and
FNV-1a fingerprint in the C payload contract), keeps single-core boot, and
adds -v to request XNU's native framebuffer text console. The same linked
kernel and the V33 window are used; the memory sampling precheck is not
repeated. Init reads the root marker, forks/execs /bin/child, reaps exit 42
and stays alive with five-second heartbeats. Any return to the loader is
reported as stopped init, never a normal-boot PASS. Host contracts, image
fit and actual FD asset/stamp/dispatch checks passed. The user confirmed
INIT ACTIVE, console=1 root_file=1 uid0=1 child_exec=1 and increasing heartbeat
at least 6 with active=1 clock_ok=1. No photograph/raw log or exact heartbeat
count above that minimum was supplied. This qualifies APFS file serving,
native live console and the computed child-exec/reap checks, with persistent
minimal PID1 over the observation; full Apple userland, GUI and long-run
stability remain unqualified. The user restored Android and ADB verified
PLQ110. The enlarged decompressed FV uses PI extended section/file headers;
the verifier now parses both forms and tests malformed length rejection.

The user subsequently requested acquisition of the matching iPhone X
16.5/20F66 IPSW. The 6,165,698,198-byte archive was downloaded from Apple's
CDN, with SHA256 c1091c401f67e3aa7cdfeb2cc19e6c79be3c957aae4e097a019e9ccea07d52f2
matching the official CDN digest metadata. BuildManifest identifies
iPhone10,3/iPhone10,6 and the exact version/build. The existing unpack script
completed rootfs, OS/App cryptex and all 43 arm64 dyld-cache parts. These are
runtime preparation results, not a full-system hardware boot.

Stock fastboot reports a 768 MiB download limit; the firmware FD is 4 MiB
and the embedded payload reservation is 64 MiB. V38 now provides the
separate USB2 RAM delivery path: the 2,476,720,128-byte system.apfs was
downloaded in one transfer and its RAM length and CRC32 678b7274 matched.
The download took 68.617 seconds (34.42 MiB/s). Before that transfer, a
distinct-block 16 MiB probe was downloaded and fully read back; its SHA256
matched the source. A cryptographic hash of the full system image in phone
RAM was not measured. The artifact record is
build-env/artifacts/v38/usb-wire-qualification.json in the private workspace.
V39/V40 connect this transport to the full-userland loader. V38 remains the
separate transfer-only baseline.

The separate ace6UsbPkg contains open generic DWC3 Function IO code from
the pinned Mu tree, Metronome and a transfer-only service. The Ace 6 layer
preserves external PHY initialization, uses a bounded controller-core reset,
and honors Sun's disable-clk-gating quirk. Runtime gates require working
clock/power/reset and inherited PHY state, a complete stream scan and one
matching USB SID 0x40 mapping. In addition to direct S2CR bypass, it supports
the observed CB2 with disabled stage 1 and stage-2 bypass: CBAR 0001F000,
SCTLR 000000E0 and zero TTBRs. Active translation remains unsupported.
No PMIC, external PHY, GCC clock-rate or SMMU configuration stores are used.

V38 adds bounded QSCRATCH USB2 PIPE clock-selection and device-session
configuration, with masked stores and readback, based on the pinned Sun
driver. It also records link, wrapper, event-count and DMA-fault snapshots.
The service owns the tested 6 GiB window and caps a transfer at 3 GiB.
Windows descriptors use WinUSB and the AOSP fastboot interface GUID.
Sixty C gate/context/wrapper cases, RAM bounds/CRC checks, actual-FD
eight-module dispatch closure and applicable packaging regressions passed.
On-device enumeration as ACE6RAM01 and bidirectional probe transfer are
confirmed by host command records. Flash/erase/slot/reset commands are
absent. The XNU runtime USB driver is still unported.

The ABI-v5 full-boot profile downloads a 19,014,024-byte kernel/auxiliary-root
payload into the owned 64 MiB low reservation and fully reads it back for
SHA256 comparison before receiving system.apfs in high RAM. The loader and
launcher require the exact images, full six-GiB ownership and a quiescent
USB controller before XNU entry. The system becomes md0 and the auxiliary
root becomes md1. The matching iPhone X identity is built from the private
20F66 inputs. Kernel return attempts USB log recovery; that recovery path
has not yet been hardware-qualified because neither desktop run returned.
V40 changes only the full-boot command line to cpus=1 bootcpu=0: the common
loader sets boot_video.v_display=1 when -v is absent. Kernel and root/system
image hashes are unchanged from V39. The user confirmed the console overlay
and flicker disappeared. Hardware evidence is stored in the private workspace
at build-env/artifacts/v39/hardware-result.json and v40/hardware-result.json.

Early bring-up used a source/configuration scaffold and diagnostic UEFI that reached
DXE on this unit in a temporary RAM boot. The third attempt's photograph
confirms EL1, MIDR `0x514f0014`, a 19.2 MHz counter, GOP and the free-memory map.
`device.conf` marks display partial for the diagnostic GOP and V30's XNU
boot-framebuffer memory/visual probe; display clients and GPU composition
remain unqualified.
The single-core ARM64 XNU kernel returned from checkpoints 1, 5, 11 and 21 in
V8–V11, according to the user's confirmation of both exact success lines on
each attempt. Checkpoint 21 is the end of `arm_init`, before `machine_startup`.
Later temporary tests passed checkpoint 60 (kernel thread constructed), 70
(first kernel thread entered), 71 (`sched_startup` complete), 72 (IOKit
initialized), 73 (interrupts enabled) and 74 (before `bsd_init`). Each result
is an exact-line user confirmation without a photograph; sustained runtime or
device interrupts are not qualified. V20's loader-computed USERSPACE PASS
subsequently confirmed execution of the minimal PID1 program; the user saw
the final computed banner but not the raw greeting lines after scrolling.
V21's computed TIMER PASS confirms three bounded one-second user-space sleeps;
the exact elapsed microseconds were not recorded. Both tests have user-reported
results without screen photographs or captured raw logs.
The initial profile emits only `cpus=1 bootcpu=0`, uses no vendor firmware, and builds no
phone or QEMU drivers. A successful configuration check is not a boot test.

The RAM-only return-path diagnostic probes `MPIDR_EL1`, `ID_AA64MMFR0_EL1`,
GIC system-register access and FP access before attempting an MMU-off round
trip. It compiles the same `xnuloader/return-path.h` as the common loader,
including TTBR1 preservation and a `returns_twice` declaration for context
save. After returning it calls UEFI AllocatePages/FreePages. The exact success
line is `RETURN-PATH PASS; UEFI services alive; no XNU executed.` This is not
a kernel test: XNU is absent and no replacement translation tables or
interrupt configuration are installed. The user confirmed V6's exact success
line; the phone then returned to Android and was checked over ADB.
V5 stopped before the context switch because it incorrectly required 16 KiB
translation support. The reported MMFR0 is `0x2100122100001024`: TGran16=0
and TGran4=0. Preprocessing the actual built kernel with its saved compile
flags confirms ARM_PGSHIFT=12 (4 KiB). V6 requires 4 KiB support and reports
the 16 KiB field for information only; no kernel rebuild is needed.

The Ace 6 early-loader profile is compiled from `xnuloader/loader.c` with
`HAKIOS_ACE6_EARLY`. Its contract requires a DXE launcher to reserve
`[0xc0000000, 0xc4000000)` for the XNUP payload, pass a 64-byte UEFI
`LoadOptions` block, and keep the console callback resident. It accepts only
the single-core command line `cpus=1 bootcpu=0` and a checkpoint-1 payload.
The launcher chooses the loader-only self-test (999), XNU checkpoint 1–5,
11 or 21. Checkpoint 10 is intentionally excluded: its C return path calls
`PE_parse_boot_argn`, which requires `PE_state.bootArgs` initialized by
`PE_init_platform`, only completed before checkpoint 11. The actual kernel's
`TCR_EL1_BOOT` was checked with its saved compiler flags against the C return
path's T0SZ range 25–33.
The ARM64 EFI application and 14,819,384-byte XNUP payload are embedded as
two strictly checked raw FFS assets inside the original 4 MiB FD. The DXE
driver reserves the payload, loads the EFI application, and passes LoadOptions.
V7's exact complete-loader self-test line was confirmed by the user. V8 then
passed actual XNU checkpoint 1. V9 passed checkpoint 5 with MMU enabled;
both exact success lines were confirmed by the user, without photographs.
V10 passed checkpoint 11 after CPU data and platform initialization; V11
passed checkpoint 21 after virtual-memory and early-console initialization.
V12's user transcription later supplied the actual window and checkpoint log,
as recorded below. Scheduler and initial IOKit checkpoints subsequently
passed; V20 subsequently qualified minimal user-space execution as described below.

`patches/early-startup-checkpoints.patch` adds bounded checkpoints 50–60
through VM bootstrap, scheduler setup, machine/clock initialization and
kernel-thread construction. Checkpoints 70–74 cover the subsequent boot
thread. `apply-early-kernel-patch.py --tree PATH` requires the exact recorded
input hashes (or verifies the already applied output), so it never applies
partially or with fuzzy context. It also writes checkpoint numbers directly
to the RAM log while a test is requested, and traps if a requested return
cannot be performed. This avoids depending on DEVELOPMENT `kprintf`, which
is disabled unless explicitly enabled and whose existing RAM hook follows
the serial route. It does not enable an unported UART.

The instrumented kernel is kept separately from the first kernel. V12
requalified checkpoint 21 with all 23 C checkpoint records. The user's
transcribed `log_bytes=483` exactly matches their encoded length. The final
summary reports the actual claim `[0xc4000000, 0xd0000000)`, 192 MiB. This is
smaller than the 256 MiB allocation-only candidate because the full launcher
and decompressed firmware volume remain resident. The instrumented kernel
also passes the bounds/working-reserve check against the actual 192 MiB.

V13 mistakenly reused the V12 compiled diagnostic even though the staged
header requested checkpoint 60; their diagnostic PE hashes are identical,
and the user saw checkpoint 21 again. It is not a checkpoint-60 kernel
failure. V14 fixes build ordering and embeds a volatile `ACE6TGT1` target
stamp in the actual diagnostic PE. Runtime LoadOptions reads that stamp.
FD verification checks the compiled target, and RAM-boot preparation binds
the FD hash and compiled target to the intended header before any reboot.
The stale-target rejection regression passes. V14 passed checkpoint 60,
V15 passed 70, V16 passed 71, V17 passed 72, V18 passed 73 and V19 passed 74.

V20 is the first minimal user-space probe. It contains the same instrumented
kernel and a newly built 16,528-byte static raw-syscall `userland/src/hello.c`,
without dyld or dynamic libraries. The loader accepts checkpoint 0 only with
a small ARM64 Mach-O RAM disk in the strictly validated payload. It adds
`rd=md0` for the RAM disk; all unported hardware remains disabled. The hello
program intentionally exits PID1, causing a panic and return to the loader.
Success requires the returned log to contain both the hello greeting and
`I am process 1, uid 0`; a generic kernel return alone does not count. The
program and kernel fit the actual 192 MiB window with the 64 MiB working
reserve. The user confirmed V20's computed USERSPACE PASS, then restored
Android. This establishes minimal EL0 execution and the raw system calls,
not a full Darwin/iOS system or a working device-driver stack.

V21 tests `userland/hello-timer.c`, a static 16,496-byte program that sleeps
three times with syscall 93 (`select`) and reads syscall 116 (`gettimeofday`)
before and after. It checks syscall carry/error returns and requires a total
wall-time delta of 2.5–15 seconds before emitting its timer success marker.
The loader additionally requires that marker in the returned log before
printing `ACE6 TIMER PASS; PID1 slept and resumed three times.` PID1 then
intentionally exits, using the existing panic-to-loader recovery. V21's
computed TIMER PASS was confirmed by the user, followed by a hardware-key
restart and an ADB check of Android model PLQ110. No screen photograph or raw
log was captured, and the exact elapsed microseconds were not recorded.
This short test does not qualify long-run
stability, other CPU cores or device interrupts.

The post-V21 read-only audit compares the initial and current runtime FDTs.
Their `/memory`, `/reserved-memory` and FDT reservation tables are identical.
The changed boot arguments are `escape_mode` and `oplusboot.mode`; a hypervisor
RPC node name and its `reg` identifier also changed. These are observed
differences, not evidence that a RAM bank changed. Android's `System RAM`
resources include additional Linux-time reservations and allocations, so the
audit conservatively excludes them as well as the existing UEFI descriptors.

V22 is a separate map-only diagnostic for `[0x900000000, 0x940000000)` (1 GiB).
`stage-uefi.py --ram-map-probe --iomem PATH` checks it against FDT memory,
every reservation tuple and the Android resource snapshot. The descriptor uses
`NoHob`, a non-system-memory resource type and reserved memory type, so the
pinned memory initialization code emits neither resource nor allocation HOBs
for it. The range is mapped for CPU translation only and is not supplied to
the UEFI allocator or XNU. The actual SEC TE image is checked for this descriptor.
The diagnostic uses `AT S1E1R/W` at both boundary pages of each 2 MiB block;
it does not load or store candidate RAM. A map PASS qualifies sampled stage-1
translations only. Allocation, physical RAM contents, stage-2 access and XNU
use still require separate tests. The user confirmed V22's exact HIGH-RAM MAP
PASS banner, without a photograph, then restored Android; model PLQ110 was
checked over ADB. This does not expand XNU's qualified 192 MiB window.

V23 reuses that mapping in an allocator-only diagnostic. After checking that
the range starts as nonexistent in GCD, it holds the old 64 MiB payload and
192 MiB kernel claims, adds the high range as system memory, and requests
the full 1 GiB with `AllocateAddress`. PASS requires an exact `EfiLoaderData`
descriptor in `GetMemoryMap` and successful release of all three claims.
The DEBUG allocator may initialize memory while adding or releasing pages;
the diagnostic does not preserve candidate contents or verify RAM patterns.
There is no XNU payload, and high-window XNU remains unqualified. The user
confirmed V23's complete ALLOCATION PASS without a photograph, then restored
Android; model PLQ110 was checked over ADB.

V24 adds two address-correlated RAM patterns inside the full high allocation.
It writes four 64-bit words at offsets 0, 8, 4080 and 4088 of each 4 KiB page,
cleans and invalidates those cache lines, and compares every sample before
releasing all claims. The final PATTERN PASS requires both pattern comparisons
and the allocation/release checks. Each pass samples 8 MiB across the 1 GiB
range; this is not a full-byte or sustained stress test. No XNU is present.
The user confirmed V24's complete PATTERN PASS without a photograph, then
restored Android; model PLQ110 was checked over ADB. The exact sample lines
were not transcribed. This qualifies the bounded sampled test, not all bytes
or long-term memory stability. Evaluating `TCR_EL1_BOOT` with the saved actual
compiler flags gives T0SZ=26 (38 input bits) and a 40-bit physical-address
setting, sufficient in range for this candidate. Bootstrap table construction,
loader ownership transfer and XNU execution were then tested separately in
V25–V29 as described below. Earlier V8–V21 XNU/PID1 results used 192 MiB.

The high-window loader is a separate `--high-ram` build using ABI version 2
and a different magic. The default low-window ABI remains version 1. DXE
loads the EFI application and assets while high RAM is unavailable to the
allocator, then adds and fully claims the 1 GiB range before `StartImage`.
The high loader requires an exact `EfiLoaderData` descriptor for that range;
it does not fall back to another bank or reallocate the already owned pages.
Returned logs must fit the owned kernel window before they are read.

Both loader and diagnostic contain a compiled `ACE6WIN1` geometry/ABI stamp.
Staging and final FD verification compare both stamps and the actual launch
checkpoint. Source/header settings alone are not accepted as build evidence.
The linked kernel and saved compiler flags show that this mapping needs five
bootstrap pages out of twenty reserved. Although `start.s` explicitly clears
only four pages, the loader zeros each complete Mach-O segment, including the
whole reserved bootstrap array. The bootstrap mapping rounds its adjusted
length down to 2 MiB blocks, leaving a 2 MiB tail unmapped before VM rebuild;
this static audit does not qualify later kernel use of that tail.

V25 first requests checkpoint 999: it copies the kernel into the high range
and exercises the loader return stub without entering XNU. The user confirmed
V25's exact self-test PASS, returned `window=900000000 bytes=40000000` and
`StartImage returned=Success`, without a photograph, then restored Android;
model PLQ110 was checked over ADB. V26 reached high-window checkpoint 5,
after bootstrap page-table setup and MMU enablement. The user confirmed both
checkpoint success lines and the 1 GiB high-window summary without a photograph,
then restored Android. V27 also reached checkpoint 21 at the end of `arm_init`;
the user confirmed both success lines and the high-window summary without a
photograph, then restored Android. V28 also reached checkpoint 74 before BSD,
with both success lines and the 1 GiB high-window summary user-confirmed,
without a photograph; Android was then restored. V29 prepares the same
bounded static PID1 timer probe used by V21, with an explicit staging flag and
an exact executable hash check. The user confirmed V29's computed TIMER PASS
and `window=900000000 bytes=40000000`, without a photograph, then restored
Android; model PLQ110 was checked over ADB. The user also confirmed that
`elapsed_us=3015034` belongs to V29 (3.015034 seconds); V21's elapsed value
remains unrecorded. This qualifies single-core minimal PID1 and three short
timer sleeps in the 1 GiB high window. Full OS boot, drivers, SMP, full-byte
RAM integrity and long-term stability remain unqualified.

V30 adds an exact-input, device-only patch after the startup checkpoints.
`apply-framebuffer-probe.py` verifies all three modified source hashes and the
device-owned `Ace6FramebufferProbe.inc`; mixed/fuzzy inputs are rejected.
Only checkpoint 75 activates the probe, just after 74 and before BSD.
It waits at most one second for the existing MiniIOMobileFramebuffer service,
checks its native 1272x2800, 5088-byte stride and 32-bit unrotated surface,
then uses `AT S1E1R/W` to check every framebuffer page against physical
`0xfc800000`. No DPU/DSI/IOMMU register is programmed by this probe.

The test saves a 1144x256 rectangle at (64,2100), writes opaque red/green/blue/
white/black/yellow bands, checks the pixels, leaves them visible for 15 seconds,
then restores and checks the saved pixels. The loader's framebuffer-specific
MEMORY PASS requires the returned kernel marker after both readback and
restore succeed. A separate visual user confirmation is required; memory
readback alone does not qualify visible output or channel order. This does
not exercise a user-space display client or GPU composition. The user confirmed
V30's complete MEMORY PASS, visible ordered red/green/blue/white/black/yellow
bands and restoration, without a photograph, then restored Android; PLQ110
was checked over ADB. V31 reused this exact new kernel with the existing
minimal PID1 timer program. The user confirmed its TIMER PASS and 1 GiB
window, reporting `elapsed_us=3015034`, then restored Android; PLQ110 was
checked over ADB. V29 and V31's equal reported elapsed values are separate
user observations. Both V30/V31 results lack photographs and raw log capture.
The earlier tested kernels and images remain unchanged.

The touch audit resolves the active HBP path from the runtime FDT and Android
driver bindings: `spi14.0` at `0xa90000` uses `hbp_spi_bus`, and `/soc/synaptics@0`
uses `syna_tcm2` from `oplus_bsp_tp_hbp_syna_s3910`. The hbp5 service is running.
The separate `synaptics_tcm_hbp@0` SPI child is disabled. Android reports ten
slots and coordinate counts 20352x44800, exactly sixteen units per native
pixel. Raw TouchComm coordinates require their own report configuration;
the Android scale is not a raw-wire format assumption.

`touch-hardware.json` records the resolved SPI, GPIO, pinctrl and clock facts.
The source references are pinned to OnePlus's Ace 6 module commit
`b8d60e4ca773ae7ffcfa62fe9611f2454561b556` and kernel commit
`affd9c73e846c6a0e4c8d564f5baedd448a65570`. Sun TLMM GPIO registers start at
TLMM+0x100000 with 0x1000 stride. Pins 48–51 are QUP1 SE4 lanes; GPIO161 is
reset and GPIO162 is the active-low interrupt. The source has both HBP frame
forwarding and an LBP kernel contact-decoding path. Which native operating
path is usable still needs qualification.

V32 is a separate no-XNU read-only bootstrap-state diagnostic. It reads GPIO
CTL/IN_OUT, AP clock votes and three CBCRs. SE firmware/status registers are
read only when all three required AP votes are set and none of the CBCRs
reports a halted clock. Otherwise SE reads are skipped. No GPIO/clock stores,
FIFO accesses, SPI transactions, resets or firmware loads occur. The exact
C probe is host-tested against read-only anonymous fake MMIO, with the SE page
inaccessible in closed-gate cases. Nine C cases and 48 Python regressions pass.
The completion banner qualifies state collection only; it is not touch input
success. The user transcribed V32's GCC vote=423C0B80, S4_CBCR=88004000,
M_AHB=08000000, S_AHB=08000000, pinmux_ready=0 clock_gate_proven=0 readable=1
and READINESS=CLOCK_GATE_NOT_PROVEN. SE reads were skipped as designed.
No firmware revision, controller communication or contacts were tested.
There is no photo or raw log of this result. Further touch initialization
is deferred while the minimal RAM-root boot is prepared.

After the user-confirmed V40 desktop milestone, V41 resumes touch bring-up.
The isolated USB diagnostic adds `oem touch-clock`: it requests the QUP1
SE4 and wrapper AHB clock votes from the pinned Sun GCC definitions, waits
at most 10 ms per branch, and reads engine firmware/status only after all
three clock branches are running. It restores only vote bits acquired by
this invocation and checks the final vote mask. GPIO state and root-clock
configuration are captured without changing pins, frequency, reset or power.
No SPI transaction, DMA, touch firmware update or XNU entry occurs.
Fourteen `getvar:touch-*` replies export the result over the qualified USB
transport, avoiding screen transcription and a full system-image upload.
Ten native fault/boundary cases pass with ASan/UBSan; the firmware and
actual-FD dispatch/layout checks pass. The initial preflight rejected changed
per-boot DT properties before any reboot. After comparing every property,
reservation table, iomem and compiled source/map, the same FD was repackaged
with the live private DTB in `build-env/artifacts/v41-live/`.

V41 hardware results were automatically captured over USB: the SE vote changed
`423C0B80 -> 463C0B80 -> 423C0B80`; the SE branch left its halted state;
firmware `00000102` reports SPI, the engine is idle, and IF_DISABLE is `1`.
The pinned OnePlus SPI driver requires GSI/DMA when that FIFO-disable bit is
set. The six GPIO configuration reads were `00000001`, with mux 0 and outputs
disabled. No SPI transaction or XNU entry occurred. Android, Root and original
slot a were subsequently verified. This qualifies clock acquisition, engine
inspection and vote restoration; controller communication and touch input
remain unqualified.

Android debugfs was temporarily mounted to resolve supply resources and then
unmounted. The touch I/O supply is `ldob4`, command-db address `0x40800`,
regulator `pm_humu_l4`, observed enabled at 1.8V. AVDD is PM8550VE slave 8 GPIO3,
peripheral `0x8a00`; kernel-regmap reads identify type/subtype `10/13` and its
current output-high configuration. These Android observations do not qualify
UEFI power sequencing by themselves. Private Android evidence is in
`device-info/touch-deep-v42/`; the subsequent hardware tests are described below.

`input/S3910Identify.h` implements bounded startup TouchComm-v1 identify reads
with `0xff` transmit fill and strict header, continuation, padding and identity
checks. The initial parser incorrectly accepted only 24- or 32-byte identities.
V42's real startup header `A5 10 1C 00` exposed the controller's 28-byte payload.
V43 accepts bounded partial extensions after the 24-byte base; 25 host cases
pass with ASan/UBSan. Integrity extensions still fail closed.

V42/V43 implement AP RSC DRV2 active TCS requests for the command-db-verified
`ldob4` resource at 1800mV, SPMIv7 ownership/type checks for SID8 GPIO3, reset
GPIO161 and low-speed mode-0 SPI using GPIO48–51. Hardware reports RSC 3.8,
SPMI version `70020000`, 896 APIDs and exactly one AP-owned match, APID654.
Both voltage/enable requests completed (`00010101`). V43 read and validated
the complete application-mode identity `S3910VA0A0-15.20`, build `45f4bb`, max
write 1024 bytes. GPIO, AVDD and TCS register cleanup succeeded. The 1.8V AP
vote intentionally remains until hardware-key reboot: old TCS command contents
cannot establish the prior regulator vote. No flash/firmware command or XNU
entry occurs. Fifteen native fault/wire cases exercise the bounded primitives.

V44 keeps that hardware session alive for at most 120 seconds, queries application
information, selects LBP and a volatile fixed report format, and verifies its
readback before enabling contact reports. Only the explicit volatile command
allowlist is supported; NVM commit and firmware operations are rejected. The
format describes every hardware slot with a four-bit index/classification and
16-bit X/Y. `input/S3910Contacts.h` rejects duplicate IDs, bad lengths and active
coordinates outside the reported range. Nineteen command/report host cases pass
with ASan/UBSan. GPIO/AVDD cleanup also runs on stop, deadline and service exit.

The user performed single- and two-finger drags and lifted all fingers. USB
captured 2174 valid report frames, zero format failures, 76 down, 2778 move and
76 up transitions. Cleanup reported GPIO=1, AVDD=1 and RSC=1. The reported range
is X=0..12719, Y=0..27999, ten slots, config capacity 128 and report capacity 256;
the configured report is 50 bytes. The firmware counter observed up to three
active contacts, while only single-/two-finger gestures were explicitly reported
by the user; this does not establish three-physical-finger tracking. Orientation,
corner calibration and long-run reliability remain unqualified. Private results
are in `build-env/artifacts/v42/`, `v43/` and `v44/`.

V44 qualifies UEFI-side power/reset, chip communication and decoded physical
contact transitions. V45 connects that device-owned software-SPI transport
to XNU's standard input queue, normalizing raw coordinates to 0..65535. The
single-core worker sleeps between polls, and explicit stop/quiesce hooks
prevent further MMIO after session cleanup. Only ACE6_S3910 is built in;
the reference phone's input drivers remain disabled. The final linked kernel
SHA256 is bece2f08e54410c37dceab04461eef641786045092ed004c39fa0e0096f708c2.

The V45 user reported working desktop swipes, opening Settings and correct
tap positions. Its 180-second test return also reached diagnostic text, but
the entire buffered kernel log was then echoed slowly to the framebuffer.
USB log recovery did not enumerate within the monitoring interval; no raw
return log was captured before the hardware-key restart. XNU cleanup remains
hardware-unqualified. This observation does not qualify GPU acceleration,
all screen corners, rotation, suspend/resume or long-run touch reliability.

V46 uses the same linked touch kernel and userland,
with command line cpus=1 bootcpu=0 and no timed return. The loader retains
the full bounded 2 MiB RAM log, limits framebuffer echo to its first 4096
bytes, and reports USB controller restart results explicitly. The user confirmed
at least four minutes of desktop operation, repeated swipes and Settings taps
at correct positions, without automatic return or console scroll. This is a
short functional observation, not long-run stability qualification. No raw
runtime log was captured during that observation. The user then held five
fingers and observed the diagnostic screen. Its final lines reported
log_bytes=1442831 and truncated=0, but USB recovery StartController timed out
and the host never enumerated the returned service. The raw RAM log and XNU
cleanup counters could not be captured before the hardware-key Android restart.
The Invalid Parameter return status came from the full loader's unconditional
post-run return value; it does not by itself identify a failed kernel boot.

V47 is a separate recovery profile. The device soft-reset path clears
USB2 SUSPHY and ENBLSLPM before halt/reset polling, since CoreExit parks that
PHY and the previous reinitialization only cleared suspension after reset.
Both waits are bounded, masked configuration is read back, and phase/register
diagnostics identify any failure. Thirteen native C cases pass ASan/UBSan.
The service performs a stop/start selftest before enabling endpoints for host
downloads. No external PHY reset, USB3 PHY, GCC, PMIC or SMMU stores are added
by this reset helper. Normal reason-zero kernel return now returns EFI success;
exception/checkpoint returns report a device error. The linked V45 touch kernel
and root/system payload remain unchanged.

The pre-XNU stop/start selftest passed on the phone and was checked through
getvar:usb-warm-restart before any payload download. The user confirmed working
desktop swipes and Settings taps, then held five fingers to return. USB
re-enumerated and exported 1,442,831 bytes with SHA256
c88be9a88d7a447b220121fb8ff752750f9fe68986b0bf41e6f67081e22bbdbf.
The captured log contains the real S3910 identity, five-finger return marker,
normal reason=0/esr=0 return and no matched kernel-panic or early-exception
marker. Touch counters report 352 frames, zero malformed frames, 13 down,
265 move and 13 up events; GPIO, AVDD and RSC restoration flags are all one.
These cleanup flags do not restore the unknown previous VDDI regulator vote,
which remains held until reboot. This qualifies the tested exit and USB log
recovery, not a runtime XNU USB driver or long-run hardware reliability.
V40 remains the original graphics baseline; V45 is the first user-confirmed
touch desktop. Private evidence is in build-env/artifacts/v45/, v46/ and v47/.

V48 adds `input/Ace6Buttons.h`, `input/XnuButtons.inc` and the generated
device-owned `drivers/input/hakios.ace6_buttons.c`. Android physical key events
and the live FDT agree: power is PMK8550 PON bit 7, volume-up is its RESIN bit 6,
and volume-down is active-low PM8550 GPIO6, SID1 register base 0x8d00. The
reference phone's BUTTONS driver remains disabled. Thirty-three native C cases
pass ASan/UBSan; linked ARM64 branches verify init, normal stop and return hooks.
Only SPMI observer read commands are issued, with version/channel/identity/input
configuration gates and bounded waits under the shared spinlock with IRQs masked.
The worker sleeps between nominal 20 ms polls, requires a released baseline and
two equal samples, and releases active logical keys on stop or repeated errors.
It does not write PMIC configuration or install a key interrupt handler.

Hardware resolves arbiter 0x70020000 with 896 channels, APID581 for PON and
APID610 for GPIO6, both owned by AP EE0 with one mapping each. PON type/subtype
is 1/9; GPIO is 0x10/0x13 and its 0x40..0x46 configuration is
00 01 00 00 00 01 80. The user confirmed both volume keys, screen lock/wake and
five-finger return. The captured log reports 5870 button samples, 11753 reads
and zero failures, with down/up counts power=2/2, volume-up=8/8 and
volume-down=9/9. Read accounting matches 13 setup reads plus two per sample.
Touch reports 58 frames, zero format errors, 8 down and 8 up events; its
GPIO/AVDD/RSC cleanup flags are all one. USB exported 1,442,831 bytes, SHA256
7f3c6ecf6271e6e4245f354270699911720f837db87834e549b58c99037a4bf1, with
normal reason=0/esr=0 return and no matched early-exception or kernel-panic marker.

The V48 two-driver kernel is 14,840,016 bytes, SHA256
9bb073b5cef5dbf2d6830c8e17ec750d7a6dddbc013da0afd63d40f89e21700e.
Userland and the V47 USB recovery implementation are unchanged. This is a short
single-core functional test, not long-press, button-chord, deep suspend/resume or
long-run qualification. The unchanged V47 image remains available as a baseline.
Private evidence is in device-info/buttons-v48/ and build-env/artifacts/v48/.

The V49/V50 runtime-USB work ports the frozen open Mu/EDK2 DWC3 controller
implementation into a device-owned XNU driver, with local type/utilities and
no firmware service calls. It exposes a bounded USB2 debug RAM channel rather
than an Apple USB stack. The service uses serial ACE6XNU01, a 64 KiB download
limit and the existing WinUSB interface identity. Only getvar and bounded
download/upload framing are accepted; persistent device commands are rejected.
The sealed ace6_usb=1 launch profile lends [0xc2000000,0xc2400000) from the
already-owned 64 MiB low payload reservation. Firmware validates payload size
at most 32 MiB before lending that slice. The driver translates every DMA
buffer back to this owned physical range; CPU virtual pointers are never
submitted as DMA addresses. Native controller/descriptor/protocol tests use
different host virtual and target physical addresses and pass ASan/UBSan.

V49 returned before the desktop with an io_map/kmem_alloc panic on its first
1 MiB register mapping. Its 23,345-byte returned log was automatically exported;
the USB controller and DMA had not started. The pinned XNU source reserves an
8 MiB permanent io_submap. V50 narrows register coverage to eight exact pages
(32 KiB) and uses ml_io_map_unmappable/kernel_map for all new register and DMA
mappings. Binary branch inspection verifies that the USB thread no longer
calls the permanent mapping API. Thirty DMA, 53 real-controller-code/protocol
and 48 map-plan cases pass. V50 hardware then enumerated as ACE6XNU01 with
product ace6-xnu-usb and kernel-state=running. The 65,536-byte pattern's RAM
CRC32 was 71adf5a9 and complete host readback SHA256 was
ef761563ca32f26aa06df659889fe4d5cd1905f3aad46a8e5b19e4ec893cb7f2.
The exported uptime counter advanced from 92,589 to 94,008 ms during the check.

The user confirmed desktop swipes, Settings, both volume keys, lock/wake and
five-finger return. The raw return log reports USB started=1, 160601 polls,
248 events, RX=65536, TX=65536, quiet=1, pool pages=0 and errors=0. The low
workspace reservation remains loader-owned until reboot; zero pool pages means
all descriptor/transfer allocations were released, not that firmware pages were
freed. Buttons report 9511 samples and 19035 reads without failures, with
power=4/4, volume-up=5/5 and volume-down=5/5 down/up events. Touch reports 1085
accepted frames, 79 down and 79 up events, and one combined read/decode rejection.
The existing counter does not distinguish those two rejection paths; no visible
touch problem was reported, and the cause remains a follow-up item. Touch cleanup
flags are GPIO=1, AVDD=1 and RSC=1, with the prior VDDI-vote policy unchanged.

UEFI USB re-enumerated and exported 1,442,842 bytes, SHA256
f31c93375156f0ff464860e86b83c4eceabdd25cc3066e19c72d37e0c7bc0392,
with normal reason=0/esr=0 and no matched panic or early-exception marker.
V50 established the initial USB-capable functional baseline; V51/V52 results
are recorded above and the unchanged V48 image remains an interactive fallback. This qualifies a polled USB2 debug
RAM function with a 64 KiB cap, not an Apple USB stack, MTP/ADB, mass storage,
USB3, role switching, hotplug, deep suspend or long-run reliability. Source is
in usb/ and drivers/usb/; private attempts are under build-env/artifacts/v49/
and v50/.

`preflight.py` reads the unit's runtime FDT and its original `uefi.img`. Its
default inputs are outside this repository, in `../device-info/` and `../images/`.
It records the GIC, CPU MPIDRs, memory reservations and ELF load addresses in
`build/preflight.json`. With `--require-bootable` it currently exits 2: the
generic full-OS path remains unqualified; private diagnostic results are
tracked separately. The public reference trees are not treated as
proof that this firmware or kernel works on this unit.

Measured blockers:

- The reference loader reserves `[0xf0000000, 0xf4000000)`, overlapping this
  unit's `trust_ui_vm_region` at `[0xf3800000, 0xf7c00000)`. Recheck the actual
  UEFI memory map was captured, and the candidate layout below passed a separate
  allocation-only test. The common profile retains its original address;
  `HAKIOS_ACE6_EARLY` uses the measured RAM-only layout.
- The original UEFI ELF and XBL configuration agree on base `0xa7000000`.
  The native FD reservation is 4 MiB. The reference package's `0xa7100000`
  map and `Binaries/pagani/` paths cannot be copied as a working platform.
  The diagnostic package below uses the native geometry and no vendor binaries.
- The normal loader's platform auto-detection is unsuitable. The separate
  Ace 6 build profile selects SM8750 explicitly and has no QEMU fallback.
- CPU MPIDRs are `0, 0x100, ..., 0x500, 0x10000, 0x10100`; an eight-core handoff
  needs an explicit affinity table instead of the reference linear shift.
- No `logdump` partition was found on this unit. The Ace 6 early build uses
  resident RAM and the diagnostic console callback without partition lookup.

## Diagnostic EFI application

`uefi/probe.c` reports CPU identity, GOP and the UEFI memory-map snapshot through
the firmware console. It does not start XNU, access physical addresses directly,
call block I/O, or write NVRAM. It returns to the firmware when finished.

On Windows, build with `./devices/ace6/build-probe.ps1` from the repository root.
Use `-LlvmBin PATH` for another native LLVM installation. The local build uses
the portable llvm-mingw 20261104 release, SHA-256 of its downloaded archive:
`552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f`.

Output: `build/ace6-probe.efi`. It is an ARM64 EFI application, **not** an Android
boot image and cannot be passed directly to `fastboot boot`. It still needs an
independently qualified Ace 6 UEFI launch path. It has compiled and passed PE
header inspection; it has not run on hardware.

Static validation: `tools/hakios-device.py check ace6`,
`tools/hakios-config.py check`, and `devices/ace6/test-preflight.py` using Python 3.
The report and all build output are ignored by git. Keep runtime DTBs, original
partition images and vendor binaries outside the public device source.

References: [UniXNU-ace6](https://github.com/xiaoan919/UniXNU-ace6),
[Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium), and the
[SM8750 Hakios experiment for Xiaomi 15](https://github.com/superboyyy/hakios-arm64e-dada).
The latter uses a different XNU/userland generation; this port has not switched
to it or copied its drivers.

## Complete stage-1 diagnostic firmware

`uefi/files/ace6Pkg/` defines a separate, minimal SEC/DXE image. It contains
exactly six modules: SEC, DXE core, PCD, Arm CPU, SimpleFb and Ace6Diagnostic.
There is no BDS/OS boot manager, storage driver, USB stack or variable driver.
The diagnostic DXE entry prints through the framebuffer serial library, then
waits in WFI. Hardware keys are needed to restart; it cannot be controlled over
USB once it has started. It does not start XNU.

`stage-uefi.py` generates its memory table from the original XBL configuration.
The native DXE heap is clipped from `0x19ca0000` to `0x16ac3000`, using the
runtime RAM segment ending at `0xd4e23000`. Overlapping descriptors and overlap
with any runtime reserved-memory tuple are rejected before staging. Platform
initialization preserves the bootloader's display/IOMMU configuration.

The library defaults are generated from Mu-Silicium revision
`8471e47f5248ebbffc2e6196b683204163efe155`, with original notices retained,
without its normal component list or unused graphics DynamicEx PCD. No vendor
binary package is needed for this first diagnostic stage. The SEC component
explicitly binds `LzmaCustomDecompressLib` as a NULL library so its constructor
registers the guided-section decoder. The first hardware attempt omitted this
binding and stopped at `Decompress GetInfo Failed - Invalid Parameter`; the
second build includes it, with the generated constructor order checked.

`package-stage1.py` creates a private Android v4 RAM-boot image with a 112-byte
BootShim, the 4 MiB FD and this unit's runtime DTB. The shim's ARM64 image-size
field includes the shim itself. Verification checks the gzip roundtrip, exact
DTB, image/header padding, firmware-volume checksum and bounded AArch64 entry
branch. `test-stage1.py --workspace PATH` exercises nine actual-data regressions.

The second image reached DXE Core but did not run its drivers. A photo showed
four discovered-but-not-loaded drivers and the final missing-services assertion
in DxeMain.c. Its PcdDxe inherited DxePcdLib's dependency on the protocol it
must itself produce. The third image adds PcdDxe to a PCD-only `APRIORI DXE`
list, following the upstream bootstrap mechanism. No additional driver was added.

`verify-stage1-dispatch.py` decompresses the actual FD, checks its executable
inventory and APRIORI, then evaluates the emitted driver DEPEX using the
protocols provided by PCD, ArmCpuDxe and SimpleFbDxe. It rejects the second
image's missing APRIORI. This is a static check, not driver execution.
Run `test-stage1.py --workspace PATH --artifacts PATH --check-dispatch` to
include it in the regressions for the corrected image.

The third image passed ten regressions, including the actual FD's static
dispatch closure and packaging/layout checks.
Its independent section extraction also passed hash read-back verification.
`fastboot boot` accepted it and the user explicitly confirmed the full line
`=== HakiOS Ace 6 stage 1: DXE reached ===` and the following parameters.
The subsequent photo confirms GOP Success, framebuffer `0xfc800000`, size
`0xd96200`, 1272x2800 and stride 1272. GetMemoryMap succeeded with 1440 bytes,
48-byte descriptors and four free regions. No partitions were flashed or slots
changed. The
runtime DTB can contain device identity: keep the boot image private.

## Allocation test and first kernel build

`plan-handoff.py` validates a private transcription of the photo against the
runtime FDT, including RAM-bank boundaries and every reserved-memory range.
`test-plan-handoff.py --workspace PATH` exercises six regressions on these inputs.
The fourth diagnostic attempts simultaneous AllocateAddress claims for payload
`[0xc0000000, 0xc4000000)` (64 MiB) and an early-test kernel window
`[0xc4000000, 0xd4000000)` (256 MiB), then releases both. The user explicitly
confirmed its exact `Allocation coexistence PASS; no XNU executed.` result.

The minimal firmware exposes only about 360 MiB of free RAM. Its current
mapping is sufficient for early handoff work; the other physical RAM banks
are not yet advertised as conventional memory. It is insufficient for the
upstream large resident-root path, which needs more than 896 MiB before the
root image itself. An expanded, qualified map is needed for full userspace.

The Linux build used XNU `c54f35ca767986246321eb901baf8f5ff7923f6a`
(`xnu-8796.121.2`) plus this repository's patch, Clang 18.1.3, cctools ld64-609
and the Theos iPhoneOS16.5 SDK. Its actual MASTER.hakios contains an empty
HAKIOS_DRIVERS list. The upstream symbol-export checks still fail as described
in `tools/make-kernel.sh`; no unrelated failure was accepted in the final build.
A local Python virtual environment supplies the `python` command needed by
the LLDB macro packaging step.

The linked ARM64 Mach-O is 14,819,224 bytes, SHA-256
`069a909f8cfacb97bc11554bab6f6206597b9fce74b06c2916c0a3b30f949192`.
`inspect-kernel.py` validates its load commands, segment/file bounds and entry
point against the allocation-tested layout. It fits with the loader's static
data and 64 MiB working reserve, excluding a root RAM disk. At the candidate
physical base its entry would be `0xc741a4a8`. Seven regressions are in
`test-inspect-kernel.py --workspace PATH`. The Mach-O alone is not an Android
boot image. The Ace 6 launcher has since reached checkpoints 1 and 5 in private
RAM-boot images; full kernel initialization and an OS boot remain unqualified.

## Generated reconnaissance notes

Made by `tools/new-device.py` on 2026-11-07, from the file device-tree.dtb. Edit it as the port goes.

| What | Value |
|---|---|
| Board (the tree's `model`) | Qualcomm Technologies, Inc. Sun MTP,ktm-g_ti |
| Compatible | `qcom,sun-mtp qcom,sun qcom,sunp-mtp qcom,sunp qcom,mtp` |

## The SoC addresses

No reference tree to compare with (devices/redwood/prebuilt/device-tree.dtb is missing).

| Argument | Value | Against the reference |
|---|---|---|
| `soc_ipa_base` | `0x3e40000` |  |
| `soc_gsi_base` | `0x3e04000` |  |
| `soc_ipcc` | `0x406000` |  |
| `soc_aoss` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_rsc` | `0x16520000` |  |
| `soc_apps_smmu` | `0x15000000` |  |
| `soc_cmd_db` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_mpss_mem` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `modem_ipa_fw_at` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_smem` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_imem` | `0x14600000` |  |
| `soc_ipa_stream` | `0x4a0` |  |
| `soc_ipa_stream_uc` | `0x4a2` |  |
| `soc_pas_mpss` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_pas_ipa` | `0xf` |  |
| `soc_ipa_fw` | `ipa_fws` |  |

`soc.args` is what `tools/soc-args.py` read out of the tree; `pull-soc.sh` makes it again from the phone on
adb. The run scripts add it to the kernel command line. Where each argument comes from in the tree:
`devices/redwood/README.md`.

## What is this phone's own

The kernel, loader and user space know nothing about a phone: addresses, interrupts, rails and firmware
come from its tree and its Android. What is written for one phone is the list below. The head of each file
says where its numbers came from; that is the map of what to rewrite.

- [ ] **UEFI**: the firmware that starts the loader: devices/redwood/uefi/ is a port of Mu-Silicium; the vendor's drivers are extracted from your own phone (uefi/README.md)
- [ ] **Display, buttons, touch**: drivers/input/hakios.input.c, hakios.buttons.c, hakios.goodix.c (the reference phone's controller; another phone has another)
- [ ] **Storage**: hakios.ufs.c and hakios.ufshc.c (UFS); a phone with eMMC needs another driver
- [ ] **CPU clocks**: hakios.cpufreq.c
- [ ] **GPU**: Adreno830 backend with AdrenoMetal / metal2vulkan / Turnip; CPU backing qualified, active GPU still pending
- [ ] **Wi-Fi**: hakios.wifi.c, hakios.lx.c and wifi/lx/ (the WCN6750 radio of the reference phone)
- [ ] **Audio and battery**: hakios.adsp.c, hakios.audio.c, hakios.sound.c, hakios.speaker.c, hakios.mic.c, hakios.battery.c
- [ ] **Cellular**: hakios.mpss.c, hakios.qmi.c, hakios.nas.c, hakios.ipa.c, hakios.cell.c; soc.args carries the addresses, the IPA layout is for IPA 4.11 (docs/cellular.md)
- [ ] **Haptics and cameras**: hakios.haptic.c, hakios.camera.c

## Configuration

The kernel's settings are layered the way an Android kernel's are: the common kernel, the SoC's, this phone's
(`docs/configs.md`). Two short files make this phone a configuration:

    configs/ace6.config          CONFIG_DEVICE="ace6"   and whatever is true of this phone only
    configs/ace6_defconfig       #include common_defconfig
                                   #include <the SoC's fragment: sc7280.config for the SC7280 family>
                                   #include ace6.config

Then `make ace6_defconfig`. Turn on only what this phone has been shown to do; `tools/hakios-config.py check` says what the
choice needs.

The drivers are part of the configuration too (`docs/drivers-config.md`): every one is built unless a configuration leaves it out,
and the addresses, pins and rails in each are the reference phone's. Leave out in `configs/ace6.config` what has not been
ported to this phone yet (`# CONFIG_HAKIOS_GOODIX is not set`, ...; `configs/qemu_defconfig` leaves out all of them), and put
each one back when it has been made to work here. `tools/hakios-config.py show` lists what is built in.

## Firmware

Pulled from your own phone, never committed: `devices/redwood/pull-firmware.sh`, or
`pull-firmware-root.sh` where the firmware is readable by root only. Check with `make doctor`.

## Before you open a pull request

`tools/provenance-check.py` must pass: no vendor firmware, no UEFI drivers, no Apple files in the tree.

## The repository

A HakiOS device repository: what is true of this device and of no other. The kernel, the loader, the drivers and the tools are
the common repository's; the sm8750 family's facts are in `soc/`, carried with the device. How the three are put together:
[docs/porting/repositories.md](https://github.com/oosexgang/hakios-xnu-kernel/blob/main/docs/porting/repositories.md).

| File | What |
|---|---|
| `metal.args` | what `tools/metal-run.sh` gives this phone: its cores, its panel's rate, the threads that copy frames, the touch poll |
| `device.conf` | what the device is, and how far each part of it works: its page in the documentation is made from it |
| `configs/ace6_defconfig` | the common kernel, the SoC's fragment, this device's: `make ace6_defconfig` |
| `configs/ace6.config` | what is this device's own: the drivers built in, the arguments it needs |
| `soc/` | its SoC family's layer (sm8750): `soc.conf`, `configs/sm8750.config`, the SoC's drivers; carried here so that this one repository is all the device needs |
| `drivers/` | drivers of its own, if it needs any (`drivers/<subsystem>/conf`, as in the common repository) |

Every phone driver of the common repository is left out to begin with: their addresses and pins are the phone they were written
for. Put one back in `configs/ace6.config` when it has been made to work here, and say so in `device.conf`.

Check with `tools/hakios-device.py check ace6`.
