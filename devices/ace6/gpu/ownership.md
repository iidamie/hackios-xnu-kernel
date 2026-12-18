# Ace 6 GPU resource integration

This is an integration plan grounded in the existing sources, not proof that
the GPU owns these resources. V73 prepares firmware and vote tables only.
No GPU power, SCM, SMMU configuration, firmware load or DMA occurs there.

| Resource | Current users and required integration |
| --- | --- |
| Command DB, 0x81C60000 / 0x20000 | Read-only GPU snapshot, touch and ADSP parsers. Preserve aligned 32-bit reads and matching mapping attributes; no parser writes. |
| SMEM, 0x81D00000 / 0x200000 | GPU guarded Device mapping versus ADSP observer's WC alias. GPU input reads require ace6_adsp_observe=0; broader concurrent observation requires a consolidated mapping. |
| APPS RSC DRV2, 0x16520000 | Touch and ADSP serialize transactions with hakios_rsc_lock. Upstream Sm8750Rpmh uses a separate weak lock word. That word alone does not serialize against existing Ace 6 consumers: every future GPU host-vote transaction must also use the common thread-context lock. Preserve inherited TCS configuration and other clients' votes. |
| GCC, 0x100000 | Shared with USB and touch. GPU power operations may change only explicitly owned GPU branch/reset fields; no blanket controller restore. |
| GPUCC / GMU / GPU windows | Not accessed by V73. Before power/SCM, define ordered partial-stage cleanup and record inherited state. A successful table build conveys no register ownership. |
| GPU SMMU streams 0, 1, 5; preferred CB0/CB2 | Board preferences only. Require a fresh survey, explicit stream/bank ownership and DMA quiescence before claiming/restoring them. USB uses its own controller/context path and must remain functional for recovery. |
| IRQ 332 | V72 qualified level/edge software pulses, public detach and original-state restore. GPU-origin interrupt delivery and affinity control remain unqualified. Other IRQs need their own source/ownership checks. |
| QFPROM page 0x221C8000, offset 0x138 | V73 optional aligned speed-bin read only. No fuse writes or programming operation exists. Failure retains the common-table fallback; nonzero data is not a success gate. |
| ZAP reserved range 0x9B09A000 / 0x2000 | Firmware hash and host MDT/load-span checks only. No writes or PAS calls in V73. Future authentication must use this device's hash and an owned metadata/load span. |
| Framebuffer / display | Existing firmware scanout remains the consumer. GPU rendering, scanout ownership and display shutdown are separate milestones. |

Before enabling active GPU hardware, the return path must stop new work,
drain workers, mask device sources, stop GMU/CP and outstanding bus traffic
with bounded timeouts, quiesce DMA, disable/detach IRQs, terminate and restore
owned SMMU state, then release backing and restore only owned power/clock
state. Failure must retain affected ownership and block return rather than
free live DMA memory. Shared rail votes cannot be dropped while another
consumer still depends on them.

The current GPU diagnostic return guard checks SPI ownership before stopping
USB, buttons and touch. That guard is not a replacement for active GPU
shutdown; V73 never starts those active resources.

## Common RPMh adapter

The optional ACE6_GPU_RPMH profile changes only the definition name of the
packaged upstream WriteActive routine, making that raw entry private. Its
transaction body remains unchanged. Public WriteActive, Send, HostRails,
HostCn0, HostDdr and the GMU direct WriteActive caller all enter the common
adapter. Both the common hakios_rsc_lock and the upstream DRV2 lock are used,
in that order. IRQ/interrupts-disabled callers are refused; common-lock
contention is bounded and performs no register I/O before acquiring the lock.

An exclusive transaction journals each writable configuration field before
its first modification. Access is restricted to the declared layout and
three ACTIVE TCSes, their command slots and shared IRQ registers. W1C/status
fields are never replayed. Once the selected TCS is idle, untriggered, disabled
and nonpending, the adapter restores the original command configuration and
its owned IRQ-enable bit while preserving current unrelated bits. A failed
or incomplete restore retains its journal, quarantines further GPU votes and
blocks loader return. A timed-out triggered TCS is not cleared or reused.
The common mutex is released so other existing users can inspect/skip the
occupied TCS. There is no automatic late replay against a possibly reused
slot and no exported reset that discards quarantined state.

Both timed and five-finger return close RPMh admission before stopping USB
and input; in-flight work, diagnostic workers or quarantine prevent return.
The common adapter has no CPU-count restrictions and does not allocate.

These register operations do not undo effective HLOS rail/bandwidth votes.
Those shared, write-only requests cannot be inferred from the command slots;
GPU power shutdown and shared-vote policy remain separate prerequisites.
V74 exercises the real mutex and original transaction against a RAM register
model, including real kernel-thread contention. It maps no physical RSC
registers and issues no hardware vote. Physical transaction/restoration and
active GPU shutdown are not qualified by a RAM-model pass.

## Read-only controller survey

ACE6_GPU_POWER_SURVEY holds a registered RPMh background admission while
performing its synchronous survey, so both return paths wait for its maps
and common lock to be released. RSC reads hold hakios_rsc_lock and inspect
version/configuration first. Only supported layouts with bounded NTCS/NCMD
allow reading the three ACTIVE TCSes and command slots. Unknown versions
remain raw observations; sleep/wake TCSes and W1C registers are excluded.
An idle-candidate snapshot is not a lease or proof of future ownership.

GCC observations cover its GPU AHB/interconnect branches, GPLL0 and the
shared vote word. GPUCC configuration registers are read only if inherited
GCC GPU_CFG_AHB enable bit 0 was observed. CLK_OFF is recorded without
gating access: this critical hwcg branch is not judged by HALT status in
the pinned power source. Missing enable or an all-ones value causes a
documented skip. No clock enable is written. The interface exposes map,
unmap and allowlisted reads, with no write or SMC operation.

The GPUCC subset lies inside the broad overlapping DT GMU reg window; these
reads are specifically clock-controller registers, not GMU execution/TCM,
GPU-core, CX_MISC or SMMU registers. Future power stages must honor the
additional clock/rail prerequisites for those execution windows.

Before activating the upstream power helper, adapt its GPLL0 vote locking:
the pinned gcc_gpll0_vote() currently proceeds with its update if its weak
lock cannot be obtained. That fail-open behavior is not acceptable for
Ace 6 shared-register ownership. It has not been enabled in this port.
Power-off also intentionally leaves critical branches enabled and never
revokes HLOS rail votes. It is not bit-for-bit restoration of arbitrary
inherited controller state, nor a proven cleanup for every partial stage.
Its GPLL0 off step requests zero for both bits 15/16 unconditionally;
an Ace 6 temporary session must instead preserve preexisting set bits and
release only votes it actually acquired. A readback does not identify the
owner of an inherited bit, and a cold-power-off sequence is not a safe
replacement for that ownership record.

## Owned shared-clock and physical rail profiles

V77 replaces the packaged power helper's GPLL0 RMW with an owned service.
Acquisition requires the common weak vote lock; contention never falls
through to register access. The lease records newly added and borrowed
bits separately, releases only newly added bits and preserves unrelated
current fields. Lock loss, failed writes or failed readback retain the
lease and block return. The physical acquire/release and full mapping
release were qualified; this is not qualification of PowerOn or PowerOff.

V78 uses the existing common RSC adapter for one physical MX/CX
request at the maxima of the fresh command database. Effective HLOS votes
are explicitly retained until hardware reset. The diagnostic does not
claim to restore the inherited HLOS vote: TCS configuration restoration
and request completion are distinct from regulator readback. A TCS left
triggered or quarantined keeps its mapping and background admission,
preventing timed and five-finger return. No extra CPU-count gate is added.

V78 qualified one completed physical transaction, restoration of all ten
journal entries and release of both mappings. No quarantine or denied
access occurred. Requests were retained on return and Android Root, slot a,
ADSP and PMIC were verified after hardware reset. Evidence is
build-env/artifacts/gpu-host-rails-integration-v1/result.json. This does not
qualify effective-voltage readback, rail-vote revocation or active GPU
power-off; partial-stage clock/domain ownership is the next prerequisite.

## CX-only request ownership (V79)

The CX lease can write only GPUCC GDSCR +0x9080 request/timing fields in
mask 0x00FFF807. It cannot write reset, PLL, RCG or branch registers. It
requires confirmed retained MX/CX requests and fresh inherited AHB/reset/
PLL prerequisites. An inherited on request is borrowed unchanged. For an
off request, changed bits are journaled before the first write; cleanup
restores those bits using a masked merge with current unrelated state.

Both clock return guards include the CX phase. Phase 1 holds a request,
phase 3 serializes an operation and phase 2 quarantines failed cleanup.
Closure prevents new acquisition while still allowing the original owner
to release. Incomplete restoration keeps the mapping and RPMh background
admission. Effective power-down is not a return gate for a votable domain;
restored request bits and an elapsed 500-us delay are distinct from a
measurement that every other voter dropped CX.

V79 hardware acquired request mask 0x7001 and restored it with two masked
GDSCR writes. PWR_ON was observed on the third poll, and the final
CFG_GDSCR also reported POWER_DOWN_COMPLETE. No quarantine or denied
access occurred; both configuration mappings and background admission
were released. Android Root, slot a, ADSP and PMIC were verified after
reset. Evidence: build-env/artifacts/gpu-cx-domain-integration-v1/result.json.
This does not qualify arbitrary active-GPU power-off: the next clock
substage must own PLL/RCG state and preserve inherited critical branches
before executing any GMU or GPU work.

## Full clock ownership adapter (V80)

The pinned power helper body remains unchanged except for the existing
owned GPLL0 hook. Its I/O enters a clock-specific snapshot/restore adapter.
Only the enumerated PLL, RCG and branch request fields can be written;
resets and CX GDSCR are excluded from its physical writer. The verified
CX lease owns GDSCR until every clock request is released or restored.

Both roots must positively latch XO with forced-root OFF clear before a
source can be stopped. The helper's park warnings alone cannot authorize
source release. A failed park retains PLL/GPLL0 and CX; partial-stage
cleanup never frees the mappings under such a retained source.

Borrowed branches remain requested. Critical enables remain requested even
if newly added; this is an explicit reset-lifetime policy, not a claim of
bit-for-bit whole-controller rollback. The 22 other snapshot fields have
masked verification after cold PLL and XO-policy restoration. Return guards
cover the clock-tree lease as well as GPLL0 and CX. Quarantine admits no
replay; failed restoration requires hardware reset.

V80 qualified the complete clock request cycle on the phone: both XO park
bits were recorded before source release, 22 noncritical fields verified,
both mappings released and the outer CX request restored. Borrowed branch
mask 0x0D600000 was preserved; critical-request mask 0x4000 was intentionally
retained until reset. Off warnings 0x9 reflect the borrowed CXO and still-
leased CX domain; neither was treated as a required physical-off gate.
No quarantine or denied access occurred. Full returned log and Android
restoration proof are in
build-env/artifacts/gpu-clock-tree-integration-v1/result.json. Active GMU/
GPU shutdown and DMA quiescence remain unqualified: this cycle loaded no
GMU firmware, configured no GPU SMMU and submitted no GPU command.

## SCM session and SMMU observations (V81, 2026-11-11)

The new restricted SCM client uses the pinned transport under a mutex
without changing CPU-count policy. INTERRUPTED arguments/A6 sessions and
WAITQ call contexts are tracked before each real instruction. An unfinished
secure session is not a recoverable clock-off condition: both return guards
retain its gate and the caller keeps clocks/CX/mappings until hardware reset.
The profile uses polled WAITQ, no SPI ownership, and excludes concurrent
legacy ADSP SCM profiles. Broader sharing needs one common SCM coordinator.

GPU_INIT_REGS secure settings are reset-lifetime state, not register journal
rollback. Only its terminal completion permits the read-only SMMU survey.
The survey's stream and context snapshots are observations, not leases or
proof that all engines were frozen. A later claim must recheck ownership
and establish context/TLB teardown before any DMA backing is freed.

V81 completed GPU_INIT_REGS(9) with x0=0 on the first instruction, then
released its isolated SCM session after six total instructions. No WAITQ
resume or interrupt was exercised. The reported two queues and INTID 994
are capability observations only; the diagnostic attaches no WAITQ IRQ.

The survey read all 24 stream groups and 21 context banks, using 327 reads
and no writes. Its mapping was released (one map/one release), with zero
retained mappings or errors. Zero valid SMRs in that snapshot do not grant
future ownership. Raw bank values, including ACTLR, were not used as gates
or interpreted as effective policy. No faults were cleared, streams claimed,
contexts programmed, PAS images authenticated or CP apertures granted.

