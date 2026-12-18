# Ace 6 Adreno 830 port

Use [Direct Metal](direct-metal/README.md) for the current 23G90 RAM build.
The following notes cover the previous backend and its diagnostic history.

**V164 hardware: leased sessions on authenticated IOKit admission.**
The opt-in wide automatic profile runs a bounded admission probe on the
existing VM worker before opening each ordinary diagnostic connection.
It uses the authenticated opening task and two retained NativeClientSession
instances, with disjoint windows at 0x50000000 and 0x50800000. Each allocates
and maps a real native16 BO, reports its own device-info range and refuses
its private range. Closing A leaves B queryable; both tasks and all mappings
retire before normal Metal initialization proceeds. A failed or uncertain
probe stays allocated, retains the connection and blocks return.

Host coverage includes four repeated dual-session lifecycles on the native16
backend, the preceding thirty integration cases and the existing IOKit shell
ASan/UBSan regression. V164 hardware logged two successful admission probes,
then the standard Metal four-frame test passed 14,246,400 pixel comparisons,
nine GPU submissions and complete display/GPU/SMP/USB return. The user
confirmed the four changes, desktop, touch and battery.

These are two kernel sessions within each authenticated connection's admission
diagnostic. Independent concurrent Mach ports, multiple userspace processes
and leased automatic GPU submission are not hardware-qualified by this test.
The publication still admits one connection at a time and retains exclusive
scanout. Evidence: ../../../../build-env/artifacts/v164/hardware-parser-result.json

**V163 hardware round complete; leased automatic session routing host verified.**
NativeClientSession now optionally routes submit/wait through a kernel-bound
leased AutomaticSubmission queue. The VM worker checks queue, lease and task
identity before opening; command mappings are tracked for the planner. Close
stops admission, drains completion, revokes CPU views, releases user objects,
retires the private image and only then removes the session claim. Three new
native16 host cases exercise session submit/completion/close, wrong-queue
refusal and uncertain ring publication retention; the preceding 27 integration
cases and pool tests also pass.

V163 linked these changes and ran a bounded kernel bookkeeping check for two
device-info windows, wrong ownership, closed admission and stale tokens.
The unchanged system Metal test then presented four full-resolution frames:
14,246,400 pixel comparisons, nine automatic GPU submissions, display restore,
GPU cleanup, eight-core return and USB cleanup passed. The user confirmed
all four changes, desktop, touch and battery. Android Root, original slot a,
name-identified ADSP and PMIC were verified after normal boot completion.

This round exercised the new lease/device-info bookkeeping on hardware and
the existing complete Metal path. Concurrent IOKit clients and the newly
leased session submission route were not activated in the hardware profile.
They remain the next integration step. V163 is the latest qualified regression
checkpoint; V162 is retained.
Evidence: ../../../../build-env/artifacts/v163/qualification.json

**Per-client device information and memory-session lifetime, host verified.**
NativeClientSession can now bind a VM-owner-issued window lease for its
memory-only methods. The owner derives GetDeviceInfo's VA range from the live
lease, preserving the board's chip/GMEM/UBWC facts; caller-supplied geometry
must match. Each call and CPU-view request rechecks owner, token, admission
and geometry on the serialized VM worker. The private command-image range
is excluded. A lease admits one retained session, so another connection
cannot duplicate its mappings or release its window while it is attached.

Normal close closes admission, removes CPU views and client mappings, detaches
the submit core, then drops the session claim. The VM owner separately releases
the window. Failed open unwinds its claim only after core cleanup; failed
cleanup or uncertain executor delivery retains the session, task and window.
An owner-thread failure also quarantines the lease. Producer-thread uncertainty
retains the claim without mutating the owner-serialized pool.

Nine native16 Windows host cases cover two different window sizes, board-fact
preservation, foreign/private-range refusal, duplicate sessions, closed/stale
leases, failed open, failed close, executor loss and malformed bindings. Four
legacy session cases, eleven legacy automatic cases, three leased automatic
cases and the pool claim tests pass. The helper also compiles to freestanding
ARM64. Task/view/MMIO callbacks remain models; this is not an XNU link or a
hardware qualification. Leased sessions do not yet expose submission; next
integration binds their automatic queues through IOKit admission. Live
concurrent clients remain disabled, and V162 remains the hardware checkpoint.
Evidence: ../../../../build-env/artifacts/client-device-info-windows-v3/review.json

**Next multi-client preparation: automatic queue bound to window leases.**
The kernel-only prepareClient entry binds the automatic queue to an owned
window lease, retained task identity and idle proof. It validates the same
geometry at each ready check, refuses new work after admission closes, and
tracks each planned submission with a monotonic lease ticket. Completion
requires both the existing fence/completion checks and the bound idle proof.
Uncertain failures quarantine the corresponding lease.

A leased private image may be retired at verified idle after admission closes,
without stopping the whole CP. User mappings and CPU views must still retire
before the VM owner releases the window. The legacy prepare/retire path keeps
its original stopped-master requirement. New leased clients may be prepared
while the CP is running only at verified idle.

Windows host integration uses the retained native16 memory, VM, ring, submit
and user-client code from the V162 snapshot. Only allocation portability and
OS test shims are adapted; MMIO and GPU completion remain modeled. All eleven
legacy scanout/automatic cases and three leased cases pass: independent plans,
wrong-task admission refusal, idle gating, A retirement while B stays usable,
warm admission into a recycled window, parse refusal, and uncertain ring
publication retention. Final shared-ring completion is acknowledged by its
owner before teardown. No live IOKit admission policy or user ABI is changed,
and no new hardware qualification is claimed. All files stay in the workspace.
Evidence: ../../../../build-env/artifacts/leased-automatic-windows-v7/result.json

**Next multi-client preparation: command-window ownership and retirement.**
ClientCommandWindowPool reserves disjoint user/private VA pairs in caller-owned
storage. Capacity and aperture are supplied by the VM owner. Each lease carries
its pool identity and a monotonic token; task identity, current job ticket and
admission state are checked before state changes. A closing lease is retained
until its job completes at actual idle and both GPU mappings and CPU views are
retired. Uncertain leases remain reserved and block final return. Reused
addresses have a new token, so stale completion/close calls cannot affect them.

Tests cover eight concurrent reservations, two real command plans, foreign
references, wrong task/pool identities, incomplete/duplicate/stale job reports,
partial retirement, retained uncertainty, aperture/size boundaries and 1,000
reuse cycles. The complete runtime grammar and the geometry header's original
C interface also pass. A freestanding ARM64 object compiles using the local
Windows compiler; this is not an XNU kernel link or hardware qualification.
All outputs and temporary files remain inside the workspace.

The pool is kernel-only bookkeeping and requires serialized VM-owner calls,
retained task identities and real completion/unmap proofs. It is not exposed
through the user ABI. The live IOKit publisher's single-client gate is unchanged;
admission, per-client device information and automatic-queue binding are the
next integration work. V162 remains the hardware-qualified checkpoint.
Evidence: ../../../../build-env/artifacts/client-window-pool-host-v2/result.json
and ../../../../build-env/artifacts/client-window-pool-arm64-v2/result.json

**Next multi-client preparation: independent command windows, host verified.**
The planner can accept a kernel-selected user/private window pair, with native
page alignment, forward private relocation, non-overlap and aperture bounds.
The existing wide profile delegates to the same checks. Two independent plans
can reuse local BO handle numbers without sharing command addresses; foreign
data references, root ranges and BO records are refused. Invalid geometry
leaves the previous configuration intact. Window reservation and scheduling
remain the VM owner's responsibility; this change does not enable concurrent
IOKit clients or desktop compositor acceleration.

The two-client tests and the complete existing runtime grammar regression pass
with the workspace's Windows LLVM toolchain. All outputs and temporary files
stay inside the workspace; no kernel build or hardware test is claimed.
Evidence: ../../../../build-env/artifacts/client-command-windows-host-v1/result.json

**Build retention cleanup.**
Superseded source snapshots and redundant early USB readbacks were removed
under the user's workspace-only cleanup instruction. Original result records,
hardware logs, baseline inputs, regression fixtures and the V154/V158/V162
rollback materials remain. All 745 V162 snapshot hashes were rechecked.
The cleanup plan records every removed path; historical references to those
removed redundant copies are intentionally retained.
Evidence: ../../../../build-env/artifact-cleanup-result-v2.json and
../../../../build-env/cleanup-preservation-verification-v1.json

**V162 standard Metal discovery and full-resolution presentation checkpoint.**
Metal automatically loads NativeAdrenoMetal through IOAcceleratorES metadata.
MTLCreateSystemDefaultDevice returns the Adreno 830 device with the accelerator's
registry ID; neither manual plugin loading nor manual registration is used.
The same device renders four full-resolution IOSurface frames and GPU-blits
them to the leased panel through the automatic driver queue.

All 14,246,400 pixel comparisons, guards and tails pass. Nine submissions
complete without rejection; all 141 BO holds retire. The saved/restored
framebuffer hashes match. Backboardd has no crash, and the user observes all
four changes with normal desktop, touch and battery display. CP/GMU/SMMU
retirement, seven secondary CPU firmware-off checks, USB cleanup and return
pass. Android boot, Root, original slot a, name-identified ADSP and PMIC are
verified afterward. Initial restoration queries preceded USB enumeration and
Android boot completion; both failed records are preserved alongside the
successful third check. No flashing or slot changes occur.

V162 supersedes V158 for this bounded scope. Rendering remains a process-only
sysmem/noubwc diagnostic; compositor acceleration and concurrent native clients
remain pending. Substantive frontend problems, absent diagnostic entrypoints
and unimplemented calls still refuse completion; benign cumulative notes do
not. Evidence: ../../../../build-env/artifacts/v162/final-result.json

**V161 system Metal discovery component verified; full checkpoint remains V158.**
Metal loads the signed bundle through IOAcceleratorES metadata and
MTLCreateSystemDefaultDevice returns the Adreno 830 device with the matching
accelerator registry ID. No manual device registration or plugin load is
used by the test. Moving the base initializer before ARC rejection restores
the desktop; no backboardd crash appears in this run. The user reports all
four changes, touch and battery display normal. Nine submissions complete,
all 141 holds retire, and return/CPU/USB cleanup pass. Android boot, Root,
original slot a, name-identified ADSP and PMIC are verified afterward.

The test incorrectly treated the frontend's cumulative diagnostic count
(which includes benign notes) as an error and omitted its final measured
checkpoint. V161 is therefore not promoted for full presentation.
The next signed build follows the API's substantive-problem text and
separately rejects missing diagnostic entrypoints and unimplemented calls;
it has not run on hardware. V160's desktop failure and V159's pre-XNU CRC
refusal remain preserved with their fixes.
Evidence: ../../../../build-env/artifacts/v161/hardware-partial-result.json
and ../../../../build-env/artifacts/v161/closure.json

**V159 system Metal discovery preparation, hardware pending.**
An opt-in IOAcceleratorES metadata change names NativeAdrenoMetal. An isolated
system-image copy adds its extension-directory link to the RAM root's signed
bundle. The bundle reuses the V158 frontend and translation runtime.
The new test calls MTLCreateSystemDefaultDevice, with no manual bundle load,
device creation or MTLAddDevice call. It checks the plugin's accelerator
registry ID and then repeats the four full-resolution display frames.
The experiment is restricted to its test process while the native queue is
still a single-client diagnostic. Desktop compositor acceleration remains
pending. The original system image and firmware placement are preserved.

**V158 full-resolution presentation checkpoint (2026-11-16).**
The user observed all four changing full-resolution frames with normal touch
and battery display. All 14,246,400 pixel comparisons, surface guards and
scanout tails pass. Nine automatic submissions complete without refusal;
all 141 BO holds retire. The saved and restored framebuffer word hashes match
(df5be391a0a8b075); mappings, imports and CPU writers retire, followed by
CP/GMU/SMMU cleanup, seven secondary CPU firmware-off checks and USB cleanup.
The strict hardware parser passes. Android boot, Root, original slot a,
name-identified ADSP running and PMIC binding pass after physical restoration.
V158 is the latest qualified checkpoint for this bounded presentation scope.
The process-only sysmem/noubwc rendering mode remains diagnostic; GMEM,
compression and desktop compositor acceleration remain pending.
Evidence: ../../../../build-env/artifacts/v158/qualification.json

**V157 diagnosis and V158 root-stream correction.**
V157 preserves a root-stream plan40 refusal at index zero across later waits.
Only one blue scene appears. Automatic return, CPU shutdown, display and USB
cleanup pass; Android boot, Root, original slot a, ADSP and PMIC are verified.
The old plan40 combines length, owner and handle conditions, so it does not
identify which condition failed on hardware.

V158 removes an inconsistent 64 KiB planner cap by matching the existing
submitter and pinned PM4 schema's 20-bit dword limit (4 MiB minus four bytes).
Live BO ownership, range, graph, opcode and relocation checks remain.
Host tests cover 80 KiB roots and children, the exact hardware maximum,
oversized/empty/unowned/handle-mismatch refusals in both VM geometries.
Root refusals now retain the actual request and a distinct subcondition.
With the same renderer and workload, V158 completes the formerly refused
four-frame sequence. The old V157 record does not retain the rejected root's
exact length; its combined code40 alone cannot reconstruct that value.

**Full-resolution bring-up V155/V156 (2026-11-16), not qualified.**
An isolated Turnip build explicitly disables an unused GMEM input-attachment
group only when recording proves forced sysmem is possible. It latches that
decision for the render pass, preserving default/autotuned rendering,
forced-GMEM priority, and the unbacked-transient fallback. The unchanged
baseline first reproduces the allocation/emission regression; the isolated
fix passes 252 host cases with ASan/UBSan and compiles/links for ARM64/iOS16.5.
The full-size Metal application uses process-only sysmem/noubwc/nocb flags;
its target is 1272x2800, with ordinary automatic GPU full-frame blits.

V155 refused an uncompressed TILE6_3 texture. Its descriptor is decoded from
the pinned A8xx schema and FDL layout code. The V156 kernel adds single-level,
single-layer RGBA8 tiled storage, checking 4 KiB base/slice units, row
alignment, 16-row padding, and ownership of the entire encoded slice.
Existing linear/GMEM rules remain. Regression tests cover changed dimensions,
read-only imported data, immutable descriptor relocation and 20 refusal
controls in each VM geometry. Automatic queue, import, display-session and
IOKit lifecycle regressions also pass.

On V156 the user saw one blue scene, with touch and battery normal.
Three submissions complete, all 43 BO holds retire, and a fourth submission
is refused. The later successful wait overwrites the shared last-stage
diagnostic, so its exact refusal is not established. Display restoration,
secondary CPU shutdown, USB cleanup and automatic return pass; Android
restoration is verified after reconnection: boot, Root, original slot a,
name-identified ADSP running and PMIC binding pass.

The next diagnostic kernel preserves the refusal reason/where/detail/count
on USB pages 16/17 and 16 surrounding snapshot words on pages 18..21.
The regression fails before the fix and passes afterward across a successful
wait, while retaining normal cleanup and corruption detection. This kernel
is linked for eight cores and has not been hardware tested. V154 remains
the qualified presentation checkpoint; four full-resolution frames,
GMEM/compression and compositor integration remain pending.
Evidence: ../../../../build-env/artifacts/v156/hardware-observation-result.json

**V154 physical inset-target presentation checkpoint (2026-11-16).**
Four changing 64x64 Metal AIR frames are drawn into an IOSurface. Ordinary
Metal blit commands GPU-fill the firmware framebuffer background and copy
64 rows per frame to (256,512). Metal2Vulkan, Turnip and the driver automatic
queue handle every submission; no host frame replay or CPU test-pixel upload
to scanout is used. The user saw the inset color block and background change,
followed by the desktop, with touch and battery display normal.

All 14,246,400 full-panel pixel checks, four 16 KiB surface guards and four
7680-byte scanout-tail checks pass. Nine submissions complete at fence 10;
all 103 BO holds, 23 CPU views and 25 task references retire. The independent
kernel record retains the successful lease mode, original backup hash and
first successful import until restoration, so early log-ring loss does not
remove those facts. Saved acquisition and restored framebuffer word hashes
match (df5be391a0a8b075), with mappings revoked, imports zero and CPU writers
released. The strict parser requires both the measured application checkpoint
and independent kernel lifecycle evidence; its two positive and 79 negative
controls pass.

CP/GMU/SMMU retirement, seven secondary CPU firmware-off checks, USB/touch
cleanup and automatic loader return pass. Android boot, Root, original slot a,
name-identified ADSP running and PMIC binding pass after restoration. The first
restoration query preceded ADB enumeration; that failed query is preserved,
alongside the successful second verification. No partition writes or slot
changes occur. V154 supersedes V149 as the latest fully qualified checkpoint
for this bounded presentation scope. Full-resolution shader rendering and
desktop compositor acceleration remain pending; the default render policy
and eight-core support are preserved.
Evidence: ../../../../build-env/artifacts/v154/qualification.json

**V153 pixel-readback component (2026-11-16); complete lease audit pending.**
The final bounded checkpoint preserves all four measured full-panel hashes:
14,246,400 pixel checks and both guard regions pass. Nine submissions finish
with no refusals and all 117 BO holds retire. Automatic return, framebuffer
restoration, CPU writer release, eight-core shutdown, USB cleanup and Android
boot/Root/slot-a/ADSP/PMIC restoration pass. The user saw black/white background
changes, but did not see the corner color block; round-corner occlusion is
possible and has not been established. Touch and battery display were normal.
The strict whole-run parser still refuses the missing initial kernel lease
BEGIN/IMPORT records. Its rejection and the separately qualified pixel
component are preserved. V149 remains the latest fully qualified checkpoint.
The next diagnostic moves the target to (256,512) within the panel.
Evidence: ../../../../build-env/artifacts/v153/hardware-observation-result.json

**V152 physical display observation (2026-11-16), full proof export pending.**
The Metal application renders four changing 64x64 IOSurface frames. Each
presentation GPU-fills the physical framebuffer background, then copies 64
rows through the automatic driver queue. The user saw the background and
small color block changes and confirmed normal touch and battery display.
Nine submissions complete with zero refusals; all 103 BO holds retire.
Display unimport/restoration, CPU writer release, seven secondary CPU stops,
USB/touch cleanup, automatic loader return and Android restoration pass.
The final application success marker and fourth frame hash are present,
but the console head/tail ring dropped the first three frame records and
early lease evidence. The strict parser rejection is preserved; V149 remains
the latest fully qualified checkpoint. Full-resolution rendering and desktop
acceleration remain pending.
Evidence: ../../../../build-env/artifacts/v152/hardware-observation-result.json

**V151 hardware result (2026-11-15): presentation failed, normal return passed.**
The user saw only the desktop, with touch and battery normal. The process-only
sysmem marker was present, but the runtime still retained a GMEM descriptor.
Turnip emits both GMEM and sysmem input-attachment draw states; the planner
walks both. A GMEM descriptor alone therefore does not establish the pass's
actual render mode. The lease was unmapped and restored with imports zero
and CPU writers released; seven secondary CPUs and USB/touch cleanup passed.
The full automatic-runtime summary is absent from the exported log, so that
broader qualification is not claimed. Android boot, Root, original slot a,
name-identified ADSP and PMIC binding passed after restoration.
Evidence: ../../../../build-env/artifacts/v151/failure-diagnosis-1.json

