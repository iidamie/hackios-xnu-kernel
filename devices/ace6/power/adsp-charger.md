# Ace6 ADSP / charger communication

## V59 r2: main ADSP start and bounded stop qualified

The hardware run verified all 53 main-image load segments, 40,128,436 source
bytes and their zero-fill ranges before PAS 1 authentication. SMP2P reported
READY after 508 ms and STOP_ACK after 63 ms. Main PAS 1 and DTB PAS 0x24 shutdown,
QMP-off acknowledgement and metadata zero verification all passed; final
safe=1 and pinned=0. The 14 secure requests used 59 SMC invocations. Normal
five-finger return, USB DMA cleanup and complete 1,443,026-byte log export passed.
Desktop, touch and battery display were confirmed by the user. Android was
then verified booted with Root, original slot a, stock ADSP running and an
actual `pmic_glink_rpmsg` driver binding. Evidence is in the private
`build-env/artifacts/v59-r2/{hardware-result,android-restored,closeout}.json`.

Operating votes remained held until hardware reset; restoring the old votes
before reset is not qualified. This does not implement the GLINK charger
client or publish charging status. Per user priority, those features are
deferred while XNU multi-core support is developed.

## V58: operating votes, QMP and DTB authentication

`ace6_adsp_dtb_auth=1` selects the DTB-only authentication probe and leaves the
V57 metadata-only probe disabled. It checks the live command database for
`lcx.lvl`, `lmx.lvl` and `xo.lvl`, including the exact resource addresses and
level tables. Under the shared RSC mutex it uses measured DRV2 active TCS0 to
request indices 7/4/3, checks all three completion statuses and restores the
TCS register configuration and owned interrupt status. A busy TCS or existing
owned completion is left untouched; an unknown in-flight completion is not
cancelled or rewritten. These are normal operating votes, retained until the
hardware-key restart. **Prior power-vote restoration is not qualified.**

The AOP mailbox at `0xc300000` and IPCC at `0x406000` use the actual Sun FDT.
Access is serialized with the platform AOP mutex. Only the fixed ADSP image
load-state on/off messages are permitted. Mailbox bounds, peer overlap and
busy state are checked; an unacknowledged message is not erased. A link that
was already open is borrowed and preserved. V58 measured the outgoing box at
offset `0x128`, size `0x2d8`, within the 1 KiB message-RAM resource.

After capability checks and acknowledged operating votes/QMP-on, PAS 0x24
receives metadata and the DTB memory setup. The relocated DTB is written only
to its reserved `0x9ed80000` destination. A byte-wise uncached readback feeds
SHA256 through ordinary scratch memory, avoiding wide or unaligned accesses
to device memory. Authentication is permitted only after this full readback
matches the source. The destination is not accessed after AUTH_AND_RESET.
Confirmed shutdown is followed by QMP-off, release of any newly opened link,
and verified metadata zeroing. An uncertain secure operation keeps its data
and resources reserved until reset.

Hardware passed all nine expected secure requests (13 SMC invocations), the
159,284-byte DTB destination SHA256, authentication, shutdown, QMP on/off
transport acknowledgements and metadata zero verification. TCS status was
`0x10101` for each resource and its configuration was restored. Desktop,
touch and battery display were user-confirmed; 193 decoded touch frames had
zero rejects. USB readback, normal five-finger return and log recovery passed.
See private `build-env/artifacts/v58/hardware-result.json`.

This authenticates the signed DTB data image. PAS 1/main ADSP firmware is not
started; no SMEM allocation, SMP2P/GLINK startup or charging property is enabled.
The next stage needs main-image loading and the processor handshake, plus a
defined bounded shutdown path. No vendor firmware is committed to this repo.

## V57: DTB metadata secure-call lifecycle

`ace6_adsp_metadata=1` revalidates the staged container at the point of use,
then builds split-ELF32 plans for the main image (53 load segments, 0x5080000
bytes) and DTB (one segment, 0x27000 bytes). `AdspImagePlan.h` validates packed
header/hash metadata, source files, relocation, destination bounds and segment
overlap. It does not copy those segments into the ADSP reservations.

The compiled full-loader profile now also seals a separate metadata workspace
at `0xc2400000..0xc2408000`, inside the existing 64 MiB low reservation and
adjacent after the USB DMA pool. Each slot is 16 KiB. XNU maps it non-cacheable
with `ml_io_map_unmappable(..., VM_WIMG_IO)`, zeroes it and verifies a copy of
the 4,044-byte packed DTB metadata before submitting its physical address.

The bounded secure-call allowlist contains only call-availability checks,
PAS support for ID 0x24, INIT_IMAGE, MEM_SETUP and SHUTDOWN. There is no
AUTH_AND_RESET path. Interrupted calls preserve the Qualcomm A6 continuation
state for up to 64 SMC invocations per request. Unsupported asynchronous WAITQ
or unresolved return status leaves the metadata reserved and untouched until
reset. No buffer is dynamically freed or reused while its ownership is unknown.
After confirmed shutdown the workspace is zeroed and read back for verification.

`adsp-meta` returns the stored result: status `s`, phase `p`, SMC count `n`,
availability mask `a`, INIT/MEM_SETUP/SHUTDOWN flags `i/m/d`, pinned flag `o`
and zero-verification flag `z`, all hexadecimal. Complete request/response
traces are retained in the returned kernel log. This milestone establishes
metadata admission/configuration/release only, not full firmware authentication
or execution. It writes no power, QMP, SMEM or ADSP destination registers.

