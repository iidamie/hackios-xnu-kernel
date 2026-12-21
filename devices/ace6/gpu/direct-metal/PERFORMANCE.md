# Ace 6 Joint Performance Runs

## Hardware-First Performance

**硬件优先，效率优先，体验优先。**

1. 充分释放 CPU、GPU、DPU 的原生硬件能力。
2. 减少软件模拟、重复合成和无意义的数据搬运。
3. 消除硬件之间不必要的等待和资源竞争。
4. 在保证画质、稳定性、功耗和响应速度的前提下最大化有效吞吐量。
5. 不把满帧率作为唯一验收标准。

### 验收指标

| 链路 | 在相同场景、输入路径和温控条件下核对的证据 |
| --- | --- |
| CPU | 八核在线和实际调度分布、各簇频率与限频原因。结合可运行队列判断大小核分工，区分正常空闲和有任务却无法运行。 |
| GPU（Adreno 830） | 提交到执行、执行到完成、完成到唤醒的耗时，异步提交重叠、队列积压、空闲窗口和动态调频。 |
| DPU | 按提交层数和格式统计 VIG、DMA、LM、QSEED 实际接管的工作、软件混合面积及回退原因。覆盖桌面、应用、视频和场景切换，区分已合成单层与独立多层。 |
| 内存 | 每帧复制字节、重复读写、零拷贝覆盖、缓存命中、带宽与缓冲区峰值。标明几何推算量和硬件实测量。 |
| 显示链路 | 关联 Fence、VSync、缓冲区轮换和 CTL 锁存，核对可提前准备的帧、复用等待、丢帧、画面连续性和输入到显示的延迟。 |
| 系统调度 | 区分发帧线程主动休眠、资源阻塞和唤醒后等待调度，按线程关联唤醒源、占锁时间及长尾延迟。 |

记录有效工作量、耗时分布和长帧原因，核对画质、稳定性、功耗、温升和交互响应。注明采集缺口、未覆盖场景和待验证项。宿主回归、内核构建与真机实测分别记录。

## Measurement procedure

The scene set follows the K90 `ui-fps.py` cases for desktop paging, App Library scrolling, Notification Center, and Control Center. The boot script unlocks the device, then measures six gestures each for desktop and App Library and four open/close pairs for each panel. The scene plan records each measured and setup gesture's normalized starting coordinates. [Touch script](performance-scenarios.taps.txt) · [Scene plan](performance-scenarios.json)

Package the boot payload with `package.py OUT --profile --ramlog --ufs-root --ufs-data DEPLOYMENT --ufs-nvram --ufs-queue-mutex --base SYSTEM03 --kernel KERNEL --kernel-taps --tap-script devices/ace6/gpu/direct-metal/performance-scenarios.taps.txt`. Pass both `--scenario-plan devices/ace6/gpu/direct-metal/performance-scenarios.json` and `--scenario-taps devices/ace6/gpu/direct-metal/performance-scenarios.taps.txt` to `test-resident-ramboot.py`. The package manifest binds the tap script by SHA-256. Each output directory retains the plan, script, and input path. `performance.json` contains the per-scene and per-action results.

The optional kernel input path runs common's `rwtouch` through a one-shot launchd job in the read-only RAM auxiliary volume. It uses the same root-only touch queue as K90's `anntouch` and repeats accepted touch-start markers before the completion line. Set the host return condition to `--active-return-after 85 --active-return-seen 'taps: the script is done'`. The historical runs below used the direct HID script and have `input_path=direct-hid` in the scene report when replayed. Use a new kernel-queue control run for comparisons with a candidate measured through `input_path=kernel-touch`.

Each scene reports latch and copy intervals, CPU cluster samples and thermal limits, GPU clocks and submissions, and UFS counters whose full sampling windows fall within the scene. The action groups report separate rates and first observed latches for each direction or panel open and close. The first observed latch can include a frame already in flight and depends on USB log coverage. It measures the gap between the script marker and the first captured latch. Use returned frames to verify the intended UI and compare complete scenes with matching input paths and action labels. Whole-run totals include boot settling, scene changes, and idle time.

## Ace 6 baseline

Two temporary boots used system-03, Direct Metal, eight cores, the 3.1 GHz ceiling, and the UFS mutex queue. Run 01 missed two Control Center input markers. Run 02 missed the setup swipe before Notification Center. The table takes each scene from a run with all of its measurement and setup inputs observed and the intended interface visible in the returned frames.

| Scene | Run | Gestures | Active latch FPS | Latch FPS with pauses | Latch P95 (ms) | UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Desktop paging | 01 | 6 | 96.84 | 91.86 | 26.188 | 1.92 / 2.88 |
| App Library scrolling | 01 | 6 | 82.37 | 82.37 | 26.521 | 8.23 / 5.82 |
| Notification Center | 01 | 8 | 50.21 | 43.82 | 36.973 | 2.57 / 3.58 |
| Control Center | 02 | 8 | 67.14 | 61.93 | 23.603 | 2.71 / 4.42 |

The UFS numbers are scene I/O rates measured over available full counter windows. Both runs accepted active return at about 104 seconds and recovered to Android A. The original `joint-perf-03` capture remains classified as mixed or unlabeled.

## CPU, GPU and UFS batch

Add `--joint-perf` to the UFS package command to build the candidate. Use the same reflection-enabled AIR and Metal artifacts as kernel-touch B2. The boot manifest records the display thread priority, GPU limit and UFS DMA option. The two display threads run at priority 92, as in the same-device PLQ110 profile. The Adreno context can queue eight submissions, following the PLQ110 K90 Metal profile. Both changes use existing K90 kernel controls. [PLQ110 display profile](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/os_ios12_package.py) · [PLQ110 GPU queue profile](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/k90_mu_package.py)

The Ace 6 UFS path coalesces adjacent physical bounce pages, maintains cache coherency for the active command and response descriptors, and cleans the write buffer before DMA. A single request still owns the transport and can carry up to 128 KiB. The host controller simulation exercises contiguous, split and original PRDT layouts with both queue modes, including Data flushes and NVRAM bank commits. [K90 scatter/gather source](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc)

The single `joint-batch-01` RAM boot and B2 both recorded all 32 kernel-touch markers. They used the same System, graphics binaries, firmware, and gestures. P95 includes pauses. UFS rates describe the workload observed during each scene. [B2 report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-kernel-touch-b2/performance.json) · [Batch report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-01/performance.json)

| Scene | Active latch FPS B2 → batch | FPS with pauses B2 → batch | Latch P95 B2 → batch (ms) | Batch UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: |
| Desktop paging | 102.20 → 105.53 | 98.28 → 102.42 | 26.052 → 17.493 | 2.83 / 3.42 |
| App Library | 77.67 → 85.80 | 75.73 → 85.80 | 27.628 → 26.828 | 8.21 / 5.87 |
| Notification Center | 58.43 → 56.29 | 50.87 → 50.77 | 28.458 → 28.016 | 2.50 / 3.90 |
| Control Center | 61.84 → 69.03 | 55.33 → 63.89 | 27.681 → 21.856 | 2.58 / 5.95 |

The candidate reached 3.072 GHz on CPU, 1100 MHz on GPU, and sampled peaks of 71.4°C and 71.0°C respectively. USB returned 72 framebuffer samples and the console confirmed CPU restore, zero UFS read errors before controller handback, and a successful Data flush. Four late requests reported errors after handback. SpringBoard and backboardd stayed up. The console captured two `siriactionsd` crashes and one `spotlightknowled` crash.

The stop command was acknowledged at 102 seconds and Android booted in slot A at about 134 seconds. The captures include the XNU exit snapshot. The final UEFI log was unavailable. Android readback matched both GPT copies and the 11,275,714,560-byte System digest. The Data checkpoint advanced from XID 65223 to 68095, matching the XNU exit log. Both NVRAM banks passed their checksums and bank 0 matched the committed generation 23. [UFS verification](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-01/ufs-verification.json) · [NVRAM verification](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-01/nvram-verification.json)

## Extended batch

Use `--joint-perf-extended` in place of `--joint-perf`. This profile enables the K90 framebuffer's dirty-row tracking and CoreAnimation's default backdrop caching. It uses the GPU floor from the PLQ110 osios12 and osios13 profiles. The PLQ110 UFS bounce buffer grows to 16 pages so the BSD block device can transfer up to 256 KiB per command. The controller continues to use one data slot, and every DMA page is translated before the list is installed. The log reports the configured limit and the first successful read and write larger than 128 KiB. [K90 row tracking](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/iokit/Kernel/MiniFramebufferRows.inc) · [PLQ110 GPU floor](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/os_ios13_package.py) · [K90 UFS transfer size](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc.c)

The `joint-batch-02` RAM run recorded all 32 kernel-touch markers. The returned frames show the same four scenes as batch 01. The display values below are for the four changes together. [Batch 02 report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-02/performance.json)

| Scene | Active latch FPS 01 → 02 | FPS with pauses 01 → 02 | Latch P95 01 → 02 (ms) | Batch 02 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: |
| Desktop paging | 105.53 → 99.95 | 102.42 → 99.95 | 17.493 → 22.826 | 2.51 / 3.74 |
| App Library | 85.80 → 92.56 | 85.80 → 92.56 | 26.828 → 16.241 | 9.30 / 5.48 |
| Notification Center | 56.29 → 53.52 | 50.77 → 52.42 | 28.016 → 28.184 | 2.63 / 4.21 |
| Control Center | 69.03 → 93.15 | 63.89 → 86.03 | 21.856 → 18.223 | 3.18 / 4.78 |

The run logged a successful 256 KiB read and write with one PRD each. GPU samples included 389 MHz and reached 1100 MHz. The CPU and GPU sampled peaks were 74.5°C and 70.2°C. The four scene windows recorded zero Metal errors. The logs contain one `spotlightknowled` crash and four rejected UFS requests after handback. Before handback, the storage counter recorded 73,139 read requests and zero errors.

The host received 69 framebuffer samples and recovered the XNU exit log. The stop request was acknowledged at 102.1 seconds and Android A booted at about 133.4 seconds. The final UEFI log was unavailable. CPU frequency restoration and UFS handback were confirmed in XNU. Android verified both GPT copies, the full System digest, Data XID 71032, and both NVRAM bank checksums. Bank 1 held the committed generation 25. [UFS verification](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-02/ufs-verification.json) · [NVRAM verification](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-02/nvram-verification.json)

## Interactive batch

Use `--joint-perf-interactive` with `--ufs-queue-mutex`. The CPU governor uses K90's touch, work interval, and deadline boost signals to grant foreground timeshare threads a preference for idle cores 6–7 during interaction. Utility tasks keep their preference for cores 0–5 while temperatures permit. The display redraws the full frame as in the PLQ110 profile. CoreAnimation uses its default filter merging and inline signed distance fields. The package keeps the tile-shader override and uses the same reflection-enabled Direct Metal and AIR binaries as the previous batch. [K90 CPU governor](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_cpufreq.c) · [PLQ110 profile](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/k90_mu_package.py)

During runtime, the UFS driver polls for 250 µs, then sleeps between doorbell reads while retaining ownership of the single in-flight command. It preserves the two-second deadline and uses polling for early discovery. NVRAM bank commits and Data writes retain the existing bounds and cache barriers. The exit log counts commands that exceeded the initial spin period. Host cases exercise deferred completion, timeout, and refusal to return a list with an in-flight command. [K90 completion path](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc)

The scene and direction reports add `latch_pacing` using the panel counter at consecutive observed latches. The report counts one, two, and three or more refresh periods, with K90's observation tolerance. The 25 and 50 ms counts use the observed time intervals. [K90 hitch analyzer](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/tools/k90auto/hitch.py)

The single `joint-batch-03` RAM run recorded all 32 kernel-touch markers. Both packages used the same Boot and System hashes, Metal binaries, and gestures. Returned frames show two home pages, App Library and its search list, Notification Center, and Control Center. Four scenes recorded zero Metal errors. The console recorded one `audiomxd` signal 10 crash. [Batch 03 report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-03/performance.json)

| Scene | Active latch FPS 02 → 03 | FPS with pauses 02 → 03 | Latch P95 02 → 03 (ms) | Batch 03 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: |
| Desktop paging | 99.95 → 100.30 | 99.95 → 97.11 | 22.826 → 22.870 | 5.72 / 4.86 |
| App Library | 92.56 → 97.53 | 92.56 → 94.73 | 16.241 → 15.314 | 8.48 / 5.28 |
| Notification Center | 53.52 → 57.47 | 52.42 → 56.49 | 28.184 → 27.512 | 2.47 / 2.71 |
| Control Center | 93.15 → 107.64 | 86.03 → 99.30 | 18.223 → 15.374 | 2.17 / 4.42 |

Control Center pull and close reached 108.28 and 106.05 active latch FPS. Notification Center reached 52.06 on pull and 68.85 on close. Desktop paging including pauses was lower, with three observed intervals at or above 50 ms. CPU and GPU peaked at 3072 and 1100 MHz, at sampled peaks of 73.3 and 71.4°C. Of 95 CPU samples, 17 reported the utility-only preference, two also granted the foreground preference, and 76 had neither. The observed differences cover the combined profile and the workload of one boot.

The driver logged successful 256 KiB reads and writes using one PRD and counted 293 commands that passed the initial spin. It recorded 72,824 read requests with zero errors before controller handback, then rejected four late requests. CPU frequency restore, APFS sync, Data cache flush, and UFS handback succeeded. USB returned 72 frames and the XNU exit log. The host acknowledged stop at 101.19 seconds and Android A completed boot at 131.13 seconds. The final UEFI log was unavailable. Android verified both GPT copies, all 11,275,714,560 bytes of System, Data XID 73846, both NVRAM bank checksums with bank 0 at generation 27, and all ten original boot partition digests. The V66 image matched its recorded digest. [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-03/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-03/nvram-verification.json) · [Android boot partition digests](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-03/boot-slot-verification.json)

## Latency and shader cache batch

Build with `--joint-perf-latency` and the corresponding kernel. Scheduler mode 3 applies K90's boost signals and each cluster's thermal budget to its own idle-core preference. The PLQ110 S3910 polling loop uses 2 ms while active, 8 ms while idle, and a 200 ms hold after activity. The profile uses three display copy threads, enables K90 source timing, and checks UFS completion on a 250 µs timer after the initial 250 µs spin. The display queue depth remains one. [PLQ110 S3910 runtime](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/plq110-s3910-runtime.inc) · [PLQ110 display profile](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/os_ios8_package.py) · [K90 display measurements](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/analysis/2026-11-02-120hz-after-gpu-clock.md)

PID 1 creates private writable roots for UIDs 0, 254, and 501 after verified APFS Data restore. The registration library sets the NIR and IR3 cache paths for supported Metal clients. The AIR and Metal binaries, graphics firmware, Boot and System digests, and 32 scripted input markers match batch 03. [K90 cache implementation and measurements](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/analysis/2026-11-09-ir3-disk-cache.md)

One RAM boot reached the desktop and recorded all 32 markers. The paired framebuffer samples show the home pages, App Library and its search list, Notification Center, and Control Center. Each scene recorded zero Metal errors. Latch metrics use the observed display events, and copy P50 uses all fully observed copies within each scene. USB log gaps occurred near the transition into App Library. [Batch 04 report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-04/performance.json)

| Scene | Active latch FPS 03 → 04 | FPS with pauses 03 → 04 | Latch P95 03 → 04 (ms) | Copy P50 03 → 04 (ms) | Batch 04 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Desktop paging | 100.30 → 101.29 | 97.11 → 101.29 | 22.870 → 22.341 | 1.552 → 1.593 | 2.44 / 3.34 |
| App Library | 97.53 → 94.41 | 94.73 → 89.62 | 15.314 → 21.574 | 3.200 → 3.224 | 7.51 / 6.22 |
| Notification Center | 57.47 → 57.13 | 56.49 → 55.92 | 27.512 → 27.632 | 1.575 → 1.563 | 2.42 / 3.76 |
| Control Center | 107.64 → 108.03 | 99.30 → 99.10 | 15.374 → 14.744 | 2.199 → 2.453 | 2.30 / 4.57 |

App Library downward scrolling fell from 95.19 to 88.69 active latch FPS. Copy P50 rose in three of the four scenes with the three-thread profile. Forty-four of 95 CPU samples granted the large-cluster preference, compared with two in batch 03. CPU and GPU peaked at 3072 and 1100 MHz, with sampled temperature peaks of 72.2°C and 70.2°C. The IR3 log showed 128 hits for SpringBoard and 27 for backboardd. WidgetRenderer_Default still reported a permission failure on the fallback cache path. The kernel touch script verified scenario input and the logs confirmed adaptive polling startup. Measuring physical S3910 latency and cross-boot cache reuse requires separate evidence. This single run measures the combined profile.

The UFS driver logged 289 commands beyond the initial spin, and 72,387 read requests with zero errors before handback. The runtime exit snapshot confirms CPU frequency restore, APFS sync, a successful Data flush, and UFS handback. It records 325 errors after handback and two `audiomxd` crashes over the run. The stop command was acknowledged at 102.00 seconds. Android A completed boot at 131.94 seconds. The final UEFI log was unavailable. Android readback matched both GPT copies, the entire 11,275,714,560-byte System, and all ten boot partition digests. Data XID 76730 and CHRP bank 1 generation 29 matched the exit log. Both NVRAM bank checksums passed. [Runtime exit snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-04/runtime-log-after-stop-ufs.txt) · [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-04/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-04/nvram-verification.json) · [Android boot partition digests](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-04/boot-slot-verification.json)

## Grouped UFS reads and UI performance batch