A completed private
image is verified before a replacement candidate may reuse its mirror or
planner. Rejected candidates can then retire without comparing old device
bytes to new unsubmitted bytes. ASan/UBSan regressions cover both refused
replacement cleanup and retention of an actually corrupted completed image.
The display probe has an explicit process-only TU_DEBUG=sysmem diagnostic
build to isolate presentation from unsupported GMEM tile descriptors. This
does not change the default render policy or add a permanent sysmem limit.
Driver-side automatic submission remains in use. V149 remains qualified.

**Firmware-scanout presentation candidate: V150 (2026-11-15), hardware attempt failed.**
The new kernel links an explicitly enabled exclusive display lease. CPU
presenters share its gate; GPU completion, task-map revocation and SMMU
retirement precede full rounded framebuffer restoration and readback.
The signed Metal probe draws four full-panel IOSurface frames and presents
through ordinary Metal blits and the automatic native queue. No host replay
or CPU test-pixel upload is used. Host lifecycle/failure tests, ARM64 objects,
27 GPU source checks, kernel link, payload contracts and 69 parser refusal
controls pass. The RAM-only attempt entered XNU and passed runtime USB readback,
but the user saw only the desktop. Two submissions completed before another
request was refused; safe-return protection retained resources. V149 remains
the latest hardware-qualified result. Presentation and compositor acceleration
remain pending. See the preserved V150 failure diagnosis and runtime snapshot.
Evidence: ../../../../build-env/artifacts/v150/prelaunch-review.json

**Metal IOSurface imported-page hardware checkpoint: V149 (2026-11-15).**
The Objective-C Metal application reuses one 64x64 RGBA8 IOSurface and one
texture for eight changing frames. Each frame changes the foreground,
background and highlighted quadrant, commits an actual Metal command buffer,
and waits for GPU completion through Metal2Vulkan, Turnip and the automatic
native queue. No host-captured frame is replayed. After a single CPU guard
initialization, the CPU only reads the target: all 32768 pixel checks and
eight full 16384-byte padding/guard checks pass. All eight commands reach
Metal Completed; final full-allocation FNV64 is 28b3313b2bec0b25.

One imported surface serves eight read/write jobs and eight post-fence
acquisitions, with physical-page cache maintenance. Nine native submissions
(one initialization plus eight application draws) complete at fence 10. All
107/107 BO job holds retire. All 26 BOs retire through 14 explicit free RPCs
and twelve process-death reclamations; all 23 CPU views and 25 task references
balance. CP/GMU stop, both SMMU banks, backing memory, eight-core shutdown,
touch cleanup and USB recovery pass, followed by automatic loader return.
The 64 KiB runtime USB full-SHA readback passes. The user confirms desktop,
touch and battery display normal; Android boot, Root, original slot a,
name-identified ADSP running and PMIC binding are verified after restoration.
No partition writes or slot changes occur.

This application-only extension reuses the V148 kernel unchanged, including
its 27 compiled GPU sources and zero compiler warnings. The prelaunch review
seals 506 inputs; parser controls pass two positive layouts and 101 negative
cases. Native ABI and rollback binaries remain unchanged. This qualifies
continuous offscreen IOSurface rendering; display presentation and desktop
acceleration remain pending.
Evidence: ../../../../build-env/artifacts/v149/hardware-parser-result.json
Final result: ../../../../build-env/artifacts/v149/final-result.json

**Metal IOSurface imported-page hardware checkpoint: V148 (2026-11-15).**
The Objective-C Metal application creates a 64x64 RGBA IOSurface and wraps it
as a Metal texture. Its actual 256-byte row stride and 32768-byte allocation
are queried at runtime. AIR vertex/fragment shaders render through Metal2Vulkan,
Turnip and the automatic native queue into the imported application pages.
The CPU verifies every byte after completion: 1024 orange and 3072 blue pixels,
plus all 16384 padding/guard bytes still equal to the initial 0x5a pattern.
Full-allocation FNV64 is c94b1ab2af51ab25; Metal status is Completed. The CPU
does not paint the target after GPU submission. This is offscreen shared-page
rendering; display presentation and desktop acceleration remain pending.

One imported BO is held through submission and the real fence, with one
read/write use and one successful post-fence acquisition. The native16 backend
maintains imported physical pages before device ownership and after writes.
Imported data is not dereferenced through a nonexistent kernel CPU mapping.
Imported executable roots, nested IBs, shaders and frozen descriptor inputs
remain rejected; live readable/writable data uses the mapped task pages.
Cache-maintenance failure retains job references and pins. Host ASan/UBSan
controls exercise sequential imported reads/writes, busy free, publication and
acquisition failures, invalid executable imports and complete cleanup.

Hardware completes two native submissions (initialization plus the app draw),
fence 3 / WPTR 147, and 16/16 BO job holds. All 24 BOs retire: 13 explicit free
RPCs and eleven reclaimed on controlled process exit. All 21 CPU views and
23 task references balance. CP/GMU stop, both SMMU banks and backing release,
eight-core shutdown, touch cleanup and USB recovery pass. The user confirms
desktop, touch and battery display normal. Android restoration is checked
separately before the final result is sealed. No partition or slot writes occur.

All 27 GPU sources compile with zero compiler warnings. The prelaunch review
seals 504 inputs; parser controls pass two layouts and 45 negative cases.
The original V147 archives, native ABI and rollback binaries remain unchanged.
Evidence: ../../../../build-env/artifacts/v148/hardware-parser-result.json
Final result after Android verification: ../../../../build-env/artifacts/v148/final-result.json


**Metal AIR shader-render hardware checkpoint: V147 (2026-11-15).**
The actual Objective-C Metal frontend loads the pinned runtime's authored AIR
fixture, creates colored_vertex/colored_fragment pipeline states and commits
one Metal render command buffer through Metal2Vulkan and signed Turnip to
Adreno 830. A 64x64 RGBA8 buffer-backed texture contains 1024 orange pixels in
the top-left quarter and 3072 blue pixels elsewhere. The application reads and
checks all 4096 pixels and every other word of the 1 MiB backing buffer. All
1032192 guard bytes remain zero; full-buffer FNV64 is b011419811feab25. Metal
status is Completed. The CPU initializes zero guards and computes the expected
picture; it does not paint the rendered target after the GPU commit. This is
offscreen rendering, not screen presentation or system-wide Metal discovery.

Two native submissions complete (runtime initialization and application draw),
with final fence 3 and WPTR 147. Runtime graph planning visits 33 streams,
applies 57 relocations and snapshots 8945664 input bytes without a captured
frame contract. All 15 submitted BO holds retire. The device creates/maps 23
BOs: 13 explicit free RPCs plus ten reclaimed through controlled client-death
teardown. All 21 CPU views and 23 task references balance. CP/GMU stop,
SMMU/root/backing retirement, eight-core shutdown, USB recovery/readback and
touch cleanup pass. The user confirms desktop/touch/battery normal. Android
boot, Root, original slot a, name-identified ADSP running and PMIC binding are
restored. No partition writes or slot changes occur.

The runtime planner now handles bounded indirect FS texture state and A8xx
GMEM descriptors. GMEM TILE6_2 uses an on-chip offset (zero is valid) and byte
pitch, checked against the pinned 12 MiB catalog extent without treating the
offset as a client VA. Ordinary texture memory still requires owned readable
backing. PM4 commands and descriptors may share a BO: binding a descriptor
base does not type every byte in that BO. Explicit indirect ranges and typed
bindless prefetch ranges are validated; the source BO remains immutable in
private storage. Unknown layouts, malformed extents, unsupported flags and
role conflicts remain refused. This is a bounded trusted-compiler diagnostic
path, not shader-ISA validation or an unrestricted Vulkan interpreter.

Hardware records four indirect loads and four validated texture records,
including two GMEM records. The typed-descriptors counter counts only bindless
prefetches and is zero in this indirect-only workload. The prelaunch parser's
incorrect positive-count expectation and its rejection are preserved. A
separate postrun parser applies the source-defined counter semantics while
retaining all pixel, fence, resource and return requirements. ASan/UBSan
controls on the unchanged booted planner demonstrate indirect-only count zero,
explicit bindless count one, shared command/descriptor allocation and retained
invalid-state refusals. Raw log, booted kernel and sealed prelaunch inputs are
unchanged. This run does not qualify bindless texture/sampler use.

All 27 GPU kernel sources compile with zero compiler warnings. 496 prelaunch
inputs are archived; native ABI and rollback binaries are unchanged. Earlier
unsuccessful V143-V146 attempts remain failed records. The compact kernel is
verified against its raw linked kernel as in the frontend checkpoint. Wider
Metal workloads, GPU execution using imported application resources, additional
texture layouts, presentation and desktop acceleration remain pending.

Evidence: ../../../../build-env/artifacts/v147/final-result.json
Counter analysis: ../../../../build-env/artifacts/v147/descriptor-counter-analysis.json

**Metal GPU blit hardware checkpoint: V142 (2026-11-15).**
The actual Objective-C frontend now commits application work through Metal,
Metal2Vulkan and Turnip to the wide automatic native queue. A Metal blit encoder
fills 64 KiB at offset 65536 with byte 0x6a, then a second command copies that
range to offset 262144 in the same 1 MiB MTLBuffer. Each command reaches Metal
Completed status. All 262144 words are read and independently checked after
each operation, including source and untouched guards. Full-buffer FNV64 is
d3a3cebb4f072245 after fill and e88ba869df229c81 after copy. This particular
copy source is the uniform GPU fill; nonconstant Metal copy workloads remain
additional coverage. CPU code supplies the initial distinct guard pattern; it
does not fill/copy the checked target ranges after the Metal commits.

Hardware records three accepted/completed native submissions (one runtime
initialization plus two application blits), zero rejections, final fence 4 and
WPTR 189. Runtime parsing visits nine streams and applies 24 relocations, with
19/19 BO job holds retired. All 21 created/mapped BOs retire; 14 have explicit
free RPCs and seven are reclaimed by controlled process-exit teardown. The
legacy result key initialization_submissions counts all three; separate
runtime_init_submissions=1 and application_blit_submissions=2 disambiguate it.
All 19 CPU views and 21 task references balance. CP/GMU stop, page-table/backing
retirement, eight-core shutdown, touch cleanup, USB recovery/readback and normal
automatic return pass. Desktop/touch/battery are user-confirmed normal. Android
boot, Root, original slot a, ADSP running and PMIC binding are restored.

The original 528-byte Metal device ABI gate, complete whole-buffer checks,
real fence/driver completion proofs and process-exit ownership requirements
remain. The compact kernel and pinned frontend/runtime are reused; no kernel
packet policy change is needed for these application blits. Source/launch
inputs and returned log are sealed. No partition write or slot change occurs.
No application AIR/SPIR-V shader draw, presentation, system plugin publication,
GPU use of imported application buffers or unrestricted Metal is qualified.
V132 remains the latest actual shader-render proof. Next is Metal shader
encoding and independent pixel readback, followed by presentation.

Evidence: ../../../../build-env/artifacts/v142/final-result.json

**Objective-C Metal frontend hardware checkpoint: V141 (2026-11-15).**
The signed frontend-only process opens NativeBridgeMetalDevice directly through
the actual AdrenoMetal frontend on the matching iOS 16.5 userland. The original
_MTLDevice runtime instance size is 528 bytes and the frontend ABI gate remains.
MTLDevice identity/protocol, a shared MTLBuffer, its length/contents/label, an
MTLCommandQueue and an uncommitted MTLCommandBuffer/status/protocol are verified.
All 262144 words of the 1 MiB buffer match; FNV64 is 8fab620e3ec6c955. No app
command buffer is committed, no application shader is executed, and OS-wide
Metal discovery/presentation is not published.

The frontend retains its device for process lifetime. Explicit profile 18
therefore tests one controlled process exit; the original automatic profile's
zero-death requirement remains. The existing task-bound close/revocation,
completed GPU fence, balanced references, CP/GMU stop, VM/root retirement and
return requirements remain. Hardware reports one initialization submission,
fence 2/WPTR 97, 19 allocated/mapped BOs, 14 explicit free RPCs and five resources
reclaimed by client-death teardown. The free RPC counter is not a total cleanup
counter. All 17 CPU views and 19 task references balance, all five submitted
job holds retire, and the native VM fully retires before returning. Eight-core
shutdown, USB recovery/readback and touch cleanup pass. The user confirms the
desktop/touch/battery display normal. Android boot, Root, original slot a, ADSP
and PMIC binding are restored; no partition writes or slot changes occur.

The frontend diagnostic count includes informational notes: six notes and an
empty real-error string are observed. The probe checks the real-error text and
an independent missing-selector callback (both clear), while preserving the
note count. V140's incorrect all-notes-are-errors verdict remains a failed
attempt. Raw returned logs remain unchanged; the parser can recover complete
records with interleaved log prefixes, and still rejects incomplete fields.

The full frontend exceeded the sealed payload budget. A separate kernel copy
removes local/debug symbols; the raw linked kernel is preserved. Mach-O header,
non-LINKEDIT segment bodies and VM layout compare exactly; only LINKEDIT and
symbol-table load commands change. This compact kernel boots and returns on
hardware. Payload size is 33000104 bytes, within the existing 32 MiB contract.
No plugin/discovery marker is added. All 27 GPU kernel source objects compile
with zero warnings; ABI and rollback binaries remain unchanged. 492 prelaunch
inputs are sealed. Host board callbacks verify expected client death and
resource retirement; hardware qualification comes from the V141 returned log.

Next: commit actual Metal encoding, verify independently computed rendered
pixels, then qualify resource imports and presentation. V132 remains the latest
shader/texture-render checkpoint; this stage qualifies frontend object and
process-exit lifecycle, not general Metal rendering or system acceleration.

Evidence: ../../../../build-env/artifacts/v141/final-result.json

**Metal2Vulkan runtime hardware checkpoint: V139 (2026-11-15).**
The actual pinned AdrenoMetal Rust C bridge opens Metal2Vulkan on signed Turnip,
creates the Adreno 830 device and verifies a 64 MiB shared buffer through its
Metal-shaped resource API. All 16777216 words match the application pattern;
full-buffer FNV64 is 3a905fd48f5def21. This is the runtime C ABI, not an
Objective-C MTLDevice registration or an application Metal draw.

Device construction itself issues a real Vulkan timestamp-query submission.
The wide automatic owner accepts and completes that job without a captured-frame
contract: three command streams, eight runtime relocations, 212992 copied input
bytes, fence 2, final WPTR 97. Its six CP_MEM_WRITE packets, two catalog-selected
64-bit CP_REG_TO_MEM timestamp reads, and one A8xx CP_BARRIER are validated at
runtime. The timestamp register comes from pinned Mesa A8xx XML. Owned-memory
copy/arithmetic and zero-operand wait forms have host coverage; no CP_MEM_TO_MEM
packet executes in this hardware run. Numeric timestamp accuracy, application
rendering and GPU-origin IRQ delivery are not qualified here.

The native topology covers 2 GiB with 1027 table pages (4 MiB plus native-page
padding allocated). The cold resource profile exposes a 512 MiB client area;
the executed automatic profile exposes 256 MiB at 0x10000000 and owns a separate
256 MiB read-only snapshot at 0x30000000. CP slices and the 12 MiB GMEM window
remain reserved. Complete root/L2/L3/padding audit is independent of the table
builder. The wide snapshot copies and checks frozen BO extents rather than
comparing every unused address-space gap. The kernel checks command, shader,
descriptor and job lifetimes; the application checks its shared buffer.

The device/buffer lifecycle creates 18 owned BOs and one imported host BO; all
19 map and free. Imported BOs now have their own counter, and the stop condition
accounts for both creation paths. Sixteen CPU views, eighteen task references
and all five submitted BO job holds balance. Import lifetime accounting does
not admit imported buffers to the automatic executable-input path: it still
requires owned CPU-backed sources. All CP/GMU stop, root/backing retirement,
eight-core shutdown, touch cleanup, USB recovery and 64 KiB runtime USB SHA
readback checks pass. Desktop/touch/battery are user-confirmed normal. Android
boot, Root, original slot a, name-identified ADSP running and PMIC binding are
restored. No partition write or slot change occurs.

Host ASan/UBSan tests cover large BOs and high-VA invalidation, both geometries,
changed runtime commands/addresses, timestamp register/flags, writable extents,
private/self-modification refusals, import/map/free accounting, actual board
callbacks and retained uncertain outcomes. These peers are software models;
V139's returned log provides hardware proof. All 27 kernel GPU sources compile
with zero compiler warnings. The native ABI and rollback binaries are unchanged;
364 prelaunch inputs are archived. Earlier unsuccessful boots remain explicitly
failed records; V139 is the complete combined initialization/memory checkpoint.

The Objective-C Metal frontend, AIR application pipelines, GPU use of imported
application resources and system presentation remain pending. The bounded
single in-order queue, no ring wrap, unsupported descriptor forms, explicit WC
coherency and unqualified Vulkan conformance still apply. V132 remains the
latest actual shader/texture pixel-render proof. Next work connects the Metal
frontend and validates application encoding and rendered output on this path.

Evidence: ../../../../build-env/artifacts/v139/final-result.json

**Automatic texture-sampling hardware checkpoint: V132 (2026-11-15).**
Actual signed Turnip samples three separately uploaded 16x16 linear RGBA8
textures through a Vulkan combined image/sampler descriptor. The nearest/repeat
fragment shader applies specialization-controlled coordinate offsets. Draw
sizes are 48x40, 64x32 and 32x48. All 5504 pixels and remaining words in each
64 KiB readback buffer match independent CPU references. Full-buffer FNV64 is
412e306e204efdc5, 47ad5bb8c902c725 and 3896e83dcca3b765 respectively. No host
command capture/scene-specific contract occurs between draws; rendering is
offscreen and does not yet present these frames on the desktop.

The runtime planner now recognizes packed A8xx bindless base registers,
preserves their descriptor-size tag while relocating table pointers, follows
bindless LOAD_STATE6 prefetches, freezes descriptor tables in private storage,
and resolves referenced linear texture ranges against owned BOs. Dimensions,
row stride, format, plane/mip/sample mode, permissions and sampler fields are
checked. Unsupported compressed/tiled/array/multiplanar/indirect forms remain
refused. The texture image stays a live pinned GPU-read dependency; commands,
shader code and descriptor tables use immutable private snapshots. Register
policy comes from pinned Mesa XML rather than recorded frames.

Hardware records three accepted/completed submissions, fences 2..4, WPTR 189,
three descriptor tables, three texture records, 78 stream visits and 123
relocations. 30/30 BO job holds retire; all 24 allocations/maps are freed;
21/21 CPU views and 23/23 task references balance. CP/GMU stop, SMMU/backing
retirement, eight-core shutdown, touch cleanup, USB recovery and 64 KiB runtime
USB SHA readback pass. Desktop/touch/battery are user-confirmed normal. Android
boot, Root, original slot a, name-identified ADSP and PMIC binding are restored.
No partition writes or slot changes occur.