Native tests cover real split-file plans, malformed headers, source/destination
bounds, the disjoint workspace, exact SMC order and failure-time pinning.
V57 hardware qualification is recorded in the completed retest at private
`build-env/artifacts/v57-r2/hardware-result.json`. All seven requests match the
expected order, arguments and successful replies. INIT_IMAGE required five
SMC invocations; the other six requests each required one (11 total). The
workspace was released and read back as zero. Desktop/touch/battery display,
five-finger return, USB cleanup and full returned-log export passed. This is
the same kernel, payload, loader and command line as the initial V57 run.

## V56: firmware RAM staging

The phone's own 58 ADSP/DTB firmware files are carried as a separate 40,321,024
byte container at `0x99b9fc000..0x99e070000`. It follows the unchanged system
APFS extent in the RAM transfer. The APFS disk size remains `0x939fc000`; the
loader places its device tree and boot arguments after the firmware container,
so `topOfKernelData` covers the staging range. The 32 MiB source-payload limit,
low USB DMA allocation and 6 GiB XNU window remain unchanged. This reserves
memory; it does not establish hardware read-only page protection.

Before handoff the host validates the combined RAM transfer CRC32 and reads
back the entire firmware container for SHA256 comparison. The original APFS
file's SHA256 is checked on the host. XNU then uses its initialized minicrypto
SHA256 provider to verify the whole container, body, directory and every file.
`AdspFirmwareRead.h` rejects malformed names, duplicates, overlapping extents,
overflow, torn containers and digest mismatches. `adsp-fw` exposes the stored
initial-validation result (`s`, `n`, `v`, `b`, hexadecimal); it does not run a
new digest pass on each USB query.

V56 hardware passed full firmware RAM SHA256 readback and all 58 XNU file
digest checks. The user confirmed desktop, touch and battery display; raw
logs verify normal five-finger return, USB DMA cleanup and recovered logs.
See private `build-env/artifacts/v56/hardware-result.json`. No firmware is
embedded in the redistributable boot image or source repository. The private
RAM data is not copied to ADSP's low-memory reservation, authenticated, or
executed yet. No PAS, QMP, GLINK startup or charger operation is requested.

The next stage must validate the retained staging data at the point of use,
implement bounded split-ELF relocation/zero-fill into the specific reservations,
and pair every successful authenticated startup with a defined shutdown path.

## V55: inherited communication metadata

V55 adds an opt-in `ace6_adsp_observe=1` diagnostic to the existing USB worker.
It maps the actual FDT's 2 MiB SMEM region at `0x81d00000` and reads metadata
once. It does not start or reset ADSP, allocate SMEM entries, change queue
indices, send doorbells, consume GLINK messages, or send charger requests.

`AdspSmemRead.h` checks the private APPS(0)/ADSP(2) partition, both ascending
uncached and descending cached records, bounds and stable allocation metadata.
It reports only items 429/443 (SMP2P) and 478/479/480 (GLINK descriptors/FIFOs).
SMP2P headers and queue indices are checked twice; invalid values remain
explicitly invalid. Reads are bounded to 32 KiB, 64 partition descriptors and
512 allocation records. It does not export FIFO payload or crash text.
An inherited valid header or queue is not evidence that the DSP is running.
No hardware spinlock is claimed; changing allocation metadata is rejected.

Read-only USB queries are `adsp-state`, `adsp-smp2p`, and `adsp-queues`, with
hex fields. Returned logs contain the full metadata summary. No independent
ADSP polling thread or IRQ handler is installed.

The actual device tree describes Sun ADSP at `0x03000000`, IPCC at `0x406000`,
LPASS client 3 / GLINK signal 0 / SMP2P signal 2. Its two firmware reservations
are `0x9ee00000 + 0x5080000` and `0x9ed80000 + 0x80000`, with PAS IDs 1 and
0x24 for `adsp.mdt` / `adsp_dtb.mdt`. Android confirms the ADSP is running and
the `PMIC_RTR_ADSP_APPS` channel is bound. These facts do not establish the
post-fastboot state; the diagnostic observes that separately.

The phone's private firmware archive contains ELF32 MDT images. The matching
Linux descriptor's `uses_elf64` controls **coredump format**, not firmware ELF
class. Both actual split images were validated against their reservations.
Firmware remains outside this device repository and is not included in V55.
TrustZone authentication, startup, rail/QMP lifetime and GLINK negotiation
still require porting and hardware qualification.

`ChargerRead.h` builds only battery STATUS and USB ONLINE GET messages:
owner 32778, type 1, opcode 0x30/0x32, battery/property/value fields all zero.
It accepts only an exact 24-byte matching response, success result and a
bounded status/online value. This protocol core is host-tested and not yet
connected to a live transport. No charger state is published and no charging
control operation is implemented. Unknown values must not be derived from
the debug USB driver's forced VBUS result or the gauge's current/flags.

Register/message facts were checked against the pinned OnePlus sources in
the private `references/OnePlus-ace6-glink` provenance records. GPL reference
implementations and vendor firmware are not embedded in these MIT files.