Clock/CX restoration, eight-core return, USB DMA cleanup and full log export
passed. Android, Root, original slot a and stock ADSP/PMIC state were verified
after reset. Evidence and source seals:
build-env/artifacts/gpu-security-integration-v1/result.json and
build-env/artifacts/v81/source-delta-review.json. GPU DMA and active GMU/GPU
shutdown remain unqualified; V81 issued no GPU submission.

## Isolated context diagnostic (V82, 2026-11-11)

The context gate is separate from the SCM session and is included in both
return guards. Only CB0/CB2 configuration, their 64-bit root writes and
their ASID/TLBSYNC operations are writable. SMR/S2CR, global control,
ACTLR, FSR and other banks are excluded. Fresh route scans and USFCFG
faulting precede every mutation phase; stream routes stay unchanged.

The diagnostic leaves both banks disabled with zero roots after a clean
cycle; it does not replay unowned random boot context values. Any
uncertainty after the first attempted write retains all backing and
prevents clock teardown/loader return. Real native16 backing also blocks
return independently of the bank gate. Hardware table walks and DMA
ownership remain unqualified until a later routed-master test.

V82 completed both bank cycles, with four completed TLB synchronizations,
verified zero roots and release of all four backing allocations. There
were 617 reads, 26 32-bit writes, eight 64-bit writes and one map/release,
with no denial, quarantine or retained resource. ACTLR=3 and FSR=0x400
are preserved raw observations. No stream or fault register was written.
Eight-core shutdown, touch/USB cleanup and returned-log export passed.
Android, Root, slot a and stock ADSP/PMIC state were verified after reset.
Evidence: build-env/artifacts/gpu-smmu-context-integration-v1/result.json.

## Stream lease diagnostic (V83, 2026-11-11)

The independent stream gate holds three exact legacy SID/slot leases
through FAULT claim, translation readback, FAULT and detach. It excludes
reserved slot 2 and checks the complete reported group range. A target
slot taken by even a nonconflicting foreign SID is refused before writes.
The cold diagnostic requires CM3 reset asserted and GX POWER_ON clear,
observed through read-only control mappings while clocks/CX are held.

Detach restores original invalid SMRs and leaves selected S2CRs in known
FAULT state until reset. It does not claim restoration of original S2CRs.
USFCFG remains fault-on-unmatched. A touched uncertain route blocks both
return paths and all resource release; a zero-write preflight refusal
allows the already-verified context cycle to clean up normally. No GPU
engine is started and no device DMA completion is inferred from readback.

V83 completed all three routes: slots 0/3/1, SID0/1/5, CB0/0/2. Claims
read back FAULT, live routes read 0x300/0x300/0x302, and final SMRs were
their original invalid values with S2CR=0x20300. This qualifies bounded
route programming and detach, not actual requests from those masters.
Six cold observations read CM3 reset=1 and GX GDSCR=0. All control/SMMU
maps and backing were released after verified context/TLB/root teardown.

Android, Root, original slot a and stock ADSP/PMIC services were verified
after reset. Evidence: build-env/artifacts/gpu-smmu-stream-integration-v1/result.json.
The result explicitly records the truncated summary-tail label; complete
individual route snapshots prove retained FAULT state. Original S2CR
restoration, device table walks, DMA and active GPU/GMU shutdown remain
unqualified. No GPU command or GMU firmware was executed in this cycle.

## GMU staging lease (V84, 2026-11-11)

Mode 7 stages the pinned GMU image while CM3 reset stays asserted and GX
POWER_ON stays clear. After the stream cycle has detached all three routes,
contexts and backing remain held until staging finishes. It introduces no
reset, control, HFI doorbell or firmware-execution write interface.

The private image view is produced by the unchanged pinned validator,
parser and pure planner. Seven bounded regions use real native16 backing;
native4K tables map 130 leaves from a 64 KiB table pool. The full 0x84000
data backing is initialized and checked, including unused zero padding.
The narrow TCM write gate admits only the exact current firmware word
at the corresponding exact ITCM/DTCM address. Every word is read back.

The staging phase uses an independent atomic lease included in both return
guards and the control-map close gate. Any uncertain post-write outcome
quarantines it and retains all context, backing, mappings and clocks. A
zero-write refusal can clean up only through the existing proven context
and stream paths. Successful staging closes its TCM map before context
disable, TLB sync, root clearing and backing release.

V84 verified 139 TCM words, including all three firmware versions, and
540,672 DDR/backing bytes. Five cold checks during staging and six during
stream cycling observed reset=1 and GX GDSCR=0 through 22 reads. TCM
maps/releases were 1/1; master maps/releases were 2/2. Both context roots
were cleared and all backing released, without quarantine or denied I/O.

The complete short stream tail is preserved as independent last-read and
last-comparison observations. A scan after comparison may change last/got
without changing expected; complete per-route FAULT/detach snapshots and
zero lifecycle errors remain the qualification criteria.

Eight-core return, USB DMA cleanup and log export passed. Android, Root,
original slot a and stock ADSP/PMIC services were verified after reset.
Evidence: build-env/artifacts/gpu-gmu-staging-integration-v1/result.json.
CM3 remained in reset throughout; firmware execution, real device table
walks, GPU DMA, active GMU shutdown and Metal acceleration are unqualified.

## Bounded boot attempt (V85, 2026-11-11)

The new boot lease holds routes, contexts, backing and clocks across
firmware/HFI-control startup and stop. Reset, GBIF halt, TCS idle and RSCC
sleep/sequencer proof precede memory acquisition; context/root/backing
teardown precedes control-map closure. An all-ones status read cannot
satisfy a completion bit. Unproven stop retains resources and blocks return.

V85 reached a responsive desktop and passed runtime USB readback, but did
not automatically return. GCC ownership remained held. Existing runtime
USB queries expose no detailed GMU state, so neither firmware execution
nor its stop is qualified and the exact blocking lease is unknown.
The next diagnostic needs saved-state GMU/stream/context USB snapshots.
No guard was bypassed and no uncertain register operation was retried.

Runtime evidence is build-env/artifacts/v85/blocked-result.json. After
physical reset, Android, Root, slot a and ADSP/PMIC were verified in
build-env/artifacts/v85/android-restored.json. V84's staging result and
V66/V64 rollback artifacts remain the qualified baselines.

## Saved-state diagnostic (V86, 2026-11-11)

Runtime USB can now read twelve bounded saved-state pages without MMIO or
any cleanup side effect. Each field is loaded atomically; the collection
is best-effort and is never a cleanup decision. Two stable samples locate
the retained state at GMU stop step 46, the RSCC sleep handshake.

Firmware init=0x100 and HFI ready=1 were observed. Reset=1, GBIF ACK=3
and the first TCS idle mask=0x3ff precede the failed sleep wait. Its last
status read was 0x6 at 0x3d50010, without bit16. Post-sleep sequencer/GX
checks and memory acquisition were not reached; their initialized fields
must not be interpreted as completed observations. All routes, contexts,
backing and clocks remained retained under the existing guards.

No shutdown gate was weakened. Complete GMU stop and GPU submission
remain unqualified. Android, Root, slot a and ADSP/PMIC were verified
after physical reset. Evidence: build-env/artifacts/v86/final-diagnosis.json.

## RSCC timeout ownership observations (V87, 2026-11-11)

Extra reads run only in the resource-owning thread while all controller
maps, streams, contexts, backing and clocks remain held. They do not add
control-register writes or change polling masks, timeouts or cleanup gates.
The primary failing offset/value are restored after the diagnostic reads.
USB reads only the saved words; validity bits distinguish unavailable
observations from initialized fields. No failed wait is retried.

Both stable hardware snapshots show validity mask 0x3f: request/ACK=1/1
immediately after the request and after timeout, sequencer-busy=1 and
GX GDSCR=0. The wait ended after 100,012 us with RSC status=0x6.
This does not prove complete RSCC sleep or quiescence of all retained
resources. Stop, route/context teardown and backing release remain blocked.

Desktop/touch/battery were normal. Android, Root, slot a and ADSP/PMIC
were verified after physical reset. Evidence:
build-env/artifacts/v87/final-diagnosis.json. No persistent command or slot
change was issued, and the qualified V84 and V66/V64 baselines are intact.

## Post-timeout platform observations (V88, 2026-11-11)

The existing owner thread reads ten TCS status words and six GPUCC status/
request words only after the RSCC wait fails. GPUCC is the fifth diagnostic
map; all closure loops and the success map-count check cover it. No GPUCC
write is added to the allowlist. Failed observations clear validity bits,
retain leases and preserve the original timeout address/value.

V88 showed valid mask 0xffff, ten TCS statuses of 1, XO/HUB requests
0x08000001 and the raw CX/AHB observations recorded in the GPU README.
The sequence still reported busy=1, request/ACK=1/1 and status=0x6.
No sleep or quiescence gate was relaxed; routes, contexts, backing and
clocks remained retained. Outstanding activity outside these ten sampled
TCSs and the dedicated PDC/AOP handshake remain unresolved.

Evidence: build-env/artifacts/v88/diagnostic-result.json. After physical
reset, Android, Root, original slot a and ADSP/PMIC were verified in
build-env/artifacts/v88/android-restored.json. The final diagnosis remains
explicitly unqualified for complete GMU stop or GPU submission.

## Sleep-order counterexample (V89, started 2026-11-11)

The diagnostic moved only the GBIF arbiter-halt operation and its ACK poll
after RSCC sleep, matching their relative order in the pinned normal
slumber path. Write values, allowlist, polling masks/timeouts and every
final quiescence gate remained intact. The later halt is not performed
when sleep fails; all routes, contexts, backing and clocks remain held.

The hardware wait still timed out with status 0x6, request/ACK=1/1 and
sequencer-busy=1. All ten sampled TCSs were idle. The saved halt-ACK value
of zero was not a hardware observation because that step was not reached.
This order-only experiment is not a qualified fix or a new rollback baseline.

HFI control-ready must not be confused with the full protocol initialized
by the pinned A830Hfi startup. The missing table/message exchange is a
confirmed scope gap, while its relation to the RSCC timeout remains a
hypothesis. Complete that lifecycle audit before changing shared power
sequencer state or weakening any return protection.

Android, Root, slot a and ADSP/PMIC were verified after physical reset.
Evidence: build-env/artifacts/v89/final-diagnosis.json.

## Full HFI protocol and next stop gate (V90, 2026-11-12)

The unchanged pinned MIT A830Hfi transport now runs through one owning
diagnostic thread in mode 9. The full native16 GMU data backing is made
write-combined before device pins; HFI is initialized while CM3 is reset.
Only the HFI doorbell and MSGQ/DBGQ clear writes are added to the mode-9
allowlist. No OOB, frequency/bus vote, GX/CP submission or Metal publication
is issued. Both return guards independently include the HFI lifecycle.

On this Ace 6, V90 observed PERF TABLE, BW TABLE, IFPC-off, CORE_FW_START
and START acknowledged successfully: sent=5, matched ACKs=5, raw ACKs=5,
stale ACKs=0, all five statuses=0, no I/O fault or timeout. Runtime USB
also passed a complete 64 KiB SHA-256 readback. The user confirmed normal
desktop, touch and battery display; no manual button sequence was tested.

The RSCC sleep poll completed in 119 us (RSC status 0x10006), advancing
past V89 step 46. This does not establish which of the HFI protocol/cache
changes caused the difference. Stop then failed at step 47: sequencer
busy remained 1 at physical 0x3d50404. CM3 reset read 1, GBIF halt ACK read
3 and the previous TCS scan was 0x3ff. The later GX read and post-timeout
platform snapshots were not reached; their initialized zeros are not
hardware observations. No completion gate was relaxed. Routes, contexts,
backing and clocks remained quarantined until physical reset; full GMU
stop, normal return cleanup, GPU submission and Metal remain unqualified.

Host evidence: 139433 upstream HFI checks, actual bridge/native16 WC
integration with 45 I/O faults and malformed/timeout/stale ACK cases,
390 boot operation faults plus mode9 stop guards, 26 saved-only query
pages and 33 evidence-parser controls (ASan+UBSan where native). All 17
GPU support sources compiled as real ARM64/iOS16 kernel objects with zero
compiler warnings. These model and compile results are separate from the
hardware observations above.

After physical reset, Android boot completion, Root, original slot a,
ADSP running and PMIC binding were verified. Evidence:
build-env/artifacts/v90/runtime-gmu-query.json, diagnostic-result.json,
final-diagnosis.json and android-restored.json. The V66 image, V64 kernel
and frozen native ABI remain unchanged. Next: audit the sequencer-busy
indication and remaining stop prerequisites before OOB/GX/CP work.

## State-specific RSCC cycle and complete GMU return (V91, 2026-11-12)