The booted counter reports nonzero sampler records only. This probe's valid
nearest/repeat default sampler is all zero, so `samplers=0` is expected. The
original prelaunch parser expected three nonzero records and its rejection is
preserved. A separate postrun parser applies the correct zero-record expectation,
with pinned Mesa encoding analysis and an explicit zero-sampler ASan/UBSan
control on the unchanged runtime planner. All typed sampler-prefetch validation,
fence, pixel, backing and cleanup requirements remain. The original raw log,
prelaunch parser and sealed source archive are unchanged. This telemetry count
does not measure the number of sampler-prefetch uses.

Host tests include changed descriptor dimensions/addresses, tagged relocation,
12 invalid descriptor/prefetch controls, actual IOKit/native16 dependency holds,
mutation isolation, repeated submission/retirement and legacy drawing regression.
All 27 GPU kernel sources compile with zero compiler warnings. The first V131
package was not booted because its inherited USB version labels failed review;
V132 corrects packaging labels while retaining the same reviewed kernel. 341
prelaunch inputs are archived; ABI and rollback artifacts remain unchanged.

Qualified scope is linear, single-plane, single-level RGBA8 with nearest/repeat
sampling on the existing bounded automatic queue. Wider texture formats,
filtering, compressed/tiled surfaces, unrestricted Vulkan, conformance,
AdrenoMetal/metal2vulkan presentation and desktop acceleration remain pending.

Evidence: ../../../../build-env/artifacts/v132/final-result.json
Counter analysis: ../../../../build-env/artifacts/v132/sampler-counter-analysis.json

**Automatic runtime submission hardware checkpoint: V130 (2026-11-15).**
Actual signed Turnip generates and submits three changed Vulkan frames in one
process/device lifetime without a host capture/rewrite step: 48x40 blue/yellow,
64x32 red/green, and 32x48 blue/yellow. Dimensions and fragment specialization
change real compiler/command input. The signed application verifies all 5504
pixels and the remaining guards of each 64 KiB readback buffer. Full-buffer
FNV64 values are a482424127bf65a5, d4d56338a9bccb25 and e8b41f7337c68925.
Real fences advance 2, 3, 4; final ring WPTR is 189. These are offscreen tests,
not desktop presentation.

`RuntimeSubmissionPlan.h` traverses PM4 graphs, resolves its own live BO inventory
and address roles, and generates relocations at runtime. The generated
`A8xxRuntimePolicy.h` contains register metadata from pinned Mesa A8xx XML,
not captured command bytes. `AutomaticSubmission.h` owns private snapshots,
original BO job holds, actual submission, fence waits and retirement. Snapshot
storage is reused only after a real idle check. No captured-frame/Golden-byte
comparison approves the automatic branch. Legacy V125/V127/V129 exact-fixture
diagnostics remain separately available for regression.

Hardware records three accepted/completed submissions, zero rejections, 78
runtime code-stream visits, 120 relocations, 933888 copied BO bytes and 24/24
balanced BO job holds. All 18 allocations/maps are freed; 15/15 CPU views and
17/17 task references balance. The driver checks immutable snapshots and
lifetimes; the application independently checks pixels. CP/GMU stop, page-table
and backing retirement, eight-core shutdown, touch cleanup, USB recovery and
64 KiB runtime USB SHA readback pass. The user confirmed desktop/touch/battery
normal. Android boot, Root, original slot a, name-identified ADSP running and
PMIC binding are restored; no partition writes or slot changes occur.

This is a bounded untextured A8xx subset on one in-order diagnostic queue,
with a 4 MiB user VA area and separate 4 MiB private snapshot. Unknown commands,
indirect texture/sampler tables and unsupported dependency forms are refused.
Ring wrap, general shader-ISA validation, production scheduling, unrestricted
Vulkan, conformance and AdrenoMetal/metal2vulkan presentation are not qualified.
Next work expands runtime texture/descriptor coverage and connects automatic
submission to Metal translation and presentation rather than scene-specific
captured contracts.

Host ASan/UBSan parser, actual IOKit/native16 and board callback tests pass,
including changed shader/scalar data, relocated BO addresses, mutation isolation,
refusal/retention controls and legacy regression. These are software models;
only the returned V130 log and app readbacks qualify the hardware claims.
All 27 GPU kernel sources compile with zero compiler warnings. 404 prelaunch
inputs are archived; NativeAdreno ABI and rollback artifacts are unchanged.

Evidence: ../../../../build-env/artifacts/v130/final-result.json

**Turnip offscreen shader-render hardware checkpoint: V129 (2026-11-15).** The
actual signed Turnip library executes the owned Vulkan vertex/fragment pipeline
on Adreno 830 and draws the fullscreen triangle into a 64x64 RGBA image. The
fragment shader generates a checkerboard from gl_FragCoord. Image-to-buffer
readback and a real hardware fence complete (fence 2, WPTR 97). Both kernel and
signed Vulkan probe compare all 4096 pixels: 2048 red and 2048 green, with every
word of 48 KiB outside the pixel region unchanged/zero. The full 64 KiB buffer
matches FNV64 5f9f83fa59c37325. No CPU pixel fill exists on this execution path;
host model writes are confined to separate test sources not linked into XNU.
This qualifies one exact offscreen render fixture, not arbitrary Vulkan frames,
Vulkan conformance, GPU IRQ completion, desktop acceleration or Metal presentation.

The complete 320 KiB V128 input image is copied into a kernel-owned allocation
mapped GPU-read-only at 0xc00000; the executable root IB is at 0xc44000. All
command/state streams, shaders, constants and border colors are read from this
private snapshot. Image and readback references retain their original writable
task addresses. The generator audits 42 pointer-word relocations, including two
inactive captured shader states, and finds no unclassified address-like values
in frozen BO contents. PC_UNKNOWN_980B's literal 0x800280 and writable image /
readback addresses are explicitly unchanged. Pinned register definitions and the
unchanged MIT PM4 decoder independently check the relocated input. This is an
exact known-fixture contract, not general address or shader-ISA validation.

Before submission the adapter checks all eight complete original BOs against
the captured sparse input. It checks every byte of the private backing before
each doorbell retry, after completion and before retirement. The test models
prove isolation from later original shader/IB mutations; corrupted pixels,
private code or completion acknowledgement retain uncertain resources. Eight
task BO references stay held through actual fence and complete pixel/guard
verification. Their references retire before userspace frees the objects; the
private graphics snapshot remains alive until CP/GMU stop. Fill, copy, legacy
NOP/direct-write, native VM and boot/return host regressions pass.

`build-env/artifacts/v129/final-result.json` binds kernel
3e964c656c2e83cedc71185648a7a56b86d55098fcdd7ae72ee8047bdb413658,
image 3201fd2c985db276ba33053148d676f1afb88ed29d82e68cb37f9d507b439056,
430 sealed launch inputs and the complete original returned log. All eight
BOs/maps/frees, seven CPU views, fourteen CPU-map calls and nine task references
balance. Native VM reports 54 writes32 / 228 writes64; native roots, private
snapshot and the fully checked 229376-byte CP backing retire. Eight-core
timer/IPI/CPU_OFF, automatic return and touch/USB cleanup pass. Desktop, touch
and battery display were confirmed; Android boot, Root, original slot a, ADSP
identified by name and PMIC pass after reset. The native ABI and V66/V64 recovery
artifacts are unchanged. The shared earlier active-stop marker text still says
"fixed NOP"; the render-specific marker and complete dual pixel checks identify
the actual graphics workload executed in this run.

Next: extend exact-frame handling to reusable/continuous rendering and connect
verified rendering to AdrenoMetal/metal2vulkan surfaces and presentation. The
desktop continues to use its existing display path in this checkpoint.

**Turnip graphics-pipeline capture checkpoint: V128 (2026-11-14).** The actual
signed Turnip library creates a real Vulkan graphics pipeline using owned
vertex/fragment SPIR-V shaders. A recorded offscreen 64x64 render pass draws
one fullscreen triangle, with a fragment-coordinate red/green checkerboard,
then records an image-to-buffer readback. Its real queue request reaches the
native boundary and is deliberately answered Unsupported. GPU drawing, pixel
output, general graphics execution and desktop/Metal acceleration are not
qualified by this run. V125 fill and V127 copy remain the GPU-execution baselines.

The complete capture contains eight BOs totaling 327680 bytes, a 1348-byte
top-level IB and 26 reachable PM4 code/state streams totaling 5028 bytes /
340 packets. The unchanged MIT structural decoder independently agrees with
every stream. The draw packet records triangle-list, automatic indices, one
instance and three vertices. Two vertex-program bases (0x808680, 0x808800) and
one fragment-program base (0x809000) resolve inside the complete captured
128 KiB pipeline BO. Their ownership and nonzero 32-byte prefixes are checked
against pinned Mesa SP_VS_BASE / SP_PS_BASE definitions. Shader instruction
lengths, ISA validity and execution are not inferred from address spacing.
`build-env/artifacts/v128/shader-reference-analysis.json` binds that additional
offline analysis to the original BO bytes and capture result.

Explicit client13/mode6/native_vm1 has a 2 MiB snapshot bound; the older 256 /
512 KiB limits remain selected by their original profiles. Native VM mapping
metadata capacity matches the existing 16 MiB aperture in this capture profile.
Actual data is only 320 KiB and its zero-run export estimate is 17460 bytes,
below the unchanged 61440-byte log budget. The owned GLSL shaders compile and
pass spirv-val for Vulkan 1.1. A future successful render must check all 4096
pixels (2048 red, 2048 green) and 48 KiB of guards in its 64 KiB readback BO;
the CPU-computed expected full-buffer FNV is 5f9f83fa59c37325. That is an
expected value, not a measured GPU image in this capture run.

`build-env/artifacts/v128/final-result.json` binds kernel
dd241993f6c559d2f8c302f0df86a013d4e91ca901537bc361d9f95aabae6586,
image 26f25bbc9f38c13688dbda037e8827379f07ac42fa34fbda28e7ac4e529798bc,
393 sealed launch inputs and the complete original return log. All eight
BOs/maps/frees, six CPU views, twelve CPU-map calls and eight task references
balance. Native VM/root/backing retirement, eight-core timer/IPI/CPU_OFF,
automatic return and touch/USB cleanup pass; native VM reports 51 writes32 /
148 writes64. Desktop, touch and battery display were confirmed. Android boot,
Root, original slot a, ADSP identified by name and PMIC pass after reset.
Native ABI and V66/V64 recovery artifacts are unchanged.

Next: preserve/freeze the graphics state and shader dependencies before
admitting this exact offscreen execution, then qualify real fence completion
and every pixel/guard. This is a larger dependency set than the three-stream
fill/copy fixtures and is not admitted by their existing execution checks.

**Turnip buffer-copy hardware checkpoint: V127 (2026-11-14).** Actual signed
Turnip completes one standard `vkCmdCopyBuffer`: 16 KiB of nonconstant source
data at offset 4096 is copied to a separate destination at offset 8192.
The hardware fence reaches 2 and ring WPTR reaches 97. The kernel and signed
Vulkan probe each compare both complete 64 KiB buffers: the source is unchanged,
the destination contains the exact pattern and its 48 KiB outside the copied
region remains zero. Source FNV64 is 6dd964e1c67233a9 and destination FNV64 is
65d9985ee1133a9. This qualifies the exact copy fixture, not arbitrary queue
submissions, shader rendering or desktop/Metal acceleration.

V126 first captured the actual 836-byte main stream, two amble streams
(500/476 bytes) and six complete BOs totaling 320 KiB. Both structural decoders
agree on 187 packets. CPU source preparation, zero destination and all capture
bytes were verified; Submit was deliberately refused and no GPU work executed
in that capture run. Its explicit 512 KiB snapshot limit leaves the earlier
256 KiB profile unchanged, and the compressed export fits the existing 60 KiB
log budget. The observed copy streams are stored in a private GPU-read-only
4 KiB mapping: 1836 bytes including alignment, with two amble references
relocated. Original code storage is never the executable IB used by the GPU.

Fill and copy now share a contract-driven lease, publication, bounded waits,
stop and retirement path. The copy contract holds all six BOs through actual
fence completion and both full-buffer checks, then retires every reference.
Only the destination must be GPU-writable; other buffers remain readable with
their existing permissions. Host cases cover read-only internals, refusal of a
read-only destination, source mutation before and after submission, destination
guard corruption, private-code mutation and failed completion acknowledgement.
Those error paths retain uncertain resources. V125 fill behavior and the old
NOP/direct-write paths pass host regressions; V125 remains the separate hardware
fill baseline, preserved unchanged.

`build-env/artifacts/v127/final-result.json` binds kernel
d400cde1e2ceb82b822a0882a7dcd21306ae45c4e1d02c42a145538bf6233e0d,
image 81e550ff84fc670de161eb82cdc4d8001369e20db85758575f5176422028d8aa,
399 sealed launch inputs and the original returned log. All six BOs/maps/frees,
six CPU views, twelve CPU-map calls and eight task references balance. CP/GMU
stop, native VM/root/backing retirement, eight-core timer/IPI/CPU_OFF, automatic
return and touch/USB cleanup pass. Native VM reports 48 writes32 / 149 writes64.
Desktop, touch and battery display were confirmed. Android boot, Root, original
slot a, ADSP and PMIC pass after reset. The first Android verifier incorrectly
assumed remoteproc1 was ADSP; this boot enumerated SPSS there and ADSP at index 0.
Both records are retained, and the corrected verifier identifies ADSP by name.
No Android service was started or stopped to change that observation.

The native ABI, V66/V64 recovery files and prior hardware evidence are unchanged.
Next: generalize beyond the exact transfer fixtures and qualify real Turnip
shader rendering before connecting AdrenoMetal/metal2vulkan composition.
Completion in this test is actual bounded fence polling; GPU IRQ completion
and Vulkan conformance remain unqualified.

**Turnip standard-fill hardware checkpoint: V125 (2026-11-14).** The actual
signed Turnip dylib now completes one standard `vkCmdFillBuffer` through its
real Darwin queue interface on the Ace 6. A 16 KiB range at offset 4096 is
filled with 0x6ace0120. The hardware fence reaches 2 and ring WPTR reaches 97.
Both the kernel and signed Vulkan user probe compare every word of the entire
64 KiB target: the filled region matches and all 48 KiB outside it remains
zero. Both report FNV64 36e684a634f70325. This is GPU execution, not the
capture-only Unsupported result used in V120/V122, and not the software GPU
peers used by host tests. It qualifies this exact fill contract, not general
Vulkan submissions, shader rendering, desktop acceleration or Metal composition.

The observed main stream and its two amble streams are copied to a private
kernel allocation, with two internal references relocated. Stored code occupies
1804 bytes of a 4 KiB GPU-read-only mapping at 0xff0000. The original code is
matched against the qualified V122 input; private code and padding are checked
before each doorbell retry, after completion and before retirement. Five task
BOs stay held through actual fence completion and target verification, then all
five job references retire. User mutation of the original IB/amble storage
cannot change the private code. All five BOs/maps/frees, five CPU views, ten
CPU-map calls and seven task references balance.

V123 did not complete the new path. V124's persistent read-only diagnostic
pages identified a pre-submit validation error: the second internal 128 KiB BO
was correctly mapped GPU-read-only, while the adapter incorrectly required RW
for every BO. V125 accepts readable internal mappings and still requires the
fill target writable. The observed permissions are 3,1,1,3,1. Host coverage now
uses those read-only layouts and separately refuses a read-only destination;
wrong results, private-code corruption and failed completion acknowledgements
retain resources. The unqualified V123/V124 attempts and the initial V124 ADB
disconnect/retry are preserved independently.

`build-env/artifacts/v125/final-result.json` binds kernel
9faff4fd9e507fa109b744cba673f64290163416a2a3ccc80adf7f3c2ecb31e3,
image e632f53e0d9f332f4fa911109ba7734826cd0c2ff2edee137eb5f6eeeb19b6cc,
378 sealed launch inputs and the complete original returned log. CP/GMU stop,
native VM/root/backing retirement, eight-core timer/IPI/CPU_OFF, automatic
return and touch/USB cleanup pass. Native VM reports 45 writes32 / 133 writes64;
the CP backing verifier checks the complete 229376-byte image, including its
separately validated ring/fence changes. Desktop, touch and battery display
were confirmed, and Android boot, Root, original slot a, ADSP and PMIC pass
after reset. Native ABI and V66/V64 recovery artifacts remain unchanged.
Legacy active-stop marker text still says "fixed NOP" for the shared lifecycle;
the fill-specific runtime marker and complete target checks distinguish this run.

Next: expand beyond this exact transfer fixture, qualify further Vulkan
submissions and real shader rendering, then connect AdrenoMetal/metal2vulkan
composition. GPU interrupt-driven completion remains unqualified; this test
uses actual bounded fence polling.

**Turnip complete-input checkpoint: V122 (2026-11-14).** The actual signed
standard-fill probe and Turnip dylib are unchanged from V120. Explicit
client9/mode6/native_vm1 captures every currently mapped owned BO, including
the IB, both referenced BIN_PREAMBLE amble streams, border-color backing and
the declared fill target. Five BOs total 262144 bytes. All contents are copied,
compared with a second full read, serialized, reconstructed and hashed. The
top-level IB also matches its corresponding range in the full BO snapshot.
The observed snapshots do not authorize execution from mutable user mappings.

The main stream is 812 bytes / 83 packets; its two amble references resolve to
500 bytes / 53 packets and 476 bytes / 50 packets. All three streams (1788 bytes,
186 packets) agree independently with the unchanged MIT `AdrenoPM4Plan` decoder.
Named address fields are checked against the complete captured BO contents;
general opcode analysis and execution authorization remain pending. The
16 KiB fill target starts 4096 bytes into its BO and is still untouched.

V121 returned normally but its dense base64 output crossed the existing log's
256 KiB preserved head; later userland logs overwrote part of the export.
That attempt is explicitly unqualified and its original bytes are retained in
`build-env/artifacts/v121/final-result.json`. V122 encodes contiguous zero
chunks as exact runs and preserves nonzero chunks as base64. Its conservative
export estimate is 10130 bytes, below an enforced 61440-byte budget. Dense
data that cannot meet this budget is refused; the log/return implementation
has not been enlarged or changed. The complete result and both cleanup
markers now survive in the original returned log.

`build-env/artifacts/v122/final-result.json` binds kernel
f8ae3535d7634136397933f77d1cba647dfb34eeaa26376cb1e6017c8b1997df,
image 72e230c47204b3a1d40303fb252898db7349d6642bb08366a0a401866bcb2481,
349 sealed launch inputs, complete BO/stream binaries and raw return evidence.
All five BOs/maps/frees, four CPU views and six task references retire. Native
roots/backing, eight-core timer/IPI/CPU_OFF, automatic return and touch/USB
cleanup pass. Desktop, touch and battery display were confirmed; Android boot,
Root, original slot a, ADSP and PMIC pass after reset. GMU/CP stay cold and
Submit returns Unsupported as intended; no GPU completion or rendering is
claimed. V117 GPU execution and V66/V64 recovery artifacts remain unchanged.