Build with `--joint-perf-grouped-io` and the corresponding kernel. The read-only APFS mount uses the K90 device policy for UFS, enabling contiguous compressed reads and an eight-block metadata read cluster for the PLQ110 device. Data uses its existing writable APFS mount. The CPU request cap is 3500 MHz, subject to firmware sustained limits and the existing PLQ110 thermal policy. This profile restores two display threads and uses the regular latch timeline. It adds the icon service UID's private cache and applies the cache paths to the widget renderer. The host acknowledges the UFS exit snapshot after its size and CRC check, ending the diagnostic wait with a one-second fallback. [K90 APFS mount](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/miscfs/apfs/apfs_vfsops_mount.inc) · [K90 CPU measurements](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/analysis/2026-12-15-thermal-policy-and-geekbench7.md) · [K90 icon service UID](https://github.com/iola1999/hackios-xnu-userland/blob/51595b4ae0d0dd581d6006370e5013ff966d9711/userland/var.skel.extra)

The fifth RAM run reused the System and Boot images, preserved the original Android slots, and captured 75 framebuffer samples. All 32 input markers matched and the images confirmed all four scenes. There were gaps in the USB logs around the transition into App Library. The panel counter also supports the K90 moving-contact and post-release measures when the kernel contact can be matched to the verified script marker. Of 28 measured actions, 27 had a complete matching contact. The gesture-phase results use injected input. [Batch 05 JSON](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-05/performance.json) · [K90 gesture method](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/tools/k90auto/ui-fps.py)

| Scene | Active latch FPS 04 → 05 | FPS with pauses 04 → 05 | Latch P95 04 → 05 (ms) | Moving contact FPS 05 | Batch 05 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Desktop paging | 101.29 → 104.65 | 101.29 → 101.88 | 22.341 → 18.002 | 97.2 | 7.97 / 7.62 |
| App Library | 94.41 → 100.39 | 89.62 → 97.32 | 21.574 → 14.085 | 94.7 | 9.63 / 9.32 |
| Notification Center | 57.13 → 54.36 | 55.92 → 53.26 | 27.632 → 27.809 | 62.1 | 0.97 / 1.69 |
| Control Center | 108.03 → 107.83 | 99.10 → 100.09 | 14.744 → 15.267 | 90.4 | 0.20 / 1.10 |

App Library downward scrolling recovered from 88.69 to 95.33 active latch FPS. CPU readbacks peaked at 3321.6 and 3283.2 MHz, with sampled temperatures of 70.6°C and 69.1°C. GPU reached 1100 MHz and 70.6°C. The four scenes recorded zero Metal errors. The logs showed 256 IR3 hits for SpringBoard, 189 for backboardd, 168 for iconservicesagent, and 23 for WidgetRenderer_Default. Android readback found NIR and IR3 cache directories with entries on Data for UIDs 276 and 501. Batch 05 reused Data from batch 04, so these results include warm cache effects. [Cache readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-05/shader-cache-readback.json)

The read-only System mount logged eight-block metadata clustering and grouped reads. Pre-handback UFS read requests fell from 72,387 to 60,434 while bytes per request rose from 23.28 to 30.10 KiB. Both runs had zero pre-handback errors. The fifth run's APFS exit sync was 13.10 ms, the Data flush succeeded, and CPU restore was verified. The host acknowledged stop at 101.08 seconds and the kernel accepted the log receipt 0.48 seconds later. The captured exit snapshot has zero UFS I/O errors through handback. Android A completed boot at 130.88 seconds. The UEFI final log was unavailable. Android verified both GPT copies, 11,275,714,560 System bytes, Data XID 79769, both NVRAM checksums with bank 0 at generation 31, and all ten original Android boot partition digests. [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-05/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-05/nvram-verification.json) · [Android boot partition digests](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-05/boot-slot-verification.json)

## Presentation and UFS completion batch

Build the Metal libraries with `ACE6_PRIVATE_AIR_CACHE=1` and package them with `--joint-perf-presentation`. This profile applies the K90 G42 SDR headroom preference when absent on Data and uses K90's stitched AIR bitcode cache under the same per-UID roots as NIR and IR3. An unavailable cache leaves the process's in-memory specialization cache active. The K90 UFS completion handler is adapted to PLQ110's DT SPI 297. It wakes the serialized request after the initial 250 µs poll. The 250 µs timer and doorbell check cover missing interrupts. Handback releases the SPI and restores its saved distributor state before switching the transfer list. [EDR change](https://github.com/iola1999/hackios-redmi-k90-annibale/commit/10419342369899e2b66c16f4fee8d6d94c329d13) · [K90 stitched AIR measurements](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/analysis/2026-11-09-ir3-disk-cache.md) · [K90 UFS completion](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_intr.inc)