The pinned MIT A830Gmu implementation waits for SEQ_BUSY=0 during wake;
its sleep sequence waits for RSC_STATUS0.SLEEP_DONE. The Ace6 diagnostic
had additionally required wake-style SEQ_BUSY=0 after sleep. V91 mode 10
corrects that state mismatch while modes 8/9 retain their prior behavior.
It adds a bounded wake and second sleep with CM3 reset held: only exact
RSCC_CONTROL_REQ wake/sleep/restore writes are authorized. No sequencer
or PDC programming, OOB, GPU frequency vote, CP work or publication is added.

On this Ace 6, the first sleep SEQ_BUSY read 1, wake ACK read 3, awake
SEQ_BUSY read 0 and wake RSC status read 0. Wake took 121 us. Resleep took
119 us and reported 0x10006; final SEQ_BUSY read 1, final RSC status
0x10006 and CM3 reset 1. Thus the observed sleep/wake/sleep sequence was
1/0/1, with SLEEP_DONE clearing on wake. The sleep-side sequence value is
an observation, not a zero gate. Final reset, GBIF ACK 3, all ten TCSs
idle (0x3ff), GX POWER_ON clear and SLEEP_DONE remained required.

The five HFI initialization messages again returned status 0 (5 sent,
5 matched ACKs, no stale ACK, I/O error or timeout). The HFI object stopped,
all three stream routes detached, both contexts disabled and roots cleared,
native16 backing released, and all five boot maps closed. Unmapped padding
was checked over 8192 bytes. No quarantine or denied access remained.

The automatic 45-second return completed normally. All eight CPUs had
timer/IPI evidence, all seven secondary CPUs were confirmed off, and the
touch and USB cleanup checks passed with zero retained USB pages. Runtime
USB had passed a complete 64 KiB SHA-256 readback. The user confirmed normal
desktop, touch and battery display; no manual button sequence was tested.

Host evidence is separate: 454 cycle operation faults (226 retained, 228
clean), nine stuck/all-ones states, unchanged 390 legacy fault outcomes,
30 saved-only query pages, and two positive/46 negative parser controls.
Native tests used ASan+UBSan. All 17 GPU support sources compiled as actual
ARM64/iOS16.5 kernel objects with zero compiler warnings; only the generated
GPU clock object changed relative to V90. HFI/cache and board vote paths
were unchanged. The V90 source archive contains 152 sealed inputs.

Evidence: build-env/artifacts/v91/hardware-review.json, runtime-gmu-query.json
and returned-log.txt. GPU submission, general GPU DMA, GPU-origin interrupts
and Metal acceleration remain unqualified. Next: bounded vote/OOB/GX power
tests, then ZAP/CP and fenced GPU writes before AdrenoMetal/metal2vulkan/Turnip
rendering. The V66/V64 rollback and frozen native ABI remain unchanged.

## V92: board-selected initial HFI vote and full return (2026-11-12)

RAM-only hardware qualification on PLQ110 added one M9 vote through the
unchanged pinned A830Hfi::start body. The selected table supplied level 1,
DDR bus index 2 and nominal 160000 kHz. The sixth command was header
0x0060041e, payload {1,1,2}. Six sent/matched ACKs all had status 0; there
were no stale ACKs, timeouts, I/O failures or retained locks. This qualifies
the request/ACK path, not a measured GPU frequency or rendering performance.

The V91 control, stop and register allowlist bodies remained byte-identical
apart from the explanatory header comment. Sleep/wake/resleep observed
SEQ_BUSY 1/0/1, wake ACK 3 and final RSC status 0x10006. Wake and resleep
each took 121 us. CM3 ended in reset, GX POWER_ON was clear, GBIF ACK was 3
and all ten TCSs were idle (0x3ff). No OOB or direct host GX request was made.

Three streams detached, both context roots cleared, native16 backing and
all five boot maps released, active maps/memory returned to zero, and the
8192-byte unmapped padding check passed. Automatic return, seven secondary
CPU shutdowns, touch cleanup and USB cleanup passed, with zero USB pages
retained. Runtime USB passed full 64 KiB SHA-256 readback. The user confirmed
desktop/touch/battery display; manual keys were not tested this run. Android,
Root, original slot a, ADSP running and PMIC binding were verified after return.

Host tests used native ASan+UBSan: the pinned upstream HFI suite passed
139433 checks, legacy/six-ACK bridges passed 45/54 I/O fault injections and
12 malformed-table controls before I/O. A second synthetic RPMh resource
profile passed the same bridge/fault controls. Existing 390 boot and 454
cycle fault outcomes remained unchanged; 32 saved-only query pages and
three positive/62 negative parser controls passed. All 17 GPU support
objects compiled with zero compiler warnings. Clock, memory-probe, S0-probe
and S0-votes generated sources changed; common platform/return sources did not.

The prelaunch parser incorrectly fixed packed ARC/dependency metadata to
one synthetic fixture (0x320302/0xffffc3ff). Hardware reported
0x320201/0xffffc2ff; the alternate resource model reported
0x320102/0xffffc2ff. These indices depend on the parsed RPMh resources.
The original parser/proof and original log remain sealed. The supplemental
parser retains exact M9 header, level/bus, six ACKs and cleanup gates,
checks the corner/index/dependency encoding bounds, and records actual
packed words. CMD_DB indices were not independently exported this run.
The running binary and native ABI were unchanged by this parser correction.

Evidence: build-env/artifacts/v92/hardware-review.json,
parser-supplement-review.json, runtime-gmu-query.json, returned-log.txt and
final-result.json. V91 has 150 sealed pre-edit inputs. V66/V64 rollback
pointers remain unchanged. No partition writes, flash, erase or slot change.
Next: bind OOB/GX power-on to a tested bounded GX shutdown path, then
ZAP/CP, fenced GPU writes and AdrenoMetal/metal2vulkan/Turnip rendering.
GPU submissions, general GPU DMA, GPU-origin IRQs and Metal acceleration
remain unqualified.


## OOB/GX preparation: software only (2026-11-12)

GxPowerLease.h adds an unbound diagnostic OOB/GX state machine. It removes
stale GPU ACKs before issuing a request, confirms a fresh ACK and GX-on
status, then clears the OOB request. Stop requires a caller-proven CM3
reset/GBIF/TCS quiet state, shared rail retention and GDSCR collapse, with
bounded CFG power-down, GDSCR POWER_ON-clear and GFX-off proofs. Uncertain
operations quarantine permanently; return remains blocked through mapping
closure. The callback contract still needs binding to the existing kernel
stop and common RPMh journal before any physical request is authorized.

GxRailPlan.h prepares top-level gfx/gmxc shared requests, memory first, with
no off request. Requests stay effective until hardware reset because their
inherited HLOS votes are unreadable. This is an intentional diagnostic
departure from the pinned reference's temporary lowest-level vote. Empty
or all-zero gmxc entries are treated as absent; malformed resources and
MX/CX/address aliases are refused. No physical request was issued.

Native ASan+UBSan tests passed: two ACK-residue profiles, 66 operation
faults permanently quarantined, 18 per-read all-ones cases, seven silent
set/ACK/collapse write losses, ten stuck/readiness cases and 13 malformed
rail/alias controls. Posted OOB-clear loss is not independently detectable
in this isolated model and is not claimed qualified; integrated CM3/GX
shutdown proof remains mandatory. Both helpers compile under the actual
ARM64/iOS16.5 kernel recipe with zero warnings, but are not linked or booted.
The v2 failed dummy-gmxc test is retained; v3 fixes it, v4 adds read/write
loss controls. V92's 172-input archive, running sources, native ABI and
V66/V64 rollback remain unchanged. Android/Root/slot a/ADSP/PMIC verified.

Evidence: build-env/artifacts/gpu-gx-host-v4/result.json and
build-env/artifacts/gpu-gx-preparation-v1/result.json.
Next: bind common RPMh background admission/mapping lifetime, the new lease
to both return guards, CM3-reset/GBIF/TCS stop gates and the widened 8-byte
GX GDSCR/CFG mapping; test the combined path before a new RAM-only boot.

## V93 integration build: OOB/GX, hardware pending (2026-11-12)

Mode12 now binds the OOB/GX lease to the actual GMU engine, common RPMh
mutex/journal, both return guards and an 8-byte logical GDSCR/CFG window.
The sequence is HFI six-ACK readiness, OOB request/fresh ACK/GX-on, OOB
clear, CM3 reset, TCS idle, GBIF arbiter halt, retained top gfx/gmxc vote,
GX collapse and strict off proofs. It then releases that arbiter request
before the previously qualified RSCC sleep/wake/resleep, reclaims it for
final teardown, detaches streams/roots, frees native backing, closes boot
maps and publishes GX/GMU return-safe states. Uncertain OOB, rail, collapse,
halt release or mapping closure retains ownership and blocks return.

The real quiet/readiness/dispatcher adapters ran against the host GMU/RSCC
engine under native ASan+UBSan: 566 operation faults, 338 retained and 228
clean, with original 390 boot and 454 cycle outcomes preserved. The actual
GX rail callback used the real common RPMh journal in 12 layout/slot/dummy
profiles. Timeout/partial/restore errors retain mappings and background
admission; failed unmap also blocks return; repeats and aliases are refused.
Six saved-only GX pages (36..41) export fresh ACK, power/off and lease
state; all 38 query routes and seven bounds controls passed.

V93-R2 linked 17 actual ARM64/iOS16.5 support objects with zero compiler
warnings. Only GPU clock and RPMh-probe generated sources changed versus
V92; common input/return/platform code stayed unchanged. R1 was an unbooted
intermediate; its exact 17 generated sources are separately archived.
The prior unbound preparation inputs are archived, including the original
GX header reconstructed by removing only the fresh-ACK telemetry field and
assignment and verifying its sealed original SHA-256.

No V93 loader has been enabled or booted. These are software-model and
target-compilation results, not physical OOB/GX qualification. Next: build
the mode12 RAM-only image, review/seal its new query and control policy,
prepare strict hardware parsers, then test fresh ACK, GX-on/off and full
cleanup on the phone. V92 remains the latest hardware-qualified stage;
GPU submissions, GPU-origin IRQs and Metal acceleration remain unqualified.
Evidence: build-env/artifacts/gpu-gx-integration-v93/result.json.

## V93-R2 physical OOB/GX on/off and full return (2026-11-12)

The mode12 RAM-only boot qualified a fresh GPU OOB ACK (0x80000000)
in 48 us and GX-on confirmation in 1 us. After CM3 reset,
TCS idle and GBIF halt, the common-journal gfx/gmxc requests completed and
were retained until reset. GDSCR collapse completed in 17 us:
GDSCR 0xf8223800 -> 0x223801, CFG
0x4088000, GFX status 0x3. These are power/handshake
measurements; no GPU clock frequency or rendering performance was measured.
The requests were 0x300d0 level 15, 0x30050 level 15
in memory-before-gfx order. TCS configuration was restored and its mapping closed.

All six HFI ACKs succeeded. RSCC sleep/wake/resleep again observed
SEQ_BUSY 1/0/1, with wake 120 us and resleep
120 us. Final CM3 reset was 1, GX POWER_ON clear, GBIF
halt ACK 0x3, TCS mask 0x3ff and RSC status
0x10006. Three routes detached, both context roots cleared,
native16 backing and all five boot maps released. The 8192-byte unmapped
padding check passed; no denied access, quarantine or active backing remained.

Automatic return, seven secondary CPU shutdowns and touch/USB cleanup all
passed, with zero USB pages retained. Runtime USB passed full 64 KiB
SHA-256 readback. The user confirmed desktop/touch/battery display normal;
manual buttons were not tested this run. Android/Root/slot a/ADSP/PMIC
restoration is recorded separately in final-result.json.

Model evidence remains separate: 566 combined operation faults (338
retained, 228 clean), unchanged legacy 390 boot/454 cycle outcomes, 12
common-journal rail profiles, 38 saved-only query pages and one positive/
60 negative GX parser controls. Seventeen real ARM64/iOS16.5 support objects
linked with zero compiler warnings. Native ABI and V66/V64 rollback are
unchanged. No partition write, flash, erase or slot change occurred.

Evidence: build-env/artifacts/v93/hardware-review.json, runtime-gmu-query.json,
returned-log.txt and final-result.json. GPU submissions, general GPU DMA,
GPU-origin IRQs and Metal acceleration remain unqualified. Next: this
device's ZAP authentication, CP startup/shutdown and fenced GPU writes,
then AdrenoMetal/metal2vulkan/Turnip render/display integration.

## ZAP preparation: Ace6 firmware, native16 metadata and private gate (2026-11-12)

This is software/model qualification only, not a new device boot. The
Ace6 gen80000_zap.mbn SHA-256 is
d64bc7bd40d62133edde89991a6bd03a531ceb54b259a34b0297fa1e2440e0a3,
different from the pinned PKX110 firmware. In an artifact-only copy of the
upstream ZAP host test, only its expected firmware hash was replaced;
implementation/parser/SCM bodies stayed unchanged. All 57 groups passed
against the actual Ace6 firmware plus synthetic malformed images.