Next: freeze and relocate the three observed streams, retain their referenced
BOs, and qualify real standard-fill execution, bounded fence completion and
retirement before rendering and Metal composition.

**Turnip queue-capture checkpoint: V120 (2026-11-14).** A signed probe calls
standard `vkCmdFillBuffer` (offset 4096, length 16384, value 0x6ace0120), ends
its primary command buffer and calls `vkQueueSubmit` through the actual Turnip
Darwin backend. The explicit client8/mode6/native_vm1 profile observes the
request and returns Unsupported, which Turnip reports as VK_ERROR_DEVICE_LOST.
There is no GPU execution or successful queue/fence-completion claim.

The real request has one 812-byte top-level IB containing 83 Type4/Type7 PM4
packets. Five owned BOs are mapped at capture time. Each IB is checked against
its task's handle, exact BO mapping and bounds, then copied into persistent
kernel storage and compared with a second read. The second read records
observed stability; it does not authorize execution from mutable user pages.
After both connections drain, all five BOs/maps/frees, four CPU views, eight
CPU-map calls and six task references balance. The unchanged MIT
`AdrenoPM4Plan` independently agrees with every captured packet. PM4 structural
decoding does not resolve every state/data reference or authorize a stream.

`build-env/artifacts/v120/final-result.json` binds kernel
f1f266a643c863701b78c736413ec9876f1056aa1b1de843222382f42e87611d,
image 8ff40b4aaddc7f913b6b4c73aff91d37b2c379411ea53c2fbe6a8c0bc23e47aa,
331 sealed launch inputs, the original return log, raw IB and packet analysis.
GMU/CP remain cold. Native roots/backing retire; automatic return, eight-core
timer/IPI/CPU_OFF, runtime USB readback and touch/USB cleanup pass. Desktop,
touch and battery display were confirmed. Android boot, Root, original slot a,
ADSP and PMIC were verified after USB reappeared; the earlier not-yet-connected
verification attempt is retained separately. No partitions or slots changed.

Next: interpret the captured register/state/data dependencies and connect the
qualified stream to active CP/completion/retirement. Standard Vulkan fill
completion, rendering and Metal composition remain pending. V117 remains the
controlled GPU-execution baseline; V66/V64 recovery artifacts are unchanged.

**Turnip initialization checkpoint: V119 (2026-11-14).** The actual signed
Turnip library creates and destroys a Vulkan logical device, obtains its
graphics queue-0 handle, and creates/checks/destroys a host-signaled fence on
the matching iOS16.5 userland. This extends V118 physical-device discovery;
there is no queue submission or GPU fence-completion claim in this run.
The device's three internal BO allocations, GPU-VA mappings and explicit frees
all complete; six CPU-map calls, three views and five task references balance.
Both connections (enumeration, then device initialization) query scoped facts
and close. The kernel records zero submit attempts.

`build-env/artifacts/v119/final-result.json` binds kernel
ccc98baa3ed947f3de0341a2dda4e5347dba59eb1af9216dd5c0026593d258bd,
image c5a1b78d118ef3583814207d66d9cc8cf28dd365f1ac8a95bb20ce2e3ed9f717,
raw logs and 316 sealed launch inputs. The unchanged V118 Turnip dylib is used
with a signed `--device` probe; client7/mode6/native_vm1 admits pure metadata
operations and keeps command submission disabled. Native VM reports 36
writes32 and 112 page invalidations, then retires every user/parent mapping
and the immutable 229376-byte CP backing. GMU/CP are not started in this run.
The library image remains mapped until process exit because device_init
registers a process-lifetime memory-pressure handler.

Eight-core timer/IPI/CPU_OFF, automatic return, runtime USB readback and
touch/USB cleanup pass. Desktop, touch and battery display were confirmed;
Android boot, Root, original slot a, ADSP and PMIC pass after reset. V117 remains
the controlled GPU-command/reuse baseline, and V66/V64 recovery files are
unchanged. Next: bounded real Turnip queue submissions on the proven active
CP/completion/retirement path, followed by rendering and Metal composition.

**Turnip discovery checkpoint: V118 (2026-11-14).** The actual signed
libvulkan_freedreno.dylib loads on the matching iOS16.5 userland, creates a
Vulkan instance and enumerates one physical device: `Adreno (TM) 830
(raytracing disabled)`, vendor 0x5143, chip 0x44050001. It reports API 1.4.354,
one heap, three memory types and one graphics queue family. Those are reported
enumeration facts, not Vulkan conformance or tested logical-device/rendering
capabilities. The probe creates no VkDevice, command buffer or GPU submission.

`build-env/artifacts/v118/final-result.json` binds kernel
a1fcecc1cdce25143974259c77e6004be1511069b2422399e4e26420546fd428,
image 63b29a87b77600470dd33025af597b9386a87983f92c504475a832358df65462,
Turnip library 8b2df9016793bed366ea223eb40dafd810ba5c738c50674781b826b6ff9889b0,
the raw log and 316 sealed launch inputs. The isolated Turnip source copy adds
an explicit named diagnostic/direct transport with ABI open type 2; normal AGX
discovery remains unchanged. DeviceInfo is opt-in, copied into each session,
and reports board-pinned A830/UBWC facts with the actual 8 MiB diagnostic VA
scope and no CachedCoherent flag. Default profiles still refuse that query.

Client6/mode6/native_vm1 is a cold enumeration path: one open/close, one
DeviceInfo query, one balanced task hold, no user CPU/GPU maps and no GMU/CP
start. Native roots/backing retire, eight-core timer/IPI/CPU_OFF, runtime USB
SHA readback, automatic return and touch/USB cleanup pass. Desktop/touch/battery
were confirmed, and Android boot, Root, original slot a, ADSP and PMIC pass
after reset. The compressed auxiliary APFS root preserves the baseline
metadata and passes a 459-entry content census. V117 remains the tested GPU
command/reuse baseline; V66/V64 recovery artifacts remain unchanged.
Next: controlled Turnip logical-device creation, its required queue/status/
timestamp interfaces, then bounded submission and rendering/Metal composition.

**Current GPU hardware checkpoint: V117 (2026-11-14).** Eight sequential
submissions reuse one 20 KiB task BO, clearing the target before each private
cross-page MEM_WRITE. Every round verifies the full 32 KiB native backing in
the kernel before CPU remapping, then independently in the signed user probe.
Fences advance 2 through 9; each round reports CRC32 d7429616. The last ring
write index is 419, with eight acknowledged doorbell completions. The private
IB remains immutable across all rounds; there is no ring wrap in this profile.

`build-env/artifacts/v117/final-result.json` binds kernel
5304e4f6be91114ee273ecd29355cb31150a93f0611cd285f91fec0672bd725d,
image 8a525b7575a63c7f59ab9fcf639f348bf081dcf736f7a731ce0ec47c996b4d7c,
raw logs and 304 sealed launch inputs. Activation is client5/mode23/native_vm1,
with `Ace6FixedRepeat` selecting `--fixed-repeat`. All 32 map calls, 16 views
and 17 task references balance, eight kernel write verifications complete,
and the target BO, private IB, roots and full CP backing retire. Strict CP/GMU
stop, eight-core timer/IPI/CPU_OFF, automatic return and touch/USB cleanup pass.
The user confirms desktop, touch and battery display. Android boot, Root,
original slot a, ADSP and PMIC binding pass after reset. V66/V64 recovery
artifacts remain unchanged.

Host coverage includes stale-data and duplicate/ninth submission refusal,
exactly-once completion, third/eighth completion failure retention, final
repeated-ring/backing corruption and the single-command regressions. This is
bounded same-buffer NC/WC execution with revoked CPU views during GPU use;
concurrent aliases, arbitrary payloads, GPU IRQs and Turnip/Metal rendering are
not qualified. Next: Turnip device initialization and queue/completion binding.
Earlier checkpoint and preparation notes follow.

**Current GPU hardware checkpoint: V116 (2026-11-14).** The bounded write
profile now passes with a 20 KiB task BO over 32 KiB native backing. A 64-byte
private MEM_WRITE starts at offset 0x3ff0: 16 bytes before, and 48 bytes after,
the boundary shared by a 4 KiB hardware page and a 16 KiB VM page. Kernel and
user independently verify the full native backing and CRC32 d7429616 after
fence 2. The task CPU view is revoked during GPU use and remapped only after
kernel validation, preserving the qualified V115 ownership policy.

`build-env/artifacts/v116/final-result.json` binds the successful run, kernel
3127bf3d034b405fe86c877e75e0188492e77b57f17a28aa333caa9f9d0d99c4,
image 501cac587371900bb8ad52303fceb8dbbad4f97ff7df01eebb39569a41413747,
raw log and 296 sealed launch inputs. Native VM reports 33 writes32 and 74
page invalidations (total context writes32/64 74/82). Four map calls, two views
and three task references balance; the private IB, target BO, roots and full
CP backing retire. CP/GMU stop, automatic return, eight-core timer/IPI/CPU_OFF
and touch/USB cleanup pass. The user confirms desktop, touch and battery;
Android boot, Root, original slot a, ADSP and PMIC binding pass after reset.
This extends the revoked-and-remapped NC/WC owned-buffer result across a page
boundary. It does not qualify arbitrary payloads, imported surfaces, concurrent
CPU aliases, GPU IRQs or Turnip/Metal rendering. Next: repeated submissions and
buffer reuse, then the Turnip execution integration. V66/V64 recovery files
remain unchanged. Earlier checkpoint notes follow.

**Current GPU hardware checkpoint: V115 (2026-11-14).** A private immutable
MEM_WRITE IB writes 16 fixed words (64 bytes, offset 0x100) into a task-owned
4 KiB BO. CPU user views are revoked and CPU leases dropped before submission;
an extra target job reference prevents premature release. After fence 2,
the kernel acquires and verifies the entire 16 KiB native backing, retires the
target reference, and only then allows a fresh user mapping. The signed user
probe independently checks the same pattern, all guards, and CRC32 d7429616.
CPU remap/free before verification, corrupted guards, early close and uncertain
submission retain ownership in host tests. The V114 NOP profile is preserved.

`build-env/artifacts/v115/final-result.json` binds the successful actual run:
kernel accaa22160f219830ffff9a58d5a35deab290d1377434458dbd15f384894f7b6,
image 5dbb40588b70eaa5a837291a9f50faa204d99c9539187f10d49972cd1e9b5085,
raw log and 296 sealed launch inputs. Activation is client3/mode23/native_vm1;
the explicit `Ace6FixedWrite` property gates the `--fixed-write` user test.
There are four map calls, two revoked views, three balanced task references,
one kernel write verification and zero transport loss. The private IB, target
BO, roots and full 229376-byte CP backing retire; CP/GMU stop, automatic return,
eight-core timer/IPI/CPU_OFF and USB cleanup pass. Desktop/touch/battery display
were confirmed; Android Root, original slot a, ADSP and PMIC pass afterward.
This qualifies the bounded owned-BO NC/WC write/revoked-and-remapped readback,
not live CPU cached aliases, imported surfaces, general write coherence,
arbitrary shaders, GPU IRQs or Turnip/Metal rendering. Next: larger buffers and
cross-page writes. The V66/V64 recovery artifacts remain unchanged.

**Current GPU hardware checkpoint: V114 (2026-11-14).** The real user-process
`--fixed-nop` test passes on Ace 6: source input is redirected to the private
immutable GPU-read-only IB, fence 2 and WPTR 97 complete, and changing the user
source after submission does not change that private command. The actual
runtime reports one open/close, two map calls, one revoked view and two balanced
task references. Native VM retirement records 33 writes32 and 70 page-level
invalidations; total context writes are 74/78. Both roots and all BO/backing
leases retire, the full 229376-byte CP backing check passes, and GMU/CP stop.
Eight-core timer/IPI activity, seven verified CPU_OFF states, automatic return,
64 KiB XNU USB SHA readback and touch/USB cleanup pass. The user confirmed the
desktop, touch and battery display. Android boot, Root, original slot a, ADSP
and PMIC binding pass after reset; the first reconnecting ADB failure is kept.

`build-env/artifacts/v114/final-result.json` binds the kernel
137e01ccddffb056cd70a8dac41ad624e9353b0bda72014e9eb2ba324bd5ef65,
image 6f708583e005483de47ac42a727c3522cbeaf2dfcb50bbb514b8274c9392fd00,
raw log and 295 sealed launch inputs. Activation is explicitly
`ace6_gpu_clock=23 ace6_gpu_native_vm=1 ace6_gpu_client=2`; client1/mode6
preserves the V113 cold path. The actor owns attach, private preparation,
publication/drain, CP scope end, full GMU/master stop, private retirement,
VM detach and root/backing retirement. The V66/V64 recovery files remain
unchanged. This qualifies one NOP, not arbitrary command streams, GPU-origin
IRQs, user-BO GPU-write coherence, Turnip rendering or Metal acceleration.
Next: a bounded GPU write/readback of a task BO under the same ownership.
The preparation notes below describe earlier offline checkpoints.

The fixed NOP now has an actual CP work/configure entry and a separate native
backing stop/release branch. The execution callback must drain the service and
doorbell gate; the CP owner independently checks fence 2, WPTR/BR 97, scratch 2,
zero mask and idle before strict halt. The stopped callback runs before ring
detach and secure shutdown. The IOKit CP-scope guard is always ended, including
failures, before the stack ring dies. Expired ring/platform cookies are rejected
without dereference, and late scope failure is reported as a setup error.

The native memory service supplies the initial-image verifier itself: pinned
firmware, fixed self-test result and committed power-up bytes must match before
capture. The NOP release branch acquires native device writes, checks the whole
backing, requires root retirement, retires/releases the doorbell binding and
only then frees backing. The old fence-1/ring-23 checks remain separate.

`build-env/artifacts/cp-nop-runtime-preparation-v1/result.json` records 26 real
native16 backing-service controls with pinned firmware, seven actual CP work
entry controls with the scope consumer enabled, independent actual IOKit scope
provider tests, full legacy regressions and four generated ARM64/iOS16.5 objects
with zero warnings. The dedicated auxiliary root (SHA256 c2206b3f3d15d5579cddfed3f1a66804c1d4ded3c015e79b6d923640409f0363)
selects the signed `--fixed-nop` probe and preserves all original permissions,
owners and existing jobs; its 458-entry APFS census passes.
These are host/object/image checks. The board runtime owner and selector must
still combine native VM attach, private IB preparation, GMU/CP start, the real
publisher callbacks and complete retirement. A fresh kernel link and loader
contract synchronization precede any temporary boot. V113 remains the hardware
baseline; this result does not qualify new GPU execution or rendering.

The first fixed-NOP profile is prepared in
`build-env/artifacts/fixed-nop-preparation-v1/result.json` (294 sealed inputs).
The task's NOP is an input snapshot only: actual GPU submission references a
private native16 kernel BO at IOVA 0xff0000, mapped GPU-read-only and never
exported through clientMemoryForType. User-source mutation after submission
does not change that IB. The explicit profile requires the fixed-test endpoint
(WPTR 23/fence 1), admits one NOP per session and polls its fence. The generic
128-IB path and default refusal profile retain their regression coverage.

The stopped readback contract requires fence 2, WPTR/BR 97, BV timestamp 2,
bounded BV pointer, scratch register 2, zero IRQ mask and idle. It compares
all other backing bytes against the independently approved starting image;
the complete ring is separately checked against the pinned encoder mirror.
The initial-image callback must verify pinned firmware and committed power-up
bytes, rather than accepting a snapshot as proof. Master-stop proof and native
device-write acquisition are prerequisites. Host tests cover 121 page-edge,
timestamp, scratch, register/mask/idle failures and missing proof cases.

The actual IOService fixed profile publishes `Ace6FixedNop=true`. The signed
iOS16.5 probe v6 requires that property before its `--fixed-nop` test, preventing
its deliberate post-submit source mutation from running against a generic
command service. CP-stop acknowledgement and private-IB retirement each hold
the return guard independently. Host integration/default regressions and three
ARM64 kernel objects pass; the signed probe links but has not run on the phone.
The runtime CP callback, production initial-image verifier, final memory-release
dispatch, fresh kernel link and auxiliary-root selection still need wiring.
No new temporary boot is claimed; V113 remains the hardware baseline.

The bounded command doorbell now routes through the actual CP writer's explicit
step 25. Binding requires the verified fixed self-test endpoint (WPTR 23,
fence 1); unbound/default paths retain their previous refusal policy. A
persistent RAM mirror uses the unchanged pinned NativeAdrenoRing encoder to
check every ring word, including history, framing and unused tail. Each IB
also needs a stable kernel-owned snapshot proof; aperture membership alone is
insufficient. The diagnostic supports up to 128 IBs, sequential completion and
at most 200 identical fenced-write attempts, with no wrap or context switch.
Only an exactly armed CP_RB_WPTR is forwarded. Drain, strict halt and root
retirement are separate prerequisites for power-down/return permission.

`build-env/artifacts/cp-command-doorbell-preparation-v1/result.json` archives
232 inputs. The actual a6ci_wr / CpControlWrite route passes 613 anomaly
controls plus maximum/subsequent-frame and retry/retirement tests. The fixed
hwInit, ME_INIT, secure-exit, post-config, memwrite and nine-round coherence
regressions pass. Two generated ARM64/iOS16.5 objects compile with zero
warnings. The early obsolete ME_INIT harness did not link its later helper
interfaces; the complete coherence harness covers those paths and passes.
These remain software CP and object checks. The execution callback still needs
the first immutable IB, concrete platform proofs and updated final fence /
BR/BV/mutable-memory validation before a new temporary hardware test.

The native VM service now exposes separate attach, detach-after-stop and
root-retirement stages. The old cold `run` wraps those stages, preserving its
default behavior. `ace6_native_vm_start_commands` publishes using that attached
VM owner; detachment refuses while the command service still holds its return
guard. A missing master-stop proof refuses detachment without poisoning an
otherwise clean VM, allowing the owner to finish stopping and detach later.

`build-env/artifacts/native-vm-split-preparation-v1/result.json` seals 118 inputs:
3400 split-path operation faults (2642 retained, 758 clean), 3340 default-path
faults (2582 retained, 758 clean), and two actual generated ARM64/iOS16.5 objects
with zero warnings. The split fixture keeps native mappings live while a
software master-running flag is set, verifies early detach refusal and held
parents, then confirms successful stop/detach/root-clear/release. These are
host and object checks only; there is no new linked kernel or phone boot.
The CP execution call site and bounded WPTR admission policy still need wiring:
the current register writer intentionally accepts only the fixed self-test
streams, so it must not be bypassed to admit arbitrary user commands.

Command publication is now wired to the actual private IOService shell through
kernel-only `ace6_native_client_iokit_start_commands`. Its captured VM,
ring address/size and memptrs identity must remain unchanged; the publishing
worker checks the running proof for every session operation. The service can
drain and unregister while the return guard remains held. Only that worker's
explicit stop acknowledgement, after the platform reports stopped and no
longer running, releases this guard. Default `start` continues to publish the
cold diagnostic profile without command admission.