The K90 v0.3.3 retest on December 16, 2026 reported 114.2 FPS during moving contact in Notification Center. Pull and dismiss measured 111.5 and 120.0 FPS. It used the photo wallpaper provider, a four-core boot, and the updated Metal reflection support. The K90 report records concurrent MercuryPosterExtension submissions on its December 9 run and calls for a same-build wallpaper comparison. Batch 06 retains the Ace 6 test wallpaper and eight-core configuration. The per-scene long-frame breakdown uses consecutive CTL flush observations. The time from copy completion to observation includes time before the presenter next checks for the latch. [K90 v0.3.3 scenario measurements](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/analysis/2026-12-09-ui-gestures-120hz-baseline.md#5-v033-发布内核复测2026-12-16)

The batch 06 RAM boot used the same Boot and System digests, AIR translator, and gesture script as batch 05. All 32 input markers matched, 27 of 28 measured actions had a complete matching moving contact, and 72 USB samples covered the four scenes. Four scene windows recorded zero Metal errors. The returned samples confirm the visible scenes. The Direct Metal backend and submissions are verified separately in the logs. [Performance trace](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-06/performance.json) · [Scene captures](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-06/scene-captures.png)

| Scene | Active latch FPS 05 → 06 | FPS with pauses 05 → 06 | Latch P95 05 → 06 (ms) | Moving contact FPS 05 → 06 | Batch 06 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Desktop paging | 104.65 → 101.96 | 101.88 → 93.82 | 18.002 → 16.942 | 97.2 → 85.9 | 7.25 / 4.02 |
| App Library | 100.39 → 93.43 | 97.32 → 89.75 | 14.085 → 23.112 | 94.7 → 90.2 | 12.09 / 14.49 |
| Notification Center | 54.36 → 52.25 | 53.26 → 51.46 | 27.809 → 31.968 | 62.1 → 57.6 | 0.18 / 1.70 |
| Control Center | 107.83 → 108.38 | 100.09 → 101.64 | 15.267 → 14.305 | 90.4 → 90.5 | 0.15 / 1.11 |

Notification Center still recorded 472 MercuryPosterExtension submissions. Among its 81 paired intervals of 25 ms or longer, the median copy took 1.506 ms and the median time from copy completion to latch observation was 25.613 ms. Both CPU clusters reached their prior peaks of 3321.6 and 3283.2 MHz. GPU reached 1100 MHz. Sampled CPU and GPU temperature peaks were 71.4°C and 69.5°C. The two batches used the existing Data volume at successive checkpoints. The scene storage rates describe measured traffic for each run. Batch 05 remains the performance baseline and batch 06 is available as its own profile.

Runtime attached SPI 297 and observed 272 completion interrupts, 276 commands needing the post-spin path, and 1,178 timer wakes. Before list handback the driver recorded 61,395 reads and 113,523 writes with zero errors. The stop acknowledgement arrived at 101.2 seconds. XNU confirmed CPU frequency restore, Data flush and list handback, then acknowledged the USB log receipt. Android A completed boot at 133.97 seconds. The final UEFI log was unavailable.

Android readback matched both GPT copies, all 11,275,714,560 bytes of System and all ten Android boot partition digests. Data XID 83342 matched the exit log, and both NVRAM checksums passed with bank 1 at generation 33. Data contained the EDR preference and 273 and 383 stitched AIR entries for UIDs 276 and 501 respectively. This run verified cache writes and persistence at shutdown. The build and run preserved the V66 image digest. [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-06/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-06/nvram-verification.json) · [EDR and cache readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-06/presentation-data-readback.json)

## Frame delivery, Metal pipeline cache and UFS timer batch

Build the Metal libraries with `ACE6_PRIVATE_AIR_CACHE=1 ACE6_PRIVATE_PIPELINE_CACHE=1`, then package with `--joint-perf-delivery`. The K90 pipeline recorder uses the Ace 6 service UID directories for its input and output files, with a 32 MiB limit per process. In batch 06 the original shared path failed to open for unprivileged processes. The new profile checks for pending CTL latches at most every 8 ms while the frame queue is empty. The K90 watchdog's stall detection and recovery deadlines are unchanged. The USB sampler copies pixels at most once per 100 ms from the native BGRA scanout path. The UFS controller keeps the 250 µs initial spin and SPI 297 completion event. The interrupt-enabled path can wait up to 1 ms between doorbell checks, within the existing two-second command deadline. The timer-only path keeps its existing settings. [K90 pipeline prewarm](https://github.com/iola1999/hackios-xnu-kernel/blob/7a5f113838d48cbfb7b39284238eff1dfbd7651c/tools/userland-driver/annibalemetal_prewarm.inc) · [K90 display watchdog](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/iokit/Kernel/MiniFramebufferFlip.inc) · [K90 UFS interrupt](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_intr.inc)

The December 17, 2026 PLQ110 run reused the batch 06 stage1 image, Boot, System, Data, eight-core configuration, and dynamic wallpaper. It recorded 32 of 32 script markers and 26 of 28 measured actions had a full matching moving contact. Both missing contact matches were in desktop paging. The 76 returned frames cover both desktop pages, App Library search and scrolling, Notification Center, and Control Center. Runtime registration and submission logs confirm Direct Metal. The four scenes recorded zero Metal errors. [Performance report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/performance.json) · [Returned scene captures](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/scene-captures.png)

| Scene | Active latch FPS 05 → 06 → 07 | Moving-contact FPS 05 → 06 → 07 | Observed latch P95 (ms) 05 → 06 → 07 | Batch 07 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: |
| Desktop paging | 104.65 → 101.96 → 108.55 | 97.2 → 85.9 → 101.2 | 18.002 → 16.942 → 15.428 | 9.00 / 9.79 |
| App Library | 100.39 → 93.43 → 91.18 | 94.7 → 90.2 → 84.0 | 14.085 → 23.112 → 22.028 | 7.18 / 4.64 |
| Notification Center | 54.36 → 52.25 → 55.20 | 62.1 → 57.6 → 63.0 | 27.809 → 31.968 → 27.596 | 0.23 / 1.39 |
| Control Center | 107.83 → 108.38 → 109.69 | 90.4 → 90.5 → 91.7 | 15.267 → 14.305 → 14.060 | 0.12 / 1.09 |

Notification Center measured 55.3 FPS pulling and 76.9 FPS closing during moving contact, compared with 54.1 and 64.0 in batch 06. The log shows 497 MercuryPosterExtension submissions in that scene. The median reported display copy cost went from 1.511 to 0.561 ms, with USB sampling included in the copy interval when it runs. The 72 paired intervals of at least 25 ms still had a median of 26.224 ms between copy completion and the latch observation. Latch timestamps depend on when the driver reads CTL_FLUSH. K90's 114.2 FPS result used a photo wallpaper, four cores, and other simultaneous changes. This Ace 6 run retains batch 05 as the overall performance baseline because App Library regressed. [Per-frame timings](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/frame-timing.csv) · [K90 v0.3.3 scenario data](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/analysis/2026-12-09-ui-gestures-120hz-baseline.md)

CPU firmware readbacks peaked at 3321.6 and 3283.2 MHz. Sampled cluster temperatures peaked at 72.9°C and 72.2°C, and GPU reached 1100 MHz. The display, CPU, and UFS settings were tested together. The capture limit and more frequent latch checks affect measured copy cost and the observed timestamp distributions. The Data readback found 502 complete pipeline records in five private cache files, led by iconservicesagent (198), backboardd (141), and SpringBoard (137). Cross-boot replay from the new files remains unmeasured. [Data readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/pipeline-data-readback.json)

UFS logged 361 completion interrupts for 370 commands entering the slow path, with 257 timer wakes. Batch 06 logged 272 interrupts for 276 slow commands and 1,178 timer wakes. Pre-handback counts were 62,045 reads and 92,111 writes with zero errors. At 102.1 seconds the host received the active stop acknowledgement. XNU completed the Data flush and UFS handback. The SCMI request to restore domain 0 returned success, but its frequency readback was unavailable, so CPU restoration could not be verified before reset. The host retrieved the XNU exit snapshot. The final UEFI log was unavailable. Android slot A booted at 131.84 seconds. [Exit snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/runtime-log-after-stop-ufs.txt)

The post-boot checks matched both GPT copies, the 11,275,714,560-byte System digest, and all ten Android A/B boot partition digests with the recorded backups. Data XID 86171 matched the exit checkpoint. Both NVRAM bank checksums passed, with bank 0 holding generation 35. V66 retained SHA-256 `6a5d51e963786cbb87ac8a2dd8be716daa9de109ef3f5269b0bc26ad3021823c`. [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/nvram-verification.json) · [Android slot readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-07/boot-slot-verification.json)

## CPU, display and UFS handoff batch

Package with `--joint-perf-handoff` and build the Metal libraries with `ACE6_PRIVATE_AIR_CACHE=1 ACE6_PRIVATE_PIPELINE_CACHE=1 ACE6_PIPELINE_REPLAY_LOG=1`. The replay reads the existing private Data files and mirrors K90's per-process replay summary to the runtime USB log. The Metal reflection and AIR translator ABI stay compatible with the harvested files. [K90 prewarm](https://github.com/iola1999/hackios-xnu-kernel/blob/7a5f113838d48cbfb7b39284238eff1dfbd7651c/tools/userland-driver/annibalemetal_prewarm.inc)

On the PLQ110 1272×2800 path with one pending swap, the presenter releases the queue before sampling pixels. The pending-flip observation interval is 4 ms while the queue is empty. The UFS waiter borrows the interrupt generation check from K90's HFI waiter, checks at 250 µs first, then falls back to 1 ms polls under the existing two-second deadline. The SCMI worker retries one failed level read after firmware accepts the restore request. A persistent failure still prevents ordinary firmware handoff. [PLQ110 native display profile](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/os_ios15_package.py) · [K90 presenter](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/iokit/Kernel/MiniFramebufferPacing.inc) · [K90 HFI waiter](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/adreno8/adreno8_hfi.c)

The December 17, 2026 RAM run used the same Boot, System, AIR translator, eight cores, dynamic wallpaper, and gesture script as batch 07. Direct Metal registration and submissions were present, with zero scene Metal errors and no observed GPU faults or SpringBoard restart. The host matched 32 of 32 script markers and 26 of 28 moving contacts. Both unmatched contacts were in desktop paging. The 72 returned frames show the two desktop pages, App Library search list, Notification Center, and Control Center. [Performance JSON](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/performance.json) · [Scene captures](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/scene-captures.png)

| Scene | Moving FPS 05 / 07 / 08 | Active latch FPS 05 / 07 / 08 | Active latch P95 07 → 08 (ms) | Batch 08 UFS read / write (MiB/s) |
| --- | ---: | ---: | ---: | ---: |
| Desktop paging | 97.2 / 101.2 / 99.5 | 104.65 / 108.55 / 108.21 | 15.428 → 14.128 | 4.44 / 4.21 |
| App Library | 94.7 / 84.0 / 92.8 | 100.39 / 91.18 / 99.72 | 21.227 → 17.179 | 6.98 / 4.69 |
| Notification Center | 62.1 / 63.0 / 63.7 | 54.36 / 55.20 / 58.24 | 27.596 → 27.279 | 0.30 / 1.69 |
| Control Center | 90.4 / 91.7 / 89.1 | 107.83 / 109.69 / 109.40 | 14.060 → 15.068 | 0.45 / 1.10 |

Notification Center pull and dismiss reached 57.1 and 75.6 moving FPS, compared with 55.3 and 76.9 in batch 07. Both runs logged 497 MercuryPosterExtension submissions in the scene. Control Center pull and dismiss reached 78.5 and 105.2, compared with 83.0 and 105.0. The 4 ms poll affects when the latch is observed, and the copy timing now ends before the diagnostic read. Storage rates describe scene traffic from a single boot. Batch 05 remains the comparison baseline. [Frame timing CSV](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/frame-timing.csv) · [GPU submissions CSV](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/gpu-submissions.csv)

The previous boot recorded 502 pipeline inputs across five processes. This run observed 221 background replays across six process instances, with 289 records already in the corresponding in-memory caches and zero refused or corrupt records. Backboardd and SpringBoard replayed 111 and 90 respectively. Both processes took roughly 24 seconds to complete the background job. CPU readbacks peaked at 3321.6 and 3283.2 MHz with sampled temperature peaks of 71.8°C and 73.7°C. The GPU reached 1100 MHz. [Runtime performance JSON](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/performance.json)

The stop was acknowledged at about 102 seconds and Android A completed boot at 131.86 seconds. XNU logged SCMI status `-6` on the first read after the accepted restore, then verified 1996800 kHz on the retry. Data sync and flush, controller handback, and USB receipt of the exit log passed. Before handback, 62,855 reads and 91,333 writes recorded zero I/O errors. UFS counted 374 interrupts, 377 post-spin waits, and 357 timer wakes, up from 257 wakes in batch 07. The final UEFI log was unavailable. [XNU exit snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/runtime-log-after-stop-ufs.txt)

Android readback matched both GPT copies, all 11,275,714,560 System bytes, and the ten original boot partition digests. Data resumed from XID 86171 and its on-disk checkpoint matched the exit XID 88967. Both CHRP banks passed header and Adler-32 checks, with bank 1 holding generation 37. The V66 boot image, FD, XNUP, and System transfer file matched their original digests. [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/nvram-verification.json) · [Android slot readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-joint-batch-08/boot-slot-verification.json)

## UFS Auto-Hibern8 and GPU idle power

The `--joint-perf-final` profile enables UFS Auto-Hibern8 and Adreno IFPC, and restores the first UFS post-spin IRQ fallback to 1 ms. The December 17, 2026 RAM run used eight cores, dynamic wallpaper, the same System volume and the batch 08 gesture script. The host retrieved 72 frames, all 32 script markers, and complete moving-contact samples for 27 of 28 actions. One desktop gesture lacked a matching contact sample. Direct Metal registration and submission were present, IFPC was confirmed, and the four scenes recorded zero Metal errors. [K90 idle power changes](https://github.com/iola1999/hackios-xnu-kernel/commit/6a5f79426891e0f44112d6a77dac50db8f6f6783) · [Performance JSON](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/performance.json) · [Scene captures](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/scene-captures.png)

| Scene | Batch 08 moving FPS | Auto-Hibern8 batch moving FPS | Auto-Hibern8 batch pull / dismiss FPS |
| --- | ---: | ---: | ---: |
| Desktop paging | 99.5 | 104.0 | |
| App Library | 92.8 | 92.9 | |
| Notification Center | 63.7 | 61.6 | 55.0 / 72.5 |
| Control Center | 89.1 | 93.2 | 82.0 / 110.6 |

K90's December 16 retest recorded 114.2 moving FPS across both Notification Center directions, with 111.5 pulling and 120.0 dismissing. It used a photo wallpaper that ran `PhotosPosterProvider`. The earlier K90 measurements and this Ace 6 run include dynamic wallpaper work. The K90 report also records concurrent changes to its kernel and userland. [K90 scene and direction data](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/analysis/2026-12-09-ui-gestures-120hz-baseline.md)

The read-only GPT probe woke the link from Hibern8. The runtime AHIT was `0xc32`, and the handback recorded 189 entries, 189 exits, AHIT cleared, and an active TX lane. Timer fallback wakes fell from 357 to 53. The pre-handback counters reached 62,594 reads and 87,537 writes with zero I/O errors. USB confirmed the active return around 102 seconds and returned the XNU exit snapshot. The final UEFI log was unavailable. Android slot A completed boot at 131.922 seconds. Android readback matched both GPT copies, all 11,275,714,560 System bytes, and ten original boot partition digests. The Data checkpoint advanced from 88967 to 91672. Both NVRAM banks passed checksum verification. Bank 0 held generation 39. The V66 image, FD, XNUP, and System transfer digests matched. [XNU exit snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/runtime-log-after-stop-ufs.txt) · [UFS readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/ufs-verification.json) · [NVRAM readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/nvram-verification.json) · [Android slot readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/boot-slot-verification.json)

## Remaining CPU, memory and storage qualification

The audit used the compiled BCM2837 XNU configuration, the staged Ace 6 APFS sources and the manifest for the tested XNUP. The compiled kernel SHA-256 matches the kernel entry in that manifest. The upstream comparison used K90 kernel `c8102945b3dde58a0210a275eac86b1642b3060b` and the same-model PLQ110 reference pinned in `sources.json`. [XNUP manifest](../../../../ios26-work/ace6-23g90-resident/desktop-expanded-direct-metal-ufs-perf-final/ace6-23g90.xnup.json)

| Item | State in the tested Ace 6 image | Remaining qualification |
| --- | --- | --- |
| UFS multi-slot asynchronous I/O | Pending. The Ace 6 transport serializes requests with `busy` ownership and a shared DMA buffer. SPI 297 wakes the owner on completion. A transfer can reach 256 KiB. K90 implements `ufshc_strategy_async`, per-slot command state and asynchronous completion. [Ace 6 transport](../../ufs/Ace6Ufs.c) · [K90 submission](https://github.com/iola1999/hackios-xnu-kernel/blob/c8102945b3dde58a0210a275eac86b1642b3060b/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc#L993) | Verify measured queue depth above one and concurrent System reads with Data writes. Exercise short transfers, timeout and completion ownership, Data flush ordering, NVRAM commit serialization and controller handback. |
| PSCI OSI deep idle | Pending. Ace 6 has SMP start, stop and affinity calls. The original device tree lists C4 (`0x4`) and CL5 (`0x01000054`). The current XNU port has no PSCI CPU suspend path. K90 negotiated OSI capability, and its December 1 C4 trial returned early before a comparable residency sample. [Ace 6 PSCI source](../../../../xnu/files/osfmk/arm64/psci_smp.c) · [K90 idle trial](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/main/docs/analysis/2026-12-01-rca-p22-interactive-thermal.md) | Measure firmware capabilities and state residency. Verify timers, touch, side-key and USB wake at eight cores and restore firmware suspend mode before Android return. |
| Vnode cache limit | Partially equivalent. The compiled kernel starts with `CONFIG_VNODES=1024`. Stage 1 successfully sets `kern.maxvnodes` to 32,768 before `exec /sbin/launchd.darwin`. K90 sizes the cache using `sane_size` before `vfsinit()`, with a range of 65,536–263,168 for its small-config override. Offline inspection of System 03 found Camera, MobileSafari and MobileSMS directly under `/Applications`. [Ace 6 boot log](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-final/runtime-log-011.000.txt#L302) · [K90 vnode initialization](https://github.com/iola1999/hackios-xnu-kernel/blob/c8102945b3dde58a0210a275eac86b1642b3060b/xnu26/patches/08-bsd%25kern%25bsd_init.c.patch) | Record the effective table and name-cache sizes following early initialization. Exercise repeated lookups and open paths under pressure, including `F_GETPATH` for mounted or synthetic entries. |
| XNU zone map | K90 change pending. Ace 6 still reserves 24 GiB of zone VA. The 8 GiB constant caps the physical zone budget, whose boot-time calculation is also bounded by `sane_size`. K90 uses 16 GiB of zone VA on BCM2837. The Ace 6 loader offers an 8.75 GiB contiguous physical window on this 12 GB phone. [K90 zone patch](https://github.com/iola1999/hackios-xnu-kernel/blob/c8102945b3dde58a0210a275eac86b1642b3060b/xnu26/patches/60-osfmk%25kern%25zalloc.c.patch) | Check the actual 38-bit kernel VA ranges and residual heap before expanding the physical window. Exercise simultaneous file, GPU and VM allocations on the chosen layout. |
| Compressor pool | Configured. `vm_compression_limit=131072` caps the pool at 2 GiB with 16 KiB pages. The multiplier `6` applies to the input-page limit. The K90 4 GiB ceiling applies to its default when the boot argument is absent. The Ace 6 interaction run sampled zero compressor usage. [Ace 6 package arguments](package.py) · [K90 compressor patch](https://github.com/iola1999/hackios-xnu-kernel/blob/c8102945b3dde58a0210a275eac86b1642b3060b/xnu26/patches/62-osfmk%25vm%25vm_compressor.c.patch) | Record actual VA use, compressed pages, allocations and Jetsam under controlled anonymous-memory pressure, including recovery after pressure is released. |
| APFS async I/O and cache management | Partial. System metadata is grouped in runs of eight blocks. APFS uses clustered paging, metadata caches and Data writeback with one exit sync. The UFS transport still serializes requests. The path-based mount retains the device vnode's lookup iocount. K90 `840f063` holds a usecount for the mount and takes iocounts around device operations. [Ace 6 APFS build](build-kernel.py) · [K90 APFS mount lifetime fix](https://github.com/iola1999/hackios-xnu-kernel/commit/840f06311c79e6198023a3f4233c20118133a8ba) | Exercise read-ahead, mmap writeback, cache invalidation, Data sync and device-reference teardown across unmount and active USB return. Verify the persisted Data checkpoint from Android. |

The Auto-Hibern8 profile passed its interaction and storage handback run. The six items above remain open for the performance release, with acceptance based on workload-specific measurements and safe return to Android.

## Combined qualification on December 17, 2026

The `--joint-perf-full` payload combined the four-slot PLQ110 UFS transport, PSCI C4 and OSI CL5, early vnode sizing, a 16 GiB zone VA reservation, the K90 compressor default ceiling and APFS device-reference changes. The explicit compressor settings were 2 GiB and an input-page multiplier of six. It also enabled the K90 screen-off refresh mode and adapted the 30 ms screen-off touch interval to S3910. The existing GPU idle-downvote worker remains active. The candidate linked all 52 kernel units. The storage simulator passed 1,272 cases including queued write/read overlap, out-of-order completion, cache flush fencing and a stuck doorbell. [Image manifest](../../../../ios26-work/ace6-23g90-resident/desktop-expanded-direct-metal-ufs-perf-qualification-01/ace6-23g90.xnup.json)

The single RAM boot requested eight CPUs and reported seven running at the initial check, switched to UFS System, read the native arm64e dyld cache, and passed the 64 KiB USB round trip in both directions. The last verified USB snapshot was collected about 10 seconds after the run command. Its final progress line was the start of writable filesystem initialization. Android slot A finished booting about 40 seconds after the run command. The host had issued no stop command, and the final XNU/UEFI logs and Android ramoops record were unavailable. The restart reason remains undetermined. The run yielded no desktop frames or scene FPS. The Auto-Hibern8 batch above remains the measured interaction baseline. [USB logs](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-01/host.txt) · [Last verified XNU snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-01/runtime-log-010.031.txt) · [Report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-01/performance.json)

| Item | Evidence from this boot | Remaining qualification |
| --- | --- | --- |
| UFS async I/O | Four slots initialized. The last snapshot had 52 submissions and completions, hardware doorbell depth one and zero errors. | Concurrent System reads and Data writes with hardware depth above one, followed by orderly flush and handback. |
| PSCI C4 and OSI CL5 | 8,565 successful C4 and two successful CL5 returns with zero recorded denials or errors. The C4 duration sums call time across cores. | Screen wake and USB return, cluster-specific idle behavior and restoration of firmware suspend mode. |
| Vnode limit | K90 sizing runs before `vfsinit()`. Init preserves the higher kernel limit. | Effective vnode target and repeated lookups under load. |
| XNU zone VA | Revised kernel reached user-space init with eight cores and a rounded 8,959 MiB reported physical allocation. | Read back the reserved ranges and exercise VM, filesystem and GPU allocations together. |
| Compressor | K90 4 GiB default ceiling is compiled in. This profile supplies the 2 GiB override. | Capture the effective pool and compression/recovery under the post-gesture load. |
| APFS I/O and cache | System root switch and dyld read passed. Readback verified that the Data checkpoint advanced once from 91672 to 91673, with a valid map and mount marker. | Reach desktop with Data mounted, then complete `mmap` writeback, cache-bypassed readback, `F_GETPATH` and orderly release. |

Android readback matched both GPT copies, all 11,275,714,560 System bytes, and all ten original Android boot partition digests. NVRAM checksums passed for both banks at generations 39 and 37. The V66 boot image, FD and XNUP hashes matched the saved manifests. [Android readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-01/android-readback.json)

The reference review covered K90 board `00fd5d0`, K90 kernel `c810294`, K90 AIR `3b33f37` and PLQ110 `89072c1`. The Metal bundle uses the separately pinned K90 stitchable reflection path. K90's SMMU invalidate-by-address comparison switch and BO protection traces are diagnostics. The stock path already invalidates by address for small ranges. K90's later RPMB transfer change serves modem startup. Its optional UFS bandwidth idle timer depends on the K90 bandwidth vote owner. Ace 6 uses the PLQ110 controller with Auto-Hibern8 and the inherited firmware vote. K90's CPU/GPU thermal limits follow its own thermal zones. Ace 6 uses the PLQ110 CPU thermal policy and retains the firmware-level and battery guards. K90 tracks APFS low-space rollback and sync CPU cost as open qualification cases. [K90 performance backlog](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/backlog/experience-and-performance.md) · [PLQ110 backlog](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/docs/backlog/README.md)

After the failed boot, CL5 was limited to the large cluster to match K90's topology. PLQ110 medium-cluster CL5 is separately selectable with `ace6_cl5_medium=1`. The combined profile also honors explicit `psci_idle=0` and `psci_cl5=0` for diagnosis. The revised kernel linked all 52 units.

### UFS asynchronous completion diagnosis

The large-cluster CL5 image lost XNU USB around 10 seconds after the run command and Android A finished booting at 39.250 seconds. A second run used the same kernel and auxiliary image with PSCI idle off and four UFS slots. It still restarted before the Data mount was confirmed over USB. Android A finished booting at 33.891 seconds. Both reads verified the GPT, System, Data checkpoint 91673, both NVRAM banks and all ten boot partition digests. [CL5 run](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-02/performance.json) · [PSCI off run](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-03/performance.json)

The serialized UFS control used the identical kernel and auxiliary image with PSCI idle still off. It completed all 28 gestures. XNU acknowledged the USB stop at 127.1 seconds. The recovered exit snapshot confirms CPU clock restoration, Data sync and UFS handback. Android A booted at 155.235 seconds. Data checkpoint 94553 matched the exit log and Android verified CHRP generations 39 and 41. The final UEFI log was unavailable. [Control report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-04/performance.json) · [UFS exit](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-04/runtime-log-after-stop-ufs.txt) · [Android readback](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-04/android-readback.json)

XNU assigns the exclusive UPL alias to the thread that calls `buf_map_range_with_prot()`. The initial port called `buf_unmap_range()` on the completion worker, where XNU asserts that the current thread owns the alias. The revised port takes physical page addresses from the pinned UPL with K90's page-list approach and copies between the pages and the PLQ110 bounce buffer. A buffer without a usable UPL page list can still use the same-thread serialized path. The host suite covers the asynchronous read and write paths across two physically discontiguous UPL pages. All 1,276 cases passed. [K90 asynchronous buffer path](https://github.com/iola1999/hackios-xnu-kernel/blob/c8102945b3dde58a0210a275eac86b1642b3060b/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc) · [Ace 6 implementation](../../ufs/Ace6UfsAsync.inc)

The serialized control measured 142,250 effective vnodes and a 2 GiB compressor pool. Seventeen children allocated 4,352 MiB and all returned valid data. Compressed data reached 159 MiB of pool usage. The temporary Data file passed mmap writeback, fsync and readback. The four System readers incorrectly targeted the 608 KiB dyld index, and their combined 622,592 bytes were exactly its uncompressed size. The revised workload reads four verified 23G90 code subcaches and advances by the actual bytes returned by each pread. [Serialized qualification report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-04/performance.json)

### Corrected four-slot qualification

The corrected RAM payload booted 23G90 with seven running CPUs (RRRRRRRu at the final registration check) with UFS System 03. It recovered 97 framebuffer samples and all 28 measured gestures, plus the setup gestures. XNU recorded GPU submissions from SpringBoard, backboardd and MercuryPosterExtension. FPS uses the panel latch timeline and touch markers. The capture protocol's per-frame producer field remained unattributed. The run used dynamic wallpaper. K90's 114.2 moving FPS for Notification Center used photo wallpaper. [Ace 6 performance report](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-05/performance.json) · [K90 wallpaper and scene data](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/analysis/2026-12-09-ui-gestures-120hz-baseline.md)

| Scene | Gestures | Active latch FPS | Moving FPS | Moving FPS by direction |
| --- | ---: | ---: | ---: | --- |
| Desktop paging | 6/6 | 105.5 | 97.4 | 102.5 left, 92.8 right |
| App Library | 6/6 | 105.6 | 99.2 | 110.2 up, 88.8 down |
| Notification Center | 8/8 | 58.1 | 68.1 | 63.3 pull, 76.8 dismiss |
| Control Center | 8/8 | 110.6 | 91.1 | 81.0 pull, 106.3 dismiss |

| Item | Qualification evidence |
| --- | --- |
| Multi-slot UFS | 156,390 submissions and completions, 47,298 submissions with overlapping active doorbells, hardware peak four and zero async errors. |
| PSCI OSI | The last runtime sample had 1,396,257 C4 and one large-cluster CL5 return with zero recorded errors or denials. The lock/wake sequence completed and USB accepted the stop request. The final suspend-mode restoration status was outside the recovered console window. The counters describe calls and returns. Hardware residency and power were unmeasured. |
| Vnode cache | 142,250 effective vnodes. F_GETPATH succeeded for all four System subcaches and the temporary Data file. |
| XNU zone VA | The linked BCM2837 configuration reserves 16 GiB of zone VA. XNU reported 8,959 MiB physical with 16 KiB pages. Desktop rendering, storage, and the bounded memory load completed. The early range diagnostic was unavailable over USB. |
| Compressor | The 4 GiB default ceiling is in the build. The tested profile read back its explicit 2 GiB pool. Seventeen children allocated 4,352 MiB and all passed. Observed pool use peaked at 168 MiB, and stored pages fell from 130,425 at the last loaded sample to 43,221 after release. |
| APFS I/O and handback | Four readers completed 128 MiB from the 23G90 code subcaches. The 32 MiB Data mmap, msync, fsync and readback passed. Exit sync and the final flush passed, Auto-Hibern8 reported 242 entries and exits with AHIT cleared, and UFS restored the request list. The exit XID was 97463. |

USB acknowledged the active stop at 128.1 seconds and returned the XNU UFS exit snapshot. Both CPU domains restored and verified their original frequencies. Android A finished booting at 179.390 seconds. The final UEFI and ramoops logs were unavailable. [USB host log](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-05/host.txt) · [XNU exit snapshot](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-05/runtime-log-after-stop-ufs.txt)

Android readback matched both GPT copies, all 11,275,714,560 bytes of System 03, the ten original A/B boot partition digests and the three V66 artifacts. The Data checkpoint advanced from 94553 to 97463, matching the XNU handback. Both NVRAM banks passed their checksums at generations 43 and 41. [Android verification](../../../../ios26-work/ace6-23g90-resident/hardware-desktop-expanded-direct-metal-ufs-perf-qualification-05/android-readback.json) · [Tested XNUP manifest](../../../../ios26-work/ace6-23g90-resident/desktop-expanded-direct-metal-ufs-perf-qualification-05/ace6-23g90.xnup.json)

The six audited performance items are integrated. The K90 review covered board revision `00fd5d0`, kernel `c810294`, AIR userland `3b33f37` and same-model PLQ110 `89072c1`. The K90 UFS bandwidth idle timer requires its board-specific bandwidth vote owner. Ace 6 uses the PLQ110 vote and verified Auto-Hibern8 path. APFS low-space rollback and sync CPU overhead remain upstream qualification items. [Reference status](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/00fd5d0a3611b1cc0f88e84501ff008f518aa9a0/docs/backlog/experience-and-performance.md)

## CPU startup, PLL retention and presentation on PLQ110, 23G90 (2026-12-19)

The pre-change mixed trace contained 7,884 swaps. Of 376 single-layer intervals from 25 to under 90 ms with consecutive latch records, the median portion before submission was 22.822 ms. The corresponding copy portion was 0.671 ms. In 67 two-layer intervals the median copy portion was 11.270 ms. These samples include differing application cadences and have no individual scene labels.

GenericARMPE reported RRRRRRRu through its last check. CPU 7 had an allocated recount record with no idle progress, so all 177 governor samples attributed 100% load to it. The PSCI idle path could build its cluster membership from partially registered CPUs during CPU_ON. C4 and CL5 now wait for scheduler registration. The governor also excludes unschedulable cores. All three desktop runs below reached RRRRRRRR.

The Ace 6 FDT names CL5 ret-pll-off. The SCMI governor cached the last acknowledged request across cluster suspend. On CPU 6 and 7 the display thread's independent clock samples also repeatedly measured about 1.02 GHz. The governor now permits CL5 after a minimum-level vote and invalidates a racing higher vote on successful resume. The next decision applies the thermal limits before reissuing it. C4 remains available during higher votes.

| Large cluster, requests above 1,017,600 kHz | Samples | Same level | Minimum level | Missing |
| --- | ---: | ---: | ---: | ---: |
| Startup ordering fix, CL5 enabled | 108 | 7 | 85 | 16 |
| C4 control | 46 | 45 | 1 | 0 |
| Coordinated governor and CL5 | 45 | 45 | 0 | 0 |

The first C4 control exceeded the init boot argument budget and failed to switch root. The successful control and coordinated run omitted the optional panel capture and GPU log arguments. Both retained the source timeline. The coordinated run captured 400 snapshots with eight gaps and 2,107 swaps. CPU 7 averaged 32.06% across 72 windows. All 72 CPU 0–5 cluster reads matched. Of 27 minimum requests on the large cluster, 18 reads returned SCMI status -2 and remain unverified. The battery temperature field was unavailable. The last captured PSCI sample reported 3,577 CL5 returns, 578 denials and zero errors. Requests, readbacks and idle calls do not establish continuous hardware residency.

The five-finger return verified both CPU boot levels, Data sync and UFS handback. Android A booted. The captured signal 10 failures for 19 process instances appeared after the Data exit record. The exit sequence needs separate investigation. No GPU fault or SpringBoard/backboardd crash was captured. The active latch p95 was 20.669 ms with 37 intervals above 33.333 ms. Workloads and capture coverage differ across runs.

Host checks passed for CPU placement, offline sampling, CL5 vote races, the GX level-4 touch path with a busy context, and 26 timeline tests. Clang and GCC ASan/UBSan compared 22 composite geometries and color combinations at one through eight shares and 132 panel copy boundaries. The full kernel linked 80 units. The coordinated run passed USB readback in both directions (65,536 bytes each). GPU votes reached 1,100 MHz. First-submission latency and two-layer parallel composition still need device measurements. No two-layer frames were present in the recovered portions of this run.

### CL5 arbitration and Data volume pressure on PLQ110, 23G90

The next kernel reserved CL5 with an atomic owner before PSCI entry. A competing vote closed admission and requested a wake on the owning CPU. Firmware sampling skipped 25 in-flight CL5 windows. The other 32 minimum-level samples on the large cluster matched. Three mismatches across the two clusters and one SCMI busy response coincided with a SET on the same tick. The subsequent build samples the preceding vote before SET. All 80 units linked. That timing change awaits hardware verification.

The arbitration run stopped presenting at swap 94 despite ongoing GPU completions. SpringBoard relaunched repeatedly. SQLite reported 4618 and writes to WAL files returned EROFS. The exit page push returned 30 and APFS commit returned 5. UFS reported flush 0 and restored 1. The initial APFS failure was outside the recovered evidence. Exclude this run from frame rate comparisons.

The prior governor with the same userspace suspension at shutdown and local APFS diagnostics reached swap 2,732. No read-only transition or signal 10 was observed in the captured portions. The final large-cluster GET failed on this control. APFS push and commit succeeded and the UFS checkpoint matched Android readback at xid 722313. Both runs reached all eight CPUs and passed the two-way 65,536-byte USB check. Neither captured a two-layer video frame.

At that checkpoint all 128 main-device chunk bitmaps agreed with the free counts, leaving 105,845 of 4,186,107 blocks free. A read-only walk of 36,882 file-system tree nodes accounted for 4,028,686 distinct file blocks. Archived temporary directories under /private/var/dirs_cleaner held 10,219 MiB, including 9,683 MiB of audiomxd caches across 123 populated groups. Of these, 101 had matching relative paths and allocation sizes of 86.80 MiB per group. The flash-backed Data path reuses these directories across boots. The archive exclusions in common/init/var_store.c apply to the packed store. The initial cause of the failed APFS transaction remains open.

### Mixed use on PLQ110, 23G90 System 03 (interactive-05 and interactive-06)

Both runs reached eight CPUs. Sampling before the next SCMI SET gave 499 and 364 matching level readbacks on the two clusters in 05, then 347 and 181 in 06. The sampler skipped 135 and 166 large-cluster windows during CL5. Battery temperature was unavailable. Both runs verified the boot frequencies on exit. The [Data volume record](../../ufs/README.md) covers the persistent storage changes.

The presenter split the YUV420 and BGRA source-over pass across helpers in 05. In 06 the unfiltered path reused the horizontal index table and processed four pixels together with the scalar path's rounding. The table restricts both traces to 715-row helper blends. The cost measures drawing within the source pass. The runs had different workloads.

| Run | Frames | Draw p50 | p95 | p99 | Over 8.333 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 05 | 2,778 | 6.005 ms | 7.883 ms | 9.223 ms | 86 |
| 06 | 901 | 3.402 ms | 4.524 ms | 5.348 ms | 0 |

The single-layer helper p95 was 1.516 ms in 05 and 1.647 ms in 06. Replaying both captures with [performance.py](performance.py) recovered 223 and 162 complete finger contacts within continuous USB segments. There were 9 and 11 capture gaps. The process reports include SpringBoard, backboardd, Runner, WebKit.GPU, widget and wallpaper processes. They lack a reliable foreground application label.

Each interval below spans consecutive observed latches during movement with a consistent 120 Hz hardware counter delta. An overlapping second contact anywhere in the interval puts it in the multi-finger group. Short travel under 40 pixels and multi-finger intervals are reported separately in the JSON. The stage columns count the longest measured stage in each interval of at least three refreshes.

| Movement | Intervals | ≥3 refreshes | Before SwapBegin | Begin to submit | Submit to ready | Copy end to latch observation |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Horizontal | 643 | 41 | 37 | 1 | 0 | 3 |
| Vertical | 573 | 18 | 15 | 0 | 0 | 3 |
| Up from bottom | 304 | 29 | 8 | 7 | 1 | 13 |
| Down from top | 160 | 7 | 6 | 0 | 0 | 1 |
| Total | 1,680 | 95 | 66 | 8 | 1 | 20 |

In 19 of the 20 last-column intervals the presenter observed CTL_FLUSH only 2–10 µs after the following frame became ready. The presenter can wait on that frame's surfaces before reading CTL_FLUSH, so this measurement includes observation delay. Copy itself never dominated these 95 intervals. Swap 7974 in 05 (681 ms) overlaps another contact. The longest single-finger pre-Begin segment was 167.212 ms at swap 1191 in 05. The intended application cadence and the cause of the pre-Begin gaps remain unresolved.

### Host regression and kernel link (interactive-07)

* CPU requests stepped down twice within 5.690 ms on cluster 0 and 16.314 ms on cluster 1 in 06. Request logs alone lack the reason for each step. A host reproduction held TSENS hot and advanced the governor by 1 ms, which previously consumed another thermal step. Each cluster now limits gradual drops to one per 50 ms and requires 200 ms continuously below 65 °C per recovery step. The 70 °C hot threshold, immediate 75 °C cut, missing-reading protection and battery limits apply on early wakes. A pending request bridges the gap between polling and registering a wait. Both clusters use the same boost snapshot.
* In 05 two GX changes took 25.966 and 13.815 ms and overlapped GPU lock waits of 24.684 and 12.171 ms. Ordinary changes probe EOP and CX once, deferring a busy vote to the next submission or idle worker. The worker resamples demand across 100 ms boundaries. Thermal reductions retain the bounded drain. An acknowledged HFI reply is required to update the level.
* A foreground submission every 10 ms used to reset the GX down timer even when requesting only the floor. The host test now reaches the floor after 500 ms of light work. A busy downvote keeps its elapsed time across retries until the vote is acknowledged or demand changes.
* VSync starts with either registration order, serializes port replacement with zero-timeout notification and advances counter and timestamp together after a delayed callback. The trace cannot attribute the pre-Begin gaps to this timer.
* The Metal statistics emitter uses the larger line buffer. The offline reader retains complete counters from older truncated records and leaves missing timings unknown.

At 120 Hz, a frame reaches 75% of its budget after 6.25 ms. In a host reproduction, a frame-start wake suppressed the ceiling request at 6.3 ms because both fell inside the 8 ms debounce interval. The 32 ms boost could expire before the next 50 ms poll. The governor now accepts one escalation within that window and coalesces repeated requests. Each work interval class publishes its timestamp and run state together. Tests include duplicate completions, late updates and callbacks arriving out of order.

When several A830 clients waited on the same end-of-pipe (EOP) fence, one retirement freed one entry. The first client used the entry and the others could wait again in `context_wait_slot` while holding the GPU lock. The host test reproduced that second wait. Each full hardware context now queues submitters in arrival order. Only the head waits on a fixed EOP target, releasing the driver lock while asleep. The FIFO wait counts against the same five-second budget. The driver rechecks queue ownership after waiting.

Run `test-cpu.py`, `test-gpu-speed.py`, `test-vsync.py` and `test-performance.py` with Python 3 on the host. Checks passed for 131,072 idle maps, thermal and early wake timing, CL5 ownership, busy GX retries, thermal priority, rejected ACK, VSync at 1–240 Hz and 36 timeline tests. Run `CXX=clang++ python3 test-gpu-submit.py` or `CXX=g++ python3 test-gpu-submit.py` in this directory. Both compilers passed ASan and UBSan checks for depths 1, 4 and 8, up to 16 submitters, independent contexts, timeout handoff, shutdown, framebuffer layers and the video compositor at one to eight shares. The kernel linked all 81 units. The 07 changes await device validation.

### Offline replay of PLQ110 System 03, 23G90

The archived kernel-touch B2, joint-batch-01 through 08, perf-final and perf-qualification-04/05 logs still contain the original swap markers. [performance.py](performance.py) now reports `display.pipeline` for complete named scenes. It pairs consecutive swaps within one continuous USB segment and one gesture, with submissions less than 50 ms apart and an observed preceding latch. All times below are means in milliseconds. The overlap runs from the current submission to the previous presenter's done marker when the latter is later. The remainder includes scheduling, queue and fence latency. The presentation interval runs from shown to done and can include CTL polling.

| Qualification | Scene | Pairs | Submit to ready | Prior frame overlap | Remaining to ready | Presentation |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 04 | Desktop | 340 | 2.895 | 0.000 | 2.895 | 1.003 |
| 05 | Desktop | 369 | 3.035 | 0.323 | 2.712 | 1.377 |
| 04 | App Library | 325 | 8.227 | 1.873 | 6.354 | 1.521 |
| 05 | App Library | 312 | 6.987 | 1.497 | 5.490 | 2.423 |
| 04 | Notification Center | 353 | 25.014 | 9.685 | 15.328 | 1.316 |
| 05 | Notification Center | 355 | 25.297 | 9.919 | 15.377 | 1.073 |
| 04 | Control Center | 950 | 5.429 | 1.285 | 4.144 | 2.983 |
| 05 | Control Center | 953 | 5.144 | 0.939 | 4.205 | 2.595 |

Across the eight joint batches, Notification Center averaged 13.837–15.897 ms remaining to ready. B2 had a different submission limit and averaged 10.222 ms. Concurrent wallpaper and compositor work appears in the captures. Per-submission GPU start and end timestamps are unavailable for attributing that time to individual passes.

`gpu_depth` pairs D/d markers by process, thread and target within each continuous capture segment. A group counts once when waits from different processes overlap on one fence. Notification Center had 130, 95, 64, 73, 54, 78, 58 and 66 such groups in batches 01–08, with up to five simultaneous processes. Qualification 04/05 recorded 60/72 groups in 412/377 waits in Notification Center and 5/2 groups in 36/18 waits in App Library. Desktop and Control Center had zero paired waits in those two runs. Mixed runs 05/06 recorded 17/11 groups in 116/147 waits. These counts establish concurrent demand. The old markers cannot quantify second waits under the lock or time saved by the FIFO.

Of the 66 single-finger intervals dominated by time before SwapBegin, 46 came from 05 and 20 from 06. Between the prior observed latch and SwapBegin, 100/37 movement samples matched a delivery record. Posted-to-sent latency was 0.122/0.128 ms at p95 and 1.630/1.331 ms at maximum. The first movement in the 167.212 ms gap arrived 57.195 ms after the preceding latch. No recorded depth wait, GPU lock acquisition of at least 2 ms or logged fence wait on the thread issuing SwapBegin overlapped these gaps. Fence waits on other threads overlapped 15/11 gaps. The captures lack per-frame work interval callbacks and leave the cause of the gaps open.

In interactive-05 and 06, `gpu_votes.first_touch_to_upvote` measured medians of 30.420 ms (35 bursts) and 27.283 ms (11 bursts). Each burst starts with a down event at least 300 ms after the last observed touch event in the same segment. The statistic requires a successful touch-related upward vote starting within 300 ms. It measures the time to the start of that request. The old idle worker skipped touch boosts until submission. The input path now wakes the GX worker alongside the CPU governor. The worker tries the existing GPU lock and keeps its 50 ms watchdog deadline. Host tests reproduced the missed wake and a queued boost surviving display power-off. They cover wake before sleep, wake during processing, invalidated touch, stop, and one profile sample after 20 periodic ticks.

### PLQ110 DPU scanout and scaling

The 23G90 System 03 captures used a native 1272×2800 canvas, 5,088-byte panel rows, `fb_flip=2` and `fb_rows=0`. The table pairs each ready marker with the preceding swap's observed CTL_FLUSH clearance. Statistics cover the subset whose prior clearance was observed at least 200 µs after readiness. They include polling and scheduling delays. Actual overlap and frame-rate gains require a device comparison.

| Capture | Draw path | Paired | ≥200 µs | Median in subset | p95 in subset |
| --- | --- | ---: | ---: | ---: | ---: |
| 05 | Single-layer BGRA | 20,998 | 5,749 | 3.701 ms | 8.216 ms |
| 06 | Single-layer BGRA | 10,087 | 2,924 | 3.752 ms | 8.254 ms |
| 05 | Video with overlay | 2,781 | 914 | 2.610 ms | 8.294 ms |
| 06 | Video with overlay | 895 | 238 | 3.767 ms | 6.010 ms |

The presenter checks the previous flush before the next GPU wait and publishes the scanout address and geometry to the loader on retirement. The optional three-slot mode uses 14 MiB spacing within the 43 MiB splash reservation. The last two slots remain protected until the previous CTL update retires. A timeout discards the prepared frame, counts the loss and retains the outstanding update. Buffer ownership still transfers through the splash copies.

The host test delays every 1 ms sleep by another 4 ms. Counting sleeps previously stretched the 40 ms CTL poll to about 200 ms. The poll now charges elapsed time and returns within one delayed wake of the budget. With `fb_queue=1`, the stalled swap itself occupied the only queue entry, so the former retry loop could never see a second swap. Failure now releases that software entry and lets the watchdog check the outstanding hardware update. `dpu.timed_out` counts lost swaps waiting for CTL and `dpu.refresh_failures` counts failed refresh resumes. Tests cover both queue occupancies and verify the published address changes only after retirement.

All 14 replayed runs above contained native backboardd BGRA imports with a 5,120-byte pitch. The panel uses 5,088 visible bytes per row. The native copy loop handles unequal pitches directly. With three slots and a matching dual-VIG split, B and C use the source pitch, so each full-width share can use one contiguous copy up to its final visible pixel. Slot A retains the boot pitch. Address and pitch change together in one CTL flush. The loader receives the matching geometry, and handback repacks visible rows into A and verifies both VIG strides. Check `dpu.config.offscreen_stride` for the selected pitch. The source timeline uses `fb_src_tl=1`. Level 2 also runs the 32,768-add clock probe on each measured RGB draw.

The separate dual-VIG mode checks the boot layout, packs valid source pixels, handles smaller full-screen input and uses a continuous horizontal phase across the split. The USB thumbnail and kernel recording paths read the configured geometry. Common loader raw screenshots only carry BGRA geometry. The previous traces establish native dimensions and flip activity. Interactive-07 confirmed the native split with QSEED disabled. Scaling still needs device validation. [K90 QSEED implementation](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/iokit/Kernel/MiniFramebufferDpuScale.inc) · [PLQ110 scaler reference](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c1/devices/ace6/xnu26/k90-gpu/iokit/Kernel/MiniFramebufferDpuScale.inc)

Run `CXX=clang++ python3 test-dpu.py` or `CXX=g++ python3 test-dpu.py` in this directory. Both compilers passed ASan and UBSan tests with simulated registers, 302 flips, timeout and retry, protected memory, return from slot C, poweroff, full-width writes, padded rows ending at the final pixel, RGB565 capture, 1206×2622 and 1320×2868 sources and the K90 split. The updated 81-unit kernel linked on the host. The two new modes await hardware testing. In `performance.json`, `dpu.config` records the detected layout and `prepared_while_pending` counts frames started with a pending update. The recorded retirement time is an observation after drawing.

### PLQ110 two-layer hardware composition

In the archived PLQ110 23G90 System 03 run `iris-layer-trace-01`, 135 swap IDs paired a 1272×2800 BGRA surface on layer 1 with a 1272×715 420v crop on layer 2 at (0, 354). Another 85 updates set only layer 1 and cleared no layers. The presenter selects the pair after resolving the client's incremental layer state. A 1280×720 decoder session can therefore deliver an odd-height rectangle to the display driver.

`package.py --dpu mix` selects `fb_flip=4`. The kernel checks the active CTLs, both VIG source and destination rectangles, the split mixers, an unused stage above the VIGs, DMA ownership and the splash reservation. The profile uses the boot A/B UI buffers and a pair of 7 MiB NV12 buffers starting 28 MiB into the 43 MiB splash region. CPU staging copies the visible pixels from the submitted surfaces. Each VIG reads an even-width half, QSEED processes luma and chroma, CSC10 converts to RGB, and the two mixers apply the premultiplied BGRA UI from DMA0/1. The 715-row crop repeats its last luma row in private storage for a 716-row fetch. The scaler uses the original 715-row height for its phase step. The driver accepts matrix IDs 0, 1, 5, 6, 9 and 10 with limited or full range. The existing software YUV conversion maps BT.2020 matrix IDs 9 and 10 to the same coefficients, which the DPU CSC path mirrors. The existing software compositor handles other inputs, additional layers and incompatible boot layouts. [SM8750 catalog](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h) · [Source pipes](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c) · [Scaler and CSC](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_util.c) · [Mixer stages](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_lm.c) · [Blend equations](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c) · [CTL routing](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_ctl.c)

Both planes change in a single CTL flush. Stable geometry needs six address writes and the flush on an auto-refresh panel. A pending update protects both planes until retirement. The first regular frame restores the saved pipe and mixer configuration with its own address change. At handback the driver flattens the last pair into the free BGRA slot, restores the registers and checks retirement before returning to the loader.

With `--profile`, check `dpu.config.mix_capable`, then `dpu.by_mode.blend_dpu.frames` and `observed_latches`. The draw time covers CPU staging. USB thumbnails and kernel recordings sample the retained layers in software before QSEED filtering. The loader's single-buffer raw screenshot sees only the UI during mixed scanout. Validation on the panel still needs to cover controls appearing and disappearing, color range, the center seam, scrolling, app exit and power transitions. Compare latch intervals and CPU cost against the same software workload.

The host runs of `test-dpu.py` with Clang++ and G++ under ASan and UBSan exercised the production layer resolver, presenter layer selection and register programming. Cases include 23G90 partial submissions, 357 and 358 chroma rows, 1280×720 input, fallback and re-entry, timeout, poweroff, handback and capture. The 81-unit kernel linked.

### PLQ110 interactive-07 on 23G90 System 03

One RAM boot used the previous Boot and auxiliary images, the deployed System 03 and kernel SHA-256 prefix `e296168c94edaa8e`. The only command-line change from 06 was `fb_flip=4`. The USB loopback verified 65,536 bytes each way. The initial snapshot, 875 runtime tails and the final UFS tail yielded 12,010 swap events through ID 12,102 with eight capture gaps. The log recorded a five-finger return, Data sync in 14.964 ms, flush status 0, UFS restoration, both boot frequencies verified and Android slot A on recheck. Captured segments contained zero GPU faults, fence failures, assertions, crashes or panic markers.

#### Mixer qualification

At swaps 1 and 120 CTL0 reported fetch and active masks 0x30000 and mixers 0x3. VIG0/1 each covered 636×2800 pixels at x=0/636, stride 5088, BGRA 0x237ff, QSEED 0 and CSC10 0x2. Each LM routed 0x4140 through stage 5. Both DMA sizes were zero. The run reported `mix=0`, 732 software blends with observed latches and zero `blend_dpu` frames. For 730 blends spanning 715 rows the draw median was 2.520 ms, p95 3.822 ms and maximum 5.771 ms. Another two covered 697 rows. On 11,276 single-layer frames draw p95 was 1.603 ms. The driver reported zero flip timeouts and refresh failures.

The initial guard rejected every nonzero CSC10 mode. PLQ110 leaves the selector in bit 1 set while bit 0 disables conversion. Replaying 0x2 failed initialization on the tested code. The follow-up accepts only 0x0 and 0x2, preserves the original mode per VIG and checks exact restoration. Both sanitized host builds verified the observed state, rejection of enabled and unknown bits, switching and handback. The follow-up kernel linked separately (SHA-256 prefix `374c70147d3e639f`). Hardware qualification remains open. The next capture should check `dpu.config.mix_rejection` for any additional failed gate, then match mixed register readback, `blend_dpu` and latch IDs against physical panel observations. [Linux CSC10 enable and source format bits](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c)

#### CPU, GPU and movement

All eight CPUs entered scheduling. The two clusters returned 161 and 155 matching frequency reads with six CL5 skips on the big cluster. Limits were below ceiling during 119 and 78 of the 161 samples, respectively. Peak cluster temperatures were 70.2 and 72.9 °C, GPU peak 73.3 °C. Battery temperature was unavailable. The last work-interval sample counted 62 wakes, 39 ceiling requests and zero in-window escalations. All 31 display samples had zero callback ticks. The escalation and VSync callback paths retain host-only coverage.

For 21 matched touch bursts, the first upward GPU request started after a median 0.117 ms and p95 0.143 ms. Across 77 votes the HFI acknowledgement p95 was 0.909 ms. Among 160 paired depth waits the maximum concurrent process count on a fence was one. All 28 contended admissions succeeded, queue p95 5.689 ms, total p95 11.091 ms. The mixed workloads differ across boots.

The 185 complete contacts include 43 short movements. The table uses the same 120 Hz interval rules as 05/06. Each of the 90 long intervals had both latch timestamps and its SwapBegin in one continuous segment.

| Motion | Intervals | ≥3 refreshes | Before SwapBegin | Begin to submit | Submit to ready | Copy end to observed latch |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Horizontal | 320 | 14 | 13 | 0 | 0 | 1 |
| Vertical | 537 | 61 | 55 | 0 | 1 | 5 |
| Up from bottom | 73 | 12 | 3 | 1 | 0 | 8 |
| Down from top | 45 | 3 | 3 | 0 | 0 | 0 |

The 74 pre-Begin cases include swap 5146 (80.985 ms before Begin) and 5611 (76.295 ms). In this subset, 101 matched movements reached the event system in 0.087 ms at p95. No logged depth wait, slow GPU lock or slow fence wait on the issuing thread overlapped these gaps. Other threads had slow fence waits in 50 gaps. In all eight bottom-up cases dominated by latch observation, the following frame was ready within 6 µs before that observation. Inspect the scheduling of the presenter and the producer separately from the hardware counter. The actual instant of CTL clearance is unknown.

Replay with `python3 performance.py <capture-directory>`. Use `motion-long-frames.csv` for the six stage durations and join by kernel microseconds with `motion-delivery.csv`, `cpu-work-intervals.csv`, `display-counters.csv` and the CPU and GPU samples. Across 1,252 matched movements, 11 deliveries exceeded one refresh. At 36.304702 s, 73.170 ms of the 74.482 ms delay preceded the input thread read. Investigate that startup backlog separately from the later pre-Begin gaps. The traces lack scheduler runnable-to-running timestamps for the relevant user threads.

### PLQ110 follow-up host validation for interactive-08

#### S3910 report transport

Replaying the existing 05, 06 and 07 captures found the following intervals between consecutive movement records while exactly one contact was active. The calculation resets contact state at every capture gap and excludes intervals of 90 ms or more. These are report posting intervals. The current captures do not timestamp the controller's report-ready edge.

| Capture | Intervals | Median | p95 |
| --- | ---: | ---: | ---: |
| 05 | 1,310 | 13.239 ms | 14.026 ms |
| 06 | 859 | 13.246 ms | 14.292 ms |
| 07 | 1,104 | 13.201 ms | 13.970 ms |

The GPIO transport waited 10 µs before and after every rising clock edge. A ten-slot report uses a four-byte header and a 53-byte continuation, so explicit bit waits alone cost 9.120 ms. The two CS sequences and continuation gap add 0.640 ms before MMIO and scheduling costs. The adaptive 2 ms active polling period still pays that transport cost on each read.

The follow-up ports the short GPIO timing from the same PLQ110 device reference. Its osios21/22 records report mean reads of 1.610/1.625 ms and zero malformed reports with zero per-bit delay. This Ace 6 build has separate hardware validation pending. The startup identity retains 10 µs half-periods. With explicit `package.py --fast-touch`, reports remain disabled while read-only GetAppInfo responses qualify 0, 1 and 10 µs timings in order. Each accepted response must reproduce the startup geometry, slot count, configuration length and payload bound. An unexpected reset aborts qualification. Report enable is sent once at the startup timing, then subsequent reads use the qualified timing. Three consecutive rejected reports select the next slower timing and retain the rejection counters. A valid report clears the consecutive count. [PLQ110 input source](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/plq110-input.c) · [PLQ110 runtime source](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/plq110-s3910-runtime.inc) · [MIT notice](analysis-tools/PLQ110.LICENSE)

With `touch_lat=1`, the first successful report and every 128th report record cumulative successful read-and-decode time, the maximum, decoded frame count, rejected count and current half-period. `profile_counters.touch_spi` and `touch-spi.csv` preserve these fields with duplicate samples removed. The mean and maximum span all successful reports since startup, including any timing changes. The three historical captures have no SPI timing samples. Posted-to-delivered delay remains a separate measurement.

#### Parallel DPU staging

The two-layer path previously copied the full BGRA plane and both NV12 planes on the presenter. It now splits each plane across the existing display helpers. Each worker owns disjoint destination rows, including independent Y and UV partitions. The final share extends an odd-height crop directly from the last source row. The presenter publishes the pair only after all helper shares complete. Pipe programming and CTL publication retain their existing entry points.

The host regression checks 1 through 8 shares in reverse completion order and with real host threads. Inputs include an x=8/y=2 crop, a 715-row luma plane, 357 visible chroma rows, padded strides and a UI allocation ending at its final visible pixel. It compares every copied row, the repeated edge rows and untouched padding. The production presenter also exercises the helper selection path. Hardware CPU cost and latch pacing remain pending. The CSC10 qualification correction from interactive-07 remains included.

#### Validation scope

The 81-unit full-performance kernel compiled and linked to `out/interactive-08/mach.development.bcm2837`, SHA-256 prefix `2691c54b73e6c7a5`. This follow-up has host validation only. System 03 remains the deployment base.

- Clang++ and G++ passed the S3910 production-function tests under ASan and UBSan. Cases cover mode-0 bit order, read bytes, 0/1/10 µs timing, length bounds, inaccessible MISO, startup timing, qualification rejection, reset, single report enable and runtime error counts.
- Both compilers passed the DPU regression under ASan and UBSan, including parallel staging, mixing, scanout ownership, capture, timeout, power transitions and handback.
- Both compilers passed the software video composition comparison under ASan and UBSan.
- CPUCP, TSENS, touch boost, shutdown and 131,072 idle-map checks passed. GPU speed and HFI acknowledgement handling, submit admission, independent contexts, timeout and shutdown passed. VSync host tests passed.
- All 38 performance parser tests passed, and captures 05/06/07 replayed successfully.

Fast touch stays explicit until hardware validation. The device follow-up needs to verify report error counts and actual read timing, confirm `mix=1` and latched `blend_dpu` frames, and check controls, app transitions and five-finger return. The recorded pre-Begin gaps and startup delivery backlog remain open. CPU/GPU thermal limits and asynchronous completion remain in force.

### PLQ110 interactive-08 on 23G90 System 03

The RAM payload reused interactive-07's Boot, auxiliary volume and deployed System 03. Its kernel SHA-256 is `4e88eb8f2a6ea23659f228cdc96d3361cb0b97ee898a0c083bc7a4f8ea3d638c`. It adds the current-thread accounting profile and `ts_fast=1`. Actual arguments were read back from XNUP and checked at 948 bytes against the 954-byte loader budget. USB verified 65,536 bytes each way. The local record is `ios26-work/ace6-23g90-resident/interactive-08-device-test`.

#### Captured performance

The 194 console snapshots cover host runtime through 119.2 seconds, with 33 capture discontinuities. They contain 7,453 swap events and 726 hardware-mixed draws, of which 721 have observed CTL retirement. The mixed frames all span 715 rows. Staging draw median was 0.876 ms, p95 1.886 ms and maximum 4.964 ms. The previous 07 software path for 715 rows measured 2.520 ms median and 3.822 ms p95. Workloads differ across boots. The remaining two software blends in 08 used other geometry. There were zero recorded flip timeouts and refresh failures.

The S3910 selected a zero additional half-period. Nineteen sparse samples reached 2,432 valid reports with zero rejects. Successful read-and-decode mean was 1.708 ms and maximum 4.706 ms. Under the same single-contact interval rule used for 05/06/07, 1,258 intervals had median 8.014 ms and p95 8.566 ms. The initial input backlog remains visible. In the 20–30 second kernel-time window, 125 delivered movement events had before-read median 8,091.673 ms. Later ten-second windows had before-read p95 values of 0.029–0.207 ms. Retain the startup samples when investigating input service readiness.

All 111 little-cluster and 107 big-cluster frequency reads matched, with four big-cluster CL5 skips. Peak cluster temperatures were 70.6/69.5 °C. Thermal limits remained active. Six matched touch-triggered upward GPU requests started after median 0.109 ms and p95 0.165 ms. All 22 contended admissions succeeded. The captured segments contain zero GPU faults, fence failures, assertions, application crash records and panic markers.

#### Producer scheduling evidence

With `touch_lat=1` in the full-performance build, SwapBegin records cumulative current-thread user time, system time and runnable time, plus its latest runnable and dispatch timestamps, CPU and priorities. The snapshot holds interrupts off only for the accounting reads. Formatting and logging occur after restoring the prior interrupt state. The active runnable timer is included in its cumulative value. These counters cover the interval between successive calls on the same thread. They do not identify every intervening wait channel.

`scheduler-samples.csv` retains 7,451 records on two issuing threads and 7,410 valid same-segment intervals. Differences require monotonic counters and running ≤ runnable ≤ wall time. All raw samples remain available when an interval fails that check. `motion-scheduler.csv` joins the 22 pre-Begin-dominated long frames to their issuing-thread samples. In that subset, accumulated runnable waiting was at most 44 µs, current-thread execution at most 65 µs and blocked time ranged through 91.452 ms. For swap 3117, 68.449 ms preceded SwapBegin while the issuing thread accumulated 4 µs of runnable waiting between its calls. The next investigation should follow the upstream producer's wait and wake chain. The data does not identify that wait's source.

#### Capture and exit limits

Android slot A was confirmed booted at host runtime 178.422 seconds. The runner exited with an error after failing to recover an exit log. The payload had `loader_return_after=0`, but the host parser recognized only positive timer values and scheduled reads through its 120-second fallback. Consequently the late part of the run and the actual return event were outside the captured window. The host now treats a disabled timer as a request to sample through the configured host deadline. Accounting profiles use quarter-second sampling after startup. All 12 simulated return tests pass, including disabled-timer, explicit deadline and normal-timer cases. This host correction has no additional device run in this round.

The user confirmed that the return was initiated by the five-finger gesture and that the tested scenes appeared normal on the panel. The inherited payload had reserved-RAM exit logging and framebuffer image capture disabled. Android pstore was empty after return. Final synchronization and controller handback remain outside the captured window. Keep this round's log validation partial and retain `hardware_tested=false` for complete-exit acceptance. No Git submission or push is part of this test record.

The scheduler snapshot passed Clang and GCC ASan/UBSan tests for active timer accounting and interrupt restoration. All 39 performance parser tests passed, alongside the previously listed driver regressions. The new data files include `scheduler-samples.csv`, `motion-scheduler.csv` and `touch-spi.csv` among 17 CSV files. Raw logs and device data remain local.

### Follow-up using interactive-08 logs

The user's panel observation and five-finger return confirmation are recorded above. The following changes have host validation and no further device run.

#### Input queue draining

The Ace 6 input bridge read one 24-byte record per system call and dispatched each queued position through IOHID. The common HakiOS reader already reads batches of 64 records and coalesces a finger's moves up to its next contact boundary in the batch. Replaying old positions adds work after a dispatch stall while newer positions continue to arrive. The Ace 6 bridge now uses that implementation's batching and coalescing rules. Down, up and button transitions retain their ordering, and forwarded events retain their source timestamps. Single-record steady-state reads keep every event.

The input thread lives in the userland component's `userland/src/ace6/InputThread.inc`, included by `inject26.c`. The source reference is `common/userland/userland/src/inject.c` as imported in kernel commit `8163af27896758ce66f1a58d8b0b5f4595235b3f`. Report transport, HID dispatch and contact locking keep their existing implementations.

Clang++ and G++ passed `hackios-xnu-userland/tools/test-input.py` under ASan and UBSan using the production input thread and mocked service IO. Coverage includes all ten contacts, interleaved movement, release and re-contact within a batch, button transitions, wake consumption, interrupted reads, partial records, EOF and reopen. A simulated 256-record backlog requires four reads and six HID dispatches. The previous reader required 256 reads and dispatched every sample in that sequence. This count measures the synthetic case's work, without predicting wall-clock latency on the device.

The normal and profiling iOS 26.5 arm64e input libraries compiled and linked. The startup delay before the first read remains unresolved. Interactive-08's first captured down was posted at 19.347483 seconds and read at 28.069475 seconds. Service creation precedes the read loop, and the existing trace lacks timestamps for its individual steps. The batch change addresses queue draining after reading resumes. The recorded service-readiness delay still needs its own cause established.

#### Correlating the preceding frame

`performance.py` now generates `motion-scheduler.csv` and `mixed_motion.producer_scheduling` directly. It pairs pre-Begin-dominated movement intervals with consecutive samples on the same issuing thread, then finds that thread's preceding swap's copy-end and observed-latch markers. Each pairing stays inside one continuous log segment. Missing, conflicting and out-of-interval completion markers leave the corresponding fields empty. Repeated samples at the start of overlapping segments retain previously observed valid accounting intervals.

Replaying interactive-08 matched all 22 pre-Begin cases. The timings between preceding completion observations and the next Begin sample are as follows.

| Measurement | Median | p95 | Maximum |
| --- | ---: | ---: | ---: |
| Issuing-thread runnable wait | 0.013 ms | 0.041 ms | 0.044 ms |
| Issuing-thread blocked time between Begin samples | 33.337 ms | 66.562 ms | 91.452 ms |
| Previous copy end to next Begin sample | 30.633 ms | 54.045 ms | 77.550 ms |
| Previous observed latch to next Begin sample | 26.126 ms | 49.506 ms | 68.453 ms |

The previous observed latch precedes the next Begin sample by 10.628–68.453 ms in these cases. Copy-end and latch timestamps identify display progress. The issuing-thread accounting still does not identify the upstream producer's blocking primitive or its wake source. This attribution remains open.

All 41 performance parser tests passed. The added cases cover same-thread predecessor selection, another issuing thread, capture discontinuities, repeated snapshots, missing markers, conflicting markers and future completion times. Existing captures 05 through 08 replayed successfully. System 03 remains the deployed system volume. The input change awaits device validation before a Git commit or push.

### PLQ110 interactive-10 on 23G90 System 03

The completed interactive capture used the interactive-08 kernel (SHA-256 prefix `4e88eb8f2a6ea236`), Boot and deployed System 03. The auxiliary image replaced only `lib/libhakios26.dylib` with the current input bridge. Readback compared every file, directory and POSIX mode against the baseline in a POSIX temporary directory. No System image was rebuilt. The local capture is `ios26-work/ace6-23g90-resident/interactive-10-device-test`.

#### Packaging correction before this capture

Interactive-09 failed before the desktop because its local repack removed `ufs=0` to fit another diagnostic argument. `Ace6Ufs.c` and `DirectRamLog.inc` explicitly require that argument. The missing UFS device prevented mounting the root and Data volumes. That attempt provides no input or rendering acceptance result.

Interactive-10 restores both original legacy-disable arguments. Five kernel-only true booleans use the native parser's equivalent bare spelling to retain space for `ace6_ramlog=1`. The production ARM boot parser passed Clang and GCC ASan/UBSan checks for all five spellings and the explicit UFS-disable requirement. XNUP readback verified 952 argument bytes against the 954-byte payload budget. The runner now rejects missing, conflicting or duplicate UFS-root arguments before starting a boot. All 13 return tests passed.

#### Capture and return

The run verified 65,536 bytes in both USB directions. There are 512 console snapshots through host runtime 144.031 seconds, 11 capture discontinuities, 9,821 swap records through ID 9,994 and 19 CSV files. The capture includes input initialization phases, sparse input batches, scheduler accounting, CPU and GPU counters, frame stages and 27 unique timestamped backboardd thread samples.

The live console records the five-finger hold return. Data synchronization took 27.374 ms with push and commit status 0. The final Data record reports flush 0 and UFS controller restoration. Android slot A was confirmed at host runtime 172.609 seconds, before the planned 360-second host request. The final live snapshot is preserved as `return-live.txt`.

The runner returned code 1 because no complete RAM/UEFI exit packet was recovered. The reserved-RAM tag was present during startup, but no matching final packet was available from USB or Android pstore. Live Data synchronization and UFS restoration are confirmed. Complete USB teardown and both CPU restore records remain outside the recovered evidence. This is a runtime capture with partial exit coverage. Panel appearance has no independent observation in this record. Framebuffer image capture stayed disabled for the performance capture.

#### Input and display

| Measurement | Recorded result |
| --- | --- |
| S3910 valid reports / rejects | 2,688 / 0 |
| Selected additional GPIO half-period | 0 microseconds |
| Successful read and decode | 1.711 ms mean, 4.429 ms maximum |
| Movement delivery, posted to sent | 1,590 matches, 0.190 ms p95, 11.007 ms maximum |
| Input batch markers | 25 unique markers, largest observed batch 3, one coalesced move |
| Input batch processing | 0.227 ms p95, 0.289 ms maximum |
| DPU mixed draws / observed latches | 1,129 / 1,129 |
| DPU mixed CPU staging | 0.663 ms median, 1.878 ms p95 |
| Ordinary BGRA draw | 8,691 frames, 0.638 ms median, 1.657 ms p95 |
| Flip timeouts / refresh failures | 0 / 0 |

One additional software blend used another geometry. Captured segments contain zero input-reader recovery errors, GPU faults, fence failures, assertions, application crash records or panic markers. These observations cover this run's captured scenes. Workloads differ from earlier boots, so their drawing-time distributions are not a controlled comparison.

The input thread started at kernel time 24.019842 seconds, opened the device 19 microseconds later and entered its read loop at 27.228188 seconds. The existing server-start delay occupied 3.002457 seconds. HID client creation took 1.575 ms, followed by 101.881 ms for the touch service and 101.600 ms for buttons. The timestamps establish the stages in this run. They do not establish whether a service can safely be created before the existing startup delay. This capture had no large observed input backlog to reproduce the previous eight-second startup queue.

#### Evidence for the next performance changes

All eight CPUs reached scheduling. Little-cluster frequency reads matched in 136 samples. Big-cluster reads matched in 129 samples with seven CL5 skips. There were zero failed or mismatched reads. Peak cluster temperatures were 70.2 and 72.9 degrees Celsius, and thermal limits remained active. All 56 contended GPU admissions succeeded.

Movement intervals include 44 long frames with full stage attribution. Thirty were dominated by time before SwapBegin, twelve by copy-end to observed latch, one by Begin to submit and one by submit to ready. All thirty pre-Begin cases matched same-thread scheduler accounting. Runnable waiting p95 was 0.069 ms and maximum 0.190 ms, while blocked time p95 was 92.838 ms and maximum 133.192 ms.

The sparse sample at kernel time 114.374 seconds identifies issuing threads `com.apple.coreanimation.display.primary` and `com.apple.coreanimation.frameinfo.primary` in `mach_msg2_trap` through the CoreFoundation run loop and QuartzCore. This identifies their wait state at one instant. It does not identify the message or wake source responsible for each long frame. Some higher frame image offsets retain pointer-authentication bits and require mapping validation before symbolization.

`performance.json`, `motion-scheduler.csv`, `scheduler-samples.csv`, `input-service-phases.csv`, `input-batches.csv`, `frame-timing.csv` and the local `sparse-thread-stacks.json` retain the measurements for follow-up. `capture-validation.json` records the return evidence and incomplete-exit limits. The parser regression suite passed all 42 tests. Clang and GCC ASan/UBSan input tests and three arm64e input-library build configurations passed before deployment. No Git commit or push is part of this capture.

### Display worker batching after interactive-10

This stage uses the existing captures and host tests. No additional device boot was performed. System 03 remains the deployed system volume. The changes remain in the working trees pending a combined device validation.

#### Fixed-share imbalance

The presenter and helper previously retained fixed, equal portions until the whole job completed. Their measured durations differed substantially more when the sampled completion CPU IDs belonged to different clusters. The CPU fields describe where each worker finished. They do not record every migration during its work.

| Draw mode and sampled CPU pair | Frames | Median difference | p95 difference | Maximum difference | At least 30 percent imbalance |
| --- | ---: | ---: | ---: | ---: | ---: |
| helper, same cluster | 5,991 | 0.007 ms | 0.053 ms | 0.609 ms | 0 |
| helper, different cluster | 2,700 | 0.054 ms | 0.440 ms | 2.126 ms | 174 |
| blend_dpu, same cluster | 860 | 0.007 ms | 0.036 ms | 0.500 ms | 0 |
| blend_dpu, different cluster | 269 | 0.035 ms | 0.490 ms | 2.581 ms | 7 |

Imbalance is the absolute duration difference divided by the longer duration. Logs are deduplicated by swap and source interval. These distributions describe the captured workload. They provide no device measurement for the new scheduler.

MiniFramebufferRows.inc now divides eligible whole-dirty jobs into pieces of at most 64 destination rows. Existing workers claim the next piece with a relaxed atomic counter. The counter allocates disjoint output ranges. Source ownership and the helper lock continue to protect publication, joining and the job lifetime. Each worker records its completed-piece count once after drawing.

The same dispatcher covers native BGRA, transformed BGRA, l10r conversion, DPU scaling copies, software YUV composition and the BGRA/Y/UV staging for DPU mixing. Each video plane retains its own partition calculation and source-based odd-height padding. Hash jobs, sparse dirty-row work and the island timing path retain their existing division. The presenter publishes the completed planes after all helpers finish.

The source timeline appends the first two workers' completed-piece counts and the total pieces. The display-workers.csv file and profile_counters.display_workers retain durations, sampled CPUs and counts. Older captures keep their missing counts empty. More than two workers can contribute to the total, so the first two counts can sum to less than it. This supports a future combined test of actual redistribution and copying costs.

#### Source review of other recorded waits

The CPU governor retains pending boost requests across SCMI work and checks them after registering its wait. The separate GPU tick registers its wait before checking its pending-touch and stop flags. GPU FIFO admission keeps one EOP waiter per context, releases the driver lock while waiting and passes admission to the successor. These reviewed mechanisms remain in place.

With two scanout slots, flip_target must observe the preceding CTL flush before its old scanout memory becomes writable. The mix profile uses both VIG and DMA staging resources. Its observed-latch timestamp can be sampled only after the following frame becomes ready. Ten of the twelve copy-to-observed-latch-dominated movement intervals have a following-ready match, followed by the observation within 2–3 microseconds. That timing leaves the physical latch time uncertain. It cannot establish an equivalent hardware stall.

The thirty pre-Begin-dominated movement intervals still require the producer's message and wake source to be identified. The existing three-second input-server startup delay also remains under investigation. Neither finding is marked resolved by the worker change.

#### Stack sampling corrections

The userland sampler used a fixed 39-bit mask before formatting code addresses. The 38-bit Ace 6 process address space exposed a remaining high bit in recorded frame offsets such as the 0x4000000000 displacement. Code-address normalization now uses the SDK's ptrauth_strip debugging API before dladdr lookup and offset calculation. The repeated-sampling filter also named the previous libhakios-air library while the loaded AIR image is libannibaleair.dylib. It now matches the deployed library name.

These changes correct diagnostic addresses and repeated-sample selection. Existing captures remain raw evidence. Their affected offsets still require executable mapping validation before symbolization.

#### Host validation

- The test-rows.py regression executes the production dispatcher, helper loop and join with real host threads. Clang++ and G++ pass 504 cases under ASan/UBSan, covering 1–8 workers, nonzero origins, short and odd spans, all drawing dispatches, static fallbacks, hash-phase separation and repeated job reuse. Separate gated cases delay the presenter or helper and verify redistribution plus source retention through joining.
- The DPU regression passes both compilers under ASan/UBSan. Native and padded copies, transformed BGRA/l10r, filtered and nearest sampling, cropped scaling copies and three-plane staging include 44-piece cases, reverse completion and concurrent execution. Existing ownership, single-publication, timeout, power and handback checks pass.
- Software video comparison and input delivery regressions pass both compilers under ASan/UBSan. CPUCP, TSENS, placement, GPU speed/ACK and submit admission, touch and scheduler regressions, VSync and thirteen resident-return tests pass.
- All 43 performance parser tests pass. Captures 05, 06, 07, 08 and 10 replay successfully and generate worker CSVs.
- The userland test-sample.py regression passes Clang++ and G++ with a modeled debug-pointer API. Native SDK builds check compilation of the actual arm64e intrinsic. Normal, timeline and screenshot library configurations compile and link for iOS 26.5 arm64e.
- The current kernel compiles and links all 81 units into the local out/interactive-11 build. No System image was rebuilt. Device performance, visual correctness and complete exit coverage remain pending for this stage.

### Software video alignment and input delivery analysis

This stage continues the offline work after interactive-10. The current software composition changes have host validation and a complete kernel build. Device performance and visual acceptance remain pending.

#### Software composition work

The four-pixel YUV path previously required the first clipped destination pixel to be 16-byte aligned. Otherwise it converted the entire row with scalar operations. MiniFramebufferYuv.inc now converts up to three leading pixels individually, then uses naturally aligned four-pixel stores and a scalar tail. This preserves vector processing across clipped left edges and differing row-pitch alignments.

For each four-pixel group, the compositor checks the UI source alpha before reading the underlying video. When all four UI pixels are opaque, it copies those pixels directly. Covered video samples have no contribution to premultiplied source-over. This removes their luma and chroma reads, color conversion and blending. Mixed-opacity groups retain the existing conversion and blending arithmetic. Stores remain aligned and use only source memory for blending.

The regression compares output pixels and guards against the scalar calculation across 2,688 cases per compiler. Coverage includes four destination base offsets, all four row-pitch alignments, clipped starts, source cropping and scaling, opacity patterns, incomplete chroma, absent column maps and 1/3/44 shares. A PROT_NONE mapping for both video planes confirms that a fully opaque overlay performs no underlying video reads through the leading, vector and trailing paths. Frame-rate and latency gains require the combined device test.

#### Input delivery within producer waits

The parser now pairs valid type-2 delivery timestamps with pre-Begin movement intervals inside each continuous capture segment. Each window begins at the same issuing thread's previous observed latch and ends at the current Begin sample. Duplicate delivery timestamps count once. Missing latch evidence leaves the fields empty. An observed window with no recorded delivery has count zero.

| Existing capture | Matched pre-Begin frames | Frames with observed delivery in the window | Last observed delivery to Begin median | p95 | Maximum |
| --- | ---: | ---: | ---: | ---: | ---: |
| interactive-08 | 22 | 20 | 3.346 ms | 6.218 ms | 6.218 ms |
| interactive-10 | 30 | 28 | 2.968 ms | 7.295 ms | 7.401 ms |

In interactive-10, the first observed delivery to Begin has a median of 19.053 ms, p95 of 41.339 ms and maximum of 50.796 ms. The issuing thread's runnable wait still has p95 of 0.069 ms and maximum of 0.190 ms. The long blocked interval and the shorter interval after the last observed delivery refer to different events. Delivery completion records return from HID dispatch. CoreAnimation event consumption, the blocking message and the wake source remain unresolved. A movement near the end of a long latch interval cannot establish that the full interval required continuous rendering.

Across the interactive-10 framebuffer reports, queue-full waits range from zero to 304 per five-second window, with zero lost swaps and no fb_beat waits. The counter records how often SwapEnd encountered a full queue, not the time spent there, so these results establish frequent producer backpressure in several workloads but do not yet attribute the 30–50 ms gaps to it. The full-performance diagnostic now records per-thread sleep intervals at the framebuffer checkpoints and wait durations for queue admission, plus the block hint, wake result, waking thread and received Mach message ID. profile-counters.py emits producer-blocks.csv and framebuffer-queue-waits.csv, grouping thread sleeps by wait hint/message ID and preserving each queue wait's duration by swap. The interactive-10 capture predates these per-wait records, so the relative contribution of queue waits and other blocking sources remains unmeasured.

motion-scheduler.csv retains the observed count, first and last delivery timestamps and both delivery-to-Begin intervals. The new summary fields are after_first_observed_move_delivery, after_last_observed_move_delivery and frames_with_observed_move_delivery_after_latch. Captures 05, 06 and 07 have no eligible producer pairings for this report. Captures 08 and 10 produce the results above.

#### Verification and pending acceptance

Clang++ and G++ pass the video, DPU and production worker regressions under ASan/UBSan. Each compiler passes 2,688 new video cases and 504 dispatcher cases, including the gated redistribution and join checks. All 45 performance parser tests and 13 resident-return tests pass. The delivery and producer-blocking regressions cover duplicate events, interval boundaries, invalid timestamps, missing latches, capture discontinuities and message attribution. Captures 05, 06, 07, 08 and 10 replay successfully.

The kernel compiles and links all 81 units into out/interactive-11. The local host-validation.json retains the current source and kernel hashes, coverage and unresolved items. Combined device validation still needs to check worker redistribution, software video pixels, DPU composition and exit coverage. System 03 remains in use. These changes remain uncommitted pending that validation.

### SwapEnd backpressure on PLQ110, 23G90 System 03

The interactive-12 replay shows 93 queue-full waits with no timeout. The project percentile function gives 1.232 ms at p50, 20.547 ms at p95 and 34.597 ms maximum. Nine intervals overlap the longest sleep of the thread that entered the corresponding SwapEnd. Eight exceed 18 ms, all between swaps 144 and 154. The ninth is swap 677. Match the previous submit checkpoint to its own swap in the same continuous USB segment. A concurrent SwapBegin sleep on another thread has a different wake chain.

The eight long waits total 191.454 ms. Of that, 182.493 ms (95.3%) elapsed before the preceding frame's ready marker. For swap 144, admission waited 34.126 ms, including 32.405 ms before swap 143 became ready. Swap 143 took 1.630 ms to copy. Readiness includes fence observation and presenter scheduling. The trace leaves the other producer sleeps and the cause of long GPU completion times open.

#### Source lifetime and queue admission

Interactive-13 uses the K90 BoardGPU and MiniIOMobileFramebuffer two-slot queue and MSM access flags as references. The Ace 6 presenter reserves every resolved pixel backing at enqueue, including child aliases and retained layers. The presenter samples the display fence under the submission lock. It releases the backing after the last source read, before CTL retirement when the DPU owns a separate staging copy. An idle filtered redraw takes a fresh reservation and verifies the fence again. A failed GPU wait counts a lost swap and preserves the last completed picture.

Conflicting submissions sleep on the backing with the GPU lock released. The queue head keeps its context position through depth and display waits. Timeout rejects publication. Buffer retirement and CPU access still track readers. The current Freedreno softpin path initializes relocation flags with both READ and WRITE, so conservative writer waits can still occur. Measure these together with SwapEnd rather than inferring a frame-rate gain from queue occupancy.

#### Host validation and device acceptance

The validation figures immediately below are the interactive-13 baseline, before the SwapEnd producer-blocking change. The later section records the replacement queue semantics and the current host regressions.

The interactive-13 kernel built with --full-performance and the PLQ110 Wi-Fi object used for interactive-11 (81/81 units). The interactive-12 kernel lacked the Ace 6 WLAN driver despite the Wi-Fi boot argument. Its auxiliary image includes the firmware. XNUP readback verified the new kernel and identical auxiliary, identity, resident size and 952-byte command line. The selected profile uses fb_flip=4, fb_beat=0, fb_hz=120 and touch_lat=1. The kernel supplies fb_queue=2 by default.

G++ and Clang++ ASan/UBSan tests cover actual SwapEnd admission with a paused presenter at depths one and two, full-queue timeout, ring reuse, shared backings, an EOP race, writer timeout and context ordering. Both compilers pass the DPU, layer, worker and video tests. All 47 performance tests and 13 resident-return tests pass.

Device validation remains pending. Compare frame-timing.csv queue_wait_us and queued_us, producer-blocks.csv queue_overlap_us, gpu-display-reuse.csv and GPU admission waits with observed latch intervals. Check rapid home-screen reversals, app transitions, Safari controls, video exit, mixed DPU layers and visual stability in the same run. Retain the five-finger return and check Data sync and USB teardown.

### SwapEnd producer blocking fix

The interactive-12 source and replay now identify the framebuffer's full-queue sleep as a direct producer-blocking point. present() previously slept on fSwapsWaiting whenever the ring was full. The eight queue waits longer than 18 ms total 191.454 ms, and 182.493 ms of them ended before the preceding frame's ready marker. show() sets ready only after the display thread has observed each source GPU fence. This establishes the dependency between a saturated ring and the producer's wait. The trace does not isolate whether the long time before readiness came from GPU completion or presenter scheduling, and this change does not shorten either operation.

SwapEnd no longer sleeps for ring space. When both ring slots are occupied, it replaces the newest frame that the presenter has not started, retaining the in-progress frame and preserving its surface read reservations until copying completes. With fb_queue=1, an additional single-entry mailbox retains only the latest frame until the ring head completes. Replaced frames release their display reservations and surface references after dropping the queue lock. This keeps queue depth unchanged at the default of two and prevents stale queued frames from holding the producer behind the presenter. GPU fence checks, failure handling, and display-copy ordering remain on their existing paths.

Host regressions cover queue depths one and two, the presenter-owned head, replacement of an unstarted frame, mailbox promotion, retained layers, surface references and display-read counts. The GPU submit tests exercise reader reservation and fence publication. Subsequent PLQ110 boots exercised depth two. Depth one remains host-tested.

### Interactive-14 and interactive-15 device evidence

PLQ110, 23G90 System 03. Both RAM boots passed the 64 KiB USB round trip in each direction. The collector saved 599 and 351 snapshots, with 14 and 10 gaps. The runtime tails include exit activity. Both runs returned to Android A before the host recovered the final RAM boot log. Neither capture contains a kernel panic or GPU fault.

The kernel defaults to `fb_queue=2`. All 9,160 and 4,248 valid queue samples used depth two. The elapsed time from SwapEnd entry to the enqueue timestamp was 5 µs median and 14 µs p95 in both runs. The nonblocking path stores zero in the legacy wait field. Use the measured timestamps and driver window counters for admission analysis. The 26 and 12 complete windows reported zero full arrivals, replacements and losses.

The backboardd thread calling SwapEnd also waited for display reads before GPU writes. Across 668 and 624 waits, median duration was 5.529 and 5.216 ms, p95 11.117 and 11.722 ms. In 192 and 166 slow producer intervals the longest sleep fell entirely inside one reuse wait on the same thread and within one uninterrupted capture segment. Those sleeps totaled 1.714 and 1.542 s. Interactive-15 includes surface IDs. All 624 waits matched one source read by ID and time. The wait ended a median 16 µs after the read. In 274 cases the writer waited across part of the interval from readiness to the preceding CTL observation before drawing. This overlap totaled 850,536 µs in the baseline.

The GPU component of recorded display fence waits had medians of 3.603 and 3.934 ms and p95 of 10.893 and 12.344 ms at the 1 ms logging threshold. Only interactive-15 separated relocking from pause time. Its 405 detailed samples had a median 11.260 ms in the pause path including wakeup delay and 0.058 ms reacquiring the lock. The timestamps leave the actual hardware completion time uncertain. Both runs used single-layer helper drawing throughout the classified frames. Both Wi-Fi scans missed the requested network in three attempts. The linker had used an older external ath12k build.

### PLQ110 interactive-17 on 23G90 System 03

With `fb_flip=4`, two RGB slots required the presenter to retire the pending CTL update before reading the next GPU surface. The GPU writer retained its dependency on that source throughout the wait. Full-frame single-layer RGB can now draw into the idle pair of 7 MiB NV12 regions while the previous flip is pending. The presenter releases the source after its last read and retires the old CTL update before programming the next one. A raw source recording retains its read until recording finishes. Only one CTL update is outstanding.

The extended B mapping requires verified splash pages and pipe ownership. If unavailable the presenter retains two RGB slots and the independent video pair. A transition from displayed C to video first retires the pending update, then exchanges B and C address and history entries. Live video and the previous scanout keep their slots until retirement. Slot A retains the boot address. Fence checks, cache visibility and timeout errors remain mandatory. Display fence logging retains failures and samples of at least 8 ms. The historical detail parser supports the earlier traces.

Built all 81 units with `build-kernel.py out/interactive-17 --full-performance --wifi-source .`. The ath12k object came from `tools/mk-ath12k-ace6.sh` using the Wi-Fi tree at ace6-port f4f2bd7a. The resident XNUP reused Boot, auxiliary, identity, cmdline and rdres. SHA-256 `84f63410b9eae5789e992a484c184f0409eded9bd53ae1e220c8773075c2228c`. GCC and Clang passed DPU and GPU submission ASan/UBSan tests, including startup mapping, unavailable pages, slot rotation, transitions, timeout and handback. Host row, scale, CPU, GPU speed, scheduler, VSync, 13 resident-return and 53 performance tests passed.

One manual RAM boot produced 436 snapshots with 10 gaps and 8,630 frame records. The host verified the XNUP readback and 65,536 bytes in each direction over XNU USB. All 8,620 valid admission records reported depth two. Entry to queue p95 was 12 µs. In 22 driver windows, six full arrivals replaced six pending frames. The driver counted zero display failures and the trace shows zero CTL timeouts or refresh recovery failures.

For each pair, require a frame, its source timestamps and the preceding CTL observation in one continuous USB segment. The last column counts observations at least 200 µs after readiness and at or before the beginning of the read. The CTL timestamp measures when software checked the register. The three interactive workloads differ.

| Run and source | Paired frames | Ready to read p95 | Prior CTL observed before read ≥200 µs after ready |
| --- | ---: | ---: | ---: |
| 14 RGB helper | 9,163 | 7.109 ms | 3,032 |
| 15 RGB helper | 4,248 | 7.237 ms | 1,340 |
| 17 RGB helper | 7,613 | 0.007 ms | 2 |
| 17 NV12 + BGRA | 1,003 | 7.104 ms | 412 |

The panel reported three slots, two mixers and 2,528 preparations during a pending update. The two remaining RGB cases were swaps 4067 and 4068 leaving video. The trace records 1,006 `blend_dpu` frames with 1,002 observed latches. Readbacks show fetch and active masks 0x30003 in mixed mode and 0x30000 in RGB mode. Four mixed frames lack a latch record. Panel appearance and frame continuity still need user assessment.

All 146 surface reuse waits completed. Their median was 6.952 ms and p95 13.188 ms. Of 138 uniquely matched single-layer reads, zero overlapped the preceding CTL observation window as defined above. In 120 matches the writer also waited during a recorded slow GPU fence, totaling 847,871 µs of overlap. Shorter fences are below the current capture threshold. The 56 longest producer sleeps inside reuse waits totaled 547,790 µs. These signals identify remaining delays without isolating GPU execution from notification latency.

The movement report has 27 single-contact intervals of at least three panel ticks and seven multi-contact intervals near the five-finger exit. Of the 27, 18 had their longest phase before SwapBegin, four from copy to latch observation, three from Begin to submission and two from submission to readiness. In 17 of the 18 pre-Begin cases, thread 529 slept once and thread 528, the SwapEnd caller, woke it 22–68 µs before Begin. The remaining sample spans several wakeups. The next investigation should correlate the submitter's activity with the wakeup and distinguish it from surface reuse. The wait hint is zero. A specific userspace wait primitive remains unidentified.

Wi-Fi initially missed the network, then joined and remained associated until shutdown. At 86 seconds associated, the driver reported 13,578 frames sent, zero send failures and 23,542 received for the station. Internet throughput was outside this run's measurements. The trace contains three analyticsd signal 11 reports and no SpringBoard or backboardd crash, kernel panic marker or GPU fault. Their relation to the changes is unknown.

The five-finger return marker, both CPU frequency restores, WLAN shutdown, Data flush and UFS restoration were captured. All 216,726 asynchronous UFS requests completed with zero failures. The speaker exit line reports phase 15, code 15 and safe=0. ADSP PAS shutdown remains unresolved. USB disconnected during the final upload. The runner returned an error after confirming Android A. The final loader handshake and complete hardware teardown remain unverified.

### PLQ110 interactive-18

The `interactive-18` snapshot covers the eighteenth performance round and includes accumulated changes since the last stable release. Earlier device results apply to the individual builds identified above. The device evidence below covers the combined development snapshot.

#### Workload evidence and scope

The archived `frame-timing.csv` samples for 08, 10, 14, 15 and 17 contain 6,723, 8,691, 9,166, 4,253 and 7,621 full-height single-layer helper frames respectively. In 17 the other populated masks are 1,006 hardware video pairs and two software pairs. These captures provide no evidence of a separate RGB foreground from desktop paging. A flattened 1272 × 2800 BGRA frame has 14,246,400 visible bytes. One full write per helper frame in 17 would total 101.1 GiB, a geometry estimate excluding padding, reads and bus transactions.

In the three-slot `--dpu mix` layout, B and C now use 5,120 bytes per row after geometry and memory ownership checks. A retains the loader's 5,088-byte pitch. When a native 5,120-byte source matches B or C, 44 worker pieces require 44 contiguous copies instead of 2,800 row copies. This trades 88,192 bytes of intervening padding for fewer calls per frame. The final pixel bounds every piece. The same helper handles the full-panel video UI and eligible RGB background pieces. Measure draw time, bandwidth, power and frame intervals on the panel before judging this tradeoff.

#### RGB layer planning

With an unscaled full-panel background and two to four independent BGRA or l10r layers, the presenter prepares a BGRA base for VIG0/1 and a premultiplied foreground for DMA0/1. LM0/1 combine the two. Horizontal extents are bounded independently at the split. The CPU converts l10r and samples scaled foregrounds. A 7 MiB inactive auxiliary plane fits 1,442 full-width rows. The CPU merges overflow and intermediate layers in 64-pixel tiles from cacheable sources. The other half stays available to the active scanout until CTL retirement. Video and RGB switch scaler, CSC, pitch and addresses together. When falling back to software, reject rectangles wholly above or left of the panel before comparing their endpoints with unsigned dimensions. The prior conversion extended negative endpoints across the panel.

The merged layer mask includes retained surfaces. A retained reference alone provides no content version, so partial submissions still stage both planes and respect the GPU completion and display reader protocol. The 412 mixed-frame CTL observations and GPU wait overlaps recorded in 17 remain separate investigation targets.

#### Offline verification for 23G90

From the kernel root, run `python3 devices/ace6/gpu/direct-metal/build-kernel.py out/interactive-18 --full-performance --wifi-source .` in WSL. The build compiled 81/81 units and linked the kernel with the local PLQ110 ath12k object. GCC and Clang ran `test-dpu.py` with ASan and UBSan. The fake register bank and full-frame software reference cover sparse layer masks, clipping, scaling, alpha, two pitches, NV12 transitions, timeout retry, RGB565 capture, recording and loader handback. Both compilers passed 576 worker cases in `test-rows.py`. The video compositor passed 2,688 cases and the off-panel regression. The scaling suite passed 11,616 cases. Layer retention, CPU, GPU submission and speed, VSync, scheduler, touch and 54 performance parser tests passed on the host.

With source timing enabled, `profile_counters.display_staging.by_mode` and `display-staging.csv` aggregate complete reported window records. `partial_frames` counts submissions retaining a layer and `matched_pitch_frames` compares the primary source and destination pitches. `staged_bytes` counts logical writes to the primary and auxiliary planes including transparent margins and replicated chroma or luma rows, excluding row padding. Pixel counts cover visible layer rectangles, including transparent pixels. CPU pixels count each software blend layer separately. Missing windows, unclassified paths and the unfinished final window are outside the totals.

#### Device evidence on 23G90 System03

The PLQ110 ran top-level commit `0f0def21` with kernel `56301740` and userland `b56e414c`. Resident XNUP SHA-256 `3e67df3011d06817483ee9d25c9f7c03e9144cc1653254304b45563fbf08265e`. The 64 KiB loopback and 42,057,728-byte Boot transfer passed. The capture has 520 snapshots and 11 discontinuities. Pair timings only inside continuous segments. The 8,813 frame records include 8,812 matched queue admissions at depth two. Across 23 reporting windows, nine full arrivals replaced nine queued frames, with zero recorded losses or refresh timeouts.

CTL0 used three slots with 5,088-byte A and 5,120-byte B/C pitches. Fetch and active masks switched between 0x30003 and 0x30000. The trace contains 2,627 early preparations, 7,852 single-layer helper frames, 947 hardware video pairs, 11 software pairs and three clears. There were 7,849 observed helper latches and 947 video pair latches. The run supplied no independent RGB foregrounds to exercise `rgb_dpu` or `rgb_hybrid`. RGB seams, hardware routing, panel appearance and power still require device evidence.

| Path | Continuous pairs | Ready to source p95 | Prior CTL observed before read ≥200 µs after ready | Draw p95 in 17 → 18 |
| --- | ---: | ---: | ---: | ---: |
| Native helper | 7,837 | 0.008 ms | 0 | 1.635 → 1.605 ms |
| NV12 + BGRA | 947 | 7.149 ms | 587 | 2.303 → 1.977 ms |

The complete staging windows count 5,119 pitch matches in 7,676 native frames and 473 in 947 mixed frames. In the latter, 460 submissions retained a layer. The 587 delayed pairs total 2,775,640 µs from readiness to observed retirement. Each had two preceding consecutive video pairs in the same segment. All 947 pairs used mask 6 with 715 visible output rows. Pitches and available space must still be checked per frame. Median draw time rose from 0.585 to 0.607 ms for native and 0.669 to 0.686 ms for video. Horizontal intervals spanning at least three refreshes numbered 14/327 versus 14/406 in 17. The workloads differ.

All eight CPUs were active. GPU samples ranged from 160 to 1,100 MHz. All 319 writer waits completed. Of 295 uniquely matched single-layer reads, 254 overlapped slow GPU fences for a summed 1,740,513 µs. In 125 producer intervals the longest sleep fell inside a reuse wait on that thread, totaling 1,216,744 µs. The 480 slow display fences had p95 of 18.092 ms overall and 18.072 ms inside GPU waits. The 109 contended GPU admissions had p95 of 19.125 ms with zero failures. GPU execution and notification delay remain unresolved within these measurements.

Of 1,127 moving single-contact intervals, 42 spanned at least three refreshes. The longest stage was before Begin in 20, copy end to CTL observation in 15, Begin to submission in six and submission to readiness in one. For all 20 pre-Begin cases, a move arrived after the previous latch and the submitter woke the Begin thread 27–67 µs before Begin. No submitter reuse wait overlapped that interval. Its own longest sleep ended with the same unidentified waker across these samples, with 3–12 wakes per interval. In 14 of the 15 late CTL observations, the next frame became ready just 2–6 µs earlier. The presenter polls on either side of fences, so this timestamp can include time spent away from the CTL register.

Five-finger return, both CPU frequency restores, WLAN shutdown, Data flush and UFS restoration were captured. All 216,294 asynchronous UFS operations completed with zero failures. The speaker exit still reported phase 15, code 15 and safe=0. Android A restarted before the final boot log arrived, the runner exited with status 1 and pstore was unavailable. No panic, GPU fault or crash marker appeared in the captured windows. The final loader handshake and complete hardware teardown remain unverified.

### PLQ110 interactive-19

#### Video reader lifetime

In 18 the presenter waited for both primary buffers to become safe to alternate before staging any part of a mixed pair. The live UI and the submitted UI occupy A and B. Their two NV12 sources use separate halves of the 14 MiB auxiliary mapping. For a 1,280-byte pitch and 716 fetch rows, Y and UV together need 1,374,720 bytes per frame. Each half can hold two such images.

After all source fences pass, the presenter checks for two consecutive video pairs and a compatible incoming pair. If CTL is still pending, it stages Y and UV in the unused 3.5 MiB bank of the live half and releases that layer's read reservation. UI copying still waits for retirement. The UI reader protects its owner even if layers alias. A retained layer is read afresh. No extra scanout allocation or additional CTL submission is needed. Full-width equal-pitch copies can span intermediate row padding. Crops, differing pitches and final pixels retain row bounds. Odd luma and short chroma tails come from the original source.

The programmed pair carries its auxiliary offset through watchdog replay, capture and loader handback. Failed retirement leaves both active fetches intact and releases outstanding readers exactly once. The next attempt revalidates and stages fresh content. RGB transitions, larger planes, missing explicit rectangles and incompatible geometry use the existing retirement path. Normal presentation and filtered idle redraw now select buffer address, history and pitch together. This corrects the stale 5,088/5,120-byte stride when idle redraw changes slots.

#### Producer and measurements

In 1,995 of 8,794 consecutive timed admissions within continuous segments of 18, the new queue timestamp preceded the previous frame's done timestamp. The presenter was already working. SwapEnd now wakes the presenter on the empty-to-nonempty transition under the queue lock. Empty slots receive one private 1,132-byte request copy. Replacing an unstarted frame still requires a separate snapshot until every layer reference has been acquired. The ring depth remains two.

The source timing span now includes the gap between the early NV12 read and the UI read. Draw time sums the two drawing passes. The worker breakdown describes the UI pass for these pairs. Read `dpu.early_video` for the number of complete records and the copy, reader release and release-to-UI timings. The last interval includes scheduling and CTL observation. Compare final frame intervals and submission stalls as well as source start times. The 587 prior delays provide an opportunity count only.

Under full profiling, `producer-blocks.csv` now distinguishes the longest sleep's waker from the final wake before each slow producer checkpoint. The suffix records both classes, the final waker ID and its wake timestamp. Classes identify interrupt context, a thread in a user task, a kernel thread-call worker or another kernel thread. Wake-to-checkpoint time includes scheduling and execution. Earlier captures leave the extra columns empty. Begin-only CPU accounting is skipped at submission.

#### Offline verification for 23G90

From the kernel root in WSL, `python3 devices/ace6/gpu/direct-metal/build-kernel.py out/interactive-19 --full-performance --wifi-source .` compiled 81/81 units and linked the kernel. The link manifest includes the framebuffer, scheduler and the existing PLQ110 ath12k object (SHA-256 `42110ff8d99182db4f786dfed161ea0583f71786dafd088a70b862156b240651`).

GCC and Clang passed DPU, scheduling, GPU admission and 576 row cases with ASan and UBSan. The DPU tests exercise both auxiliary banks, immediate source overwrite, live and submitted buffer isolation, timeout and retry, register replay, sampling, handback, queue rejection and wake counts. Layer retention, 2,688 compositor cases, 11,616 scaling cases, CPU, VSync, GPU speed and 55 parser tests passed. Replaying the archived 18 data reproduced the prior fields for 3,498 producer samples, 319 reuse waits and 27 staging windows.

#### Device verification on 23G90 System03

The PLQ110 ran top-level `f543b8c9`, kernel `e8215885` and userland `b56e414c`. Only the kernel entry changed from 18. The resident XNUP SHA-256 was `cd73080f1655bc65be0be1952cde57fc95dfb129c28490260f59841491153d9f`. Boot transfer verified 42,057,728 bytes and USB verified 65,536 bytes each way. There were 459 snapshots with 11 discontinuities, five during startup and six around 69–71 s. Compare adjacent events within uninterrupted segments. Reproduce the standard reports locally with `python -B devices/ace6/gpu/direct-metal/performance.py ios26-work/ace6-23g90-resident/interactive-19-device-test`.

The trace has 7,849 frame records and 7,846 matched admissions at depth two. In 23 completed counter windows covering 7,891 frames, 16 full arrivals replaced 16 queued frames and zero losses were reported. Window counters and recovered frame records have different capture boundaries. There were zero CTL timeouts and zero refresh-resume errors. The submit-to-queue median was 5 µs and p95 was 13 µs, versus 6 and 13 µs in 18. The trace does not count wakeups avoided.

| Mixed video measurement | 18 | 19 |
| --- | ---: | ---: |
| Observed latches / hardware pairs | 947 / 947 | 1,539 / 1,539 |
| Prior CTL observed ≥200 µs after ready and before first read | 587 | 0 |
| Ready to first source read p95 | 7.149 ms | 0.007 ms |
| Drawing p95 | 1.977 ms | 1.815 ms |
| Ready to presenter done p95 | 8.748 ms | 7.863 ms |
| Ready to observed latch p95 | 16.039 ms | 15.244 ms |
| Observed latch interval p95 | 32.363 ms | 35.683 ms |

**Video reader lifetime passed the trace checks.** All 614 early staging records fit the following order within a single capture segment. Readiness preceded the NV12 copy, release preceded the prior CTL observation, UI preparation followed that observation, and presenter completion preceded the new latch observation. Of these, 600 had a prior CTL observation at least 200 µs after readiness. The NV12 copy took 67 µs median and 135 µs p95. Release led UI work by 2.540 ms median and 7.125 ms p95. This measures the earlier end of a read reservation. Actual producer savings depend on contention. The first read now covers just the video plane in these frames. The UI still waits for a safe slot.

The DPU switched between 0x30000 and 0x30003 three times in each direction. VIG pitch read back as 0x05000500 for NV12 and DMA alternated between 5,088 and 5,120 bytes. There were 814 partial hardware video updates and 77 software video pairs. All 77 software pairs had observed latches. Native helper observations covered 6,229 of 6,233 frames. Native draw p95 rose from 1.605 to 1.699 ms. Independent RGB layers, the idle redraw stride change, panel quality, exact bank addresses and power still need separate evidence. Content and gestures differed between runs.

#### Remaining producer stalls

Of 749 single-contact movement intervals, 55 spanned at least three refreshes. The longest stages were before Begin in 25, Begin to submission in 15, copy to observed latch in 14 and submission to readiness in one. In ten of the 14 late observations, the presenter sampled CTL within 10 µs after the next frame became ready. Of the 15 Begin-to-submission cases, eight used DPU video, five software video and two native helper frames.

Horizontal motion had 17/228 long intervals versus 14/327 in 18. In 15 of the 17, the longest stage preceded Begin on a native frame. Each Begin thread slept once and the submitter woke it 18–61 µs before Begin. The submitter's longest sleep ended earlier, with the same kernel thread-call worker as waker in all 15. Durations fell within 60 µs of one, two, three or four periods at 120 Hz (11, 1, 2 and 1 samples respectively). Ten final submitter wakes came from a thread-call worker and five from a user task. All five user-task wakes occurred after the Begin thread had already been woken. No recorded submitter reuse wait overlapped the interval from previous latch to Begin wake. The worker class does not identify the callback. Trace its scheduling and deadline relative to the producer before changing frame pacing.

All 3,322 slow producer records included both wake classes. The 337 GPU writer waits completed without failure. Of 316 unique single-layer read matches, 284 overlapped slow display fences for 2,148,444 µs in total. The longest sleep fell inside a same-thread reuse wait in 139 intervals, totaling 1,390,620 µs. The 414 slow display fences had p95 of 18.743 ms including 18.736 ms p95 in GPU waits. The 106 contended GPU admissions had p95 of 14.640 ms and zero failures. Execution and notification delay remain combined. All eight CPUs participated, GPU samples covered 160–1,100 MHz with a 67.9 °C sampled maximum and IFPC confirmed. The final touch counter reported 3,072 successful reports and zero rejected.

#### Return and evidence limits

The five-finger 1,500 ms marker, both CPU frequency restores, station and ath12k stop, Data push/commit/flush success and UFS restoration were captured. All 194,323 asynchronous UFS requests completed with zero failures. Two amplifier power-off messages were captured. Speaker exit still reported phase 15, code 15 and safe=0. Android completed boot on slot A before the runner recovered the final RAM boot log. The runner exited with status 1 and the reserved console remained unavailable on retry. Final GPU retirement and complete teardown remain unverified. Captured windows contained no panic, GPU fault or crash marker.

### PLQ110 interactive-20

#### Shared GPU work

Replaying the PLQ110 23G90 System03 captures with the updated performance.py found client waits overlapping 478 of 480 slow presenter fences in interactive-18 and 411 of 414 in interactive-19. Each matched display wait counts once. The parser pairs F and f for the same process and thread within one continuous snapshot segment. The ioctl duration includes taking the GPU lock. The overlap starts at the post-lock F entry and excludes the presenter's initial lock and final cache work. A preliminary 300 µs limit on lock acquisition missed 14 and 10 matches respectively. These counts describe concurrent demand. The captured logs cannot measure actual redundant EOP reads.

The A830 completion path reuses a hardware-observed EOP only for the exact timestamp in the same registered slot under the GPU lock. A pending timestamp, different target or expired 1 ms health window requires fresh sampling. Registration, unregister, timestamp wrap and recovery discard the observation. A slot isolated during HFI polling fails the check. The depth wait uses the same hardware sample to track progress. Queue admission checks slot health after its last possible sleep, and the caller retains the lock through publication. Asynchronous submission, display read reservations and CPU cache maintenance still apply.

With touch_lat enabled, gpu_completion counts hardware reads and cached completed-target reuses in completed reporting windows. A sampled EOP also proves completion of every older target in the same registered slot under the timestamp wrap ordering. Health and transport checks still run at their existing interval. For slow successful presenter waits that paused, display-fence-details.csv records CPU observations of pending and completed work, pause time including wakeup delay and GPU lock reacquisition. The first completed observation is an upper bound on completion time. These observations alone cannot separate GPU execution from interrupt delivery.

#### Display work and producer handoff

The 19 capture contained 77 software video pairs. Their draw time was 2.729 ms at p50 and 5.718 ms at p95, compared with 0.613 and 1.815 ms for hardware pairs. Detailed input rectangles were unavailable. Both normal and early staging now accept inset NV12 under a full BGRA layer when the destination crosses the mixer split and the source lands exactly on a UV pair. Each VIG receives its own source and output rectangle with a common QSEED ratio. Other rectangles keep the software sampler. The blend_dpu window reports inset_video_frames. Check seam quality, margins, capture and return on the panel before attributing savings to this path.

Software composition batches contiguous background rows. The last row helper wakes the presenter only when it is waiting under the same lock. Both hash and draw jobs still require all helpers to finish before releasing their sources.

In 19, the longest submitter sleep for 15 horizontal stalls before Begin ended on the same thread-call worker. The full-performance build compares the active callback with the XNU kqueue and Mach timer callbacks in their original translation units. Producer records distinguish both timer classes, other thread calls and ordinary kernel threads for the longest and last wakes. callback_to_wake_us covers callback entry to the longest sleep's wake when the clocks are ordered. The worker's pending timestamp can use a different clock. The actual callback and the cause of the missed periods still need device evidence.

#### Offline verification

From the kernel root in WSL, `python3 devices/ace6/gpu/direct-metal/build-kernel.py out/interactive-20 --full-performance --wifi-source .` compiled 84/84 units and linked the 23G90 kernel. The link manifest selects the three timer profiling objects once each and the same PLQ110 ath12k object as 19. The kernel SHA-256 is `d9a0a51334841745ddcf5e4c7442bf3023bd555389848c0f09b9d9cae838969d`.

GCC and Clang passed test-gpu-fence.py, test-gpu-submit.py, test-schedule.py, test-dpu.py and test-rows.py. The tests cover completion and fault handling, pause and relock accounting, queue handoff, timer classification, asymmetric splits, invalid seams, bank reuse, capture and both orders of worker completion. Host coverage also included 576 row jobs, 2,688 video cases, 11,616 scaling cases, CPU, GPU speed, VSync, touch and 59 parser tests. Historical replay retained 3,498 and 3,322 producer records respectively. Device performance, visual quality, power and shutdown remain pending for this round.
#### Device evidence and remaining acceptance on 23G90 System03

The interactive-20 kernel binary was verified against the WSL build by SHA-256 d9a0a51334841745ddcf5e4c7442bf3023bd555389848c0f09b9d9cae838969d. Mach-O inspection reports entry 0xfffffff0075584a8 and five fixup segments. The resident root, stage1, auxiliary image and identity were reused from interactive-19. Kernel, root, identity and resident-resource hashes matched their source artifacts. The XNUP manifest records the actual kernel and component revisions. Its diagnostic command line explicitly enables ace6_direct_capture=1.

The first run used the obsolete software-desktop capture argument. The current direct-metal kernel registers its capture lock only when ace6_direct_capture is nonzero, so the firmware correctly replied no desktop frame available and the runner could not request its normal active return. That run is not visual acceptance evidence. A host preflight now rejects Direct Metal frame capture when the required boot argument is absent or duplicated. Its 15 host regression tests pass.

With the correct argument, runtime USB verified 65,536 bytes in both directions and the device reached all 23 GPU batch stages. The 120-second mixed-or-unlabeled window contains 421 console snapshots, 5,235 swaps and 77 framebuffer samples with 71 distinct RGB565 samples. Captured thumbnails show lock-screen, SpringBoard and application content. This verifies frame transport and changing output. The samples are 64 by 140 and do not establish full-resolution image quality. The runner acknowledged oem stop and Android completed on slot A, but it timed out before collecting the final UEFI RAM boot log. The window did not contain a kernel panic, GPU fault, assertion or SpringBoard/backboardd crash record.

The timing failure came from the host deadline. With loader_return_after=0, the runner previously imposed a 150-second total deadline regardless of a host stop sent at 120 seconds. Thirty seconds was insufficient for return and final-log collection. runtime_capture_plan now extends the default deadline to at least 90 seconds after --active-return-after. An explicit --return-timeout still supplies the requested deadline. A second on-device run is checking final-log retrieval with this change.

The captured DPU path reported 5,060 helper frames, queue depth two for 5,050 samples, 1,874 preparations while a prior update was pending, zero timeouts and zero refresh failures. No DPU multi-layer blend or inset video frame occurred in this workload. The run therefore does not exercise the new video inset path. Across 18 completion windows the GPU reported 202,025 hardware EOP reads and 14,764 exact-target reuse hits before the follow-up watermark change. The parser recorded 357 paused display-fence waits with zero failures. GPU wait p95 was 20.034 ms, lock acquisition p95 0.266 ms and cache work p95 0.008 ms. CPU-observed pause p95 was 18.671 ms and lock reacquisition p95 1.428 ms.

The mixed motion data contains 41 horizontal and 19 vertical contacts. Horizontal movement has 14 intervals at or above 25 ms, with 15 of 30 matched long pre-Begin frames attributed to before_begin. The matched producer thread blocked for a median 33.259 ms and p95 67.151 ms before Begin. Its runnable wait p95 was 0.036 ms and running time p95 0.056 ms. This points to time spent blocked before the presenter begins, rather than CPU run-queue delay for these matched frames. It does not identify the wakeup owner for every interval. Mach timer classification remains available in the producer records for follow-up correlation.

The capture also records 13 DPU staging windows, all native, and 5,060 helper draw samples. Whole-window counters include idle and startup activity. They are workload evidence and cannot establish a performance gain against interactive-19 because the scene plan and capture windows differ.

The second run acknowledged the host stop at 75.7 seconds and returned Android on slot A at 106.7 seconds from boot. The new host deadline allowed this return without timeout. The normal final UEFI RAM log was still unavailable, so the runner reports runtime logs only and leaves reset cause and teardown unverified. This acceptance boundary remains open for interactive-21.

The logs, frame samples and generated CSV files remain in the untracked local directories ios26-work/ace6-23g90-resident/interactive-20-device-test-direct-capture and ios26-work/ace6-23g90-resident/interactive-20-device-test-return-deadline.

#### interactive-20 follow-up optimization

The 120-second run recorded 14,764 cached completions across 202,025 hardware EOP reads. The fence trace and historical interactive-18/19 analysis show presenter and client waits commonly observe the same registered context. A single hardware EOP sample is a monotonic completion watermark for that context. The completion check now uses it when the sampled EOP equals or has passed the requested target, with the existing serial timestamp comparison. It retains the one-millisecond health interval, context-state checks, HFI checks, queue validation, and cache invalidation on registration, unregister, wrap and recovery. This removes a redundant register read when a later waiter asks for an already completed older fence within the healthy window. Host fence and submission suites passed with Clang and GCC, including wrap, fault, isolation and recovery cases. The full interactive-21 kernel candidate compiled and ran on the device. Its fence counter and remaining acceptance boundaries are recorded below.

#### interactive-21 device acceptance

The device ran kernel SHA-256 4eb89608906f4eb21be31a09d724ca99751987b3b167b7fa917027741e0f4bbe in XNUP SHA-256 2466488c689bd36ce3ac4d55da76b5df2e9bad60be511988dde60a83f9ee37fe. The System03 root, stage1, auxiliary and identity were reused. Runtime USB verified 65,536 bytes in both directions. GPU stage 0 was observed and stages 1 through 23 completed. The 90-second mixed-or-unlabeled window contains 303 console snapshots, 5,066 swaps and 69 framebuffer samples with 64 distinct RGB565 samples. Captured samples include lock screen, SpringBoard and application content at 64 by 140 pixels. They verify changing frame output and transport with limited image detail.

The candidate reported 44,469 cached EOP completions and 201,914 hardware EOP reads across 14 windows. These counts confirm the new watermark path ran. The interactive-20 comparison had a different workload and sampling duration, so the counters do not establish a causal performance gain. The display path recorded 4,938 helper frames, queue depth two in 4,936 samples, 1,759 preparations while a prior update was pending, zero timeouts and zero refresh failures. It recorded no DPU multi-layer blend and no inset video frame.

The mixed input window recorded 61 horizontal and 24 vertical contacts. Six horizontal intervals and two vertical intervals reached 25 ms, with no horizontal interval reaching 50 ms. The 13 matched long pre-Begin frames had blocked p95 66.797 ms, runnable wait p95 0.033 ms and running p95 0.059 ms. Eight other long frames were attributed to copy-to-latch. This workload does not establish DPU multi-layer behavior or compare performance gains with interactive-20.

The host acknowledged the stop at 90.6 seconds and Android completed boot on slot A at 121.7 seconds from XNU start. The final UEFI RAM console snapshot remained unavailable. The runner reports runtime logs only with reset cause and complete teardown unverified. The test did not record a kernel panic, GPU fault, assertion or SpringBoard/backboardd crash. Raw logs, sampled frames and generated CSV files remain in the untracked local directory ios26-work/ace6-23g90-resident/interactive-21-device-test.