ZapMetadata.h verifies the Ace6 board hash before parsing and owns a full
16 KiB contiguous WC allocation for the 4044-byte metadata. All 12340
padding bytes are zero-checked in the native16 host test. Publication and
one device reference precede PAS admission. Prepared memory can be cancelled
before PAS; after handoff it is not CPU-inspectable and failed/ambiguous
PAS outcomes quarantine it permanently. Release requires successful
AUTH_AND_RESET and explicit PAS_SHUTDOWN result records; the future gate
must prove their PAS13 request arguments. This extends retention beyond
the upstream loader's auth-success free point for a bounded diagnostic.

ZapPasGate.h is a separate, currently unbound gate: exact INIT_IMAGE,
MEM_SETUP(13,0x9b09a000,4096), AUTH_AND_RESET and SHUTDOWN only, with the
unchanged SCM engine's INTERRUPTED, WAITQ and bounded EBUSY handling. Four
transport profiles, 32 mutated register requests and 20 invalid completions
passed. It does not grant CP SMMU aperture or hyp_assign operations.
The existing runtime SCM allowlist remains unchanged.

Native ASan+UBSan checked metadata cancellation, auth/shutdown release,
eight invalid result tuples, corrupted/truncated firmware, early cache
allocation failure, later cache failure and descriptor-completion failure.
V1 retained the incorrect early-allocation-failure test expectation; v2
exposed missing host-fixture bookkeeping cleanup for intentional quarantine;
v3 fixed the simulated-reboot cleanup without adding a driver force-free.
Actual ARM64/iOS16.5 recipe compilation passed with zero warnings after
using the native16 header before the upstream native4K include path.

The Linux v6.12 SCM header defines PIL PAS_SHUTDOWN as command 0x06 and its
SCM implementation passes the peripheral ID as one argument. These were
interface references only; no GPL implementation was copied. References:
https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/firmware/qcom/qcom_scm.h
https://kernel.googlesource.com/pub/scm/linux/kernel/git/netdev/net-next.git/+/b4a8e1fae5173cf7a8e81f20027cafef074f3bb1/drivers/firmware/qcom/qcom_scm.c

No new component is linked into the running kernel, no SMC was issued on
the phone, no ZAP reserved-region write occurred, and CP remains unstarted.
V93 remains the latest hardware-qualified stage. Its sources/documentation
were archived before this update. Next: bind full-page metadata ownership,
reserved-region WC mapping, isolated PAS session/return guards and shutdown
to the qualified GX/GMU path; test the combined failure paths before a
RAM-only authentication boot. Evidence:
build-env/artifacts/gpu-zap-preparation-v1/result.json.

## V94-R3 ZAP integration build; physical PAS deliberately closed (2026-11-12)

The private PAS13 session is now integrated in mode13 code: board-pinned
firmware, a whole native16 WC metadata page, exact address/sequence gate,
reserved-region mapping/load/readback, AUTH, immediate CPU unmap, explicit
SHUTDOWN and only then metadata retirement. Its transport shares the
existing SCM mutex and first closes the old GPU SCM admission. ZAP gates
both return paths and the GX stop dispatcher; an uncertain ZAP session
prevents GX/GMU/SMMU/native-memory teardown. No CP commands, SMMU aperture
grant, hyp_assign or change to the existing SCM allowlist was introduced.

The unchanged pinned MDT parse/build/load bodies are packaged into the S0
parser object. Native metadata/session service lives in the existing memory
probe object; there is no extra driver or native wire ABI change.
Seventeen real ARM64/iOS16.5 sources compiled/linked with zero warnings.
Only clock, memory-probe, S0-parse and S0-probe changed versus V93-R2.
Common input, return and platform code remain unchanged.

Combined native ASan+UBSan tests exercise actual native16 backing, pinned
MDT helpers, the private gate and pinned SCM engine. Four-call success
verified 948 payload bytes plus 3148 zero bytes in a host-only region.
Fifteen post-handoff SMC/map/readback/unmap failures permanently retained
ownership. Failed AUTH still unmaps the CPU view; return races, repeat
attempts and readiness/hash refusals were checked. These are model results,
not physical PAS execution.

Fresh Android FDT confirms ZAP no-map [0x9b09a000,0x9b09c000), but its
conservative native16 mapping cover [0x9b098000,0x9b09c000) also includes
the tail of IPA GSI no-map [0x9b090000,0x9b09a000). No System RAM overlaps
that cover. A logical 4096-byte descriptor does not independently establish
the physical mapped span or cache aliases. Accordingly the real service's
region-mapping qualification constant remains zero and rejects PAS before
metadata preparation. No new image was enabled or booted and no physical
PAS/region write was issued. The current kernel cannot bypass this guard
through a boot argument.

R1's failed memory-probe source/log and R2's exact generated source archive
are preserved. R3 adds the explicit physical mapping guard. V93 remains
the latest hardware-qualified stage; its archive and V66/V64 rollback are
intact. Android/Root/slot a/ADSP/PMIC were verified.

Next: establish the actual IOKit/pmap mapping granularity and aliases for
the ZAP reservation without touching the adjacent IPA region, bind a proven
mapping contract, add PAS saved-only diagnostics and run full GX/ZAP/GMU
failure controls before a RAM-only authentication test.
Evidence: build-env/artifacts/gpu-zap-integration-v94/result.json and
device-info/memory-audit-v94/zap-reserved-context.json.

## V95 physical mapping translation probe (2026-11-12)

Mode14 completed a RAM-only AT/PAR translation probe using the actual
IOKit physical descriptor and mapping path. It issued no PAS13 call and
performed no load/store of ZAP or IPA reserved-memory contents. The
physical PAS gate stayed zero. Native VM is 16 KiB while TCR_EL1
0x22a51a251a selected 4 KiB TTBR1 translation pages.

The descriptor reported logical length 4096 and VA offset 8192, but all
four 4 KiB subpages of the native16 cover translated:
0x9b098000, 0x9b099000, 0x9b09a000, 0x9b09b000.
Their PAR values were 0x440000009b098b00, 0x440000009b099b00,
0x440000009b09ab00 and 0x440000009b09bb00: all report normal non-cacheable
WC attribute 0x44. The first two addresses are in adjacent IPA GSI no-map
memory; the last two are in the ZAP reservation, although the requested
load span is only one 4 KiB page. Thus a 4 KiB IOKit request does not
provide an exclusive 4 KiB alias in this native16 profile. Translation
observations are not an ownership grant and do not establish absence of
other aliases.

Explicit IOMemoryMap::unmap returned success, then the descriptor/map
references were released. All four post-unmap AT operations returned
PAR 0x80f (fault), with fault mask 0xf. The probe's API exposes no mapped
physical-memory read/write callback. AT/PAR sampling masks local interrupts
only around the translation and PAR read; no page data was accessed.

The existing fresh OOB/GX on/off, six HFI ACKs, GMU/RSCC stop, three stream
detachments, two cleared roots, native backing release and 8192-byte
padding check passed. Automatic return, eight-core timer/IPI evidence,
seven secondary CPU shutdowns, touch/USB cleanup and zero retained USB
pages passed. Runtime USB completed 64 KiB SHA-256 readback. The user
confirmed desktop/touch/battery display normal; manual keys were not tested.
Android/Root/original slot a/ADSP/PMIC restoration is recorded separately.

Host-only evidence: 22 operation failures, four length/attribute/address/
late-VA-reuse controls, 46 saved-only pages with seven bounds controls,
one positive and 56 negative parser controls under native ASan+UBSan.
Seventeen actual ARM64/iOS16.5 GPU support sources linked with zero compiler
warnings. Only clock and memory-probe generated sources changed versus
V94-R3. Unchanged legacy GMU/RSCC bodies, PAS metadata/session bodies and
SMMU helpers were checked against the archived baseline. The V94 archive
contains 139 input records (including path aliases) and remains intact.

Evidence: build-env/artifacts/v95/hardware-review.json,
runtime-gmu-query.json, returned-log.txt and final-result.json;
build-env/artifacts/zmap-source-v95.json binds actual local compiled
IOMemoryDescriptor, io_map and pmap source assumptions.
V66/V64 rollback and the native ABI remain unchanged; no partition write,
flash, erase or slot change occurred.

Next: replace the broad IOKit native16 alias with a privately owned window
whose 4 KiB translations exclude IPA, qualify its allocation/PTE/TLB/
unmap lifecycle first with AT/PAR only, then reopen the bounded PAS13
authentication/shutdown path. ZAP authentication, CP execution, general
GPU DMA, rendering and Metal acceleration remain unqualified.

## V96 exact single-leaf ZAP window, physical translation check (2026-11-12)

Mode15 qualified a new privately reserved native16 VA window with exactly
one 4 KiB hardware mapping: PA 0x9b09a000. The three remaining hardware
leaves stayed zero and produced AT/PAR faults throughout. This replaced
the broad alias behavior observed in V95 for this probe; no IOKit mapping
of the IPA/ZAP native16 cover was created in mode15.

The helper lives in a single included extension at the end of the actual
arm/pmap/pmap.c; all pre-existing generic pmap bodies are byte-identical.
It allocates pageable, VA-only native16 space, calls PMAP_OPTIONS_NOENTER
only to expand page tables, and checks a zero group under the exclusive
kernel-pmap lock. It refuses PPL, managed PA, wrong page/granule, interrupt
context and disabled interrupts. It writes only one fixed RW/NX, outer
shareable, WC leaf using a single atomic PTE store. It deliberately does
not use write_pte(), which populates PAGE_RATIO leaves in this profile.
Close compares all four leaves with its owned state, clears the single
leaf, performs strong publication/native-range synchronized TLB invalidation,
checks all four zeros, then frees the VA allocation. Foreign/uncertain PTE
state retains the lease and blocks both return paths; there is no retry.

Actual VA was 0xfffffff96cb70000, logical offset 0, length 4096 and TCR_EL1
0x22a51a251a. The live PTE was 0x6000009b09a607; its three neighbors were
zero. PAR for the target was 0x440000009b09ab00 (PA 0x9b09a000, WC attribute
0x44); all three guard addresses returned PAR 0x80f. After close, all four
PTEs were zero and all four AT operations returned 0x80f. The report recorded
two single-leaf stores, two synchronized TLB invalidations, no active mapping
and a freed allocation. This proves this window's mapping extent, not global
absence of other aliases or ownership granted by the secure world.

No mapped reserved-memory data was read or written and no PAS13 call was
issued. The physical PAS gate stays zero. Fresh OOB/GX on/off, six HFI ACKs,
GMU/RSCC stop, stream/root/backing cleanup, 8192-byte padding verification,
automatic eight-core return, seven secondary CPU shutdowns and touch/USB
cleanup passed. Runtime USB passed complete 64 KiB SHA-256 readback; no USB
pages remained. The user confirmed desktop/touch/battery display normal;
manual buttons were not tested. Android restoration is recorded separately.

The actual included pmap helper ran under host ASan+UBSan with 48 operation
faults: 46 quarantined and two effective-store cases completed safely.
CPU/managed/granule refusals, foreign leaf retention and return race passed.
The exact translation probe added 22 operation-failure cases and six guard/
attribute/PA/length/reuse/granule controls. All 53 saved-only query pages,
seven bounds controls and one positive/106 negative parser controls passed.
Seventeen GPU support sources linked with zero compiler warnings. The
whole native pmap object and its unmodified baseline were separately checked
with the same target recipe. Two existing DEVELOPMENT-only diagnostics
(boolean bitwise tests with required side effects, and two unused static
helpers) used explicit compatibility warning exceptions; no blanket warning
disable or generic pmap logic edits were added.

The original parser correctly gated offset=0, but its derived JSON copied
V95's logical_offset=8192 constant. hardware-review-r2.json derives that
field from VA-base and adds a regression assertion. All acceptance gates,
running binaries and raw log/saved query bytes are unchanged. The original
parser/test/record and original review are preserved under
derived-offset-r1-snapshot. This correction did not trigger another boot.

Evidence: build-env/artifacts/v96/hardware-review-r2.json,
runtime-gmu-query.json, returned-log.txt, final-result.json and
build-env/artifacts/exact-source-v96.json. V95's 158-record archive and
V66/V64 rollback remain intact; native wire ABI unchanged; zero partition
writes, flash/erase commands or slot changes. The one-include pmap extension
can be reproduced with build-env/install-exact-zap-window.py, which rejects
any unreviewed baseline or helper drift.

Next: bind the PAS region callbacks to this verified exact window and test
the full metadata/INIT/MEM_SETUP/load/AUTH/unmap/SHUTDOWN/retirement lifecycle,
including all retained failures, before a RAM-only authentication boot.
ZAP authentication, CP execution, general GPU DMA and Metal rendering
remain unqualified.