`build-env/artifacts/native-client-publication-preparation-v1/result.json`
records the host integration: 128 IBs through the actual IOKit session/worker,
in-flight buffer hold, fence retirement, drain-before-stop protection, ring
identity/running-proof loss retention and the existing diagnostic/unmap
regressions. Two ARM64/iOS16.5 objects compile with zero warnings. All CP and
platform proofs in these tests are software peers. No new linked kernel or
phone boot is claimed; V113 remains the hardware baseline. Actual CP callbacks
and the combined native-VM/GMU/CP start-stop ordering are still to be wired.

The next command-session preparation is recorded in
`build-env/artifacts/native-client-command-preparation-v1/result.json`.
The persistent request now holds the complete 3104-byte/128-IB v2 record and
is reset in place. An explicit kernel-owned, attached, unpoisoned ring enables
Submit and zero-timeout WaitFence polling; the unchanged four-argument IOKit
open still refuses commands. The caller must retain the matching live VM,
fence source and ring for the whole session and serialize the worker.
Sleeping completion and running-CP ownership are not bound yet.

Host ASan/UBSan tests exercise the actual native16 VM/client/submit/ring with
software CP peers: full-record copy, caller mutation, invalid tail/task/size,
in-flight BO holds, completion retirement, outstanding-close and poisoned
commit retention. The ring owner separately observes completion before ring
detach; session closure alone does not acknowledge the ring's cached fence.
The default-session regression passes 113 refusals, 862 operation faults and
10 retention controls. The explicit command entry and existing IOKit/task
bridge compile as ARM64/iOS16.5 objects with zero warnings. These are offline
checks, not a new kernel link or phone boot. V113 remains the hardware baseline;
the next step is binding the proven running CP and bounded stop/return owner.

V111 (2026-11-14) is an incomplete diagnostic client attempt. XNU and its
runtime USB ran, but launchd rejected the auxiliary root's writable
LaunchDaemons; the desktop and diagnostic process did not start. The early
return timer requested worker stop, so opens/maps remained zero. Five-finger
return later completed route/root/backing retirement, all seven CPU_OFF
checks, touch cleanup and USB log export. Android Root, slot a, ADSP and PMIC
were verified afterward. The unmodified log and both capture attempts are
bound in `build-env/artifacts/v111/anomaly-result.json`; no client or desktop
PASS is claimed.

V112 retains Linux file permissions when building the auxiliary
root. Independent APFS census compares all 458 entries, including the
original modes/owners and the new signed probe. Automatic return is deferred
until the asynchronous worker acknowledges safe completion; manual return
still requests a guarded stop. Host sanitizer tests cover 1000 worker races
and six cases using the actual timer/callback. The hardware run restored
desktop/touch/battery display and returned automatically with complete
eight-core, touch and USB cleanup. The real diagnostic process opened the
service, allocated a 4 KiB BO with 16 KiB CPU backing and checked its full
pattern (CRC32 `a379a909`). IOConnectUnmapMemory64 then returned BadArgument;
task death revoked the view and all resources were retired. No complete
client-lifecycle PASS is claimed. See
`build-env/artifacts/v112/anomaly-result.json`.

V113 resolves reference-only unmap lookups from the driver's
retained map set using exact task/address/length/descriptor/cache checks.
It creates no new mapping in that path. Host tests cover a failed superclass
reference lookup, iterator allocation failure, wrong addresses, foreign
tasks, normal revocation and retained failures. Hardware now qualifies the
unchanged signed process probe: three connections opened/closed, six main
BOs (4/8/12/16/20/64 KiB), two explicit imports (8/20 KiB), and a child that
exits with a live BO/view/import/connection. Seven CPU maps pass zero/pattern
readback and independent CRC checks; all seven views and ten task references
are retired. CB0 receives 112 page invalidations, with 42 total TLB syncs.
The worker completes before the 45-second return timer is armed. Automatic
return, all seven secondary CPU_OFF checks, touch/USB cleanup and the user's
desktop/touch/battery observation pass. Android Root, original slot a, ADSP
and PMIC binding pass afterward. See
`build-env/artifacts/v113/final-result.json` (215 sealed files, 238 aliases).
This is a private diagnostic service, not a published AGX/Metal accelerator.
No GMU/CP execution, new GPU-origin IRQ proof, general write coherence or
rendering is claimed by V113. The next step is bounded user-task command
submission with completion/stop ownership, then Turnip/Metal rendering.

The selected route is **AdrenoMetal → metal2vulkan → Turnip → NativeAdrenoABI v2
→ the source-built Adreno830 backend**. The known-good eight-core desktop is
V66, using the V64 kernel. GPU work does not replace that baseline.

## Board input contract

`derive-board.py` reads this phone's captured Android FDT and the independently
hashed firmware provenance. It uses the pinned public 13T generator's FDT
reader and table renderer, but extracts the Ace 6 windows, INTIDs, stream IDs,
power bins and firmware pins. `generated/board-inputs.json` records their
origin and hashes. The independent level generator is wrapped by
`derive-levels.py` to handle Linux dtc's NUL-separated string output.
The board generator requires Python 3.12+, as does its pinned upstream input;
the WSL Ubuntu24.04 toolchain is the verified generation environment.

`Ace6GpuFillBoard` fills the upstream `Adreno830Board`. It performs no hardware
access and calls no startup function. The caller supplies vendor firmware
views and an explicit allocator/ACTLR policy. The firmware is still hashed by
the upstream validator before any later execution. The upstream S0 path uses
the board-supplied hashes; the separate reference `validatePinned` helpers
contain the 13T pins and must not be substituted for the Ace 6 board policy.

The initial board is configured to stop at S0. Advancing the stop stage is an
explicit bring-up choice. It is not a CPU-count gate: no UP/SMP restriction is
introduced in peripheral code. Context indices and preferred stream slots
are driver policy, not proof of ownership. Likewise a requested ACTLR value
is not a measured effective value. The reference board's effective `0x303`
must not be presented as an Ace 6 measurement.

The actual live power bins include duplicate top rows. Keep their DT indices
and `initial_level` semantics. The driver accepts nondecreasing frequencies
and builds a deduplicated common table; sorting or dropping rows in the
board adapter would change the initial-level mapping.

## Signed ZAP load plan

The Ace 6 ZAP hash differs from the reference 13T; use this phone's image.
The signed ELF32/MDT file is 12088 bytes. Its loadable segment contains 948
bytes and has a page-rounded span of 4096 bytes, fitting the FDT's 8192-byte
reserved region at `0x9b09a000`. The 4044-byte authentication metadata fits
one 4096-byte page. File size is not the load-span bound.

`zap_load_plan.py` mirrors the pinned upstream parser's bounds and checks the
actual reserved region. An independent native executable runs the unchanged
upstream C++ `parseMdt`, `buildMetadata` and `loadSegments` on host memory.
Eighteen actual/synthetic/malformed comparisons pass under ASan/UBSan.
These tests make no PAS call and do not establish TrustZone authentication.

## Build evidence and limits

The workspace artifacts are outside this source repository:

- `build-env/artifacts/gpu-zap-oracle-v2/result.json`: 18 C++/Python comparisons.
- `build-env/test-ace6-gpu-board-v2.log`: native ASan/UBSan board mapping,
  actual four-image hashes and corruption/truncation/policy refusals.
- `build-env/artifacts/a830-kernel-objects-v4/result.json`: 50 unchanged A830,
  platform and kit sources compiled to ARM64/iOS16.5 Mach-O objects using the
  actual XNU8796 make recipes. `-Werror` is enabled without the XNU wrapper's
  blanket `-w`. Clang18's missing-aggregate-tail diagnostic is disabled
  explicitly for legacy typed-allocation macros and valid zero initializers.
- `build-env/artifacts/ace6-gpu-board-kernel-v1/result.json`: the Ace 6 board
  adapter also compiles with the real kernel recipe.
- `build-env/artifacts/aarch64-sanitizer-control-v1/`: qemu ARM64 ASan crashes
  even the independent hello/vector control; normal and UBSan controls pass.
  ARM64 model-test results must therefore be labelled UBSan-only.
- `build-env/artifacts/turnip-source-audit-v1/result.json`: primary-source
  audit of the selected Mesa candidate. It has A8xx Vulkan entrypoints and
  the actual `0x44050001` A830 chip record. Source presence is not a driver
  build or runtime qualification.
- `build-env/artifacts/gpu-userspace-v2/build-result.json`: the unchanged
  AdrenoMetal frontend builds against the iOS16.5 SDK with header name
  aliases; its matching metal2vulkan source plus the frontend's upstream
  runtime patches builds as an iOS static library. All 374 archive members
  are ARM64/iOS objects with minimum versions no later than 16.5. This is
  not a linked plugin or an execution test. `source-pins.json` and the
  artifact's `source-inputs.json` / `Cargo.lock` pin the inputs.

Forty-three upstream model-test programs have positive AArch64/qemu/UBSan
results across three cohorts: 32 in `test-a830-aarch64-ubsan-v3.log`, ten
additional programs in `test-a830-aarch64-ubsan-v4-focus.log`, and the startup
orchestrator in `test-a830-start-aligned-v2.log`. Preserve the failed attempts
in those logs; they are not clean full-suite runs. The independent Mesa
register-export comparison (`test_a830regs`) remains unverified because its
input exports are absent from the public driver checkout. The real four-image
validation is covered by the separate Ace 6 ASan/UBSan test, not the skipped
13T firmware fixture.

The startup model originally faulted on an unaligned AArch64 `STLR` into its
byte-array DMA substitute. `patches/a830-host-page-alignment.patch` aligns
that test-only array to a page, matching the actual allocator contract. The
patched test completes all its startup/failure/power cases; production
sources and `NativeAdrenoABI.h` are byte-identical to the reference checkout.
The patch was applied only to an isolated test snapshot. No production
barrier or atomic operation was removed.

The complete startup orchestrator has not been linked into a boot image. GPU
power/GMU/ZAP/SMMU/DMA have not been started on Ace 6, and GPU composition or
performance has not been demonstrated. The next section records the linked
userspace artifacts separately from those hardware milestones.

The reference accelerator and plugin were written for iPadOS17.7.11; this
port runs iOS16.5/20F66 and XNU8796. Compiling its declaration is not an audit
of the original `IOAcceleratorES` vtable/constructor/metaclass or `_MTLDevice`
runtime contract. Keep the staged initializer disabled until that audit.
Do not copy iOS17 binding addresses or remove the frontend's size gate merely
to get past discovery. The measured iOS16 profile below retains that gate.

## Linked iOS16 userspace (2026-11-10)

Turnip from Mesa `85fda3b36405bcaea8bffc64aa4f2651dc90770d` now builds and
links as ARM64/iOS16.5. Its 17 upstream patches reconstruct the pinned source
when reversed. One upstream patch needed its missing `new file mode` metadata;
no hunk content or application order changed. The local native-v2 profile is
an additional recorded patch; reversing all 18 patches reconstructs the
original source. Artifacts and profile are under
`build-env/artifacts/turnip-build-v1/`.

The selected A830 wire header is unchanged. Current upstream userspace also
knows optional `SetPriority`, `Note` and `ParamsOwnedCoherent` extensions that
are not declared by this header. `tu-darwin-abi-profile=base-v2` explicitly
refuses the first two and obtains owned-BO coherence from the actual kernel's
`DeviceInfo::CachedCoherent`, as `NativeAdrenoPublish::clientMemoryForType`
does. A clear flag requires write-combine, a set flag requires copyback. It
must neither alias an unrelated Params flag nor always choose one cache
mode. The actual helper passes 24 flag combinations under native ASan/UBSan.
The default extended-v2 profile preserves the upstream implementation.

The linked library exports both Vulkan loader entrypoints. It has no strong
flat-namespace unresolved symbols; its generated weak dispatch references
remain weak. The upstream macro-redefinition and ld64 dynamic-lookup warnings
are retained in the logs, not presented as a warning-free build. A direct
comparison with the original 20F66 cache confirms every linked system-library
path, including the versioned IOKit install name. This proves static linkage
and dependency-path consistency, not execution or Vulkan conformance.

The original 20F66 Metal cache contains a **528-byte `_MTLDevice`**, not the
536 bytes expected by the upstream iPadOS17 gate. Its class name, read-only
metadata and size were cross-checked directly in the original, read-only data
subcaches with the cache pointer-slide decoder. An extracted inspection copy
agrees. The optional `.symbols` debug cache is absent; no fake symbol file or
changed cache UUID/header was supplied. These facts are recorded in
`build-env/artifacts/gpu-ios16-abi-v1/metal-original-ro-abi.json`.

The frontend profile defaults to 536 bytes for upstream builds and explicitly
uses 528 for this iOS16 artifact. The real compiled object still contains the
size comparison (`cmp x0, #0x210`); the check was not removed. The plugin's
self-check uses an explicit declaration of the frontend's own shared-event
method missing from the older SDK. Three unused fixed-address diagnostic/
text-patch helpers for other OS builds are excluded from the iOS16 build.
All three frontend patches reconstruct the pinned upstream files exactly.

`build-env/artifacts/metal-bundle-ios16-v1/NativeAdrenoMetal.bundle` now links
the plugin, frontend and the previously built Rust bridge and carries the
matching Turnip library. Authored smoke GLSL was compiled and SPIR-V validated;
no Apple shader corpus was generated or committed. Both binaries have an
iOS16.5 minimum version. The plugin/frontend compile with `-Werror` and zero
compiler warnings. The bundle is unsigned, has no publish marker, and has
not been deployed, trusted or executed on the phone.

The original iPhoneX kernelcache is a classic prelinked ARM64 image, not a
fileset. Its GPU kext inventory and the original accelerator's static ABI
are now recorded. Relocation/binding and runtime lifecycle remain unqualified.
A correct `_MTLDevice` size alone does not qualify those runtime interfaces,
the scanout handoff, GPU ownership or the return path.

## Original accelerator static ABI and read-only input probe

The original 20F66 IOAcceleratorES metadata initializer names the class,
passes the original IOService metaclass as parent and requests 136 bytes.
Both protected constructor aliases call that original parent's constructor
and install the matching vtable. The table has 168 entries, differing from
the original IOService table only at destructor and getMetaClass slots
0, 1 and 7. Constructor, non-deleting destructor and class getter instruction
hashes are in build-env/artifacts/gpu-ios16-abi-v1/ioaccelerator-static-abi.json.
This is static evidence from the unmodified original kernel, not rebased
bindings or proof that an accelerator instance can be created in HakiOS.

The default-off ACE6_GPU_INPUTS test driver calls the pinned upstream
command-DB and SMEM parsers in separate translation units. Its Ace 6 wrapper
exposes aligned reads, temporary mappings and unmapping only. It reads the
128 KiB command DB and guarded SMEM metadata, with a finite read budget,
then releases both mappings before returning. There is no CPU-count gate.
The SMEM access bounds start as conservative 13T-derived policy; only actual
successful Ace 6 reads can qualify the pages accessed, not the whole range.
The speed-bin fuse and GPU registers are deliberately outside this probe.
It is neither the complete upstream S0 nor GPU initialization.

Native ASan/UBSan tests exercise the actual wrapper and unchanged parsers:
valid data, both mapping failures, four I/O failure positions, invalid
command DB/SMEM, wrong SoC identity, eight denied offsets and exhausted
read budget. The real ARM64/iOS16.5 recipes also compile its three C sources
with explicit warning errors and no warnings. The generated manifest records
all inputs; no parser body or NativeAdrenoABI bytes are changed.

V67 packages this probe on the eight-core baseline with a 45-second loader
return. ace6_adsp_observe=0 avoids the old observer's retained write-combined
SMEM alias while this test uses Device attributes. This does not qualify
combined ADSP/GPU ownership. V66 and its exact V64 kernel remain the rollback.
V67 passed both input parsers and released both mappings. The user confirmed
desktop and touch operation. Its generic timed-return path halted USB but
retained 66 DMA pages, so its full-cleanup result remains false in the record.

V68 uses a diagnostic-only thread timer that follows the established
five-finger stop order: confirm ADSP return is allowed, stop USB under its
lock, confirm again, stop buttons/touch, then enter the low-level return.
The sequence and both refusal points have native model coverage. The original
generic timer, emergency quiesce and V66 source/binaries are not replaced.
This helper owns no GPU state and is not GPU teardown.

V68 hardware passed: SoC 618, revision 2.0, code 2; command DB version 1,
gfx/mx/cx/gmxc ARC resources and SH0/MC0/ACV/CN0 BCM entries parse successfully.
SMEM global partition is offset 0x1000, size 0x9d000, cache line 0x20; item
137 is at 0x9408 with 0x374 bytes. The probe issued 32,825 aligned reads
(56 in SMEM), with zero denied or failed reads; both temporary mappings
were released. This proves the accesses actually made, not all SMEM pages.
The full input probe took 7,290 microseconds in this run.

The runtime USB channel again passed 64 KiB full readback SHA-256. After
the 45-second clean return, USB reports quiet=1, pages=0, errors=0 and touch
GPIO/AVDD/RSC restoration succeeds. All eight CPUs have timer/SGI activity;
seven secondary firmware OFF states are verified. The returned log contains
no kernel panic or return exception. Android, Root, original slot a, stock
ADSP and the PMIC driver's actual binding were verified after hardware reset.

Evidence: build-env/artifacts/gpu-input-integration-v1/result.json and the
separate V67/V68 return-capture.json / returned-log.txt files. The V67 anomaly
is retained. GPU clocks/power, SMMU, GMU/HFI, ZAP, fences, acceleration,
combined ADSP/GPU operation and performance remain unqualified.

## Native CPU pages versus GPU leaves

The baseline XNU uses 16 KiB pages; the pinned reference backend's
NativeAdrenoQueryCpu4K accepts only a native 4 KiB kernel. Copying that
allocator unchanged would refuse allocations. The local opt-in
NATIVE_ADRENO_XNU16K profile keeps GPU leaves and the wire ABI at 4 KiB.
It checks the actual CPU conversion granules, native VM page size and
kernel-map page size; it does not require allocation and conversion units to
be equal. XNU's PAGE_RATIO explicitly supports a VM page covering several
hardware leaves. Only supported 4/16 KiB conversion granules that divide the
native allocation unit are accepted; unknown/mismatched layouts stay refused.

A logical 4 KiB-granular object gets an exclusive, native-page-rounded
descriptor. The logical GPU span list still covers exactly the request;
a separate private list covers complete CPU backing pages for cache changes.
Padding is zeroed and cleaned before any mapping could expose it. CPU cache
attributes use PAGE_SHIFT rather than a hard-coded physical-page shift of 12.
Partial native pages are refused by the generic cache-mode helper; imported
user ranges do not gain permission to change neighbouring pages' attributes.
Reference/quarantine and descriptor-completion refusal paths remain in force.

The patch is gpu/patches/a830-native16k-memory.patch; reversing it reconstructs
the pinned sources. NativeAdrenoABI.h is unchanged. Target builds use the
isolated patched snapshot, not a mixed set of old/new private class headers.
Native CPU/memory objects compile with the actual XNU8796 recipe and no
warnings. Self-contained packaging only marks flattened header static-inline
helpers unused; their bodies are unchanged.

