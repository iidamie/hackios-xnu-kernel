# Ace6 multi-core bring-up

The Android FDT identifies eight CPUs with MPIDRs 0, 0x100, 0x200, 0x300,
0x400, 0x500, 0x10000 and 0x10100. PSCI uses SMC. GICD is at 0x16000000;
GICR spans 0x16080000..0x16280000 with 0x40000 redistributor stride.
`Topology.h` records these measured identities; a linear MPIDR shift loses
the last two cores. Generic XNU reset and CPU lookup must preserve Aff2.

V60 was a candidate dual-core test (cpus=2 bootcpu=0). It preserved the 6 GiB
RAM layout and existing desktop/input/power-source baseline. Main ADSP is
not started in this test. Qualification requires a secondary joining the
scheduler, per-core timer and IPI evidence, desktop/input regression, normal
five-finger return, and exact PSCI AFFINITY_INFO=OFF before UEFI reuse.
An unknown state blocks return and requires a hardware restart. Native
topology/SGI tests and a successful build alone do not establish hardware
support or a performance gain. More cores and workload measurements follow
the dual-core hardware result.

V60 reached a visible desktop, but the user reported touch, buttons and
battery display abnormal; runtime USB did not enumerate. No returned kernel
log was available. This is a failed peripheral regression, not SMP support.
Android/Root/slot a and stock ADSP/PMIC binding were verified after reset.
V61 returned automatically at checkpoint 74, before BSD and before secondary
startup; it therefore does not prove CPU_ON or secondary scheduling.

V62 excluded all four Ace6 drivers and returned from a platform-stage probe.
The raw log confirms CPU 1 / MPIDR 0x100 joined the scheduler, 2/2 processors
running, 7 SGIs on CPU 0 and 6 on CPU 1, then exact firmware OFF for CPU 1
before both kernel and loader returned. CPU 0 saw seven timer interrupts;
CPU 1 saw zero during the brief idle probe, so its timer is not qualified.
This proves isolated startup, SGI delivery and bounded OFF only. Full-driver
desktop regression, secondary timer exercise and performance remain open.
Evidence: private `build-env/artifacts/v62/hardware-result.json` and
`build-env/artifacts/v62/returned-log.txt`. V59 r2 remains the validated
desktop baseline.

V63's timed full-userland diagnostic confirmed timer and SGI activity on
both cores (CPU 0: 8,782 timers / 58,149 SGIs; CPU 1: 8,969 / 57,666), then
firmware OFF and normal return. USB started=0 and button samples=0 matched
the explicit `cpus!=1` guards in all three peripheral initializers. Their
absence was an initialization policy, not evidence of failed MMIO or IRQs.

V64 removes CPU-count checks from touch, buttons and USB. Their feature
switches remain; CPU availability is the kernel/loader topology's job.
There is no replacement 1-or-2-core gate. Host tests execute the actual three
initializer bodies with varied CPU boot arguments and verify feature-disable
and thread-creation failure paths. All three linked initializers have one
feature-argument read and a real `kernel_thread_start` call.

V64 then passed the complete two-core desktop regression: the user confirmed
touch, Settings, battery display, both volume keys and power lock/wake.
Raw logs show 288 touch frames, no rejects, 39 balanced down/up events and
balanced physical keys (power 4/4, volume-up 4/4, volume-down 3/3), without
button read errors. USB passed complete 64 KiB SHA256 readback and zero-page,
zero-error DMA cleanup. The power source published 16 times without failure.
Both cores had timer/SGI activity and CPU 1 was firmware-OFF before normal
five-finger return. The early JOINED printf had left the bounded message
buffer; retained per-core interrupt counters establish actual activity.
Android, Root, stock ADSP/PMIC binding and slot a were checked after reset.
This is a two-core regression result, not an eight-core or performance result.

V65 used the same isolated kernel with all eight FDT identities. CPU 6 and
CPU 7 (0x10000/0x10100) matched redistributor offsets 0x180000/0x1c0000.
All eight joined; each secondary handled six SGIs, and all seven secondaries
were firmware-OFF before kernel and loader return. The first payload transfer
failed before any XNU launch. The original attempt is preserved. After the
loader still answered ready/no-complete-payload, one RAM-only retransmission
passed full payload SHA256, system RAM CRC and firmware readback before the
first kernel handoff. The transport failure is not an eight-core boot failure.

V66 reused the exact V64 kernel with an eight-core loader profile and full
drivers. Every core recorded nonzero timer and SGI activity. The user confirmed
desktop, Settings, touch, battery display, volume keys and display lock/wake.
Raw logs show 352 touch frames, zero rejects, 50 balanced down/up events;
power 2/2, volume-up 3/3 and volume-down 3/3, with zero button read failures.
The power source published 26 times without failure and all 47 temperature
readings were valid at quiescence. USB passed full 64 KiB SHA256 readback,
then quiet=1/pages=0/errors=0 cleanup. CPU 4 initiated the five-finger return,
handed it to CPU 0, and all seven secondary CPUs were firmware-OFF before
normal UEFI return and complete log export. Android, Root, slot a, stock
ADSP and the actual PMIC driver binding were rechecked after reset.

Private evidence: `build-env/artifacts/v65/hardware-result.json` and
`build-env/artifacts/v66/{hardware-result,return-capture,android-restored,closeout}.json`.
V64 remains the qualified two-core baseline; V59 r2 the single-core baseline.
This establishes eight-core basic desktop/peripheral operation. It is not a
quantitative speedup, long-run stability, DVFS/idle or combined main-ADSP/SMP
qualification. No peripheral CPU-count gate was reintroduced.