## V97-R2 Ace6 ZAP PAS13 authentication/shutdown (2026-11-12)

The RAM-only mode16 boot authenticated this Ace6's signed ZAP firmware
(SHA-256 d64bc7bd40d62133edde89991a6bd03a531ceb54b259a34b0297fa1e2440e0a3).
All four PAS13 requests succeeded with transport status 0, x0=0 and x1=0:
INIT_IMAGE 0x42000201, MEM_SETUP 0x42000202, AUTH_AND_RESET 0x42000205
and SHUTDOWN 0x42000206. Total 5 SMC instructions in
17856 us included 1 INTERRUPTED continuation,
0 WAITQ and 0 EBUSY events. This was one authenticated
session; no failed PAS retry was attempted.

The 4044-byte metadata used one private native16 WC allocation at PA
0x9a012c000, pinned and published before PAS. The private gate
accepted only its fixed PAS13 metadata address and reserved load span.
The load used V96's fixed single-leaf 4 KiB WC window at PA 0x9b09a000,
not the old broad IOKit native16 alias. Actual readback verified 948 image
bytes plus 3148 zeros before AUTH. The CPU mapping was removed immediately
after AUTH, before SHUTDOWN; only after successful AUTH plus SHUTDOWN was
the entire metadata allocation retired and released.

The exact window's report showed phase2/step60, no allocation or active
mapping, one unmap and one VA free, two single-leaf PTE stores, two
synchronized TLB invalidations, live PTE 0x6000009b09a607 and three zero
guard leaves. Before/after leaf snapshots were zero. This session did not
globally enumerate aliases; it used only the already qualified window.
The old mode13 path is refused; physical PAS is admitted only in mode16
after qualified GX/HFI/stream/context and isolated SCM prerequisites.

Six HFI ACKs, OOB/GX on/off, GMU/RSCC sleep/wake/resleep and stop, three
stream detachments, two cleared context roots, native backing release and
the 8192-byte unmapped-padding check all passed. Automatic return, seven
secondary CPU shutdowns, touch/USB cleanup and zero USB pages retained
passed. Runtime USB completed a full 64 KiB SHA-256 readback. The user
confirmed desktop/touch/battery display normal; manual keys were not tested.
Android/Root/original slot a/ADSP/PMIC restoration is recorded separately.

Host-only evidence is separate: the actual included pmap helper, exact
region adapter, native16 metadata and pinned SCM/MDT code passed the full
four-call lifecycle and 15 post-handoff retained failure cases. Host memory
emulated the physical region; no target operation was inferred from that
test. Sixty-five saved-only query pages, seven bounds controls, one positive
and 101 negative parser cases passed under native ASan+UBSan. All 17 actual
ARM64/iOS16.5 GPU support sources linked with zero compiler warnings.
Pmap/GX/GMU controls and the PAS gate were unchanged; session changes only
added saved telemetry. R1's failed source/log preserves an unused legacy
region-ops variable; it was removed for R2 rather than suppressing warnings.

Evidence: build-env/artifacts/v97/hardware-review.json, runtime-gmu-query.json,
returned-log.txt, final-result.json and build-env/artifacts/zap-auth-source-v97.json.
Native wire ABI and V66/V64 rollback remain unchanged. No partition write,
flash/erase or slot change occurred.

This qualifies PAS13 authentication/shutdown and resource retirement only.
No CP startup/secure-exit command, GPU job or Metal rendering was performed.
Next: CP firmware/ring/register startup and bounded stop, then secure exit
with an authenticated resident ZAP and fenced GPU writes before
AdrenoMetal/metal2vulkan/Turnip rendering.

## CP preparation: pinned CP model and native16 backing (2026-11-12)

The pinned A830Cp implementation passed its complete upstream register-level
host model: 18 cases covering design/annibale hw-init sequences, strict
readbacks, ring/SQE start checks, ME_INIT/idle, secure exit, GMEM/power-up
list, HWCG behavior and recovery halt/re-run/fault paths. No upstream body
was edited. This is a model result, not hardware CP execution.

CpBufferLayout.h and CpBacking.h add an unbound private native16 backing
owner for six fixed GPU ranges: SQE 0x100000/0x1c000, AQE 0x180000/0x7000,
ring 0x200000/0x8000, memptrs 0x300000/0x1000, power-up 0x301000/0x1000
and scratch 0x302000/0x1000. Permissions match NativeAdrenoGpuContext:
RX/unprivileged-readable microcode, privileged RO ring, privileged RW data.
Every object starts at a separate CPU native16 boundary inside a contiguous
0x38000-byte data allocation. The 0x4000 table pool remains cacheable;
all data CPU mappings are WC. No CPU execute permission is enabled.

Actual Ace6 SQE/AQE hashes are validated before allocation. Unchanged
A830Cp::stageMicrocode skips each file's first dword and zero-pads its GPU
range. The full 229376-byte backing was compared, including 111888 SQE
bytes, 25336 AQE bytes, zero buffers and all padding. Actual ArmSmmu4KBuild
and the existing context software walker built four table pages and checked
46 mapped leaves. Eight explicit null/gap/GMEM addresses remained invalid.
The C table fixture consumes the shared production layout, not a copied
test layout. CPU backing padding is not part of any GPU range.

Native ASan+UBSan tests checked WC/data and cacheable-table isolation,
publication references, pre-device cancellation, explicit external
mapping/TLB/master-quiescence prerequisites for release, corruption and
failed-device retention, bad firmware before allocation, and five allocation/
fragmentation/cache/publication/completion failures. The future orchestrator
must prove hardware quiescence; the boolean finish contract is not a fence.
The new helper compiled with the actual ARM64/iOS16.5 kernel recipe and zero
warnings, but is not linked into the running image. Initial v1/v2 host
attempts lacked the separate PM4 C object; their failure logs remain intact.
V3 linked it; v4 added guard translations and failure controls.

No new temporary boot, GPU MMIO write, SMMU change, CP command or SQE start
was performed on the phone this turn. V97 remains the latest hardware
qualification. Its sources and documentation are archived before this update.
Android/Root/slot a/ADSP/PMIC and the live SQE/AQE firmware hashes were verified.
Native ABI and V66/V64 rollback pointers remain unchanged.

Next: bind this backing and six ranges to CB0 and qualify its real map/
cleanup lifecycle. Then add held-OOB CP MMIO admission, exact startup write
policy and bounded SQE/GBIF/GX stop. The V97 auth diagnostic shuts ZAP down
immediately: CP secure exit must instead keep an authenticated ZAP resident
until CP has stopped, then perform PAS shutdown and metadata retirement.
Only after those dependencies are qualified should a CP-start RAM boot run.
Evidence: build-env/artifacts/gpu-cp-preparation-v1/result.json.

## V98-R3 cold CP backing / CB0 integration build (2026-11-12)

Mode17 code now binds the six CP ranges to CB0's native16 allocation,
native4K table builder and publication/release callbacks. CB2's GMU profile
is unchanged. The CP data backing is 0x38000 bytes and the cacheable table
pool 0x4000; software layout needs four table pages and 46 leaves.
Data are WC, with pinned firmware and per-range permissions from the shared
layout. Firmware/ring/data padding is fully checked before publication.

The actual XnuCpMemoryService.cpp.inc is host-tested against the real
native16 owner and native4K table builder. Prepared and published states
block both timed and gesture return. Publication pins both allocations.
Release is called only after context root clearing/TLBI and stream detach;
when GMU memory was armed it also requires the existing strict GMU stop
proof. No SQE/CP operation exists in this cold mode. After that proof the
complete data backing is rechecked, references retired and both allocations
released. Corruption or uncertain completion permanently retains them.
Unpublished cancellation, allocation refusal and return-admission races
were checked. The memory service publishes stable endpoint telemetry.

The unchanged pinned A830Cp::stageMicrocode body is packaged into the S0
parser; the two image views come from the existing external firmware bundle.
The backing and service are linked into the existing memory-probe object:
there is no extra driver. SmmuContextMemory.h gained only an include guard,
with no struct/prototype/layout change, for repeated flattened packaging.

Seventeen real ARM64/iOS16.5 GPU support sources linked with zero compiler
warnings. Only clock, memory-probe, S0-parse and S0-probe changed versus
V97-R2. Generic platform/return/input, pmap helper, GMU/GX controls and
PAS session/gates remain unchanged. Initial R1 preserved a log-string
generation error; R2 preserved a missing register-header packaging error;
R3 corrected generation dependencies without changing the pinned staging body.

The actual-service test passed under native ASan+UBSan, along with the
unchanged upstream CP model's 18 cases. These are software and target-link
results. No V98 image was enabled or booted, no physical CP/MMIO command
was sent, and no SQE start occurred. Mode17 runs the qualified GX/GMU return
path without invoking PAS authentication. V97 remains the latest physical
qualification; Android/Root/slot a/ADSP/PMIC were verified.

Evidence: build-env/artifacts/gpu-cp-integration-v98/result.json and
build-env/artifacts/xnu-ace6-gpu-irq-v98-r3/build-provenance.json.
Next: add saved-only CP-backing diagnostics, review a cold CB0 map/readback/
cleanup RAM image and qualify its physical lifecycle. Only then admit a
held-OOB CP register writer with bounded SQE/GBIF/GX stop and resident
authenticated ZAP. GPU execution/rendering remain unqualified.

## V99 cold CP buffers and physical CB0 lifecycle (2026-11-12)

The mode17 RAM-only boot qualified the six CP backing ranges on this phone
without any SQE/CP start, CP MMIO writer, GPU command submission or PAS13
request. CB0 was programmed/read back with four native4K table pages and
46 mapped leaves, all software-walked before publication. CB2/GMU behavior
was unchanged. This establishes context programming and software table
contents, not an independently observed GPU table walk or GPU DMA.

Native data backing was 229376 bytes at PA 0x9a0320000, table pool 16384
bytes at PA 0x9a0198000. SQE image 111888 bytes and AQE image 25336 bytes
exclude their original first dword. All contents and padding were compared
before publication and again after strict master-stop proof, with no mismatch.
The six layout/permission records matched: SQE RX, AQE RX, privileged RO
ring and privileged RW memptrs/power-up/scratch, each at the pinned GPU IOVA.
The output table root at CB0 was cleared after disable/TLBI/stream detach;
both native allocations and publication references were released. Endpoint
phase was 2, enabled/prepared/published/released all 1, checked=229376,
code=0 and active=0. There was no active CP allocation at return.

The existing OOB/GX on/off, six HFI ACKs, GMU/RSCC stop, three stream
detachments, two cleared context roots, native-memory retirement and
8192-byte GMU padding check passed. Automatic return, eight-core timer/IPI,
seven secondary CPU shutdowns and touch/USB cleanup passed; zero USB pages
remained. Runtime USB passed complete 64 KiB SHA-256 readback. The user
confirmed desktop/touch/battery display normal; manual keys were not tested.
Android/Root/slot a/ADSP/PMIC restoration is recorded separately.

Host-only evidence remains separate: the actual memory service/native16
owner/table-builder test and unchanged upstream CP model (18 cases), 69
saved-only query pages, seven bounds controls and one positive/53 negative
CP/context parser controls. Seventeen actual ARM64/iOS16.5 support sources
linked with zero compiler warnings. Only the saved-query clock source
changed from V98-R3. No new native pmap, CP/GX/GMU control or PAS body change
was made. The archived V98 baseline contains 151 input records.

Evidence: build-env/artifacts/v99/hardware-review.json, runtime-gmu-query.json,
returned-log.txt, final-result.json and build-env/artifacts/cpmem-source-v99.json.
V97's PAS13 authentication result remains valid as its earlier separate
qualification; it was deliberately not repeated here. Native wire ABI,
V66/V64 rollback and original slot a remain unchanged. No partition writes,
flash/erase commands or slot changes occurred.

Next: held-OOB CP register admission, pinned hardware-init/start sequence
and bounded SQE/GBIF/GX stop. Keep an authenticated ZAP resident for CP
secure exit, stop CP before PAS shutdown and only then retire its backing.
CP execution, general GPU DMA and Metal rendering remain unqualified.

## V100-R2 held-OOB CP hardware initialization and halt

Mode18 RAM-only hardware testing completed the unchanged pinned Annibale
A830Cp::hwInit prefix under an exact ordered-write admission policy. The
UBWC/bank/access/LLCC configuration was 5/16/32/off, matching the board
inputs and pinned defaults. A host execution of that unchanged method
generated the 193-entry register transcript. The only variable word is
XOCLK0 selector: its upper bits are preserved from its sampled value and
the low selector takes GPU_BUSY. All 193 writes completed, hw-inits=1,
the aperture returned to zero, and the upstream failure record stayed zero.