Native ASan/UBSan models cover 20 native16 allocation/failure cases,
logical-versus-backing bounds, zeroed padding, whole-page WC/restoration,
neighbour/import isolation and retained quarantine. The original 4 KiB
allocator suite also passes: 18 allocation profiles, 16 failure controls,
20 argument/CPU refusal controls, pool fragmentation/concurrency, maintenance
and scanout controls. Only the host model substitutes the ARM store barrier
with an atomic fence; target assembly is retained and cross-compiled.
Source, host and target evidence are under build-env/artifacts/a830-native16-v3.

V69 enabled only this backend's CPU-side allocator/cache smoke test. Its first
layout check was too strict: it required equal VM and conversion pages, so
it refused before allocation. The log shows native VM/kernel-map pages of
16384 bytes, TCR 0x22a51a251a (TG0=0, TG1=2, both 4096-byte conversions).
V69 remains a blocked memory result, with normal return and peripheral cleanup.
Its compiled sources and log are retained separately.

V70 corrects that check using the actual supported VM-to-hardware ratio of 4.
The prior command-DB/SMEM probe is disabled; the clean diagnostic return timer
is shared and scheduled once. Real kernel memory tests passed for these cases:

| Logical GPU bytes | Exclusive VM backing | Native VM pages restored |
| --- | --- | --- |
| 4096 | 16384 | 1 |
| 20480 | 32768 | 2 |
| 65536 | 65536 | 4 |

Every case passes zero-fill (including padding), exact logical span coverage,
CPU pattern readback after clean/invalidate, whole-VM-page write-combine
attribute readback, zero unexpected reassertions, release refusal while a
reference is held, default attribute restoration and descriptor release.
No GPU performed those reads/writes: this qualifies CPU backing and cache
operations, not device coherency. The user confirms desktop/touch operation.

The kernel USB channel again passes full 64 KiB SHA-256 readback. Clean timed
return leaves USB quiet with zero DMA pages/errors and restored touch state;
all eight CPUs have timer/SGI activity and seven secondary OFF states are
verified. Android, Root, original slot a, stock ADSP and PMIC driver binding
are verified after reset. Evidence is
build-env/artifacts/gpu-native16-integration-v1/result.json.

This profile does not yet qualify user-client 16 KiB mapping/token lengths,
rounded backing quota accounting, GPU DMA coherency, hardware table walking,
pool shutdown or active GPU teardown. Those remain required before publishing
the linked Metal frontend. Logical byte budgets are preserved in this test;
rounded backing bytes are reported separately.

## SPI interrupt bridge

The default-off ACE6_GPU_IRQ profile supplies strong armcpu_spi_attach,
armcpu_spi_enable, armcpu_spi_disable and armcpu_spi_count exports. The bridge
has 48 fixed ownership slots, generation/reference tracking, IRQ-context
masking and thread-only detach. Detach drains callbacks and restores the
inherited distributor state; retained ownership blocks both diagnostic and
five-finger return before USB/touch teardown. It has no CPU-count gate.

Native ASan/UBSan tests cover 16 profiles and 10 failure controls, including
foreign ownership, IRQ masking, timeout quarantine and failed restoration.
Evidence: build-env/test-gpu-spi-v2.log. Seven device sources and the GIC
source are also compiled with their target kernel recipes and zero warnings.

V71 delivered a level software-pending interrupt on INTID 332. Its handler
ran in IRQ context, masked the line, counted one entry, detached successfully
and restored the original state. An extra diagnostic affinity-equality check
blocked the result before the edge cycle. IROUTER read 0 while the handler
MPIDR was 0x80000100. Preserve that discrepancy as an observation: affinity
control is unqualified. The V71 compiled source snapshot and returned log
are retained under build-env/artifacts/v71.

V72 separates functional delivery from affinity observations and records
the pending writer MPIDR, handler MPIDR, router, GICD_CTLR/TYPER/ITARGETSR
and ICC_CTLR. Both level and edge software-pending cycles require actual
ISR/count evidence, masking, public detach and complete state restoration.
These pulses do not exercise GPU-origin interrupts, GPU MMIO or GPU DMA.

V72 hardware results: both cycles passed, with actual readbacks 0xA003 and
0xA007, one IRQ-context handler entry/count each, successful masking/detach
and full inherited-state restoration. Both pending writes and both handlers
ran on MPIDR 0x80000100, while IROUTER read 0. GICD_CTLR=0xD2,
GICD_TYPER=0xF96B011F, ITARGETSR=0 and ICC_CTLR=0x88400 are observations,
not proof of affinity control. Runtime USB passed full 64 KiB SHA-256
readback. Timed return restored touch state, left USB quiet with zero DMA
pages/errors, and verified seven secondary CPUs OFF. Returned-log evidence:
build-env/artifacts/v72/return-capture.json. The user confirmed normal
desktop and touch operation.

Android restoration was subsequently verified: PLQ110, original slot a,
KernelSU root, boot completed, stock ADSP running and PMIC rpmsg driver
bound. Final evidence is build-env/artifacts/gpu-spi-integration-v1/result.json.
V66/V64 rollback hashes and NativeAdrenoABI remain unchanged. Metal remains
unpublished; neither GPU-origin IRQ delivery nor acceleration is qualified.

## S0 input preflight

ACE6_GPU_S0 packages the unchanged pure A830Votes, firmware SHA-256 and
selected GMU parser bodies, plus the Ace 6 board adapter. It does not call
adreno830_start(), execute firmware, issue an RPMh vote or program GPU/SMMU
registers. It is an input preflight, not qualification of the full S0 stage.

The existing guarded command DB / SMEM reader supplies an explicit snapshot.
An optional single aligned speed-bin read uses the generated QFPROM cell;
mapping/read failure retains the upstream common-level fallback. The default
and full common tables are built by upstream A830Votes with fused faster
levels disabled. Requested pool size 128 MiB and ACTLR 0x303 are future policy
inputs only: no pool reservation or ACTLR write occurs.

All four firmware arrays are generated into an external workspace artifact
after checking the Ace 6 size/hash pins. The kernel validates them again;
the ZAP validator uses board-supplied Ace 6 rules, not validatePinned()'s 13T
ZAP pin. Generated repository sources contain only an include path to that
external artifact. No vendor firmware bytes are added to the repository.
Only the unchanged GMU parse() body and its pure helpers are selected;
load(), plan() and hardware programming functions are excluded.

Native ASan/UBSan checks cover six synthetic command-DB / fuse profiles,
four corrupted firmware images, length refusal, a missing resource and two
GMU parser bounds controls. The successful test log is
build-env/test-gpu-s0-v2.log; the initial missing-host-include failure is
preserved in build-env/test-gpu-s0-v1.log. V73 target evidence records 13
device sources compiled with zero warnings and the linked kernel hash.

The live preflight releases input/fuse mappings, clears temporary tables
and snapshots, then uses the previously qualified thread-context cleanup
and eight-core return path. Future shared resource and active-shutdown work
is listed in ownership.md. In particular, the upstream DRV2 weak lock alone
does not coordinate with the current touch/ADSP hakios_rsc_lock.

V73 hardware preflight passed. The input path made 32825 reads with zero
refusals or I/O failures and released both maps. QFPROM speed-bin read
0xE8 (SoC code 2), with its one map released. All four firmware hashes
matched. The GMU parser found 15 blocks (11 metadata, 4 data, 11 PREALLOC
requests), ending at 88896 bytes; version words were core 0x50010019,
power 0x50000112 and HFI 0x20070001. The default table had 3 GPU levels,
4 GX entries, 3 CX entries and 12 DDR rows; the full common table had
11 GPU levels, 12 GX entries, 3 CX entries, 12 DDR rows and 8 ACD entries.
Both builds returned success with no table error. No vote was issued.

The user confirmed normal desktop, touch and battery display. Runtime USB
passed 64 KiB full SHA-256 readback. Timed return verified seven secondary
CPUs OFF and all-core timer/SGI activity, restored touch state and left USB
quiet with zero DMA pages/errors. Evidence is
build-env/artifacts/v73/return-capture.json. This result qualifies input
preparation; active GPU resources and the complete orchestrator remain
unqualified.

After reset, Android boot completion, Root, original slot a, stock ADSP and
PMIC driver binding were verified. Final evidence is
build-env/artifacts/gpu-s0-integration-v1/result.json. The V66 image and V64
kernel remain unchanged rollback artifacts.

## Common RPMh lock and return guard

ACE6_GPU_RPMH binds public Sm8750RpmhWriteActive to hakios_rsc_lock before
entering the upstream DRV2 lock. The raw transaction has private linkage;
its body is unchanged. Send and host-vote helpers therefore use the adapter
without changing NativeAdrenoABI. The adapter journals writable command
configuration, restores only an idle owned TCS and its IRQ-enable bit, and
retains the journal on timeout or failed restoration. IRQ/status/W1C state
is never replayed. This is not restoration of effective shared rail votes.

Timed and five-finger return close admission before stopping peripherals.
In-flight transactions, test workers or quarantine block return. There is
no allocation, ISR logging or CPU-count gate. See ownership.md for ordering,
shared-vote limitations and the remaining active GPU shutdown requirements.

Native ASan/UBSan tests cover 18 layout/count/slot profiles, the public Send
wrapper, real pthread mutex contention, IRQ refusal, timeout/partial and
failed-restore quarantine, shutdown admission including closing while waiting,
foreign-TCS denial and invalid commands. Evidence is
build-env/test-gpu-rpmh-v2.log and
build-env/artifacts/gpu-rpmh-bridge-v2/source-proof.json. The latter verifies
that the raw upstream transaction body is identical.

V74 compiles 14 device sources with zero warnings and retains the initial
unused-header compile failure separately. Its default-off kernel probe uses
a real kernel thread to hold the shared mutex, then calls the public Send
interface against RAM registers with lock assertions. No physical RSC is
mapped and no real GPU supply/bandwidth vote is issued. Physical transactions,
effective shared-vote policy and complete GPU shutdown remain unqualified.

V74 integration passed: a kernel thread held the actual common mutex and
the contended call returned Busy with zero register accesses. After the
worker drained, public Send completed one RAM transaction and restored its
command configuration. The model recorded 44 reads, 21 writes, one trigger,
65 successful common-lock assertions and zero errors; no worker or
quarantine remained. The linked kernel's strong symbols and private raw
entry were checked in build-env/artifacts/v74/symbol-audit.json.

The user confirmed normal desktop, touch and battery display. Runtime USB
passed full 64 KiB SHA-256 readback. Timed return verified all-core timer/SGI
activity, seven secondary CPUs OFF, restored touch state and zero USB DMA
pages/errors. Android boot completion, Root, original slot a, stock ADSP and
PMIC binding were verified after reset. Final evidence:
build-env/artifacts/gpu-rpmh-integration-v1/result.json. Physical RPMh votes
and restoration, complete GPU shutdown and GPU acceleration remain untested.

## Physical controller read-only survey

ACE6_GPU_POWER_SURVEY collects physical RSC/GCC state and conditionally
GPUCC clock-controller state. It exposes only map/unmap and allowlisted
reads, with no register write or SMC operation. The RSC snapshot holds the
shared mutex. Only supported version/NTCS/NCMD combinations permit reading
the three ACTIVE TCSes and their bounded command slots. IRQ/W1C and foreign
TCS writes are not available. Candidate-idle observations confer no lease.

GPUCC reads require the inherited GCC GPU_CFG_AHB enable bit. CLK_OFF is
recorded without gating: the pinned power helper treats that critical hwcg
branch as set-only, without HALT validation. If enable is absent or the
readback is all ones, GPUCC is skipped and no clock is enabled. Only clock
controller registers are read; GPU-core, GMU execution/TCM, CX_MISC and SMMU
registers are excluded. The broad DT GMU reg window overlaps GPUCC, so this
distinction is by register function rather than disjoint address windows.

V75 returned early with a pmap_remove_options panic while releasing the GCC
mapping: the logical 0x1F4200 length was passed directly to ml_io_unmap,
which does not round the allocation span. This is a port bug, not a qualified
controller survey. Its returned log and compiled sources are retained in
build-env/artifacts/v75; failure-review.json records the diagnosis.

V76 separates logical register bounds from VM allocator coordinates.
IoMapWindow.h records aligned physical/base addresses, the offset and the
rounded native PAGE_SIZE span. Unmap uses exactly the allocator base/span;
the register reader still accepts only the logical window's allowlist.
At 16 KiB VM pages, GCC spans 0x1F8000 and GPUCC spans 0xC000. A bad or failed
release retains the mapping and background admission instead of allowing
loader return. Native ASan/UBSan allocator-contract tests cover 18 survey
paths across 4K/16K/64K pages, unaligned physical offsets, incorrect/double
release, overflows and retained release failure. Evidence:
build-env/test-gpu-io-map-v2.log. The initial host-test counter warning is
preserved separately in build-env/test-gpu-io-map-v1.log.

The entire survey registers background admission until maps and locks are
released. Incomplete reads are reported with validity counts instead of
printing zero-filled placeholders. Native ASan/UBSan checks cover 24
layout/command-count/AHB profiles, three unsupported layouts, three mapping
failures, 147 per-read failure cleanup paths and busy-lock/allowlist controls.
Evidence is build-env/test-gpu-power-survey-v1.log. V75 target evidence
records 15 device sources compiled with zero warnings.

V76 completed 243 physical read-only accesses with zero denied reads and
released all three native VM mappings. RSC ID 0x30800 reports major 3,
8 TCSes and 16 command slots. The three ACTIVE TCS control/wait/enable
fields were zero with STATUS 1 and IRQ_STATUS 0; TCS0 retained nonzero
command configuration, which is not a readback of current HLOS votes.

GCC GPU_CFG_AHB read 0x88000003, yet all 28 allowlisted GPUCC reads
succeeded: its CLK_OFF bit did not deny configuration-register access.
GPLL0 MODE/L/ALPHA read 0xE0000005/0x1F/0x4000; shared clock vote word
0x60257F had neither GPU GPLL0 bit 15 nor bit 16 set. GPUCC PLL0
MODE/OPMODE read 0x100/0, and CX GDSCR/CFG/HW_CTRL read
0x0222F801/0x04088000/0x2A00010A. Preserve these as observations, not proof
of ownership or a successful power stage. Several branch enable bits were
already set, so a future off sequence must not blindly clear inherited bits.

The user confirmed desktop, touch and battery display. Runtime USB passed
64 KiB full SHA-256 readback; timed return verified all-core timer/SGI
activity, seven secondary CPUs OFF, restored touch state and zero USB DMA
pages/errors. Android boot completion, Root, original slot a, ADSP and
PMIC binding were verified after reset. Final evidence:
build-env/artifacts/gpu-power-survey-integration-v1/result.json. V75 remains
an unsuccessful experiment; no clock/rail changes or GPU start occurred.

The survey does not qualify physical votes, GPU power or active shutdown.
In particular, adapt the pinned power helper's GPLL0 weak-lock fail-open
behavior and define inherited-state ownership before enabling it. Its
power-off path leaves critical branches and HLOS votes intact, so it is not
arbitrary initial-state rollback. Details are in ownership.md.

## Shared GPLL0 vote qualification (V77, 2026-11-11)

The physical GPLL0 vote word at GCC +0x52000 changed from 0x60257F to
0x61A57F and back to 0x60257F. This session acquired bits 15/16, issued
two writes, and released only its acquired bits. Nine allowlisted reads
completed with no denied accesses. The native 16 KiB VM mapping was
released with its full 0x1F8000 allocator span. The operation lease, weak
peer lock and background admission were all clear before return.

Four bounded read-only USB queries agreed with the returned log. Actual
USB query routing and twelve inherited/unrelated-bit profiles have native
ASan/UBSan results; lock failure, interrupt context, I/O/readback failure,
owner loss and return closure are covered. Seventeen GPU support sources
compiled with zero warnings. Runtime USB passed a full 64 KiB SHA-256
readback; all eight cores recorded timer/IPI activity, seven secondaries
were verified OFF and peripheral/DMA cleanup passed. Android Root, slot a,
ADSP and PMIC were verified after reset. Evidence:
build-env/artifacts/gpu-gcc-vote-integration-v1/result.json.

This qualifies the shared clock vote lease only. The GPU domain, GMU,
SMMU and GPU DMA were not started, and the Metal plugin remains unpublished.

## Physical host-rail diagnostic (V78, 2026-11-11)

The default-off RPMh diagnostic now has two explicit modes: mode 1 retains
the existing RAM model; mode 2 copies the live command database, parses
its MX/CX ARC tables and requests each table's highest level through the
existing common-mutex/journal adapter. It sends MX before CX, requires
completion of both commands and checks that repeating the same request
does not send another transaction. No fixed reference-board rail address
or level index is substituted for the live table.

Shared HLOS requests cannot be read back or restored to an inferred prior
value. This diagnostic retains the top requests until hardware reset; it
does not revoke them during return. Restoration of the selected TCS's
configuration and IRQ bit is recorded separately from effective votes.
A triggered timeout or incomplete journal restore keeps its RSC mapping
and return admission, requiring hardware reset rather than unsafe return.
GPU clock/domain, GMU, ZAP and DMA remain disabled in this candidate.

The new host-rail tests use the actual packaged HostRails/Send transaction
and journal with ASan/UBSan: six layout/slot profiles, maximum-level
selection, idempotence, malformed-resource and busy/IRQ zero-I/O refusals,
completion/partial timeout and restore-failure quarantine. The eighteen
existing bridge profiles also pass. Evidence:
build-env/test-gpu-host-rails-v2.log. The initial host-test compile failure
for an unused counter is retained in the v1 log.

V78 hardware completed one physical request through ACTIVE TCS0. The live
tables selected MX address 0x30010, hlvl 9 / vlvl 0x1C0 and CX address
0x30000, hlvl 10 / vlvl 0x1E0. Both command statuses were 0x10101; the
transaction completed in one poll. All ten journal entries were restored.
The RSC path performed 54 reads and 27 writes with no denied accesses,
released the command-database and RSC mappings and drained background
admission with no quarantine. These are request/completion and register
restoration results, not a measurement of physical voltage or prior votes.

The user confirmed desktop, touch and battery display. Full runtime USB
readback, all-core timer/IPI activity, seven secondary CPUs OFF and
peripheral/DMA cleanup passed. After hardware reset, Android boot completion,
Root, original slot a, stock ADSP and PMIC binding were verified. Complete
evidence: build-env/artifacts/gpu-host-rails-integration-v1/result.json.
The GPU clock/domain, GMU, GPU SMMU and DMA remain unstarted in this profile.

## Owned CX request substage (V79, 2026-11-11)

Clock diagnostic mode 2 requires the completed physical host-rail profile
and an inherited GCC configuration AHB enable. It maps only GCC and GPUCC
configuration. Fresh CX/GMU reset and PLL0 observations must show deasserted
resets and an idle PLL before the cold CX diagnostic can change anything.
These are resource prerequisites, not CPU-count gates. It writes no reset,
PLL, RCG, branch, GMU execution or GPU register.