The outer GX lease held its fresh OOB request throughout register access,
rather than auto-clearing it after GX-on. Admission also required active
GX, completed six-ACK HFI, CB0/CB2 enabled, all three routed streams and two
pinned CP allocations. The service used an unattached ring object and
invoked only attach+hwInit; the callback gate admits no SQE START, ring
register setup, WPTR/packet, secure exit, interrupt enable or aperture SMC.

Stop performed a completed CP_SQE_CNTL=HALT write and barrier, then bounded
GX, GBIF-client and GBIF-arbiter halt handshakes, releasing the owned GBIF
arbiter request only after all required bits were observed. The physical
report had 30 reads, 198 writes (193 init + 5 stop), 28 barriers and three
polls. GX ACK=1, client ACK=3, arbiter ACK=3 and aperture=0. SQE_CNTL read
back 1 after its halt write. That value is retained as an observation,
never a gate; no SQE start occurred. This does not independently qualify
halting a CP after actual SQE execution.

The dedicated 0x3d00000/0x40000 GPU MMIO map closed before one-shot held-OOB
release. Endpoint maps/releases=1/1, no active mapping/errors, held=0,
cleared=1. The initialization lease then reached phase2/step60, with
init/stop complete, no denied access or quarantine. An uncertain init,
readback, barrier, halt, map-close or OOB-clear permanently retains ownership
and blocks both loader return paths. No retry can discard a failed lease.

Existing six CP backing ranges and their full 229376-byte contents/padding
check, CB0's four table pages and 46 software leaf walks, root clearing and
both allocation releases passed. OOB/GX power-off, six HFI ACKs, GMU/RSCC
stop, stream/context/backing retirement, the 8192-byte GMU padding check,
automatic eight-core return, seven secondary shutdowns and touch/USB cleanup
passed. Runtime USB passed a complete 64 KiB SHA-256 readback. The user
confirmed desktop/touch/battery normal; manual keys were not tested.
No PAS call was issued this round; V97's separate authentication qualification
was preserved. Android/Root/slot a/ADSP/PMIC restoration is recorded separately.

Host-model evidence is separate: two inherited counter profiles and 1024
operation failures through the actual pinned C++ method/service, five
halt-timeout/all-ones states, plus 512 operation failures through the actual
MMIO work/map/OOB adapter. Readiness, mapping, failed release and OOB failures
retained ownership. Held-OOB tests preserved the previous auto-clear profile.
All 77 saved-only pages/seven bounds controls and two positive/57 negative
parser controls passed under ASan+UBSan. One positive parser case explicitly
accepts a differing SQE halt observation without changing the halt gates.
The V1 adapter test's overbroad window assertion substitution is retained;
V2 checks the actual window state without changing the production policy.

Seventeen GPU support sources linked under the actual ARM64/iOS16.5 kernel
recipe with zero compiler warnings. The unchanged pinned hwInit prefix is
packaged into the existing S0 parser; no extra driver/native ABI was created.
R1 was an unbooted intermediate with its 17 exact generated sources archived
before saved-query expansion. The V99 archive has 166 records. Generic
platform/input/return, pmap extension, SMMU and CP backing lifetimes stayed
unchanged. V66/V64 rollback/native wire ABI remain intact. No partition
writes, flash/erase or slot changes occurred.

Evidence: build-env/artifacts/v100/hardware-review.json,
runtime-gmu-query.json, returned-log.txt and final-result.json;
build-env/artifacts/cpinit-source-v100.json binds the generated transcript,
compiled sources, adapter/failure tests and exact mode18 scope.

Next: admit microcode base and ring registers, then first SQE CP_ME_INIT
under the verified held-OOB hwInit/stop path. Device execution changes ring
and memptrs, so the cold all-zero comparison cannot serve as the future
executing-buffer retirement proof. Preserve immutable firmware/padding
checks and actual SQE/GBIF/GX/DMA quiescence. An authenticated resident ZAP
is required before secure exit; shut it down only after CP stops.
Actual SQE/CP execution, general GPU DMA, GPU jobs and Metal rendering
remain unqualified.

## V101: microcode bases and fresh ring configuration (2026-11-13)

The Ace 6 RAM-only test ran the unchanged pinned Annibale loadMicrocode and
startRing methods against the six real native16 CP buffers. SQE/AQE bases
were 0x100000/0x180000; the 32 KiB ring was at IOVA 0x200000, control 0x20c,
and BR/BV read-pointer shadows were at 0x300000/0x300008. Both initial
hardware pointers were zero under this deliberately strict cold Annibale
profile. Every microcode/base/control/address half was read back by the
pinned method; 11 configuration writes followed the 193-write hwInit.

Fresh OOB remained held through the strict GX/client/arbiter halt. The
unsubmitted software ring detached without issuing a packet. GPU MMIO
closed before the one-shot OOB release; full cold contents/padding of all
229376 backing bytes were still checked before retirement. Writable-memory
retirement was not relaxed for future CP execution.

Measured totals: 43 CP reads, 209 writes, 37 barriers, 3 halt polls.
The SQE halt readback was 0x1 (telemetry only); GX/client/arbiter ACKs
were 0x1/0x3/0x3. Complete GMU/GX, routes, roots and backing cleanup, eight-core
return and USB recovery passed. Runtime USB also passed a complete 64 KiB
SHA-256 readback. User interface observations are recorded separately.

Host ASan+UBSan controls covered 578 operation failures, 11 register
readback mismatches, cold-pointer rejection, four invalid/unavailable
buffer views and map/unmap/OOB failures through the actual adapter. The
79 saved query pages and 73 negative parser controls passed. Seventeen
ARM64 kernel support objects compiled with zero compiler warnings.

No SQE START, WPTR write, CP command, secure exit or PAS call occurred.
This does not qualify CP execution, a device GPU page-table walk, post-run
CP stopping, rendering, or Metal acceleration. Next: bounded CP_ME_INIT,
with explicit mutable-region retirement and a stop proof after execution.

Evidence: ../../../../build-env/artifacts/v101/hardware-review.json
Kernel SHA-256: d700a2855b8c7937a05106c3f7ff84694f036db666e34eab3f07c8f58982b260
Image SHA-256: a091edca4417be6b03e25cca26614be5afa07129c1f7d172aa3f4b3ef5c7a9e5

## V102: first CP_ME_INIT and post-execution halt (2026-11-13)

This RAM-only Ace 6 test started SQE once and consumed the unchanged pinned
THREAD_CONTROL + CP_ME_INIT sequence (10 dwords). The Annibale profile
required SQE readback 1, a valid LPAC route, no new sGFSR bits across SQE
start, and its bounded polled idle criterion. Initial stale sGFSR/CB fault
words remained read-only; no fault status was cleared.

Measured: BR RPTR 10, BR memory shadow 10, BV RPTR 10, BV shadow 0.
SQE starts 1, WPTR writes 1, idle wait 136 us. The raw WPTR target
is a ring index, not a timestamp fence. There was one ME_INIT submission;
no generic command, rendering, interrupt-fence or throughput test ran.

After successful idle, the strict SQE halt write and GX/client/arbiter bus
handshakes completed before the software ring detached. Halt SQE readback
0x1 is telemetry; bus ACKs were 0x1/0x3/0x3.
GPU MMIO closed before OOB clear. Following stream detach, root clearing
and TLB completion, the backing checker validated 225272 immutable bytes,
including firmware, exact command words, unused ring, scratch and padding.
Only two 4-byte pointer shadows and the mapped 4096-byte power-up page
(4104 bytes total) could differ. These bytes were not accepted without
successful execution, CP bus halt and the GMU/master quiescence proof.

GMU/GX, streams, roots, backing, eight-core return and USB recovery all
passed. Runtime USB passed a complete 64 KiB SHA-256 readback. UI user
observations and Android restoration are recorded separately.

Host ASan+UBSan: 636 operation failures, eight execution/health failures,
five halt failures, bounded dropped-WPTR retries, 14 immutable corruptions,
missing stop/completion and invalid shadow values. The previous no-start
profiles remained covered. There are 87 saved query pages, 117 negative
execution-parser controls and 14 memory-parser controls. Seventeen target
kernel support objects compiled with zero compiler warnings.

No PAS, secure exit, GMEM-protect transition, power-up list patch, fence
self-test, rendering or Metal publication occurred. This qualifies only
the first initialization command and its clean stop; it does not qualify
general GPU submissions, memory coherence, or accelerated desktop output.
Next: keep authenticated ZAP resident across bounded secure exit, then
stop CP before PAS shutdown and resource retirement.

Evidence: ../../../../build-env/artifacts/v102/hardware-review.json
Kernel SHA-256: b4777ec01ec05c41b174916cc448c254e2bd2e9ee4ef2120903092226afb296f
Image SHA-256: 3545621a9d548bcd0bff312fad635ed8106027381223d989d6cf2201f2fde080

## V103: resident ZAP authentication and bounded secure exit (2026-11-13)

This Ace 6 RAM-only test consumed the unchanged pinned CP_ME_INIT and then
the unchanged exitSecure command (CP_SET_SECURE_MODE 0). The ring contained
exactly 12 dwords: 10 initialization words plus the two secure-exit words.
No post-secure GMEM-protect register, power-up list patch or HWCG write ran.

ZAP used this device firmware pin, the existing exact 4 KiB reserved window
at 0x9b09a000 and a separate 16 KiB WC metadata allocation. INIT_IMAGE,
MEM_SETUP and AUTH completed; the CPU window closed immediately after AUTH.
The session remained resident, holding its PAS lease and metadata, while
the secure-exit command ran. Every WPTR=12 attempt required a resident
session. Return and premature shutdown remained blocked. Only after idle,
strict CP bus halt and ring detach did PAS SHUTDOWN run and metadata retire.

Measured initial BR RPTR/shadow 10/10, secure-exit BR RPTR/shadow 12/12.
Initialization idle 135 us; secure-exit idle 11 us; WPTR writes 1/1.
The lifecycle saved one successful secure exit and a completed post-exit
halt; SQE halt readback 0x1 remains telemetry. GX/client/arbiter
ACKs were 0x1/0x3/0x3. PAS transport made 5 SMCs in 17847 us.
Metadata PA 0x9a7f00000 was aligned, under the 36-bit limit and
disjoint from every still-owned CP/GMU table/data range. Metadata and
reserved-region readbacks stayed within the established 4044-byte metadata,
948-byte load and 3148-byte zero-padding contracts. No adjacent IPA leaf
was mapped. No reserved-RAM/metadata access occurred between AUTH and
successful PAS SHUTDOWN.

After stream detach, root clearing and TLB completion, all 225272 immutable
CP backing bytes were checked against firmware, the exact 12-word ring and
zero padding. Only the existing 4104-byte pointer/power-up allowance remained.
CP/GMU/GX, mappings, metadata/backing, eight-core return and USB recovery
all passed. Runtime USB passed a full 64 KiB SHA-256 readback. User interface
and Android restoration observations are recorded separately.

Host ASan+UBSan controls: 680 CP operation failures, resident-session
premature shutdown refusal, four shutdown/retirement failures and seven
secure command/pointer/padding corruptions; prior no-start/ME_INIT profiles
remain tested. The 94 saved query pages and 156/111/23 CP/PAS/memory parser
negative controls passed. Seventeen ARM64 support objects compiled without
compiler warnings. NativeAdrenoABI, exact pmap helper and V66/V64 rollback
artifacts remain unchanged.

This qualifies the bounded secure-exit command and its authenticated
lifetime/stop path. It does not qualify GMEM/power-up programming, GPU
timestamp fences, general submissions, rendering, or Metal acceleration.
Next: pinned post-secure GMEM protect and power-up-list programming under
the same ownership rules, then a bounded memory-write/fence self-test.

Evidence: ../../../../build-env/artifacts/v103/hardware-review.json
Kernel SHA-256: ef57da71e0aa7509c3aa039a4d4a42fbca1296d43f02c747dade4f6ff7052693
Image SHA-256: 96d9d1cbf141a8fe34b639b37938f3fc79a6d84956a2ac6ab880173592b6c335

## V104: GMEM readback and read-derived power-up page (2026-11-13)

The RAM-only Ace 6 test ran the unchanged pinned programGmemProtect and
patchPwrup after CP_ME_INIT and secure exit, while authenticated ZAP and
fresh OOB remained held. An explicit BR aperture readback confirmed
RB_GC_GMEM_PROTECT = 0xc000000. The aperture returned to zero before
the established strict halt, ring detach and PAS shutdown path.

The fixed policy admitted exactly 228 ordered operations: 200 reads, 14
writes and 14 barriers. It captured 186 real register values. Independent
image descriptors tied each value to exactly one power-up list slot;
77 IFPC pairs, 49 power-up pairs and 60 dynamic triplets produced 1744 bytes,
followed by 2352 zero bytes. All 4096 bytes matched before commit and again
after CP/GMU quiescence, stream detach, root clearing and TLB completion.