CxDomainLease.h implements the documented CX GDSC request timing, bounded
2000-us PWR_ON polling and retain-FF step. A domain already requested on is
borrowed without a write. Otherwise it journals only request/timing bits
that this session changes, before any possibly effective failed write.
Release merges just those bits into the current register value, waits
500 us and verifies those request bits. CFG POWER_DOWN_COMPLETE is only
recorded: another voter may keep a votable domain physically on. No rail
request is revoked.

The request lease is included in both existing clock return guards. Failure
to restore its request keeps the lease quarantined and its mappings and
background admission retained. A failed acquire still attempts bounded
request restoration; it does not invoke the generic full PowerOff routine
against a partial stage or clear inherited critical clocks.

Native ASan/UBSan tests pass eight inherited/retain/other-voter profiles,
23 acquire and five release operation failures, bounded PWR_ON timeout
rollback, ignored restore, identity checks and pthread release/return
contention. The GCC vote, real HostRails wrapper and eighteen RPMh bridge
profiles also pass. Evidence: build-env/test-gpu-cx-v3.log; the initial
host-test assertion compile warning is retained in the v1 log.

V79 hardware qualified an owned request cycle rather than a borrowed
on-domain observation. GDSCR was 0x0222F801 before, 0xFA228800 while on
and 0x0222F801 after restoration. Only changed request bits 0x7001 were
owned. GDS_HW_CTRL changed from 0x2A00010A to 0x82000202; documented PWR_ON
was observed on poll 3. CFG_GDSCR after release was 0x04088000, including
POWER_DOWN_COMPLETE; that observation was not made a required off gate.

The CX path completed 19 allowlisted MMIO reads and two masked GDSCR
writes, with zero denied accesses and no quarantine. Both GCC/GPUCC
configuration mappings were released and return admission drained. Reset,
PLL and inherited branch fields were not written. The MX/CX request and
ten-entry TCS restoration repeated successfully in the same boot.

The user confirmed desktop, touch and battery display. Runtime USB passed
full readback; all-core timer/IPI activity, seven secondary CPUs OFF and
peripheral/DMA cleanup passed. Android boot completion, Root, original
slot a and stock ADSP/PMIC binding were verified after reset. Evidence:
build-env/artifacts/gpu-cx-domain-integration-v1/result.json. Source delta
review is build-env/artifacts/v79/source-delta-review.json: only the clock
and RPMh diagnostic generated sources changed from V78; common platform
sources and NativeAdrenoABI.h were unchanged.

This qualifies the CX request lifecycle only. PLL0/RCG/branch lifecycle,
SMMU/GMU/ZAP startup, GPU DMA and Metal rendering remain separate stages.

## Owned full clock tree (V80, 2026-11-11)

Clock diagnostic mode 3 keeps the verified CX lease live and runs the pinned
Sm8750GpuPowerOn/PowerOff bodies through ClockTreeLease.h. GPLL0 still uses
the owned shared-vote service. Fresh cold prerequisites require idle PLL0,
deasserted resets, inherited configuration AHB and visible XO RCG sources
without a pending update or forced root. No CPU-count gate is added.

The adapter snapshots 28 clock request/configuration fields. Borrowed branch
requests are never cleared. Critical requests are never cleared, including
ones newly requested during this session: those stable requests intentionally
remain until reset. Critical readback is an observation, not an enable gate.
Cleanup keeps CX held by its caller; the generic off request is delegated to
that lease rather than collapsing CX before clock restoration completes.

The adapter requires both roots' XO update acknowledgments while their
forced roots are live before allowing PLL outputs or owned GPLL0 votes to
stop. An incomplete park prevents source shutdown and retains ownership.
After the generic off sequence it restores cold PLL configuration, restores
and latches the original visible XO policies and checks 22 noncritical
request/configuration fields. Effective status and critical enable readback
are excluded. Failure retains the clock/CX leases, mappings and return
admission; no automatic replay discards a quarantined stage.

The actual pinned MIT dependency model and power bodies pass three inherited
branch profiles, 234 acquire failure points (231 restored, three retained),
151 release failure points and 30 effective-but-failed writes. Frozen RCG
updates preserve their source clocks; ignored restoration is quarantined.
Seven cold/IRQ/parent refusals perform zero writes. Identity and pthread
release/return contention also pass. Evidence: build-env/test-gpu-tree-v3.log.
The first test's incorrect unrelated-bit expectation is retained in the v1
log; it was a test assertion, not a physical failure. CX/GCC/host-rail/RPMh
regression evidence is build-env/test-gpu-cx-v4.log.

V80 hardware completed both pinned power stages. The live observation was
PLL_MODE 0xE0000005, OPMODE 1, GMU_CFG 0x201 and HUB_CFG 0x505. These are
register/configuration observations, not a measured-frequency benchmark.
Both roots recorded XO parking before source release; all 22 noncritical
snapshot fields verified after restoration. Borrowed branch mask was
0x0D600000 and the newly retained critical-request mask was 0x4000 (the
0x9008 request; its enable readback is not a gate).

The generic off trace warned 0x9: borrowed CXO remained requested and CX was
still held by its outer lease. These are deliberate adapter policies. CX
request bits were then restored from 0xFA228800 to their original
0x0222F801 by the outer lease. No quarantine or denied access occurred.
The clock path made 479 physical MMIO reads and 54 writes and released
both mappings. Shared GPLL0 queries independently showed
0x60257F to 0x61A57F to 0x60257F, with the operation lease and peer lock
clear. MX/CX requests and TCS restoration also repeated successfully.

The user confirmed desktop, touch and battery display. Runtime USB full
readback, all-core timer/IPI activity, seven secondary CPUs OFF and
peripheral/DMA cleanup passed. Android boot completion, Root, original
slot a and stock ADSP/PMIC binding were verified after reset. Complete
evidence: build-env/artifacts/gpu-clock-tree-integration-v1/result.json.
Source-delta review confirms that only the generated clock service changed
from V79; common platform sources, the pinned power body and wire ABI
remained unchanged. The V80 prelaunch metadata's inherited mode-2 zero
vote mask was corrected to 0x18000 before launch, preserving the original
metadata record; no image or kernel bytes changed for that correction.

This candidate maps only GCC and GPUCC configuration. It loads no GMU
firmware, issues no GMU start, programs no SMMU and submits no GPU work.

## SCM and read-only GPU SMMU (V81, 2026-11-11)

Clock profile 4 runs while the verified CX/clock leases remain held. The
pinned Sm8750Scm source is packaged unchanged, with an instruction gate
allowing only the three capability queries, PAS13 support, WAITQ info/
poll/resume and GPU_INIT_REGS(9). PAS authentication, memory arguments
and CP aperture grants are not allowed. A6 interrupted continuations
must retain their exact arguments and returned session; WAITQ resumes
must name the captured call context.

This isolated profile serializes calls with a private mutex and polls
WAITQ. It attaches no wait-queue interrupt and requires legacy ADSP boot/
authentication profiles off. Timeout or incomplete secure-world work
retains the SCM gate, clock/CX leases and mappings, blocking loader return.
Capability results are observations. GPU_INIT_REGS accepts x0 0 or signed
low-32 -4 per the pinned helper; x1 is recorded without gating. Execution
and an accepted unsupported result must be reported separately.

After an accepted terminal initialization, a read-only SMMU interface
captures IDs, global control/fault observations, every reported SMR/S2CR
group and every bounded context bank. The full span is derived from IDR1
and checked against the live 0x40000-byte window before bank reads. It
does not assume 24 groups, reject raw fault/status values, clear faults,
claim streams, reset banks, program contexts or issue DMA. Matching
SID0/1/5 and translated CB0/CB2 routes are counted without claiming them.

Native ASan/UBSan tests run the original SCM scripted suite and the real
request engine through the new gate, including A6 sessions, WAITQ resume/
timeout retention and forbidden calls. The read-only survey covers six
24/132/255-group and 21/32-bank layouts, all 327 baseline read failures
and five unsupported layouts. Evidence: build-env/test-gpu-security-v2.log.
The first host-test compile failure for a fixture name is preserved in
the v1 log. Clock-tree regression is build-env/test-gpu-tree-v4.log.
V81 hardware qualification completed. GPU_INIT_REGS(9) returned x0=0 and
x1=0 on its first instruction, in 153 us; this was executed successfully,
rather than accepted as unsupported. Six SCM instructions completed in
total, with no denied access, pending session or interrupted continuation.
The WAITQ information query reported two queues and INTID 994. No WAITQ
resume, polled wait or IRQ delivery was exercised by this device run; no
WAITQ IRQ was attached. PAS13 support was queried, without authentication.

The read-only SMMU snapshot reported IDR0=0x4c017e18, IDR1=0x40000015,
IDR2=0x5511, SCR0=0x280406, SACR=0x1c and GFSR=0. All 24 reported stream
groups and 21 context banks were captured; the decoded output width was
36 bits. There were 327 reads, zero register writes, one map and one
release, with no retained mapping or access error. Every SMR was zero and
every S2CR was 0x03000018 at capture. Raw context fields, including ACTLR=3,
remain observations, not proof of an effective policy or an ownership lease.

The qualified clock/CX cycle, eight-core timer/IPI checks, seven secondary
CPU shutdowns, runtime USB SHA-256 readback and return cleanup all passed.
The user confirmed normal desktop, touch and battery display; a complete
manual button sequence was not tested this run. The 1,443,487-byte returned
log was exported without truncation. After reset, Android boot completion,
Root, original slot a, running stock ADSP and bound PMIC service were
verified. Evidence: build-env/artifacts/gpu-security-integration-v1/result.json.
Source review seals both changed generated services (clock and power): the
V80 power body remains intact and the unchanged pinned SCM module is
appended. Common input, platform, loader return and native wire ABI stayed
unchanged. V66 image and V64 kernel rollback hashes remain intact.

Next, establish fresh stream/bank ownership and bounded 4 KiB page-table
setup and teardown before GMU startup. V81 does not qualify SMMU context
programming, GPU DMA, GMU firmware execution or Metal hardware rendering.

## Context/table diagnostic (V82, 2026-11-11)

Clock mode 5 runs the qualified SCM/read-only stages, then takes a separate
bank lease for CB0 and CB2. A fresh complete dynamic stream scan must find
no valid route covering SID0/1/5 or translating to either bank; CLIENTPD
must be clear and USFCFG must fault unmatched masters. No stream register
is changed, no GPU/GMU work is started and no fault register is cleared.

Each bank uses a real contiguous 16 KiB table allocation and a separate
16 KiB pattern allocation from the native16 memory backend. The pinned
ArmSmmu4K builder makes native 4 KiB leaves; a software walk checks all
four leaves before table/data publication to PoC. Walks are outer NC
because coherent GPU table walks remain unqualified. The polled image
uses SCTLR=0x27, TCR=0x00802019, TTBR1=0 and MAIR0=0xf404ff44. ACTLR and
FSR are observations. The full image is checked while disabled and again
after enabling. TCR2's documented read-only TBI bits are tolerated.

Teardown verifies both images, disables each bank, completes bounded
TLBIASID/TLBSYNC, clears and reads back both roots, and only then drops
the four backing allocations. Data patterns must remain intact. Any
uncertain post-write operation retains resources, mappings and clocks
and blocks both return paths; it never retries an unproven cleanup.

Native ASan/UBSan tests pass six layouts, 1,314 operation-failure controls
(including writes that reached the model before reporting failure),
pre-enable mismatch, bounded timeout, foreign routes and return closure.
The actual native16 backend also passes allocation/pin/publication, data
integrity, cache-failure and release-quarantine tests. Packaged clock-tree
regression passes. Evidence: build-env/test-gpu-context-v3.log. The first
full-kernel build's missing flattened kit headers is preserved in
build-env/build-gpu-context-kernel-v82.log; corrected packaging is built
separately as v82-r2.

V82 hardware qualification completed: both banks read back SCTLR=0x27,
TCR=0x00802019, TCR2=0x38071, CBAR=0x1f300, CBA2R=1, their own ASID/root,
TTBR1=0 and MAIR0=0xf404ff44, with zero image mismatches. Each 16 KiB
table allocation contained three table pages and four data leaves, all
four checked by a software walk. Both roots were cleared and verified,
all four ASID/TLB synchronizations completed with four total polls, and
the four backing allocations were released with unchanged data patterns.
ACTLR=3 and FSR=0x400 were recorded for both banks; neither was a gate.

The live register cycle used 617 reads, 26 32-bit writes and eight 64-bit
root writes. No denied access, quarantine, retained memory or mapping
error occurred (one map/one release). Stream routes were unchanged and
no fault was cleared. The preceding SCM and complete clock-tree cycle
also passed. Runtime USB full 64 KiB SHA-256 readback, eight-core timer/IPI
checks, seven secondary shutdowns, touch/USB cleanup and full log export
passed. The user confirmed normal desktop, touch and battery display;
no full manual button sequence was requested this run.

After reset, Android boot completion, Root, original slot a, stock ADSP
running and PMIC binding were verified. Evidence:
build-env/artifacts/gpu-smmu-context-integration-v1/result.json. The source
delta is limited to the generated clock, power and memory-probe services;
common platform/input/return sources, native wire ABI and V66/V64 rollback
artifacts are unchanged. V81 compiled sources and inputs were archived
before editing under build-env/artifacts/v81/compiled-source-snapshot.

This diagnostic cannot qualify an actual device table walk, translation
permissions, DMA or Metal rendering: no master is routed through its banks.
The next stage is fresh stream fault/translate ownership and teardown,
followed by GMU firmware memory and its bounded start/stop lifecycle.

## Stream routing diagnostic (V83, 2026-11-11)

Clock mode 6 extends the owned bank cycle with three exact stream routes:
SID0/CB0, SID1/CB0 and SID5/CB2. A fresh full scan chooses invalid slots,
preferring 0/3/1 while excluding reserved slot 2. There is no 128-slot cap.
Selected slots are rechecked before mutation; late overlapping SIDs or
foreign routes to either bank retain resources instead of being overwritten.

The diagnostic requires read-only cold observations before and throughout
the cycle: CM3_SYSRESET bit 0 asserted and GX GDSCR POWER_ON clear. It
issues no reset or power-control command. Claims publish exact SMRs only
after confirmed FAULT S2CRs. The active contexts are rechecked before
translation routes are installed; every route is read back. Cleanup first
returns all routes to FAULT, then restores their original invalid SMRs.
Selected S2CRs intentionally remain FAULT until reset; unowned reset
S2CR values are not replayed. No bypass is introduced and unrelated slots
are never written. Bank/TLB/root/backing teardown follows only after detach.

Native ASan/UBSan tests cover seven stream/context layouts, including high
free slots 130/131/254, and 2,050 operation-failure controls (including
effective writes reporting failure). Slot takeover, late conflicts, idle
loss, reserved-slot preservation and return closure are covered. The
existing context and packaged clock-tree tests pass. Evidence:
build-env/test-gpu-stream-v2.log. The initial v1 compile log preserves
two indentation diagnostics, corrected without weakening warning flags.

Both return guards include the stream lease. Uncertain post-write state
retains streams, contexts, backing, clocks and control mappings. This
diagnostic performs no GPU/GMU submission and cannot qualify a real device
table walk or DMA.

V83 hardware qualification completed. Slots 0/3/1 carried SID0/1/5 to
CB0/0/2. Every claim read back the exact valid SMR and FAULT=0x20300;
translation readbacks were 0x300/0x300/0x302. All three returned to FAULT
and their original invalid SMRs were restored. Selected S2CRs intentionally
remained 0x20300 until reset; original 0x03000018 values were not replayed.
Six cold checks observed CM3_SYSRESET=1 and GX GDSCR=0, with twelve reads
and two control maps/releases. There were no master-control writes.

The stream stage used 321 reads and fifteen writes, with no denied access
or quarantine. Total SMMU activity was 964 reads, 41 32-bit writes and
eight 64-bit root writes. Both contexts passed image checks and four TLB
synchronizations; their roots were cleared and all backing released. The
clock-tree cycle, eight-core return, runtime USB full 64 KiB SHA-256
readback, touch/USB cleanup and returned-log export passed. The user
confirmed normal desktop, touch and battery display; buttons were not
manually regressed. After reset Android boot, Root, original slot a,
running stock ADSP and PMIC binding were verified. Evidence:
build-env/artifacts/gpu-smmu-stream-integration-v1/result.json.

One long summary line was cut after the prefix "ret" before the next PASS
marker. Its state/counter fields and all three detailed FAULT/detach
snapshots survived. The parser accepts only that exact observed boundary
or the full label, while still requiring every route snapshot and all
cleanup checks; it records summary_tail_truncated=true. The captured log
bytes and digest were not modified, and no hardware rerun was required.
Future diagnostic summaries should be split into shorter lines.

Only the generated clock service changed from V82; native backing, pinned
power/table helpers, common input/platform/return code and wire ABI stayed
unchanged. V82 compiled sources and inputs were archived before editing.
Next is retained GMU firmware memory and a bounded SID5/CB2 cold start/stop
test that can establish actual device table-walk evidence.

## GMU firmware staging under reset (V84, 2026-11-11)

Clock mode 7 combines the pinned GMU parser and pure memory planner with
the native16 backing and owned context lifecycle. The upstream parser,
planner and firmware SHA-256 implementation remain unchanged. The image
is 88,896 bytes, SHA-256
1ad8175e6cd01ea76c64d20b83600038c52dd29844b48d57b11b769b038863a5.
Firmware bytes remain outside Git. The native wire ABI is unchanged.

CB0 retains its 16 KiB table/data allocations. CB2 uses a 64 KiB table
pool and 0x84000 bytes of contiguous backing for seven GMU regions:
four firmware/cache regions and the persistent, log and HFI regions.
Six native4K table pages contain 130 leaves, all software-walked against
the actual backing. The full 0x84000 bytes, including zero gaps and
alignment padding, are checked before/after staging and before release.

The three stream routes are cycled and detached before TCM staging.
With clocks, contexts and backing still held, a single logical 0x8000-byte
TCM window at physical 0x3d6d000 admits only exact pinned firmware words
at their exact addresses. CM3 reset and GX power state remain read-only.
Both return guards include a separate GMU staging lease; uncertainty
after a write retains the lease, mappings, backing and clocks.

Native ASan/UBSan tests exercise the actual pinned parser/planner, native16
backend, all regions and table leaves, DDR/padding corruption and 566 GMU
operation faults (562 retained, four clean). The stream/context and clock
regressions also pass. Two positive and 27 negative synthetic parser
controls qualify evidence handling, not hardware behavior.

V84 hardware staging passed: all 139 words across three TCM blocks were
written and read back, including core=0x50010019, power=0x50000112 and
HFI=0x20070001. All 540,672 backing bytes passed comparison. Five staging
cold checks supplement six stream checks; the shared control windows
report 22 reads, reset=1 and GX GDSCR=0. There were no reset writes,
denials or quarantines. The TCM window, both context roots, all backing
and the stream/control windows were released after verified teardown.

The shorter stream summary now preserves its complete retained-FAULT
tail. Its last-read value and last-comparison expected value are recorded
independently: a later full scan updates only the former. All three
individual claim/live/FAULT/detach snapshots remain mandatory evidence.
No captured log bytes were changed.