Measured page diagnostic FNV-1a32: 0x8be0f9cb; post-stop value 0x8be0f9cb.
The hashes are supplementary: full byte comparisons authorize retirement.
All-ones data observations: 0 of 186. Data reads preserve legitimate mask
values, including all ones; failed accesses and aperture/readback mismatches
still retain ownership. No generic register-read/write admission was added.

The committed power-up page became part of the immutable retirement
contract: 229368 backing bytes were checked, with only eight pointer-shadow
bytes permitted to change. CP/ZAP/GX/GMU, mappings, metadata/backing, eight
cores and USB all returned cleanly. Runtime USB passed a complete 64 KiB
SHA-256 readback. UI and stock Android restoration are recorded separately.

Host ASan+UBSan covered 2284 operation failures across two value profiles,
including 93 all-ones data observations in one profile, explicit GMEM
readback/commit/corruption failures, six late power-up page corruptions and
missing commits. Previous secure-exit/ME_INIT/no-start profiles remained
covered. There are 99 saved query pages, 198 negative CP parser controls
and 32 memory-parser controls. Seventeen ARM64 support objects compiled
with zero compiler warnings. Native ABI, exact pmap helper, ZAP lifecycle
and the V66/V64 rollback artifacts remain unchanged.

This qualifies the bounded host configuration, read-derived page and its
retirement. It does not qualify executing that list during IFPC/slumber,
HWCG, GPU memory-write/fence self-tests, general rendering or Metal output.
Next: one bounded CP_MEM_WRITE and a polled timestamp-fence readback using
the same authenticated ownership and strict post-execution stop path.

Evidence: ../../../../build-env/artifacts/v104/hardware-review.json
Kernel SHA-256: 489040b51fdfb3d57e0f418a4061b43651f172caedaee57b9533531cff0b3335
Image SHA-256: 74862dae6dfa9a745124ecf34da686148dbd899b425d1ecb3478755c282f62af

## Fixed memory-write/fence contract preparation (2026-11-13)

Host-only preparation uses the unchanged pinned memWriteWords and actual
NativeAdrenoRing submit/poll/detach. Two raw initialization submissions
precede one four-word CP_MEM_WRITE plus the seven-word ring timestamp fence:
WPTR 23, sequence 1, scratch IOVA 0x302000, value 0x08750830.
The packet retains the upstream IRQ-request flag; the planned test keeps
the GPU interrupt mask zero and polls. IRQ delivery is not qualified.

ASan+UBSan covered uncertain I/O, timeouts, future fence values, bad data,
packet/padding mutations and bounded dropped-WPTR retries. Two standalone
ARM64/iOS16.5 objects compiled with zero warnings. They are not linked into
the production kernel, and no new image was booted. V104 remains the latest
hardware result. Native retirement must admit exactly 16 device-written
bytes (BR/BV shadows, BR fence and one scratch word), retaining all 229360
other bytes, before a real submission may be enabled. Full native adapter,
retirement, saved-query and hardware integration remain pending.

Evidence: ../../../../build-env/artifacts/memwrite-contract-preparation-v1/result.json

## Native memory-write retirement integration (2026-11-13)

The native16 backing/service now has an unbound one-shot memory-write
profile. It requires the committed post-secure power-up image and ready
ownership before arming, then requires fence 1, scratch 0x08750830, BR
pointer/shadow 23, bounded BV shadow, actual idle/halt and masked GPU IRQ
proofs before marking stopped. A failed stop observation quarantines both
allocations. Execution retirement cannot bypass this new stop proof.

After root clearing/TLB completion and master quiescence, it compares the
exact 23-word ring and all firmware/padding, validates the 16 defined write
bytes, and separately rechecks the committed power-up page. Immutable byte
count is 229360. Tests covered 17 immutable corruptions, eight bad stop
proofs, four bad observations and four late changes; older retirement
profiles passed. All use the actual native16 backend under ASan+UBSan.

Seventeen target objects compiled with zero warnings and a complete kernel
linked. The execution adapter does not call the new API yet; no boot image
was prepared or booted, and no hardware memory write/fence result is claimed.
V104 remains the latest validated device run. Next are the owned CP submit/
poll/halt adapter, saved diagnostics, parser controls and image review.

Evidence: ../../../../build-env/artifacts/memwrite-retirement-integration-v1/result.json

## Fixed memory-write adapter and V105 candidate (2026-11-13)

The owned CP adapter now binds fixed WPTR 23, exact ring checking, pinned
NativeAdrenoRing submit/wait and bounded idle. Scratch 0x08750830, fence 1,
hardware/BR shadow 23, scratch register 1 and mask 0 are required before
strict halt and native retirement. Resident ZAP stays held through halt.
A separate callback accepts retirement only after native allocation release
and cleared roots/streams. Both whole-kernel return guards check that state.

Actual-adapter ASan+UBSan tests retained 1186 uncertain operation failures,
five execution/result faults and three retirement refusals. All 107 saved
query routes passed. The new-stage parser passed 40 negative controls.
Seventeen target objects compiled without warnings and the full kernel
linked. A RAM-only V105 candidate image is packaged, but has not been booted.

The joint CP/ZAP/native-memory parser candidates still require synthetic
integration controls and a complete source/image prelaunch review. No
hardware memory-write, fence interrupt, coherency or rendering result is
claimed. V104 remains the latest validated hardware run.

Evidence: ../../../../build-env/artifacts/memwrite-adapter-integration-v1/result.json

## V105: fixed GPU memory write and polled fence (2026-11-13)

The RAM-only Ace 6 test consumed one fixed CP_MEM_WRITE after the validated
initialization, resident-ZAP secure exit and read-derived power-up setup.
The unchanged ring appended its seven-word timestamp fence: ring end 23,
fence sequence 1, scratch IOVA 0x302000, readback 0x08750830.

GPU IRQ mask stayed zero. The packet retained its upstream IRQ-request
flag, but completion was polled; GPU-origin interrupt delivery is not
qualified. Hardware/BR shadow reached 23, scratch register 2 read 1, the
fence was retired, and bounded idle plus GX/client/arbiter halt completed
before detach and PAS shutdown. Native memory retirement rechecked the
exact 23-word ring, scratch/fence/pointers, all firmware/padding and the
committed power-up page. Immutable bytes: 229360; defined write bytes: 16.

The full normal return, seven secondary cores off, USB cleanup/recovery
and 64 KiB runtime USB SHA-256 readback passed. UI and stock Android
observations are recorded separately. The native ABI and rollback remain
unchanged. Host controls included 1186 operation faults, 107 saved query
routes, 204 joint CP parser negatives and 32 native-memory parser negatives.

This qualifies only the fixed memory write and polled fence with this
owned WC/NC mapping. It does not qualify GPU IRQs, cached import coherence,
general submissions, rendering or Metal acceleration. Next: bounded V4/
V9a coherence checks before native user-client and Turnip publication.

Evidence: ../../../../build-env/artifacts/v105/hardware-review.json
Kernel SHA-256: 6d201f83bd84f6fe0dd81ae95e6bfdbce5698fb266e811d31f296ddb452ce83a
Image SHA-256: 55ab8a52b014e228789cfd7d0e519a5efba22c7c2f55994196d331a8646678ee

## V4/V9a read-coherence preparation (2026-11-13)

The fixed packet contract matches the unchanged pinned copyWords. V4 has
16 reads from a cleaned NC/outer-shareable source; V9a reads 64 lines in
eight CPU-dirty rounds through a WB/inner-shareable read-only GPU mapping.
Both source BOs stay CPU-cacheable, native16 and pinned; only their first
4 KiB is GPU-visible, with six unmapped neighbouring leaves. The actual
native4K builder produces five table pages: 47 inactive leaves with V4 zero,
48 after the planned live insertion. Hardware visibility is not proven.

Actual native16 cached-owner tests showed zero maintenance calls during
the eight dirty V9a rounds and 24 KiB of source guards checked only after
stop/unmap/TLBI. Cache/guard/cleanup failures retain ownership. Model
controls included five V4 and 40 V9a faults; three ARM64/iOS16.5 objects
compiled with zero warnings. None is linked into the live driver.

No coherence level was granted and no device test was run. V105 remains
the latest hardware result. An owned live-leaf/TLB transaction is still
required: preinstalling and cleaning a leaf must never count as V4. Dirty
V9a rounds must not acquire a hidden clean callback. Initial publishing
and post-experiment maintenance are separate from the measured rounds.

Evidence: ../../../../build-env/artifacts/coherence-read-preparation-v1/result.json

## Live V4 leaf transaction preparation (2026-11-13)

A one-shot journal now locates V4 through the actual native4K table image,
requires its leaf and neighbouring guards to be zero and verifies the
adjacent V9a WB/IS read-only leaf. Only the 0x400000 V4 leaf may change.
Insertion uses atomic CAS plus store ordering, no table clean, and bounded
CB0/ASID1 TLBIASID/TLBSYNC polling. Removal requires stopped masters, CAS
to zero, a clean of the exact 4 KiB table page, and completed TLB sync.
No global control, FSR clear, context switch or other bank write is admitted.

ASan+UBSan exercised 136 before/after-effective operation faults, timeout,
all-ones and stalled-clock states, foreign descriptors and missing stop.
The native16 bridge uses real atomic PTE accesses and the native cache
helper: insert performed zero maintenance; cleanup failure retained the
table and source owners. V4 journal retirement alone never releases V9a.
Two ARM64/iOS16.5 objects compiled with zero warnings.

Controller callbacks and the production context/return guards are not
bound yet. No new kernel image was linked or booted, and no coherence
level was granted. V105 remains the latest device result. Full root/V9a
unmap and TLBI remain necessary before both cached sources can be retired.

Evidence: ../../../../build-env/artifacts/live-v4-preparation-v1/result.json

## Cached source / CB0 controller integration (2026-11-13)

The dormant production profile now owns a 32 KiB CB0 table pool and two
native16 WB source pages. Six neighbouring 4 KiB leaves remain unmapped.
The actual native backend checks 16 CPU AT/PAR translations before use.
The live-leaf bridge is connected to the actual context write allowlist
and fresh root, ASID, SID0/SID1, OOB, resident-ZAP and CP-stage checks.
Both kernel return paths join the native/coherence ownership guards.

ASan+UBSan passed the legacy profiles, eight dirty rounds without source
maintenance, 25 late-content corruptions, five CPU translation failures
and 46 controller read/ownership rejections. V9a owners remain pinned
after V4 removal until complete root detach/TLBI and guard verification.
Post-stop checks stream the full ring with bounded kernel stack usage.

All 17 support sources compiled with zero compiler warnings and the
eight-core kernel linked. The existing make/strip tool warnings are
separate from those compiler checks. The V105 command lease, adapter and
16-byte global write mask are unchanged. Only the dormant profile has
a 336-byte device-result mask; it validates the full expected ring too.

No activation mode or coherence command execution adapter is bound yet.
No new image was booted. CPU memory and GPU completion are simulated in
the host controls; these results grant no hardware coherence level.
V105 remains the latest hardware result. Android Root, slot a, running
ADSP and PMIC binding were rechecked. Next is the fixed CP execution
ledger, saved-query/parser controls and a reviewed RAM-only test image.

Evidence: ../../../../build-env/artifacts/coherence-profile-integration-v2/result.json
Kernel SHA-256: c4947a34ecf6e2e038cced830578d50673d145ac0628693b82fbdb22bdc8b558

## Fixed V4/V9a command adapter (2026-11-13)

The dormant optional CP path now uses the unchanged pinned ring submit,
fence wait and CP idle methods for one V4 copy and eight V9a copies.
Each kick checks the complete fixed ring prefix and zero tail; each
result checks fence, hardware BR pointer, shadow, bounded BV, zero IRQ
mask, scratch register and copied words. Final fence is 10 / BR 3279.
No CPU source maintenance occurs in the eight dirty V9a rounds.

The command journal is armed before a potentially effective WPTR write.
CP/GX/client/arbiter stop precedes live-leaf removal and ZAP shutdown.
The native stop callback independently checks final shared memory.
Both whole-kernel returns remain blocked until full root detach/TLBI,
native backing/content/guard checks and both journals are retired.
The V105 memory-write contract and its global 16-byte mask are unchanged.

ASan+UBSan passed 1588 command-operation faults, 108 per-round data,
pointer, fence, mask, register and foreign-ring controls, 10 native stop
failures, 25 late corruptions and five CPU translation failures.
The V105 command path still passes its 1186 fault controls; prior
ME_INIT, secure-exit, power-up and native retirement profiles also pass.

All 17 support sources compiled without compiler warnings and the full
eight-core kernel linked. The activation mode remains disabled. No new
phone boot or GPU coherence test was performed; host GPU outputs are
modeled. V105 remains the latest hardware result and no coherence level
or Metal acceleration is granted. Android Root, slot a, ADSP and PMIC
binding were rechecked. Saved-state/log diagnostics and strict parsers
must be added before reviewing and booting the next RAM-only image.