Eight-core timer/IPI and secondary shutdown, runtime USB full 64 KiB
SHA-256 readback, touch/USB cleanup and returned-log export passed. The
user confirmed normal desktop, touch and battery display; no manual button
sequence was requested. Android boot, Root, original slot a, stock ADSP
running and PMIC binding were verified after reset. Evidence:
build-env/artifacts/gpu-gmu-staging-integration-v1/result.json.

Only generated clock, memory-probe, S0 parser and S0 probe sources changed
from V83. Its compiled sources and additional S0 inputs were archived
before edits. Common input/platform/return code, the wire ABI and V66/V64
rollback artifacts remain unchanged. There were zero GPU compiler warnings.

CM3 was never released from reset. This qualifies firmware staging and CPU
readback, not firmware execution, device table walks, DMA, active shutdown
or Metal acceleration. Next is retained SID5/CB2 memory ownership through
bounded reset release, handshake and a proven stop/teardown sequence.

## Bounded GMU boot candidate (V85, 2026-11-11)

Mode 8 retains the three SMMU routes during firmware/HFI-control startup.
Its stop path requires CM3 reset readback, GBIF arbiter halt, ten idle TCSs,
RSCC sleep/sequencer completion and GX-off observation before acquiring
device writes and releasing backing. Runtime firmware/log/HFI regions may
change; the unmapped padding remains guarded. There is no OOB request,
HFI message exchange or GPU submission.

Native ASan/UBSan tests passed 382 boot/stop operation faults, ten stuck
or all-ones status controls and the actual native16 mutable-memory backend.
Retained-stream regression passed 2,054 operation faults; staging/context
and clock regressions passed. All 17 GPU sources compiled without warnings.
The initial offline candidate was archived before tightening all-ones
status rejection; only the r2 kernel was temporarily booted.

V85 hardware did not qualify GMU execution or bounded stop. Payload/system
checks and runtime USB full 64 KiB SHA-256 readback passed. The user
confirmed normal desktop, touch and battery display, then a responsive
desktop past the automatic-return time. USB reported a running kernel and
the GCC vote still held. No complete returned kernel log was available.
Existing USB queries cannot expose the GMU/stream/context phase, so the
exact retained lease and failed step are unknown. Return guards were kept.

Evidence: build-env/artifacts/v85/blocked-result.json. After physical
reset, Android boot completion, Root, original slot a, stock ADSP running
and PMIC binding were verified in
build-env/artifacts/v85/android-restored.json. No flash, partition write
or slot change was issued. V84 remains the qualified staging baseline.

Before repeating startup, add bounded read-only runtime USB snapshots for
GMU phase/step, boot/stop errors, handshake/stop observations and the
stream/context leases. Query handling must read saved state without MMIO
or cleanup commands.

## Runtime retained-state diagnosis (V86, 2026-11-11)

Twelve new saved-state USB queries expose GMU, stream, context and clock
lease observations. Each response holds four hexadecimal words in at most
43 characters; formatting is bounded to the existing 56-byte buffer.
The source mapping is XnuDiagnosticQuery.inc and the decoded field mapping
is in build-env/capture-gpu-saved-v86.mjs. These are best-effort observations,
not a cross-field atomic snapshot or authorization to release resources.
Query handling issues no MMIO, allocation, reset, vote or cleanup call.

ASan/UBSan tests cover all twelve actual query pages and seven bounds
controls. Source reconstruction proves boot/stop/return policy unchanged
from V85. The USB delta still reconstructs the V64 baseline after removing
the three read-only query blocks; DMA, framing and reset paths are unchanged.
The 17 GPU sources compiled with zero warnings.

V86 hardware passed the runtime USB full 64 KiB readback and all twelve
queries. Two stable samples showed firmware INIT_RESULT=0x100 after
3,590 us and HFI_STATUS=1 after 2 us. Stop reached step 46: CM3 reset
read back 1, GBIF halt acknowledgement was 3 and the first ten-TCS idle
mask was 0x3ff. The RSCC sleep wait timed out; its last read at 0x3d50010
was 0x6 without the required bit16. The GMU, stream and context leases
were quarantined, with backing and clocks retained.

The post-sleep sequencer and GX checks were not reached. Their zero-valued
saved fields are initialization values, not hardware observations. Memory
quiescence, route/context teardown and the complete GMU stop remain
unqualified. No HFI message, OOB request, GPU submission or Metal
acceleration is qualified by these ready bits.

The user confirmed normal desktop, touch and battery display. Android,
Root, original slot a and stock ADSP/PMIC were verified after physical
reset. Evidence: build-env/artifacts/v86/final-diagnosis.json and
build-env/artifacts/v86/runtime-gmu-query.json. Next, inspect RSCC request
readback, sequencer prerequisites and dedicated GPU vote lifecycle from
the owning thread before repeating complete stop qualification.

## RSCC owner-thread timeout observations (V87, 2026-11-11)

The owning thread now records the RSCC request/ACK immediately after
the sleep request, then request/ACK, sequencer-busy and GX GDSCR after
a failed wait. Observation failures never change a handshake or cleanup
decision. The original failing address/value survive these extra reads.
Two saved-state USB pages expose the observations and their validity mask.
Bits 0/1 validate immediate request/ACK; bits 2/3/4/5 validate post-timeout
request/ACK/sequencer/GX. Invalid reads retain UINT32_MAX without a valid bit.

Source reconstruction verifies the same ordered control-register writes,
write allowlist, polling masks/timeouts and startup/finish bodies as V86.
ASan/UBSan passed 390 operation-failure controls (166 retained, 224 clean),
including eight observation-only failures, the ten stuck/all-ones controls,
and the native16 mutable-memory backend. All fourteen actual query pages
and seven bounds controls passed. The 17 GPU sources compiled without
warnings; USB transfer/DMA/reset paths remain unchanged.

V87 hardware reproduced the sleep timeout with all six diagnostic-valid
bits set (0x3f). Immediate request/ACK were 1/1. After 100,012 us they
remained 1/1, sequencer-busy read 1 and GX GDSCR read 0. The original
failure remains RSC_STATUS0_DRV0 at 0x3d50010, value 0x6 without bit16.
These observations narrow the investigation to an unfinished RSCC
sequence; they do not identify its missing prerequisite or authorize
resource release. Firmware INIT_RESULT=0x100 and HFI ready=1 were again
observed. Complete stop, context/backing teardown and GPU submission
remain unqualified; all relevant leases stayed retained.

Runtime USB full 64 KiB readback passed. The user confirmed normal
desktop, touch and battery display. Android boot, Root, original slot a
and stock ADSP/PMIC were verified after physical reset. Evidence:
build-env/artifacts/v87/final-diagnosis.json. Next inspect the dedicated
RSCC sequencer's wait condition and power/clock prerequisites without
changing the completion gate or programming shared sequencer state.

## Post-timeout TCS/GPUCC survey (V88, 2026-11-11)

The owner-thread timeout capture now reads all ten known GPU RSCC TCS
status registers and six pinned SM8750 GPUCC registers. An additional
GPUCC diagnostic map is read-only through the unchanged write allowlist.
Five bounded USB pages expose these sixteen words and their validity/idle
masks. The original timeout address/value are preserved. Control writes,
poll masks/timeouts, startup and completion gates remain unchanged.

Host tests passed 390 operation-failure controls plus all sixteen added
post-timeout read-failure controls and a late-TCS-busy case. Read failures
retain resources and never authorize cleanup. Nineteen actual saved-state
query pages and seven bounds controls passed under ASan/UBSan. The first
query fixture generator did not recognize array fields; the corrected r2
fixture passed, without a driver change. All 17 GPU sources compiled
with zero warnings.

V88 hardware observed all sixteen reads valid (mask 0xffff). Every TCS
status was 1 after timeout, matching the earlier idle mask 0x3ff. RSCC
XO/HUB request registers both read 0x08000001. Other GPUCC observations:

| Physical address | Register | Raw value |
| --- | --- | --- |
| 0x3d99080 | CX GDSCR request | 0xfa228800 |
| 0x3d99084 | CX CFG_GDSCR | 0x04070000 |
| 0x3d99094 | CX GDS_HW_CTRL | 0x82000202 |
| 0x3d990bc | AHB CBCR | 0x08000000 |

These saved observations are not frequency/voltage measurements or new
cleanup gates. Request/ACK remained 1/1, sequencer-busy was 1 and the
sleep status remained 0x6 without bit16 after 100,009 us. Firmware
INIT_RESULT=0x100 and HFI ready=1 were again observed. Complete stop,
context/backing teardown and GPU submission remain unqualified.

Runtime USB full 64 KiB readback passed. The user confirmed normal
desktop, touch and battery display. Evidence:
build-env/artifacts/v88/runtime-gmu-query.json and
build-env/artifacts/v88/diagnostic-result.json. Next inspect dedicated
RSCC wait conditions and PDC/AOP/CX handshake prerequisites; the sampled
idle TCSs and asserted clock requests do not establish complete sleep.
After physical reset, Android boot, Root, original slot a and stock
ADSP/PMIC were verified in build-env/artifacts/v88/android-restored.json.
The final record is build-env/artifacts/v88/final-diagnosis.json.

## Sleep-before-halt experiment (V89, started 2026-11-11)

The pinned normal slumber path completes RSCC sleep before GBIF arbiter
halt; its force-off path uses the opposite order and treats sleep failure
as a warning. V89 tested the normal relative ordering in the partial
GMU boot diagnostic. Only the arbiter-halt write and its ACK poll moved
after successful sleep. Their values, write allowlist, all poll masks/
timeouts and final reset/halt/TCS/sequence/GX/memory gates were preserved.
Source proof: build-env/artifacts/gmu-boot-source-v89.json.

Native ASan/UBSan tests passed 390 operation-failure controls, the sixteen
post-timeout read failures and mutable-native16 regression. The model
also asserts sleep is requested without the arbiter-halt bit and that
halt follows a completed sleep request. Synthetic success-log parser
tests passed two positive and 38 negative controls. All 17 GPU sources
compiled with zero warnings.

Hardware did not confirm the ordering hypothesis as a fix. Firmware
init and HFI-control ready were observed, but the sleep wait again ended
with status 0x6, request/ACK=1/1 and sequencer-busy=1 after 100,075 us.
All ten TCSs were idle and the same GPUCC request observations remained.
The later arbiter-halt step was not reached; its zero saved ACK field
is initialization, not a new hardware observation. Resources remained
retained and complete stop is unqualified. V89 is an unqualified
experiment, not a replacement for the qualified V84/V66/V64 baselines.

The user confirmed normal desktop, touch and battery display; runtime
USB full 64 KiB readback passed. Evidence:
build-env/artifacts/v89/runtime-gmu-query.json and
build-env/artifacts/v89/diagnostic-result.json.

The next audit must distinguish HFI_CTRL_STATUS ready from complete HFI
protocol initialization. The present diagnostic sends no performance/
bandwidth tables or initialization messages; the pinned A830Hfi startup
has additional acknowledged stages. That is a confirmed implementation
gap, not yet a proven cause of this RSCC timeout. Investigate the complete
first-boot/slumber prerequisites before changing shared PDC/sequencer
state or removing any cleanup gate.
After physical reset, Android boot completion, Root, original slot a and
stock ADSP/PMIC were verified. Final evidence:
build-env/artifacts/v89/final-diagnosis.json and
build-env/artifacts/v89/android-restored.json.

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

## Integration order

1. Rebase the statically verified original iOS16 accelerator's constructor,
   metaclass and imports against the owned XNU image; qualify its lifecycle. The linked base-v2
   userspace artifacts above stay unpublished until that interface is ready.
2. Bind the Ace 6 interrupt/time/memory services, with explicit shared
   RPMh/ADSP/display ownership. Define bounded GPU shutdown and memory/context
   return before enabling hardware in a temporary image.
3. Qualify S0 identity/input reads, then power, SMMU, GMU/HFI and this phone's
   ZAP authentication in bounded stages. Preserve register observations.
4. Run a fenced memory-write probe, submit/readback, then a small Vulkan
   compute/render workload with verified pixels and cache maintenance.
5. Audit/stage the iOS16 Metal plugin and display handoff; qualify desktop
   composition together with eight cores, input, USB return and thermal data.
6. Measure performance and long-run behavior before changing DVFS, power
   collapse, coherency or submission policies for speed.

All hardware tests remain RAM-only temporary boots. No persistent storage
driver, flash, erase, slot change or repartitioning is part of this work.
Firmware binaries and Apple/user shader artifacts stay outside Git.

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

## V110 cold native VM hardware lifecycle (2026-11-14)

The independent native VM owner and constrained MMIO bridge are now linked
and qualified on the phone with ace6_gpu_clock=6 ace6_gpu_native_vm=1.
GMU and CP remain stopped throughout this diagnostic. The fresh 16 MiB
topology uses 48 KiB native16 table backing, ten used table pages, six
borrowed CP views and 46 kernel leaves. Three real client BOs of 4 KiB,
20 KiB and 64 KiB exercised allocation, live CB0 mapping and retirement;
their full native CPU backing totals 114688 bytes.

The returned log records 68 native64 page invalidations, 27 native32
maintenance writes, 18 native plus four outer TLB syncs, detached streams,
cleared roots and released parent pins. All 229376 immutable CP backing
bytes were rechecked, with no active allocations at completion. FSR 0x400
and ACTLR 3 remain raw observations, not pass/fail gates.

The actual service/context/stream/platform host suite passed 3340 operation
faults (2582 retained, 758 clean) under ASan/UBSan. Legacy context/stream
and cold CP regressions passed. All 22 target support sources compiled
without compiler warnings and the complete eight-core kernel linked.
Separately, the post-run parser passed two positive and 202 synthetic
negative controls; these controls are not additional hardware tests.

Real runtime USB completed a 64 KiB SHA-256 readback. Automatic return, all
eight CPU timer/IPI records, seven secondary firmware-off confirmations and
USB DMA cleanup passed. The user confirmed desktop, touch and battery
display; no complete manual button sequence was requested. Android boot,
Root, original slot a, ADSP running and PMIC binding were then verified.
No partition write or slot change occurred.

The diagnostic selects the reviewed v8 native16 backend; the generator
default remains v3 and the new driver remains default-off. The 141-file
prelaunch archive covers 160 input aliases. Launch-mutated USB result
metadata is recorded separately from its sealed original; image, kernel,
FDT and loader identity fields are unchanged. ABI and V66/V64 rollback
assets remain unchanged.

This qualifies cold VM ownership and retirement on actual CB0. It does
not establish device table walks, DMA through these BOs, GPU-write
coherence, general submissions, GPU interrupts, shaders or Metal rendering.
V109's bounded V4/V9a read evidence remains historical evidence. Next is
diagnostic user-client publication/open/import/map/close with real task
ownership, followed by bounded command completion/stop integration before
Turnip and AdrenoMetal rendering.

Evidence: ../../../../build-env/artifacts/v110/final-result.json
Kernel SHA-256: 08691e533d7e81bcb5df709b4acb759b652ef35368cdf248fc20651118928b0a
Image SHA-256: fc3b18ef6d877dc1c4e94cee656698e3493acad521c5aab316673d05fe69566e


## Task-bound native client session preparation (2026-11-14)

A private diagnostic session now wraps the unchanged v2 wire records and the
reviewed v8 native16 user-client core. Query/BO allocation/import/map/free and
CPU-map leases are admitted; queues, submissions, fences, device discovery,
mailboxes and display forwarding are refused. The inert ring has no memory,
register callbacks or doorbell. Requests are copied into bounded persistent
records and synchronously handed to the existing VM owner thread.

The session retains its opening task, rejects other tasks and rechecks the
same live VM in the owner context. Native16 CPU descriptors are admitted only
over owned CPU spans. The final CPU lease removes maps/descriptors before
backing release. Trusted kernel shutdown handles client death independently
of current_task. Closing admission and ambiguous delivery/removal retain the
session, task and backing; no force-free or retry-reset API exists.

Host ASan/UBSan passed six BO sizes, two import sizes, exact-size records,
113 refusals, 862 operation-fault cases and eight retention controls. The
session also completed on a real two-thread software channel; a separate
1000-call channel test covered pending/running timeouts, no late dispatch,
duplicate poll, completion-before-wait, uncertain delivery and owner reentry.
Metadata failure, shutdown with a live CPU view and worker/close races passed.
Successful lifecycle leak checks remain enabled; retained faults use children.

The real current_task/root-privilege/task-reference bridge and channel compile
as one ARM64/iOS16.5 kernel object with zero compiler warnings. This object
is not linked or activated. Task, queue and descriptor platform operations in
host tests are software peers, and no IOService has been published. No phone
boot occurred; V110 remains the latest hardware qualification. Next is the
diagnostic IOService, real XNU wait/wake and descriptor removal hooks, then
a real-process open/import/map/close test before bounded GPU submission.

Evidence: ../../../../build-env/artifacts/native-client-session-integration-v1/result.json


## Diagnostic IOService and process-probe preparation (2026-11-14)

The default-inactive shell publishes only Ace6NativeVmDiagnostic, with root
opening-task checks and unchanged native v2 records. It adds no AGX identity,
accelerator/coherence property, sandbox exception or command submission.
start/pump/stop are a one-shot API for the existing live VM owner thread.
Producer serialization, real XNU deadline sleep/wakeup and retained orphan
connections protect the parent VM and the persistent channel request.

The native16 descriptor checks the actual makeMapping call, since IOKit
overrides clientMemoryForType options with caller flags. Only the opening
task may create explicit WC mappings. Static/unique/cache aliases and foreign
tasks are refused. Reference-only lookups support IOConnectUnmapMemory64 but
cannot create a new map. Independent map references allow forced unmap before
descriptor, task or BO release, including stale ports and client death.

The earlier session preparation is superseded for transport-loss handling:
a timeout may return while the callback runs. The caller now writes only an
atomic lost latch and never touches the worker report/core/request afterward.
In-flight open and view timeout controls retain the entire session/task.
The session suite passed 113 refusals, 862 operation-fault cases and ten
retention controls. The actual shell, actual native16 core and actual VM
binding passed host IOKit peers: open/attach/allocation refusals, two sessions,
imports, constrained/reference maps, forced revocation, client death, stop
racing an accepted request, stale ports and two failed-unmap retention cases.
ASan/UBSan and successful-path leak checks passed; fault children retain
ownership. These task/map/framework peers are software models.

Two actual ARM64/iOS16.5 kernel objects compile with zero warnings. The
separate signed ARM64 process probe also links successfully to IOKit. Its
four dependency install names occur in the matching 20F66 cache metadata.
It will check six own BO sizes, two imports, CPU zero/padding/readback,
explicit unmap and child-process death/reopen. It has not been executed.

No new RAM boot occurred: V110 remains the latest hardware qualification.
No driver configuration, generator activation or boot profile changed. The
current GenericARMPE path calls GPU initialization synchronously; the client
profile needs a dedicated, return-guarded VM owner worker before waiting for
a launchd process. That bootstrap, RAM-root job, full kernel/image link and
actual task/map/teardown verification are the next integration step.

Evidence: ../../../../build-env/artifacts/native-client-iokit-integration-v1/result.json