Evidence: ../../../../build-env/artifacts/coherence-command-integration-v1/result.json
Kernel SHA-256: a0fad46971826c98c0894d9abcdfc19de761d5c43436d659c55fbf6a8ebb5710

## V106/V107 hardware attempts and CPU shareability correction (2026-11-13)

V106 reached the RAM USB loader but its payload was rejected before XNU: the
firmware validator still expected the old command line. V107 generates that
contract directly from loader provenance. The actual generated USB header
accepted the full payload in a host test; final firmware verification also
found the exact command line in the compiled USB application.

V107 then completed payload/system verification, XNU USB 64 KiB readback
and normal desktop/touch/battery observations. The GPU experiment stopped
at the first CPU table-page audit: PAR ff0000099f178b00, physical 99f178000,
WB attribute ff, SH=2, no translation fault. No GMU or CP execution began.
The remaining 15 CPU pages were not sampled, so their attributes are unknown.
No automatic return or GPU coherence pass is claimed. The retained owners
required a physical Android reset; Root, slot a, ADSP and PMIC were rechecked.

XNU pmap uses SH_OUTER_MEMORY for default WB mappings. The CPU guard had
unnecessarily required SH=3. V108 accepts WB shareable SH=2/3 and continues
to reject SH=0/1, wrong PA/attributes and faults. It does not change CPU page
attributes or the GPU V9a WB+IS leaf. All copy, pointer, fence, stop and full
retirement checks remain necessary; shareable CPU attributes alone prove
no GPU coherence. The Arm ACE specification describes outer domains as
including the corresponding inner domain; this does not qualify the actual
SM8750 device path: https://developer.arm.com/-/media/Arm%20Developer%20Community/PDF/IHI0022H_amba_axi_protocol_spec.pdf

Evidence: ../../../../build-env/artifacts/v106/attempt-review.json
Evidence: ../../../../build-env/artifacts/v107/attempt-review.json

The pinned implementation plan states that V4/V9a results determine the
coherence defaults and need not block later milestones. Until actual copies
pass, imports remain non-coherent and explicit maintenance remains required.

## V108/V109 read experiment and complete retirement (2026-11-14)

V108 passed all nine copy/fence/pointer/data observations, but a dependency
cycle blocked full retirement: GX memory op5 used the whole-kernel return
predicate, which waited for source/root retirement after GX-off. All owners
remained retained. The user reset to Android; Root, slot a, ADSP and PMIC
were verified. V108 is a partial observation, not a complete pass.

V109 separates the intermediate CP power-down predicate from whole-kernel
return. The actual GX op5/stop model passed eight operation failures and
15 premature/foreign/failed proof controls. Whole-kernel return still waits
for full root, native backing and source retirement. Previous 1588 command
faults, 108 per-round controls, native corruption/stop controls and the
legacy command profiles pass. The full eight-core kernel links with zero
compiler warnings across all 17 support sources.

V109 hardware passed one V4 live-leaf copy (16 dwords, no insertion clean)
and eight CPU-dirty V9a read rounds (64 lines each, no CPU source maintenance
during those rounds). Fences 2 through 10, BR targets 127 through 3279, all
word comparisons and pattern hashes matched. All 16 CPU AT/PAR observations
were WB/outer-shareable SH=2; the device V9a leaf remained WB+IS read-only.

After CP/GBIF halt, the V4 leaf was removed with one table-page cleanup
and two total live-leaf TLB syncs. GX/GMU stopped, all context roots were
cleared and synced, 24 KiB source guards were checked, and all owners were
released. The native CP backing rechecked its full ring, power-up image,
229040 immutable bytes and 336 defined result bytes. Eight-core normal
return, seven secondary-core shutdowns and USB DMA cleanup/recovery passed.
The runtime USB 64 KiB readback also passed; the user confirmed desktop,
touch and battery display. No full button sequence was requested this run.

This qualifies the bounded V4/V9a read observations and complete return
under this profile. It does not qualify GPU-to-CPU write coherence, GPU IRQ
delivery, general submissions, shader rendering or Metal acceleration.
No public coherence flag or accelerator user-client has been published.
The V66 image and V64 kernel rollback pointers and native ABI are unchanged.

Evidence: ../../../../build-env/artifacts/v109/hardware-review.json
Kernel SHA-256: 61ee5931526e2a458bc6b5908766100305491f37120288d4acef0177549bf251
Image SHA-256: 700539b39892c52ada12e530509b1f11950b826d712d6b8277e79f9767f95714

The sealed first post-run recorder retained an inherited attempt-105 path.
The r2 recorder only corrects the evidence binding to attempt-109; original
launch inputs, raw snapshots/log, kernel and image are preserved unchanged.
All joint verifiers pass against the corrected attempt/image binding.

## Native16 client BO / CPU view preparation (2026-11-14)

The staged backend now gives every pooled BO exclusive native16 pages,
while GPU spans and the unchanged v2 wire ABI retain logical 4 KiB units.
Initial/reused backing is zeroed through its full native-page padding.
The publish shell builds CPU descriptors from the complete native spans
after an owned-view check; a rejected view does not create a descriptor.
Pool reserves use rounded physical backing and overflow-safe subtraction.

The actual native user-client, VM, submit and ring passed 22 upstream
user-client blocks, 14 kopt blocks and one fault-attribution block against
native16 allocation and software SMMU/CP peers. The actual userspace client
also completed its wire round trip, version/size checks and eight refusals.
Dedicated pool tests passed six BO sizes, whole-page reuse zeroing,
neighbour cache isolation, nine malformed/null view refusals, two metadata
allocation failures and failed zero-publication retention. The pool test
keeps ASan leak detection enabled. Upstream client fixtures retain their
software contexts/fault objects, so only those tests disable leak checks.

Eight real ARM64/iOS16.5 kernel objects compile with zero warnings.
The staged patch reproduces the reviewed sources from the V109 backend;
CRLF normalization of the upstream UserClient/Publish files is explicit.
Pinned references and NativeAdrenoABI.h remain unchanged.

This is prepared source and object evidence: the new BO/client code is
not linked into the phone kernel, no IOService is published, and no new
RAM boot occurred. V109 remains the latest hardware qualification.
The production memory generator still selects its qualified v3 backend.
Android Root, slot a, ADSP and PMIC binding were rechecked. Next is live
VM/CB0 ownership plus diagnostic client publication, followed by real
task import/map/close tests before Turnip submission and Metal rendering.

Evidence: ../../../../build-env/artifacts/native-client-integration-v1/result.json

## Native live VM ownership / CB0 policy preparation (2026-11-14)

A separate native owner prepares an empty live topology; V109 fixed tables
are not reinterpreted. The bounded profile has a 16 MiB aperture, 8..16 MiB
client window, 48 KiB native16 table backing, ten used table pages and six
CP views totalling 46 native4K leaves. Borrowed CP views resolve through
their real parent descriptor. Independent parent pins outlive VM detach.
An inactive-pool proof precedes preparation; stopped masters precede unmap;
detached streams, cleared/synced roots and an empty audit precede pin drop.

The Ace6 policy preserves SCTLR 0x27, MAIR0 0xf404ff44, no upper walk and
the qualified TCR2 tolerance. It freshly checks CB0 and exact SID0/1 routes.
TLB I/O admits ASID1, normalizes TLBSYNC to one and requires native64
TLBIVAL. Other banks, globals, root writes and fault clears are refused.
Failures fault only still-owned routes and retain backing; foreign SIDs
are never overwritten. The platform still must supply real lease proofs.

ASan/UBSan passed six actual user-client BO/CPU-lease sizes, task import,
45 policy refusals, 762 operation faults and four retention controls.
Successful paths keep leak detection enabled. Fault children exit after
retention assertions, without a production force-free API. The native
owner/policy compiles as an ARM64/iOS16.5 object with zero warnings.
Register and stop peers in these tests are software models.

This code is not linked or activated on the phone. The real MMIO/lease
bridge, hardware lifecycle and IOService publication remain next. No boot
occurred; V109 remains the latest hardware qualification. The production
memory generator still uses v3. ABI and V66/V64 rollback are unchanged.
No GPU-write coherence, IRQ delivery, general submission, shaders or Metal
acceleration is newly qualified.

Evidence: ../../../../build-env/artifacts/native-vm-binding-integration-v1/result.json

## V110 native VM lease closure on hardware (2026-11-14)

The real bridge now proves inactive pool ownership before preparation,
captures the diagnostic thread, and admits live operations only during the
owned context/stream phases. CB0 uses a separate empty native topology;
the fixed V109 tables are not reinterpreted. Borrowed CP descriptors retain
independent parent pins. Fresh root/route checks precede each admitted
native operation; only ASID1 maintenance and exact still-owned routes are
eligible for writes. Foreign routes, other banks, globals and fault clears
remain outside the maintenance allowlist.

Three BO lifecycles completed while the three diagnostic routes were live.
The raw log jointly proves 68 native64 TLBIVAL writes, 27 native32 writes,
route fault/detach, both context roots cleared and all four outer syncs
before parent-pin release. The native owner retired with holds=0,
cp-released=1 and active=0; the full cold CP backing was unchanged. The
selected S2CRs intentionally retain FAULT until reset. No original bypass
route is replayed. CM3 stayed in reset and GX remained off.

The service participates in both return guards. Failure retains uncertain
backing; successful retirement precedes outer CP memory release, clock
closure, seven-secondary shutdown and USB DMA cleanup. V110 qualified this
ordering on the phone and recovered the complete log before Android
restoration. No task-owned user-client service was published in this test.

Next, publication/open/import/map/close must preserve these owner phases
and task CPU leases. GPU execution needs separate completion and stop
proofs before client backing can be reclaimed. Cold lifecycle success
must not enable a public coherence capability or general submission path.
The native wire ABI, default-off activation and V66/V64 fallback remain.

Evidence: ../../../../build-env/artifacts/v110/hardware-review.json


## Diagnostic user-client handoff and teardown preparation (2026-11-14)

The prepared boundary keeps the V110 worker ownership rule: IOKit callers
must not invoke CB0 maintenance from arbitrary task threads. A single-slot
persistent channel hands work to that owner; the publisher serializes
producers. A timeout or ambiguous wake retains callback storage, session
and task even when an operation may have completed. The worker must be
joined/acknowledged before its channel is freed. There is no forced reset.

Each session holds a kernel-captured task reference, a bounded 8..16 MiB
window and its own handles/CPU leases. Its kernel bridge checks administrator
privilege and replaces task-reference hooks with actual XNU calls. The future
IOService must retain standard IOKit security checks and pass copied kernel
records. No user-provided task identity, AGX compatibility grant or accelerator
property is added. The diagnostic byte budget is private and is not a CPU
count gate or a new wire ABI. Parent VM/root leases outlive every session.

The descriptor owner must remove all IOMemoryMaps and then cached descriptors
before a final CPU unmap, free or shutdown can release BO backing. Failures
quarantine the session. The return guard first seals admission, drains
connections in the owner context, then applies the V110 stream/root/pin
retirement sequence. Actual IOService publication and real-task lifetime
proofs remain unqualified; the prepared object is not linked or activated.

Evidence: ../../../../build-env/artifacts/native-client-session-integration-v1/result.json


## Diagnostic IOService ownership preparation (2026-11-14)

Publication keeps one active diagnostic connection and retains it before
opening its core, so a rejected/uncertain open cannot free callback storage.
The root/opening-task identity comes from IOKit/current_task, not the wire.
Normal IOKit MAC/filter checks remain external and are not bypassed.

A descriptor lock serializes actual map creation against revocation. Its
independent set retains every map; force-unmap must succeed before BO backing
can be released. Reference requests may only find a recorded existing map.
A failed map-record/unmap keeps its map, descriptor, task, connection and
VM/root leases. Closing admission uses owner-side TryLock plus pumping,
avoiding a deadlock against a producer waiting for that owner. Closed Mach
ports may remain, so synchronization infrastructure outlives them; no BO,
live CPU translation, explicit task reference or VM lease may do so.

A running callback may outlast a timeout. Only the atomic lost latch is
written by the timed-out caller; reports are no longer sampled or rewritten
while that worker can run. The persistent session is never reset or freed.
Actual XNU wait/wake and descriptor API objects compile, but publication
and revocation have only been exercised with host framework peers so far.

Before activation, move the opt-in profile from synchronous platform start
to one return-guarded owner worker. Keep pending-start, active client and
uncertain-delivery holds in both return paths. Only after the service drains
may the V110 stream/root/TLB/pin retirement sequence run. The signed process
probe and its RAM-root launch job must be bound to that same profile.

Evidence: ../../../../build-env/artifacts/native-client-iokit-integration-v1/result.json
