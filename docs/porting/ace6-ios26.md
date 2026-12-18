# 一加 Ace 6 的 iOS 26 RAM 启动

## 当前 Direct Metal 候选

已暂停图标资源专项修复。新 [PLQ110 只读 UFS 探测包](../../devices/ace6/ufs/README.md) 位于 `desktop-expanded-direct-metal-ufs-scan-01`，沿用第十二轮系统卷和图形库，新增 `ace6_ufs_ro=1`。XNUP 的 SHA-256 为 `08c68b63418a8aa3b5557f93ae1f407d140f8375c152aac3106f897cf6dd89a0`。42 个编译单元、36 组模拟 UFS 测试、9 项日志分析、11 项返回测试和 6 个文件的校验均通过。没有真机 UFS 结果。现有分区记录没有独立的 darwin，暂未释放系统卷常驻内存。

`profile-12` 配套 `system-02`，已在 PLQ110 真机进入桌面并验证八核负载、双簇调频及主动返回 Android。`profile-11` 配套 `system-01`，保留作同平台性能对照。性能记录与校验摘要见文末。[Direct Metal 构建入口](../../devices/ace6/gpu/direct-metal/README.md)

以上目录都在 `ios26-work/ace6-23g90-resident/` 下，目录名前缀为 `desktop-expanded-direct-metal-`。历史 `profile-01` 到 `profile-10` 已清理重复的启动包与辅助卷，保留清单和真机记录。

## 已验证的早期桌面候选

2026-12-12，12 GB 版 PLQ110 在 8.75 GiB 连续 RAM 窗口下启动了 23G90 桌面。当前通过实体键和音量条验证的真机候选位于 `ios26-work/ace6-23g90-resident/desktop-expanded-audio-route/`，使用该目录内的系统卷。较早的 `desktop-expanded-async-off/` 完成了两次脚本上滑并处理了 371 帧物理触控，最终画面停在「设置 → 关于本机」。原配置 `desktop-expanded-pool3g/` 在冷启动复测中复现了上滑后的合成器崩溃。已移除它们依赖的 `desktop-touch-01/system-23g90.apfs`，二者仅供历史对照。v126 的 `desktop-expanded-a830-keyboard-01/` 使用 `desktop-expanded-audio-route/` 的系统卷，两处均保留。镜像包含本机设备信息，供本机测试使用。

| 参数 | 真机测试值 |
| --- | --- |
| 内核 | 标准 38 位 VA，arm64e，`cpus=8`，`ufs=0` |
| 系统卷 | `md0`，4,638,081,024 字节，`rdres=114738000` |
| 内存 | `vm_compression_limit=196608 kern.compressor_pool_multiplier=4` |
| 桌面 | `touchscreen=1 gpu=0 caenv=CA_DISABLE_BACKDROP_CACHE=1 caenv=CA_DISABLE_ASYNCHRONOUS=1` |
| 按键和音量 | `buttons=1`，`audiomxd` 和 `HakiosAudio.driver` |
| 验证窗口 | 内核计时 120 秒，主机等待 USB 150 秒。系统卷上传另计 |

在 WSL 的 `hakios/` 下，使用 `bash ios26-work/build-kernel-ace6.sh` 构建标准内核。固件和桌面构建都指定 `ACE6_RAM_PROFILE=expanded`。复测两次上滑时指定 `TAP_SCRIPT`，日常触控测试可以省略它。构建合成器对照时用 `CA_EXTRA_ENV` 传入空格分隔的 `CA_` 环境变量，例如 `CA_EXTRA_ENV=CA_DISABLE_ASYNCHRONOUS=1`。

```sh
ACE6_RAM_PROFILE=expanded bash ios26-work/build-firmware-ace6.sh
ACE6_RAM_PROFILE=expanded APFS_WORKERS=3 \
  CA_EXTRA_ENV=CA_DISABLE_ASYNCHRONOUS=1 \
  TAP_SCRIPT="$PWD/ios26-work/ace6-23g90-resident/desktop-touch-01-taps.txt" \
  bash devices/ace6/build-23g90-resident.sh ios26-work/ace6-23g90-resident/desktop-expanded-rebuild
```

## 版本基线

| 层 | 固定版本 | 工作区位置 |
| --- | --- | --- |
| HakiOS 官方底座 | 默认分支 `common`，2026-12-11 的 `f6255b626910bede2f147b91f763af359119fd9f` | `../references/HakiOS-common/` |
| Apple 开源 XNU | `xnu-12377.121.6`，提交 `ac9718fb1af618d5ce8678d0dc6e8a58f252216f` | `xnu-src/xnu-12377.121.6/` |
| 用户态首个验证目标 | iOS **26.6.2 (23G90)**，iPhone 17 Pro `iPhone18,1` / `v53ap`，`arm64e` | `ios26-work/inputs/` |
| Apple 开源依赖候选 | `AvailabilityVersions-157.2`、`libdispatch-1542.100.32`、`libpthread-539.100.4` | `ios26-work/deps/src/` |

各源码提交见 [ios26.json](../../devices/ace6/ios26.json)。`26.6.2 / 23G90 / iPhone18,1` 取自同为 SM8750 的 dada 启动配方，适合作为第一个可对照的 arm64e 用户态。Apple 在 2026-11-09 已发布 iOS 26.7.3。Ace 6 先验证 23G90，再把更新的 build 作为独立变量验证。参考 [dada 启动配方](https://github.com/superboyyy/hakios-arm64e-dada/blob/f1ae906fcc43ba8f763663257724ba938fb820ab/base/tools/dada-ios.sh)、[Apple 开发者发布记录](https://developer.apple.com/news/releases/)和 [Apple 安全更新](https://support.apple.com/en-us/100100)。

Apple CDN 上的 23G90 恢复包 ZIP 目录及 `BuildManifest.plist` 已通过按范围读取确认。`v53ap` 的完整恢复身份包含 `KernelCache`、`DeviceTree`、`OS` 和两组 Cryptex 输入。完整包大小为 `11518964040` 字节，CDN 公布的 SHA-256 为 `0ca5a8e383df508b464951410e9e8d627ead8454e47b57c21d06a27d0d04598c`。

在 `hakios/` 下运行预检。Windows 可直接用 `python`，Linux、macOS 或 WSL 用 `python3`。

```sh
python3 tools/ios26-preflight.py --source-only
make ios26-check IPSW="/path/to/iPhone18,1_26.6.2_23G90_Restore.ipsw"
make ios26-check IPSW="/path/to/iPhone18,1_26.6.2_23G90_Restore.ipsw" IOS26_SDK="$(xcrun --sdk iphoneos --show-sdk-path)"
```

省略 `IPSW` 时从 `ios26-work/inputs/` 读取。预检检查工作树、源码提交和版本元数据，并确认 manifest 引用的组件存在于 ZIP 中。构建与真机验收单独进行。macOS 构建候选为 Xcode 26.6，自带 iPhoneOS 26.5 SDK。参考 [Xcode SDK 支持表](https://developer.apple.com/xcode/system-requirements/)。

## 官方同步和社区参考

本地 `hakios/` 的 iOS 16 修改基于官方 `main` 的 `63fc2b4633bac3af8e57dadab9f5a8d4cb940438`。已抓取 `origin/common`，并在 `../references/HakiOS-common/` 检出。两分支快照相差 1,758 个文件。`common` 的板级描述、分层内核补丁、loader 和产品打包应作为新移植入口。原 iOS 16 补丁对纯 Apple 源码的 `git apply --check` 在 82 个文件段中拒绝 42 个，dada 的 210 个文件段可在同一源码上通过检查。`common` 的公开内核构建说明仍以 `arm64` 为主，Ace 6 的原生 `arm64e` 支持需要单独移植和验证。参考 [HakiOS 迁移说明](https://github.com/oosexgang/hakios-xnu-kernel/blob/f6255b626910bede2f147b91f763af359119fd9f/Documentation/migrating.md)及 [其内核说明](https://github.com/oosexgang/hakios-xnu-kernel/blob/f6255b626910bede2f147b91f763af359119fd9f/kernel/README.md)。

已用 `common` 的 `kernel/assemble.sh --from` 从本地 Apple 源码组装独立的 `ios26-work/xnu-12377-hakios/`。`upstream` 指向锁定的 Apple 提交，`assembled` 的 Git tree 为 `ce161866e3bfeefea0463fbddcaf26d2d6450f47`，共新增或修改 316 个文件。此目录用于继续内核移植和构建，源码预检使用未打补丁的 Apple 检出。

| 子系统 | 参考及移植边界 |
| --- | --- |
| 启动、CPU 和用户态 ABI | 以 `common` 的 `arch/arm64/boot/`、`arch/arm64/kernel/` 和 `darwin/` 为入口，对照 [dada](https://github.com/superboyyy/hakios-arm64e-dada/tree/f1ae906fcc43ba8f763663257724ba938fb820ab) 的 arm64e 内核与同版本用户态。先验单核 PAC、页表和回退交接，再验八核 PSCI、GICv3、计时和退出。 |
| 板级描述、显示、触控及 USB | 以本机 `devices/ace6/` 下的实测配置与 V66 为基线。用同机型 [UniXNU-ace6](https://github.com/xiaoan919/UniXNU-ace6/tree/8de1723e196dffaaf050fe6ef55bc8c1d1d37b48) 交叉核对 DTS、GPIO、S3910 和 UFS。其公开状态主要为静态验证，设备寄存器、内存窗口和时序仍以 PLQ110 测量为准。 |
| Adreno 830、Mesa 与 Metal | Ace 6 的板级资源、固件和退出顺序来自本机 V271。借鉴 [OnePlus 13T Adreno830](https://github.com/Shad0w23333/Adreno830/tree/1a1321056ffc5428ae925f4680093718b46ca7c2) 的 GMU、CP、IRQ、SMMU 与回收，并对照 dada 的 arm64e Turnip/Metal 构建和 [xuanwu](https://github.com/hchyhchyxh/hakios-arm64e-xuanwu/tree/45fec237ffc005188432fd00e3b89611564b1d27) 的 iOS 26 ABI 调查。先验软件显示及返回 Android，再验 GPU 提交、呈现、退出和 compositor 稳定性。 |
| 电源、音频和网络 | 沿用 Ace 6 的 SN28Z729、TSENS、ADSP/GLINK 和 USB 真机证据。用 [K90 annibale](https://github.com/iola1999/hackios-xnu-kernel/tree/f29b768341a4a2c121ba28f07b81d075ef720b8f) 对照 XNU 12377 的构建和 ath12k/MHI 结构。外设型号、固件、校准及寄存器由 Ace 6 的板级数据确定。 |

## 从新工作树撤出旧依赖

| 旧组件 | iOS 26 处理 |
| --- | --- |
| `xnu/`、`xnu-build.sh`、`xnu-env.sh` | `common` 采用 `kernel/assemble.sh`、`kernel/build.sh` 和板级目录。移植 Ace 6 的独有代码和已验证的约定。 |
| `sysimage/unpack.sh`、`20F66` 的 APFS/Cryptex/dyld 提取配置 | `common` 已移除旧 `sysimage/`。在 `ios26-work/` 内按 23G90 的 manifest 准备新版镜像输入及输出。 |
| `prebuilt/`、`tools/m2v/` 中的 iOS 16 补丁与 `_MTLDevice` 布局假设 | `common` 已移除这些路径。以 23G90 的二进制元数据重新核对 IOKit 和 Metal ABI，从源码构建 arm64e 插件。 |
| Theos `iPhoneOS16.5.sdk`、旧宿主包装器、`xnu-deps/` 内的旧库 | 正式构建候选使用独立的 iPhoneOS 26 SDK 和针对 XNU 12377 的依赖配方。`common` 的 Linux 构建当前仍默认寻找 16.5 SDK 并复用旧依赖提交。上表的新依赖仅验证了源码提交，须在新版配方中先导出头文件，再重编 Firehose 和 pthread 内核库。 |

保留原 iOS 16 树、20F66 本机输入、V66 回退和 V271 记录。旧 SDK、工具与产物的物理清理放在 Ace 6 的 iOS 26 RAM 启动、触控/按键、日志回传及返回 Android 全部通过，并确认回退所需文件后执行。

## 首轮 RAM 启动候选

移植源码位于 `ios26-work/common-ace6/` 的 `ace6-23g90` 分支，提交为 `ca5b639`。内核由 UniXNU 工具链中的 Clang 24 和 cctools `ld64-956.6` 在 WSL 原生文件系统上构建。Clang 通过了内核模式的 `__ptrauth` 语法检查。iPhoneOS 26.5 SDK 位于 `/root/hakios26-sdk/iPhoneOS26.5.sdk`，使用带 TAPI 的 `ld64-951.9` 额外验证了 arm64e 程序可以链接 SDK 的 `libSystem.tbd`。

完整 23G90 IPSW 位于 `ios26-work/inputs/`。解包目录为 WSL 的 `/root/hakios26-23g90`，包括 `rootfs/`、`cryptex/os/`、`cryptex/app/`、`var.skel` 以及 `DeviceTree.bin`。当前 64 MiB XNUP 传输区用于 4 MiB 最小 APFS 根。完整 23G90 用户态需要独立的 RAM 根装载路径。

在 WSL 中进入 `hakios/ios26-work/`，运行以下命令重建内核与 XNUP。第一阶段固件可用 `build-firmware-ace6.sh` 重建，随后用 `devices/ace6/package-stage1.py` 的 `usb-ram-root` 模式打包到新路径。

```sh
bash build-kernel-ace6.sh
bash package-ramboot-ace6.sh
(cd ace6-23g90-ramboot && sha256sum -c SHA256SUMS)
```

交付目录 `ios26-work/ace6-23g90-ramboot/` 包含两份同一轮测试的文件。

| 文件 | 用途 |
| --- | --- |
| `ace6-stage1-ramboot.img` | 用已解锁的 Ace 6 bootloader 临时启动 UEFI USB 服务 |
| `ace6-23g90.xnup` | 通过该服务装载的 arm64e 内核、项目自有 PID 1、v53ap identity 和启动参数 |
| `ace6-stage1-ramboot.json`、`ace6-23g90.xnup.json`、`SHA256SUMS` | 镜像结构、内核入口、PAC 修复段和文件校验结果 |

首轮参数为单核、`rd=md0`、`ufs=0`、关闭按键和触控，以及 `loader_return_after=30`。同一内核和最小根已在 QEMU `virt` 上挂载 `md0`、启动 PID 1、执行带 PAC 的间接调用，并定时返回 16,995 字节内核日志。记录保存在 `ace6-23g90-ramboot/qemu-smoke.log`。

真机测试时确认产品为 `sun`、bootloader 已解锁且处于 bootloader fastboot。用 `fastboot boot` 临时启动第一阶段，等待 USB 服务报告 `ace6-23g90-ramboot`，再用 `fastboot stage` 传输 XNUP。用 `fastboot get_staged` 回读并核对 SHA-256 后，执行 `fastboot oem run`。USB 返回后用 `fastboot oem log` 和 `fastboot get_staged` 取回日志。`boot-state: Success` 是 EFI 加载器的返回状态。启动结果按日志中的 CPU 数、PID 1、PAC、退出原因和 panic 标记判定。

2026-12-12 的单核真机日志报告 GICv3 和 CPU 0 虚拟定时器，随后记录 `ram-init: entered /sbin/launchd`、`ram-init: PID 1 returned from an authenticated call` 与 `loader_return_after expired`。USB 在启动命令获接受后 30.818 秒重新枚举，取回 18,744 字节，其中 17,022 字节为内核日志。手动重启后，ADB 报告 Android 已开机，槽位为 `a`。记录位于 `ace6-23g90-ramboot/hardware-20261212-000548/`。

V66 回退使用 `build-env/artifacts/v66/ace6-stage1-ramboot.img`、`build-env/artifacts/full-loader-v66/payload.xnup` 以及 `build-env/artifacts/adsp-firmware-v56/system-with-adsp.bin`。第一阶段镜像与原真机记录的 SHA-256 一致。两份传输文件已从原始输入恢复，SHA-256 与 V66 记录一致，系统传输文件也通过了原 CRC32 校验。从设备重启后的 bootloader 进入原 V66 流程。

## 多核 RAM 启动

Ace 6 的八个 MPIDR 依次为 `0x0`、`0x100`、`0x200`、`0x300`、`0x400`、`0x500`、`0x10000`、`0x10100`，与 `device-info/memory-audit-v66/smp-layout-verification.json` 的设备树审计一致。加载器按板级表枚举核心，并在返回时通过 PSCI `AFFINITY_INFO` 检查副核是否关闭。

两核首次测试在 CPU 1 的 `pmap_clear_user_ttb` 触发 IB 返回地址认证 panic。固件返回 USB 并保留了现场。修正后的加载器在两种主核启动路径上都向副核入口发布并写回 PAC 初始化数据。复测中两核均加入调度器，GICv3 为两核分别配置虚拟定时器，PID 1 通过 PAC 探针，且内核按 30 秒定时返回。USB 在 30.976 秒重新枚举，取回 19,478 字节。记录位于 `ace6-23g90-ramboot-2cpu/pac-trampoline-fix/hardware-20261212-001715/`。

多核固件用 `getvar log-bytes` 报告返回缓冲区长度。取回日志后，执行 `fastboot -s ACE6RAM01 oem reboot` 可退出 RAM 固件并复位手机。两核复测已用 ADB 确认 Android 开机和槽位 `a`。`RAMBOOT_CPUS=2` 或 `RAMBOOT_CPUS=8` 会将 XNUP 打包到独立目录。先把对应的第一阶段镜像放到该目录，再运行 `package-ramboot-ace6.sh` 生成载荷和 `SHA256SUMS`。

八核候选沿用两核复测的固件、内核、最小 APFS 根及 identity，将 `cpus=2` 改为 `cpus=8`。XNU 报告八核均加入调度器，GICv3 为八核各配置一个 redistributor 和虚拟定时器 PPI 27，PID 1 通过 PAC 探针。定时退出时 PSCI 确认七个副核均已关闭。USB 在 30.987 秒重新枚举，31.141 秒时已取回 22,202 字节。USB 重启后 ADB 再次确认 Android 已开机，槽位为 `a`。记录位于 `ace6-23g90-ramboot-8cpu/hardware-20261212-001856/`。本轮的用户态为最小 APFS PID 1 探针，完整 23G90 用户态仍需接入 RAM 根装载路径。

6 GiB 版 Mu 固件的内层 `FVMAIN` 剩余 16 字节，8.75 GiB 扩容版剩余 1,552 字节。新增 DXE 代码前需要复核对应构建的固件卷容量。

## 23G90 用户态的独立 RAM 根

Ace 6 的 RAM 服务逐块接收 APFS 系统卷，再由 loader 将窗口起点加 `0x08000000` 处的常驻映像交给 XNU 的 `md0`。这在 6 GiB 固件上是 `0x908000000`，在 8.75 GiB 固件上是 `0x8C8000000`。XNUP 的 `rdres` 项声明根卷字节数，内联辅助 APFS 卷在 `md1`，由 stage0 挂载到 `/hakios`。桌面构建将根卷对齐到 16 KiB 并限制在 `0x138000000`（4.875 GiB），因此同一个系统卷能用于两种固件。`private/var` 使用 RAMFS，测试参数关闭 UFS。

在 WSL 的 `hakios/` 下，用原始 23G90 解包目录、iPhoneOS 26.5 SDK 和现有 Ace 6 arm64e 内核构建候选镜像。

```sh
APFS_WORKERS=3 bash devices/ace6/build-23g90-resident.sh \
  ios26-work/ace6-23g90-resident/desktop-exclave-rebuild
(cd ios26-work/ace6-23g90-resident/desktop-exclave-rebuild && sha256sum -c SHA256SUMS)
```

工作目录包含从 23G90 IPSW 解包的系统卷以及 OS、App 和 ExclaveOS Cryptex。由于 RAM 窗口限制，系统镜像按桌面启动筛选文件，裁剪部分语言、字体、摄像头、机器学习和 DriverKit 资源。保留原始 arm64e Apple `launchd`、`dyld`、`SpringBoard`、`backboardd` 及运行所需的 dyld 缓存文件，构建时无需 PAC strip。系统卷的 Preboot 目录承载 Cryptex，同时为缺少原生 Preboot 卷时 dyld 使用的系统缓存路径提供链接。

Windows 主机使用 `devices/ace6/test-resident-ramboot.py` 的 `--stage1`、`--root` 和 `--payload` 分别指定 `ace6-stage1-screen.img`、`system-23g90.apfs` 和 `ace6-23g90.xnup`。该脚本使用 512 MiB 分块验证 CRC32，核验 XNUP 回读，采集 USB 日志和可选的 `--screenshot`，然后重启并核对 Android 开机状态及初始槽位。设备操作限定为临时启动、RAM 传输和复位。

新桌面载荷默认在内核定时机制启动后 120 秒返回，可用 `RETURN_AFTER` 调整。主机默认在加载器接受运行命令后等待 USB 日志至多 150 秒，可用 `--return-timeout` 调整。早期卡死时内核定时机制可能尚未运行，主机超时只能结束等待，复位仍需要设备的 USB 接口或硬件按键响应。

独立 RAM 根的八核最小探针实测通过了 PID 1 的 PAC 调用和 30 秒 USB 回传。2026-12-12 首轮桌面候选的 4,299,866,112 字节根卷已全部回传 CRC，XNU 挂载 `md0` 并执行 Apple `launchd`。`libignition` 查找 Preboot 返回 25，dyld 无法加载共享缓存和 `libSystem.B.dylib`，PID 1 触发 panic。已取回 46,785 字节日志及 1272 × 2800 帧缓冲，手机重启后 ADB 确认 `sys.boot_completed=1`、槽位 `_a`。记录位于 `ace6-23g90-resident/hardware-desktop-01/`。

第二版候选位于 `ace6-23g90-resident/desktop-exclave/`，系统卷为 4,633,034,752 字节。宿主已校验四份产物的 SHA-256，并核对 XNUP 中的 `rdres`、辅助卷及 identity。测试载荷配置 300 秒返回，并用 `trace_open=launchd.darwin trace_open_path=dyld` 记录 PID 1 查找缓存的路径。2026-12-12 本次真机尝试在 Android 开机预检阶段停止，当时 Windows 未枚举手机，ADB 和 fastboot 均无设备。`hardware-desktop-02/host.txt` 记录了预检结果，本次尝试没有上传镜像。

`hardware-desktop-02-retry/` 记录了重新连接后的真机测试。系统卷通过分块 CRC，XNUP 通过 USB 回读校验，stage0 启动原版 `launchd.darwin`，SpringBoard 和 backboardd 显示锁屏。该候选关闭触控，用户报告锁屏与加载页反复切换。Jetsam 因 `vm-compressor-space-shortage` 终止 runningboardd 和 backboardd，后者的内存占用约 5.28 GiB。随后日志出现新的 SpringBoard 和 backboardd PID。定时返回时另有一次内核 IA 地址认证失败，位置在 XNU 的跨核回调路径。

跨核回调的认证使用编译器生成的函数指针判别值，与调用方的签名匹配。第一次修复探针在回调中调用 `printf`，触发中断屏蔽上下文的控制台断言。改用 `snprintf` 写入回传缓冲后，`ace6-23g90-ramboot-8cpu/xcall-pac-irq/hardware/` 的独立探针验证了八核调度、PID 1 PAC 调用和 CPU 0 到 CPU 1 的定时退出。PSCI 报告七个副核均关闭，USB 在启动命令后约 31 秒恢复，取回 22,410 字节日志。Android 在原槽 `_a` 启动。V66 的三份回退文件重新通过原 SHA-256 校验，原八核最小探针也通过各自的 `SHA256SUMS` 校验。

`desktop-touch-01/` 启用 S3910 和 backboardd 的 `libhakios26.dylib` HID 桥接。RAM 配置关闭详细用户态日志，撤除没有服务提供方的 `com.apple.libEDR.Notification` 注册，略过 ScreenTimeAgent 与 PerfPowerServices，并重新生成 launchd 缓存。`TAP_SCRIPT` 可将诊断手势写入辅助卷。该候选在 backboardd 输入服务启动后约 55 秒和 110 秒执行两次上滑。物理触控需结合 S3910 硬件计数与手机上的操作确认。

用户已确认物理触控可用。`hardware-desktop-touch-01/returned-log.txt` 记录了 S3910 的 541 帧，坏帧为 0。三次上滑均伴随不同 PID 的 backboardd 在 QuartzCore 中触发 `ogl-context.cpp:1186` 的 `push_surface` 断言并以 SIGABRT 退出。加载页之后回到锁屏与 backboardd、SpringBoard 的重启时间吻合。晚些时候同一轮测试还出现了 `vm-compressor-space-shortage`，当时 backboardd 的 footprint 为 `5585380KB`。

上滑候选日志没有 SpringBoard 的 dylib 加载记录，故原配置没有实际运行 SpringBoard 的 Setup 助理抑制逻辑。`desktop-expanded-flatten-reuse-off/` 使用原桌面系统卷、8.75 GiB 固件和 `caenv=CA_DISABLE_FLATTEN_SURFACE_REUSE=1` 打包了一变量诊断候选。五点物理内存检查与 PAC 通过，系统卷全部回传 CRC，随后 XNU 在 SpringBoard 启动前触发 `kmem_range_init` panic。内核报告 `hole 0x417fc000 < size 0x55555555332ac000`，本轮未到达 QuartzCore。

`desktop-touch-flatten-reuse-off/` 将同一 `caenv` 参数与之前成功启动到锁屏的 6 GiB 固件、23G90 系统卷组合。backboardd 确认读到 `CA_DISABLE_FLATTEN_SURFACE_REUSE=1`，但自动上滑仍三次触发相同的 `push_surface` 断言。锁屏最终可见，稍后 Jetsam 仍因 `vm-compressor-space-shortage` 处置内存，其中 backboardd footprint 为 `5512149KB`。日志和帧缓冲保存在 `hardware-desktop-touch-flatten-reuse-off/`。测试脚本在定时返回后重启 Android，确认 `sys.boot_completed=1`、槽位 `_a`。

`desktop-touch-springboard-fix/` 在保留原辅助卷文件与元数据的基础上，把已有 `libhakios26.dylib` 同时加入 SpringBoard 注入规则。后续 `hardware-desktop-touch-backdrop-cache-off/` 在 6 GiB 固件下曾显示桌面，第二次自动上滑时仍记录了 `push_surface` 断言和 backboardd 的 SIGABRT。

## 12 GB 机型的扩容窗口

这台 12 GB Ace 6 的 Android 报告 `MemTotal=11392676 kB`。`ACE6_RAM_PROFILE=expanded bash ios26-work/build-firmware-ace6.sh` 构建 8.75 GiB 固件，认领 `[0x8C0000000, 0xAF0000000)`。v38 和 v66 的设备树、Android `/proc/iomem` 及 UEFI 内存图均支持该范围。紧随其后的保留区从 `0xAF0808000` 开始。其余内存分布在离散物理区间，接入它们需要 XNU 的物理页分配器和 physmap 支持多段。默认固件仍使用此前的 6 GiB 窗口。

`ace6-23g90-ramboot-8cpu/expanded-875g/` 保存了扩容固件、打包记录和真机日志。真机通过五点独立物理地址回读校验，XNU 报告 `max_mem_actual=0x22ff00000`，八核均加入调度，PID 1 通过 PAC 调用。30 秒定时退出后，PSCI 确认七个副核关闭，USB 取回 22,467 字节日志。手机已恢复 Android，ADB 核验 `sys.boot_completed=1` 和 `ro.boot.slot_suffix=_a`。桌面测试复用原有 4,633,034,752 字节系统卷，把新增的 2.75 GiB 留给运行时使用。

`ACE6_LARGE_KERNEL_VA=1 bash ios26-work/build-kernel-ace6.sh` 编译了实验性的 42 位内核 VA 候选。该候选使用 8.75 GiB 固件及原 23G90 桌面系统卷。`hardware-desktop-touch-large-kva/host.txt` 记录了根卷 CRC 和 XNUP 回读校验成功，加载器接受运行命令。手机停在 `Starting the arm64e RAM Loader`，未显示启动动画，USB 日志回传超时。当前缺少内核入口之后的现场，故障位置尚未确认。手机随后重新进入 Android，ADB 确认槽位 `_a`。

`desktop-touch-large-kva-120s/` 保存了缩短计时后的桌面候选，尚未上机。随后用同一固件、大内存内核和 4 MiB 最小根运行 `checkpoint=999`，加载器在进入 XNU 前走返回路径自检。五点 RAM 检查、加载器 PAC 自检及返回路径均通过，USB 取回 2,142 字节。记录位于 `hardware-large-kva-loader-selftest/`。

大内存内核与标准 VA 内核分别使用同一 4 MiB 最小根、`cpus=1 bootcpu=1` 和入口检查点 `30` 实测。两轮均在副核启动路径记录相同的 PAC 探针故障，加载器等待 50 秒后通过 USB 返回，内核日志为空。该对照表明该入口检查点无法用于验证大内存配置。两轮都由脚本复位回 Android 槽位 `_a`，记录位于 `hardware-large-kva-kernel-entry/` 和 `hardware-standard-kva-kernel-entry-control/`。随后用标准 VA 完成了 8.75 GiB 的桌面验证，记录见下文。

### 加载器停顿与地址空间

原实验内核的 `common_start` 写入 `T1SZ=22`，加载器及副核入口仍按 `T1SZ=26` 签名和初始化。原构建还沿用了 `0xfffffff007004000` 链接地址，超出 XNU 大内存布局的内核上界。新实验构建把链接地址改为 `0xfffffe0007004000`，加载器同步使用 `0xfffffe0004000000` 虚拟基址和 `T1SZ=22`。独立构建目录为 `/root/hakios26-ace6-xnu-kva42`。

`ace6-23g90-ramboot-kva42/smp/qemu-smoke.log` 记录了修正后的 42 位候选在跳入内核后 33 秒仍未返回。同一 QEMU 配置下，`qemu-control.log` 中的标准内核通过 PID 1 PAC 并返回 16,933 字节。该平台的 `TCR_EL1.TG1` 选择 4 KiB 硬件页，`osfmk/arm64/start.s` 中的启动映射从 L1 开始，三级表可覆盖至多 39 位。42 位需要 L0 支持，桌面使用标准内核。XNU 向用户态报告的逻辑页大小为 16 KiB。

### 8.75 GiB 桌面验证

`osfmk/vm/vm_compressor.c` 在 iOS 上默认按 `max_mem` 预留压缩池地址空间。系统卷占用静态映射后，原配置中 `kmem_add_extra_claims` 的 `free_size -= total_claims` 会下溢。桌面扩容配置将压缩池预留调至 196,608 个 16 KiB 逻辑页（3 GiB），用倍率 4 设置压缩输入页上限。物理内存窗口仍为 `[0x8C0000000, 0xAF0000000)`，末尾 1 MiB 用于返回日志。

`hardware-desktop-expanded-pool3g/` 的真机日志显示 `memory 8959 MB, page size 16384, 8 cpu`。八核加入调度，PID 1 启动 Apple `launchd.darwin`，backboardd 和 SpringBoard 分别为 PID 33 和 30。两次脚本上滑执行完毕，S3910 记录 8 帧、0 坏帧。USB 在运行命令后约 121.5 秒返回，取回 868,599 字节日志及 1272 × 2800 桌面帧。七个副核已关闭，ADB 确认 Android 完成开机，槽位 `_a`。本轮日志未见 `push_surface`、桌面进程重启或 `vm-compressor-space-shortage`。仍有 `nearbyd` 的 UWB 断言和 `FinHealthXPCServices` 异常退出。

`hardware-desktop-expanded-pool3g-repeat/` 使用相同的固件、系统卷和 XNUP 冷启动。第一条脚本上滑后，日志还记录了物理触控事件，随后 backboardd 在 `ogl-context.cpp:1186` 的 `push_surface` 断言处以 SIGABRT 退出，PID 从 33 变为 347。SpringBoard 随后以 SIGKILL 退出，PID 从 30 变为 349。使用 23G90 dyld 缓存的本地符号解析调用栈，路径为 `CA::OGL::ImagingNode::render → CA::OGL::AsynchronousNode::retain_surface → CA::OGL::Context::push_surface`。日志记录的 382 个 S3910 帧均有效，崩溃前后均未见 `vm-compressor-space-shortage`。USB 在运行命令后约 121.5 秒返回，取回 818,054 字节日志和 1272 × 2800 帧缓冲，最后画面显示「设置 → 关于本机」。ADB 确认 `sys.boot_completed=1`、`ro.boot.slot_suffix=_a`。

`desktop-expanded-filter-merging-off/` 保持上述对照的固件、内核、系统卷和辅助卷，追加 `caenv=CA_DISABLE_FILTER_MERGING=1`。在 `hardware-desktop-expanded-filter-merging-off/` 的真机日志中，backboardd 和 SpringBoard 读取了变量并保持原 PID。两条脚本上滑均已下发，日志截点前未记录第二条的完成标记。该轮只记录了 4 个有效物理触控帧。USB 约 121.5 秒后取回 825,450 字节日志和桌面帧，ADB 确认恢复到 Android 槽位 `_a`。相同断言在该窗口内未出现，仍需用物理触控覆盖复现时的操作。

`desktop-expanded-async-off/` 在原配置上只追加 `caenv=CA_DISABLE_ASYNCHRONOUS=1`。`hardware-desktop-expanded-async-off/` 的日志显示 Apple `launchd.darwin` 为 PID 1，XNU 报告 8 核及 8959 MB。两次脚本上滑均完成，S3910 收到 371 帧物理触控、0 坏帧，其中有从底边向上的手势。backboardd 和 SpringBoard 保持 PID 33 和 30，日志未记录 `push_surface` 断言或 `vm-compressor-space-shortage`。运行命令后约 121.5 秒取回 898,942 字节日志和 1272 × 2800 帧缓冲，最终画面为「设置 → 关于本机」。测试仅使用 RAM，ADB 确认恢复 Android 槽位 `_a`。该结果覆盖一次 120 秒物理交互测试，长时间稳定性仍待验证。`nearbyd` 和 `FinHealthXPCServices` 仍有异常退出。

标准 XNU 源码重新构建成功。新产物 `/root/hakios26-ace6-xnu/BUILD/obj/mach.development.bcm2837` 的 `__TEXT` 链接地址为 `0xfffffff007004000`，`common_start` 写入 `TCR_EL1=0x00080022a51a251a`（`T1SZ=26`）。上述真机测试使用既有 XNUP 内的已验证内核。重新构建的扩容第一阶段镜像在 `ace6-23g90-ramboot-8cpu/expanded-875g-rebuild/`，SHA-256 为 `8a61a6123e2fa7f67b076d6a71f8e651c7353a551b1c3769037b0211fe8148b2`，已通过结构校验。

## 按键、USB 和 Adreno 830

| 项目 | 23G90 接入范围 | 真机验收点 |
| --- | --- | --- |
| 实体按键 | `buttons=1` 启用 Ace 6 的 SPMI 观察通道，读取 PON 电源键、音量加和 PM8550 GPIO6 音量减。去抖后的按下和释放事件由 `/dev/hakios-touch` 送入现有 HID 桥接。 | 查找 `ACE6 XNU BUTTONS READY`，核对三个键各自的按下、释放及桌面响应。 |
| USB | `ace6_usb_probe=1` 只读检查固件交接，`ace6_usb=1` 启用独立的 USB2 RAM 诊断服务。 | 运行期使用 `ACE6XNU01` 验证 64 KiB 回读。定时退出后由 `ACE6RAM01` 回传日志和截图。 |
| Adreno 830 | `ace6_gpu_inputs=1` 读取 AOP CMD DB 的 RPMh 资源和 SMEM 的 `socinfo`，解析代码取自 V67/V68 及 UniXNU-Adreno830 的 `1a1321056ffc5428ae925f4680093718b46ca7c2`。SMEM 读操作限于 `[0x1000, 0x9e000)` 和 `[0x1ff000, 0x200000)`。 | 查找 `ACE6 GPU INPUT READ PASS`，核对 `soc id=618` 和映射释放计数。GMU 启动、GPU 提交及桌面硬件加速待接入。 |

两项探针仅匹配 Ace 6 的板级特性，通过临时只读 Device 映射访问资源，返回前解除映射。USB 复用 Ace 6 UEFI 的检查条件，`QUIESCENT` 表示控制器已停止且事件缓冲区已清空。

### 社区实现与验证范围

| 来源 | 可复用内容与实测范围 |
| --- | --- |
| [Mu-Silicium `8471e47`](https://github.com/Project-Silicium/Mu-Silicium/tree/8471e47f5248ebbffc2e6196b683204163efe155) 与 [mu_basecore `64f4789`](https://github.com/microsoft/mu_basecore/tree/64f478939955e45faa632c160ae2a75a5ff7ef7f) | 旧 XNU USB 服务用这组来源的 DWC3 UsbFn 核心、端点和协议实现，逐文件哈希在 `devices/ace6/usb/dwc3/source-manifest.json`。Ace 6 的 V160 真机日志记录 `ACE6XNU01` 枚举、收发各 65,536 字节、退出时 `quiet=1 pages=0 errors=0`，并经 UEFI 取回日志。 |
| [OnePlusOSS SM8750 `affd9c7`](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/tree/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/usb/dwc3) | 核对 Qualcomm QSCRATCH 的 USB2 时钟选择和 VBUS session 位。Ace 6 的 SMMU 路由、DMA 地址、UEFI 停机状态用本机记录核实。 |
| [UniXNU-ace6 `8de1723`](https://github.com/xiaoan919/UniXNU-ace6/tree/8de1723e196dffaaf050fe6ef55bc8c1d1d37b48) | 项目提取了 Ace 6 的实机 DT 和板级常量，README 标记启动验证待做。本项目用本机 `device-info/device-tree.dts` 的 `pon_hlos@1300` 和 `gpio_keys` 确定电源、音量加和音量减。V160 日志确认两个 SPMI 外设观察通道就绪。 |
| [Adreno830 `1a13210`](https://github.com/Shad0w23333/Adreno830/tree/1a1321056ffc5428ae925f4680093718b46ca7c2) 与 [UniXNU-Pagani_SM8750 `25b1109`](https://github.com/Shad0w23333/UniXNU-Pagani_SM8750/tree/25b110978fec628cc29bf5bd1b5b5ce830156bfd) | 社区在同 SoC 的一加 13T 上记录了 iPadOS 17.7.11 的 GMU/HFI、SMMU、GPU 栅栏自检及 Metal 桌面。23G90 采用其 CMD DB 读取与校验逻辑。GMU 和 GPU 提交复用前，以 Ace 6 真机记录核对固件、SMMU、板级电源和停机交接。该设备早期 build 50 另有电源键熄屏与唤醒、音量键报告计数记录。 |
| [HakiOS common `f6255b6`](https://github.com/oosexgang/hakios-xnu-kernel/tree/f6255b626910bede2f147b91f763af359119fd9f) | `darwin/userland/root26-darwin.sh` 用 `audiomxd`、`bluetoothd` 和 arm64e `HakiosAudio.driver` 提供虚拟扬声器音量。Pagani 的社区记录也要求活动音频路由有音量控件。Ace 6 已验证物理音量键采样，单独测试该音频路由。 |

主机对当前移植代码重跑了按键 33 项、USB 16 项模拟寄存器和 12 项实测寄存器及边界用例。Adreno 830 输入测试覆盖正常解析、映射和读取失败、损坏数据、SoC ID 不匹配及禁止访问的偏移。三份 V66 回退文件已重新通过原 SHA-256 校验。

`ios26-work/ace6-23g90-resident/` 下的 `desktop-expanded-driver-control/` 使用新编译的标准 VA arm64e 内核。`desktop-expanded-usb-probe/` 和 `desktop-expanded-a830-inputs/` 各自在其基础上追加一个探针参数。三者复用 `desktop-expanded-async-off/` 的第一阶段固件、辅助卷、identity 和 `desktop-touch-01/system-23g90.apfs`，沿用 8.75 GiB、八核、软件渲染和 120 秒返回。各目录包含 XNUP 条目校验记录及 `SHA256SUMS`。单独的 `desktop-expanded-buttons/` 使用原真机桌面内核和 `buttons=1`，便于先验实体按键。

新内核在 QEMU `virt` 上用 4 MiB APFS 最小根完成单核启动，加载器 PAC 自检及 PID 1 认证调用通过，7 秒内核定时退出后返回 16,789 字节日志。即使传入两个探针参数，QEMU 的板级配置也不会启动 Ace 6 探针。串口记录位于 `desktop-expanded-driver-control/qemu-minimal-root.log`。

2026-12-12，按键候选首次尝试停在 Android 开机预检，记录在 `hardware-desktop-expanded-buttons/host.txt`。重新连接后，`hardware-desktop-expanded-buttons-retry/` 取回 874,667 字节日志，截图为 iOS 主屏幕。SPMI 观察通道就绪，内核记录电源键、音量加和音量减分别为 4、25 和 23 组按下与释放。用户确认电源键响应正常，两枚音量键均无可见反应。定时退出后 ADB 确认 Android 开机及原槽 `_a`。

`hardware-desktop-expanded-driver-control/` 的启动日志确认该轮对照显式传入 `buttons=0`。用户观察到三个实体键均无响应。后续桌面构建默认启用实体键，需关闭按键的对照构建可显式设置 `ACE6_BUTTONS=0`。

早期按键候选的服务清单过滤了 `com.apple.audiomxd`，辅助卷也缺少 `HakiosAudio.driver`。桌面构建现默认启用实体键及音频路由，按 common 的方式把 arm64e HAL 插件放入辅助卷的 `/hakios/lib/HakiosAudio.driver`，并启用 `audiomxd` 和所需的 `bluetoothd` 作业。需关闭音频路由的对照构建可显式设置 `ACE6_AUDIO_ROUTE=0`。Ace 6 物理扬声器尚无输出后端。

`hardware-desktop-expanded-usb-probe/` 取回 878,251 字节日志和 1272 × 2800 主屏幕截图，ADB 确认恢复 Android 槽位 `_a`。GCC 五路时钟为 `0x08000001`，GDSC 为 `0xfa22f800`，控制器和 PHY 复位值均为零，DWC3 ID 为 `0x33313130`。SID `0x40` 唯一匹配 SMMU 条目 2，`SMR=0x80000040`、`S2CR=0x00000002`，探针判定 `USB_STREAM_TRANSLATED`。控制器已停止，端点与事件 DMA 缓冲区均已清空，交接标记为 `QUIESCENT`。该次测试由定时退出后的 UEFI 回传日志。

### XNU 运行期 USB2

23G90 复用上表的 Mu-Silicium DWC3 核心和端点代码，以及 V160 验证过的 64 KiB RAM 回读协议。`ios26-work/build-kernel-ace6.sh` 生成 23G90 用的驱动输入。驱动匹配 Ace 6 板级特性，并要求 `ace6_usb=1`、固件确认的 XNUP 预留和载荷长度、SMMU 直通，以及已停止的 DWC3 和清空的事件缓冲。SMMU 检查包含 SID `0x40` 唯一匹配上下文的 stage 1 关闭、stage 2 bypass 路径。4 MiB DMA 池 `[0xC2000000, 0xC2400000)` 使用固件保留区内的空间，启用条件包括 XNUP 至多 32 MiB。退出时先停止轮询并在 DMA 静止后释放缓冲。引导核在交回 UEFI 前再次核对停机状态。

`ios26-work/ace6-23g90-resident/desktop-expanded-usb-runtime/` 包含独立的第一阶段镜像及 24,798,200 字节 XNUP。候选复用 `desktop-expanded-audio-route/` 的 4,638,081,024 字节系统卷、辅助卷和 identity，沿用八核、8.75 GiB 连续窗口、38 位内核 VA、实体按键和 120 秒返回。arm64e Mach-O、五个链式修复段、第一阶段结构和候选的 `SHA256SUMS` 均通过验证。九套既有 USB 主机测试及精简协议的 57 项主机用例通过。桌面基线和三份 V66 回退文件均通过原 SHA-256 校验。

2026-12-12 的真机测试在 Android 预检超时。Windows 的 ADB 和 fastboot 均未枚举手机，`hardware-desktop-expanded-usb-runtime/host.txt` 只记录了 ADB 属性查询。该轮设备未重启，也未传输镜像。重新连接后使用 `test-resident-ramboot.py --runtime-usb --screenshot` 验证 `ACE6XNU01` 的 `kernel-state`、双向各 65,536 字节和设备计数，再取回 `ACE6RAM01` 日志及截图。脚本检查定时退出和 `quiet=1 pages=0 errors=0`，最终核对 Android 开机及初始槽位。

同日重连后，`hardware-desktop-expanded-usb-runtime-02/` 确认进入 iOS 主屏幕。`ACE6XNU01` 枚举超时，回传的内核日志记录 `INHERITED_PHY_CONFIG_NOT_READY` 和 `EFI_NOT_READY`。23G90 USB 适配层使用的映射表遗漏了 PHY 页 `0x088e3000`，而 Mu DWC3 初始化前的板级检查需要从该页读取三个寄存器。定时退出后，`ACE6RAM01` 回传 880,607 字节日志和 1272 × 2800 截图，ADB 确认 Android 在原槽 `_a` 完成开机。

`desktop-expanded-usb-runtime-phy/` 改为复用 V160 的完整 MMIO 映射表，通过已有只读映射路径接入 PHY 页。重新编译 arm64e 内核并打包后，XNUP 的五个链式修复段通过验证。逐项 SHA-256 确认只有内核条目发生变化，第一阶段、启动参数、系统卷、辅助卷和 identity 均与首次运行期 USB 候选一致。

`hardware-desktop-expanded-usb-runtime-phy/` 真机复测通过。运行命令获接受后约 1.1 秒，主机收到 `ACE6XNU01` 的 `product` 响应，`kernel-state=running`。日志确认 DWC3 `0x33313130` 和 SMMU bank 2 的 `S1_DISABLED_S2_BYPASS`，控制器和端点均启动成功。主机双向各传输 65,536 字节，CRC32、逐字节回读和设备计数一致。120 秒定时退出时记录 `quiet=1 pages=0 errors=0`。UEFI 回传 863,399 字节日志及 1272 × 2800 的 iOS 主屏幕截图。ADB 确认 Android 已开机，槽位为 `_a`。两轮均使用临时 RAM 启动，三份 V66 回退文件重新通过原 SHA-256 校验。

`desktop-expanded-audio-route/` 的 4,638,081,024 字节系统卷、辅助卷、identity、XNUP 和第一阶段固件均通过 SHA-256 校验。`hardware-desktop-expanded-audio-route/` 取回 933,246 字节日志和 1272 × 2800 主屏幕截图。SPMI 驱动就绪，电源、音量加和音量减分别记录了 2、5、4 组按下与释放。电源键事件后，触控检测模式先后切换为 `0x1fe` 和 `0x101`，分别对应熄屏和唤醒。`audiomxd` 成功载入 HAL 并打开 `/dev/hakios-audio`，记录过一次 `0.400` 音量设置和一次 2.41 秒的播放。用户确认三个按键均有响应、音量条弹出且对应操作正确。定时退出后 ADB 确认 Android 完成开机，槽位 `_a`。

`hardware-desktop-expanded-a830-inputs/` 记录 `ACE6 GPU INPUT READ PASS`。CMD DB 版本为 1，读出了 GFX、MX、CX、GMXC 及四项 BCM 资源，GBX 为空。SMEM 的 `socinfo` 读到 SM8750 ID `618`、格式 `0x16` 和修订号 `0x20000`。探针完成 32,825 次读取，2 次映射均已解除，拒绝和读取失败计数均为零。系统以软件渲染到达主屏幕，120 秒定时退出后取回 907,480 字节日志及 1272 × 2800 截图，ADB 确认 Android 在槽位 `_a` 完成开机。GPU 固件加载、命令提交和硬件加速仍待验证。

### Adreno 830 电源和时钟探针

`ace6_gpu_survey=1` 在 Ace 6 上启用 V76 验证过的只读寄存器探针。读取规则对照 UniXNU-Adreno830 `1a13210` 的 `Sm8750GpuPower.c` 和 `Sm8750Rpmh.c`，三个 MMIO 窗口与 PLQ110 的板级定义逐项核对。探针持有 common 的 RSC 互斥锁时读取 TCS，GCC 的 GPU 配置 AHB 使能位置位后才读取 GPUCC。全部映射使用只读权限并在探针返回前解除。日志记录 RSC 版本、TCS 状态、GCC/GPUCC 寄存器以及映射和读取计数。

`desktop-expanded-a830-power-survey/` 复用运行期 USB2 候选的第一阶段、系统卷、辅助卷和 identity。仅内核以及新增 `ace6_gpu_inputs=1 ace6_gpu_survey=1` 的启动参数发生变化。arm64e 及五个链式修复段通过验证。原探针的 ASan/UBSan 主机测试覆盖 24 种布局与 AHB 组合、3 种不支持的布局、3 种映射失败、147 个逐次读取失败和锁忙路径。

2026-12-12，`hardware-desktop-expanded-a830-power-survey/` 同时记录 `ACE6 GPU INPUT READ PASS` 和 `ACE6 GPU POWER SURVEY PASS`。RSC 为版本 3，报告 8 个 TCS、每个 16 个命令位。采样的 TCS 0 至 2 均报告空闲候选。7 个 GCC 和 28 个 GPUCC 寄存器值与同一台 Ace 6 的 V76 记录逐项一致。探针完成 243 次读取，3 次映射全部解除，拒绝计数为零。启动进入 iOS 主屏幕，截图中部分应用图标未绘制。运行期 USB 双向各校验 65,536 字节，120 秒定时退出时记录 `quiet=1 pages=0 errors=0`，UEFI 回传 924,368 字节日志和 1272 × 2800 截图。

UEFI 回传后接受了 `oem reboot`，但主机在 120 秒内未通过 ADB 确认 Android 开机。超时后复查 ADB、fastboot 和 Windows USB 设备列表，均未枚举手机。本轮只执行临时 RAM 启动与重启，原槽位 `_a` 的 Android 恢复状态待设备重新连接后核对。三份 V66 回退文件通过原 SHA-256 校验。

手机重新进入 Android 后，ADB 核对 `sys.boot_completed=1` 和 `ro.boot.slot_suffix=_a`。

### Adreno 830 GMU 固件解析探针

23G90 的 `ace6_gpu_gmu_probe=1` 使用 Adreno830 社区提交 `1a1321056ffc5428ae925f4680093718b46ca7c2` 的固件段解析器和 SHA-256 实现。Pagani SM8750 提交 `25b110978fec628cc29bf5bd1b5b5ce830156bfd` 的同型号 GPU 固件记录与 Ace 6 本机提取件的长度和摘要一致。构建时通过 `ACE6_GMU_FIRMWARE` 指定本机 `gen80000_gmu.bin`，校验后生成仅供本地 XNU 构建使用的输入。内核重新读取和校验 88,896 字节，再记录段地址、大小和版本字。固件 SHA-256 为 `1ad8175e6cd01ea76c64d20b83600038c52dd29844b48d57b11b769b038863a5`。

探针通过 CPU 读取内核中的只读字节。GPU 上电及执行阶段需先在 23G90 上验证 V79 至 V83 的时钟和电源所有权、SMMU 上下文与流路由，以及有界退出。旧系统上的 V84 已验证 GMU 保持复位时的固件写入与读回。

`ios26-work/ace6-23g90-resident/desktop-expanded-a830-gmu-probe/` 包含独立的 24,913,976 字节 XNUP。它复用 `desktop-expanded-a830-power-survey/` 的第一阶段和 `desktop-expanded-audio-route/` 的系统卷、辅助卷与 identity，使用八核、8.75 GiB 窗口、38 位内核 VA 和 120 秒定时返回。arm64e 和五个链式修复段通过校验。主机 ASan/UBSan 用实际固件核对四个段及三个版本字，截断段被拒绝。同长度损坏文件和缺字节文件均未通过构建校验。常规构建也通过，且内核镜像中没有本机固件字节。

2026-12-12，`hardware-desktop-expanded-a830-gmu-probe/returned-log.txt` 第 114 行记录 `ACE6 GPU GMU FIRMWARE PASS`。内核校验了 88,896 字节，解析出 11 个元数据块、11 条预分配请求和 4 个数据段。固件版本字为 core `0x50010019`、power `0x50000112`、HFI `0x20070001`。输入及电源只读探针均通过，XNU 启动八核，`launchd.darwin` 为 PID 1。回传的 1272 × 2800 截图确认系统以软件渲染进入主屏幕，日历图标和时钟图标背景仍存在绘制缺失。

运行期 USB2 双向各校验 65,536 字节。定时退出关闭七个副核，USB 记录 `quiet=1 pages=0 errors=0`。主机在运行命令后约 121.8 秒开始取回 915,473 字节日志，随后取回截图并向 UEFI 发送重启。约 27 秒后 ADB 核对 Android 已开机，槽位为 `_a`。本轮为临时 RAM 启动，分区刷写次数为零。三份 V66 回退文件通过原 SHA-256 校验。

### Adreno 830 GPLL0 共享时钟投票

23G90 的 `ace6_gpu_clock=1` 在 Ace 6 上启用 V77 的共享投票租约。探针先只读检查 GPLL0 的 `MODE/L/ALPHA`，再以可写权限映射投票寄存器所在的一个原生页。锁超时会拒绝读写投票寄存器。释放时仅清除本次取得的位，保留已有投票。内核在停副核前关闭探针入口，有未确认恢复的操作时走 PSCI 复位。内核检查点的直接返回同样经过这项检查。寄存器偏移 `0x52000`、投票掩码 `0x18000` 和共享锁协议均已与 [Adreno830 的 SM8750 实现](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/platform/sm8750/Sm8750GpuPower.c) 核对。

`desktop-expanded-a830-gcc-vote/` 的 XNUP 为 24,914,904 字节。候选沿用上一轮的第一阶段镜像、系统卷、辅助卷及 identity，使用八核、8.75 GiB 连续 RAM 窗口、38 位内核 VA 和 120 秒定时返回。arm64e、五个链式修复段及候选的输入 SHA-256 通过验证。V77 的 ASan/UBSan 主机测试覆盖 12 种已有投票及无关位组合，以及锁忙、读回失败、所有权丢失和返回关闭路径。三份 V66 回退文件通过原 SHA-256 校验。

2026-12-12，`hardware-desktop-expanded-a830-gcc-vote/returned-log.txt` 第 109 至 111 行记录 `ACE6 GCC VOTE PASS`。GPLL0 的 `MODE/L/ALPHA` 读回为 `0xe0000005 / 0x1f / 0x4000`。共享寄存器从 `0x60257f` 变为 `0x61a57f`，释放后恢复为 `0x60257f`，与 V77 的真机记录一致。两次写入仅切换 `0x18000`。两次映射均已解除，原生页大小为 16 KiB，`can-return=1`。CMD DB、只读电源探针及 GMU 固件解析也通过。

`launchd.darwin` 以 PID 1 启动，1272 × 2800 截图确认进入软件渲染的主屏幕，日历和时钟图标仍有绘制缺失。运行期 USB2 双向各校验 65,536 字节，120 秒定时退出关闭七个副核，记录 `quiet=1 pages=0 errors=0`。主机约在运行命令后 122 秒取得日志长度，回收 886,467 字节日志及截图。UEFI 重启后约 27 秒，ADB 确认 Android 已在原槽 `_a` 开机。本轮为临时 RAM 启动，分区刷写次数为零。RPMh 和 CX 请求、GMU 执行及硬件渲染仍待移植和验证。

### Adreno 830 RPMh MX/CX 供电请求

`ace6_gpu_rails=1` 从现有的只读 CMD DB 快照选出 MX 和 CX 的最高级，并核对 PLQ110 在 V78 实测的地址和级别。探针持有 common 的 `hakios_rsc_lock`，只在应用侧 DRV2 的空闲 ACTIVE TCS 中提交一次两条命令的事务，先 MX 后 CX，等待两条命令完成。移植沿用 V78 的寄存器日志和读回检查。TCS 未确认恢复时，内核立即走 PSCI 复位。事务成功时，恢复 TCS 配置后可以返回单次启动的 UEFI USB 服务回收日志，再通过 `oem reboot` 执行 PSCI 复位。共享供电票的原值和物理电压无法从 TCS 读回，票会保留到硬件复位。[Adreno830 的 SM8750 RPMh 实现](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/platform/sm8750/Sm8750Rpmh.c)

`desktop-expanded-a830-host-rails/` 的 XNUP 为 24,915,816 字节。候选复用通过 GPLL0 测试的第一阶段镜像、常驻系统卷和启动配置，增加默认关闭的供电探针。arm64e、五个链式修复段和输入 SHA-256 均通过验证。V78 的供电和 RSC 桥接测试通过 ASan/UBSan。移植后的 ARC 最高级选择和 ACTIVE TCS 代码另用寄存器模型复测，覆盖两种布局、三个槽位、正常恢复及硬件超时。

2026-12-12，`hardware-desktop-expanded-a830-host-rails/returned-log.txt` 第 112 至 114 行记录 `ACE6 GPU HOST RAILS PASS`。MX 为 `0x30010`、HLVL 9、VLVL `0x1c0`，CX 为 `0x30000`、HLVL 10、VLVL `0x1e0`。ACTIVE TCS 0 在首次轮询报告两条命令均为 `0x10101`。全部 10 项配置恢复，54 次读取和 27 次写入与 V78 一致，拒绝访问和隔离计数均为零，RSC 映射已解除。GPLL0 投票循环和 GMU 固件解析也通过。

八核启动，`launchd.darwin` 为 PID 1，1272 × 2800 截图确认进入软件渲染的主屏幕。日历和时钟图标仍有绘制缺失。运行期 USB2 双向各校验 65,536 字节。120 秒退出关闭七个副核，USB 记录 `quiet=1 pages=0 errors=0`，UEFI 回传 825,777 字节日志和截图。UEFI 执行 PSCI 重启后约 27 秒，ADB 确认 Android 在原槽 `_a` 启动。分区刷写次数为零，三份 V66 回退文件通过 SHA-256 校验。

### Adreno 830 GPUCC CX 电源域

`ace6_gpu_cx=1` 在同次启动的 MX/CX 供电请求成功后启用 V79 的 `CxDomainLease.h`。探针先以只读映射确认 GCC 的 GPU 配置 AHB 已启用，再检查 GPUCC 的 PLL 与复位状态。可写映射限于包含 GDSCR 的单个原生页。写入限于 `0x9080` 上本次持有的请求位。申请中途失败时同样执行释放，读回确认恢复后解除映射。未确认恢复时沿用 GPU 返回保护走 PSCI 复位。释放后记录 `POWER_DOWN_COMPLETE`。CX 是共享投票电源域，其他投票者仍可使它保持开启。[UniXNU-Adreno830 电源顺序](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/platform/sm8750/Sm8750GpuPower.c) · [Linux SM8750 GPUCC 寄存器定义](https://github.com/torvalds/linux/blob/995832b2cebe6969d1b42635db698803ee31294d/drivers/clk/qcom/gpucc-sm8750.c)

`desktop-expanded-a830-cx-domain/` 的 XNUP 为 24,949,304 字节，SHA-256 为 `a175d52402c8d2b2ba6a4c212975d8db8900163d36bf412e681ff75e834045f3`。候选沿用上一轮的第一阶段镜像、4,638,081,024 字节系统卷、辅助卷和 identity。arm64e、五个链式修复段及输入 SHA-256 校验通过。V79 的 ASan/UBSan 测试覆盖 8 种继承状态、23 项申请和 5 项释放故障注入，以及超时回滚、释放隔离与并发返回保护。

2026-12-12，`hardware-desktop-expanded-a830-cx-domain/returned-log.txt` 第 115 至 118 行记录 `ACE6 GPU CX DOMAIN PASS`。GDSCR 从 `0x0222f801` 变为 `0xfa228800`，释放后回到 `0x0222f801`，持有掩码为 `0x7001`，与 V79 一致。第二次轮询观察到 `PWR_ON=1`，释放后 `CFG=0x04088000` 且 `POWER_DOWN_COMPLETE=1`。两次写入、三次映射均正常，三处映射全部解除，拒绝与隔离计数均为零。RPMh ACTIVE TCS、GPLL0 投票、GMU 固件解析和 PAC 自检均通过。

八核使用 8.75 GiB 连续 RAM 窗口启动，`launchd.darwin` 为 PID 1。1272 × 2800 截图确认到达软件渲染的主屏幕，日历与时钟图标仍有绘制缺失。运行期 USB2 双向各校验 65,536 字节，120 秒定时退出关闭七个副核，USB 记录 `quiet=1 pages=0 errors=0`。主机在运行命令后约 122 秒取回 937,118 字节日志及截图，发送重启命令约 27 秒后确认 Android 在原槽 `_a` 开机。分区刷写次数为零，三份 V66 回退文件通过原 SHA-256 校验。

### Adreno 830 时钟、SCM、SMMU 与 GMU 固件暂存

`ace6_gpu_tree=1` 在 MX/CX 供电请求与 CX 电源域申请成功后运行 V80–V84。时钟树沿用 Adreno830 的 SM8750 电源序列和 GPLL0 共享投票。SMMU 上下文使用 ArmSmmu4K 生成的 4 KiB 页表，内核用 16 KiB 原生页分配连续物理内存并维护缓存。流路由完成翻译、故障拦截和解除绑定后，GMU 仍保持复位，驱动写入并读回 ITCM、DTCM 和 DDR 固件段。退出依次清理 SMMU 上下文、停靠时钟根、释放 PLL 投票和 CX 电源域。无法确认恢复时由内核返回保护触发 PSCI 复位。社区源码和版本记录在 [source-pins.json](../../devices/ace6/gpu/source-pins.json)。

`desktop-expanded-a830-gpu-batch/` 将这五个阶段打包到同一份 24,972,456 字节的 XNUP，保留 120 秒定时返回。它复用 V79 的第一阶段镜像，以及 `desktop-expanded-audio-route/` 的系统卷、辅助卷和 identity。arm64e Mach-O、五个链式修复段、XNUP 条目、启动参数和输入 SHA-256 均通过校验。时钟树、SCM、SMMU 上下文和流路由的现有主机回归以移植后的源文件复跑通过。使用同一固件的 GMU 暂存 ASan/UBSan 回归也通过。单独编译 23G90 的固件适配层，验证生成输入、7 个内存区域和 540,672 字节的 DDR 内容与填充。

2026-12-12，`hardware-desktop-expanded-a830-gpu-batch/returned-log.txt` 记录一次整批真机启动。GPU 时钟树通过，`PLL_MODE=0xe0000005`、`OPMODE=1`、GMU/HUB 配置为 `0x201/0x505`。退出时两个时钟根切回 XO，22 项非关键字段恢复，关键时钟请求 `0x4000` 保留到复位。SCM 共完成 6 次调用，`GPU_INIT_REGS(9)` 返回 `x0=0`，拒绝计数为零。CX 电源域恢复到 `0x0222f801`。

首个阻断点是 SMMU 上下文写入前的先决条件，日志为 `rc=3 step=0`。该轮未读取 SMMU IDR，流路由和 GMU 暂存也未执行。GMU 固件 SHA-256 和元数据解析通过。`hardware-desktop-expanded-a830-gpu-batch-diagnostics/` 的复测确认原生页大小为 16 KiB、三处映射均成功。arm64e 目标文件的反汇编显示，内联汇编的分号被 Apple ARM64 汇编器当作注释起始，实际机器码缺少 MMIO 读写指令。诊断日志中的 CM3、GX 和 SMMU IDR 读值无效。

加载器 PAC 自检通过，XNU 使用八核和 8.75 GiB 连续 RAM 窗口，Apple `launchd.darwin` 为 PID 1。截图确认进入软件渲染的主屏幕。运行期 USB 双向各校验 65,536 字节，定时退出记录 `quiet=1 pages=0 errors=0`。启动命令获接受后约 122 秒取回 896,267 字节日志及 1272 × 2800 截图，随后 ADB 确认 Android 在原槽 `_a` 完成开机。分区刷写次数为零，三份 V66 回退文件的 SHA-256 与记录一致。

`desktop-expanded-a830-gpu-batch-mmio/` 的 XNUP 含修复后的 23G90 内核。32 位 MMIO 读取复用板级 `ace6_probe_load()`，SMMU 的 32 位和 64 位写入及 TCM 写入保留单次对应宽度的 store。以换行分隔指令，读写前后执行 `dsb sy`。已反汇编核对 CM3、GX、SMMU 和 TCM 的实际指令。候选与诊断镜像相比只有 XNUP 的内核条目发生变化。第一阶段镜像、4,638,081,024 字节系统卷、辅助卷、identity、120 秒启动参数、arm64e PAC 元数据、五个链式修复段及输入 SHA-256 均已核对。

2026-12-12，`hardware-desktop-expanded-a830-gpu-batch-mmio/returned-log.txt` 第 115 至 127 行记录整批通过。CM3 复位值为 `1`，GX GDSCR 为 `0`，SMMU IDR0/1/2 为 `4c017e18 / 40000015 / 5511`，与 V84 一致。两个 SMMU 上下文通过 4 次 TLB 同步并释放，三条流的路由、故障拦截和解绑掩码均为 `7`。GMU 保持复位，TCM 完成 139 次写入和逐字读回验证，DDR 验证覆盖 540,672 字节。SCM、时钟树及 CX 恢复也通过。下一批 GMU 启动与 HFI 迁移可复用 Ace 6 的 V92 记录，其中包含六条 HFI 应答、RSCC 睡眠与唤醒循环，以及 GMU 停机回收。

加载器 PAC 自检通过，`launchd.darwin` 以 PID 1 启动，1272 × 2800 截图确认进入软件渲染的主屏幕。日历与时钟图标仍有部分绘制缺失。运行期 USB 双向各校验 65,536 字节，120 秒定时退出记录 `quiet=1 pages=0 errors=0`。主机在运行命令后约 123 秒取回 834,136 字节日志及截图，发送重启命令约 27 秒后通过 ADB 确认 Android 在原槽 `_a` 完成启动。全程为临时 RAM 启动，分区刷写、擦除和切槽次数均为零。V66 的启动镜像、FD、XNUP 和 ADSP 系统传输文件均与原 SHA-256 一致。

### Adreno 830 GMU 启动、HFI 与 RSCC

`ace6_gmu_boot=1` 在同一轮启动内执行 CM3 固件启动、六条 HFI 应答及初始 M9 投票、RSCC 睡眠和唤醒循环、GBIF 停机与 SMMU 回收。寄存器、HFI 和投票表来自 Adreno830 `1a13210`。板级数据和停机顺序复用 Ace 6 的 V92 实现，固件摘要与 Pagani SM8750 `25b1109` 的记录一致。GMU 共享内存沿用 V92 的 write-combined 配置，23G90 按 16 KiB 原生页调整缓存属性，SMMU 使用 4 KiB 翻译页。驱动确认 CM3 已复位、RSCC 已入睡、GBIF 已停且 TCS 空闲后解绑流路由，恢复页缓存属性并释放内存，最后清除 GBIF halt。社区版本见 [source-pins.json](../../devices/ace6/gpu/source-pins.json)。

`desktop-expanded-a830-gmu-boot/` 的 XNUP 为 25,032,184 字节，SHA-256 为 `0f6b9552d270a1e0c1878f5844f68b3af2236759fbdba8f33dcdf53dace731a0`。与上一轮的 MMIO 修复候选相比，XNUP 的改动限于内核和启动参数。候选复用第一阶段镜像、4,638,081,024 字节系统卷、辅助卷和 identity。arm64e PAC 元数据、五个链式修复段和输入 SHA-256 均通过验证。主机端复跑 GMU 启停与 RSCC 的 ASan/UBSan 回归，390 项操作故障注入通过。镜像使用八核、`gpu=0` 和 120 秒定时返回。

2026-12-12，`hardware-desktop-expanded-a830-gmu-boot-01/returned-log.txt` 第 118 至 126 行记录整批通过。CM3 初始化结果为 `0x100`，HFI 状态为 `1`，收到六条匹配应答，初始 M9 投票为 level `1`、bus `2`。RSCC 唤醒应答为 `3`，再次入睡后的状态为 `0x10006`，CM3 回到复位。GBIF 停机应答为 `3`，SMMU 三条流全部解绑，两个上下文及五处临时 MMIO 映射全部回收，共享内存末尾 8,192 字节填充完整。

同一轮中 PAC 自检通过，`launchd.darwin` 为 PID 1，1272 × 2800 截图确认进入软件渲染主屏幕。日历和时钟应用图标仍有绘制缺失。运行期 USB 双向各校验 65,536 字节，定时退出记录 `quiet=1 pages=0 errors=0`。主机在运行命令获接受后约 123 秒取回 874,147 字节日志及截图。UEFI 重启后约 27 秒，ADB 确认 Android 在原槽 `_a` 完成开机。本轮只进行临时 RAM 启动。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均通过原 SHA-256 校验。

### Adreno 830 GX 电源、固件和 CP 冷初始化

沿用 Adreno830 `1a1321056ffc5428ae925f4680093718b46ca7c2` 的 Annibale 初始化及 ZAP 解析器，复用 Ace 6 V103 验证过的 GX OOB、CP 寄存器顺序和停机约束。`ACE6_CP_FIRMWARE_DIR` 与 `ACE6_GMU_FIRMWARE` 一同传给 `build-kernel-ace6.sh`。构建逐一核对本地固件大小和 SHA-256。启动参数 `ace6_gpu_cp=1` 在 GMU 诊断中启用本批功能。

SMMU bank 0 以 16 KiB CPU 原生页分配 `0x38000` 字节，把 SQE、AQE、ring、指针影子、电源恢复表和 scratch 分为六个 4 KiB 粒度的 GPU 映射。HFI 六次应答通过后，GX 持有 OOB，CP 完成 193 项冷初始化写入和 11 项微码基址及 ring 配置。CP 停机及 GBIF 应答通过后释放 OOB。GMU 复位后通过共享 RPMh journal 保留 GMXC `0x300d0` 和 GFX `0x30050` 的 level 15 投票，确认 GX 掉电后完成 RSCC 睡眠循环和 SMMU 回收。ZAP 本轮仅校验 SHA-256 和解析 MDT。CP 命令执行及 ZAP PAS13 认证仍待接入。

`desktop-expanded-a830-cp-cold/` 的 XNUP 为 25,219,416 字节，SHA-256 为 `af66f7ce8c5c4ef48a944bad69246d20db829466040c3d00479a5ddb4e8bb827`。镜像沿用八核、8.75 GiB 连续 RAM 窗口及 120 秒返回。arm64e PAC 元数据、五个链式修复段和镜像输入均通过校验。无固件、仅 GMU、GMU 与 CP 三种 arm64e 构建均通过。既有 ASan/UBSan 用例覆盖 GMU/RSCC、GX OOB 及 CP 的 193 项写入顺序和故障注入。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均通过原 SHA-256 校验。

2026-12-12，`hardware-desktop-expanded-a830-cp-cold-01/returned-log.txt` 第 117 至 131 行记录单轮真机结果。ZAP MDT 解析得到单个装载段、`0x1000` 跨度和 4,044 字节元数据。GX OOB 应答为 `0x80000000`，两个 RPMh 投票的 TCS 配置恢复成功。CP 完成 193 项初始化及 11 项配置，ring 指针均为零，GBIF 停机应答依次为 `1`、`3`、`3`，缓冲区完整性校验通过。GMU 收到六条 HFI 应答，RSCC 重新入睡为 `0x10006`。SMMU 三条流全部解绑，两个上下文及后备内存均释放。

同一轮 PAC 自检通过，八核运行，`launchd` 以 PID 1 启动。1272 × 2800 截图确认软件渲染的主屏幕已出现，日历和时钟图标仍有绘制缺失。运行期 USB 双向各校验 65,536 字节，定时停机时 `quiet=1 pages=0 errors=0`。运行命令获接受后约 123 秒，主机开始回收 850,883 字节日志和截图。UEFI 重启后约 27 秒，ADB 确认 Android 在原槽 `_a` 完成启动。全程仅临时 RAM 启动。

### Adreno 830 CP 执行与资源回收

`ace6_gpu_cp=2` 为 23G90 接入 Adreno830 `1a1321056ffc5428ae925f4680093718b46ca7c2` 的 `A830Cp::startCp` 和 `NativeAdrenoRing::submitRaw`，PM4 编码沿用 AdrenoPM4 `282606b528b2595bc4274ea7490b62b323f35a5f`。复用 Ace 6 的 `CpInitLease` 和固定包检查。SQE 启动前确认 LPAC SID 1 指向 SMMU bank 0，写入 WPTR 前逐字核对 `THREAD_CONTROL` 与 `CP_ME_INIT` 共 10 个 dword。完成条件包括一次 SQE 启动、一次提交、硬件 BR 读指针及其内存影子均为 10、CP 空闲、GMU 无报错，以及 SMMU 全局、bank 0 和 bank 2 无新增故障位。

同一批移植了 SQE 与 GBIF 停机、ring 和 MMIO 解绑、OOB 释放及停机后内存比对。允许 GPU 更新 BR/BV 指针影子及 4 KiB 电源恢复区，其余区域按固件、固定命令包和零填充逐字节比对。`ace6_gpu_cp=1` 仍可独立执行冷初始化。

`desktop-expanded-a830-me-init-r2/` 的 XNUP 为 25,238,504 字节，SHA-256 为 `50e152d62bafb0b5760d219a74275860e302aadcdcf79b1bfed3171677f86a4d`。它沿用第一阶段、4,638,081,024 字节系统卷、辅助卷、identity、八核、8.75 GiB 连续 RAM 窗口及 120 秒定时返回。arm64e PAC 元数据及五个链式修复段通过检查。主机已复跑 CP 执行和停机故障注入、GX OOB 及 GMU 启停状态机的 ASan/UBSan 用例。旧 GMU 共享内存 C++ 集成用例仍依赖旧服务符号，本轮未通过链接。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均通过原 SHA-256 校验。

首轮 `hardware-desktop-expanded-a830-me-init-01/` 回收 838,048 字节日志和主屏幕截图，核对 Android 回到 `_a`。GMU 清理会清空平台上下文中的执行模式字段，导致首轮日志缺少 CP 执行明细。复验候选改为从 CP 租约报告执行结果，并追加 SMMU 两个上下文的故障状态前后比对。

2026-12-12，`hardware-desktop-expanded-a830-me-init-02/returned-log.txt` 第 117 至 132 行记录整批通过。CP 单次启动和单次提交均完成，目标与硬件及影子 BR 指针均为 10，BV 影子为 0，137 微秒后确认空闲。SMMU 全局故障状态维持 `0`，bank 0 与 bank 2 均维持原值 `0x400`。三条流全部解绑，两个上下文均释放，停机后固件、队列及填充字节校验通过。

PAC 自检、八核和 PID 1 通过。运行期 USB 双向各校验 65,536 字节，120 秒定时退出时记录 `quiet=1 pages=0 errors=0`。USB 回收 877,699 字节日志及 1272 × 2800 的截图，截图确认进入软件渲染主屏幕。日历与时钟图标仍有绘制缺失。UEFI 执行重启后，ADB 确认 Android 在原槽 `_a` 完成开机。两轮均使用临时 RAM 启动，分区刷写、擦除及切槽次数均为零。

已用 23G90 的 arm64e 编译参数对 V96 精确 ZAP 映射做兼容性检查。补齐 `pmap_enter_options_addr` 的 `PMAP_MAPPING_TYPE_INFER` 参数，并使用 23G90 的 `ARM_PTE_TYPE_VALID` 后，单页映射实现通过语法检查，编译配置符合 4 KiB 硬件页和无 PPL 的前提。原有主机模型复跑通过。PAS13 认证、CP 安全模式退出与桌面硬件加速待接入。

### Adreno 830 ZAP 认证、CP 安全退出和固定写入

`ace6_gpu_cp=3` 把 V96 的精确 ZAP 映射和 PAS13 生命周期接入 23G90。`0x9b09a000` 独占一个 4 KiB 页表项，其余三个页表项保持 fault。签名固件的 4,044 字节元数据独占一个 16 KiB WC 页。通过已有 SCM 所有者线程和锁执行 `INIT_IMAGE → MEM_SETUP → AUTH_AND_RESET`。在认证前回读装载区，认证后撤下精确映射。PAS13 保持驻留直至 SQE 停机和 GBIF 停机应答通过，再执行 `SHUTDOWN` 并回收元数据。

沿用项目固定版本的 Adreno830 和 AdrenoPM4。CP 执行 `CP_ME_INIT` 后，通过标准 `CP_SET_SECURE_MODE` 包将 BR 指针推进到 12，回读 GMEM 保护值，并用寄存器采样独立核对完整的 4 KiB 电源恢复表。固定 `MEM_WRITE` 写入独立的 scratch 映射，将 BR 指针推进到 23。完成判定包括 fence 1、scratch 值 `0x08750830`、GPU 空闲和零新增 SMMU 故障位。停机后复核 ring、指针影子、fence、scratch、恢复表及其余后备内存。模式 1 和 2 分别保留冷初始化与 `CP_ME_INIT` 验证入口，桌面使用软件渲染。

`desktop-expanded-a830-post-init/` 沿用八核、8.75 GiB 连续 RAM 窗口、4,638,081,024 字节系统卷及 120 秒定时返回。ASan/UBSan 主机用例覆盖单页映射、PAS 生命周期、CP 后续初始化及 `MEM_WRITE` 的故障保留。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均通过原 SHA-256 校验。

2026-12-12，`hardware-desktop-expanded-a830-post-init-01/` 已通过载荷分块校验、XNUP 回读和 UEFI `oem run`。随后主机未在 45 秒内检测到运行期 XNU USB，也未能从 UEFI 取回日志或帧缓冲。测试脚本在 150 秒窗口内等待 `log-bytes` 时超时。ADB 随后确认 Android 在原槽 `_a` 完成启动，`/sys/fs/pstore` 为空。主机记录位于 `host.txt`。现有证据不能区分内核早期异常、GPU 批次触发的保护复位或 USB 尚未启动，故本轮不计为 GPU 功能验收。此前 `hardware-desktop-expanded-a830-me-init-02/` 的 CP ME_INIT 基线仍有效，包含 PID 1、桌面截图及运行期 USB 双向回环验证。下一次合批需先补足运行期 USB 枚举之前的诊断可观测性，再判断 PAS13、CP 安全退出、GMEM 保护、电源恢复表和固定 `MEM_WRITE` 的真机结果。

`desktop-expanded-a830-post-init-diag/` 的 XNUP 为 25,260,648 字节，SHA-256 为 `e146bb1d54fd1b7abdd5c926b54fef3eda96cf087f02a1992de701178745702a`。镜像复用原第一阶段、辅助卷、identity、23G90 系统卷和 120 秒定时返回参数。`ace6_gpu_cp=3` 模式先启动 Mu-Silicium DWC3 运行期 USB，预留 3 秒枚举，然后运行整批 GPU 验证。`getvar:gpu-batch-stage` 只读取内核发布的阶段编号。主机把观测到的变化写入 `gpu-batch-stages.json`，完整验收仍以 GPU 结果、DMA 回收和 RAM 返回日志为准。若 GPU 流程明确返回未完成清理，线程保留 2 秒供主机取样，随后执行原有 PSCI 复位保护。

USB 阶段值以十六进制传输，主机 JSON 保存十进制。`GpuStage26.h` 定义阶段编号，其中 3 为 GMU，4–5 为 CP 冷初始化和 ME_INIT，14–18 对应精确映射、PAS INIT_IMAGE、MEM_SETUP、AUTH_AND_RESET 和撤映射。7–9 为 CP 安全退出、GMEM 与恢复表、固定 MEM_WRITE，10–13 为 CP 停机、PAS 关闭、GMU 资源回收和 CX 资源归还。阶段表示执行位置，部分操作可在两次 USB 轮询之间完成。

2026-12-12，`hardware-desktop-expanded-a830-post-init-diag-01/` 在运行命令获接受后 1.094 秒采到阶段 1，并通过运行期 USB 双向各 65,536 字节的内容和计数校验。随后 USB 停止响应，约 32 秒后 ADB 确认 Android 在原槽 `_a` 开机。UEFI 日志和桌面截图均未回收。原脚本在每次 GPU 采样之间向尚未出现的 UEFI 端点查询，单次最长阻塞 4 秒。复测脚本在启动后的前 12 秒优先连续读取 XNU 阶段，之后用短超时探测 UEFI 日志。

这个候选的根卷路径由 XNUP 清单中的 `resident_root` 给出，指向 `desktop-expanded-audio-route/system-23g90.apfs`。`hardware-desktop-expanded-a830-post-init-diag-02/` 误选了外层较早的系统卷，已在 RAM 传输期间终止并重启至 Android，未执行 `oem run`。主机脚本现于设备操作前校验清单声明的根卷长度，复测拒绝了错误的 4,299,866,112 字节卷。

`hardware-desktop-expanded-a830-post-init-diag-03/` 使用清单所指的 4,638,081,024 字节根卷复测。分块 CRC、XNUP 回读和运行期 USB 双向 65,536 字节校验均通过。主机在 1.078 秒读到阶段 1，在 3.687 秒读到阶段 3（GMU），其后 USB 失联。ADB 确认 Android 在原槽 `_a` 恢复。现有阶段样本只能证明执行进入 GMU，USB 失联前仍可能经过若干更短的步骤。

`desktop-expanded-a830-post-init-trace/` 是包含整个 `cp=3` 批次的诊断候选。XNUP 为 25,277,144 字节，SHA-256 为 `ede7dc50051399ab2fc30667e052377b830d2c3b6a40d1f47070007a6b06a217`。启用 `ace6_gpu_trace=1` 时，在阶段切换处留出 250 毫秒供 USB 取样，保持 ZAP 认证后的立即撤映射。阶段 19 对应 GMU HFI，阶段 20 对应 ZAP 映射成功后的装载。arm64e、PAC 元数据、五个链式修复段、第一阶段哈希和根卷哈希均已复核。GMU、GX/RSCC 与 PAS13 的 ASan/UBSan 用例通过。官方 `common` 和两个社区仓库的远端分支头与当前固定参考 `f6255b6`、`1a13210` 和 `25b1109` 一致。

`hardware-desktop-expanded-a830-post-init-trace-01/` 记录阶段 `1 → 3 → 19 → 4 → 5 → 6 → 15 → 16 → 14`。最后一个阶段在 5.562 秒观测到，随后 USB 失联，Android 自行回到 `_a`，UEFI 日志未回收。23G90 在 arm64 的 `kmem_alloc_guard_internal` 禁止同时指定 `KMA_PAGEABLE` 和 `KMA_DATA`，这与旧版 ZAP 精确映射沿用的参数冲突。

`desktop-expanded-a830-post-init-vaonly/` 使用 `KMA_VAONLY | KMA_KOBJECT | KMA_DATA` 预留空的 16 KiB 虚拟地址范围，由精确映射建立其中单个 4 KiB 页表项。通过 23G90 arm64e 编译和链接。精确映射的主机模型按新分配参数和 `pmap_enter_options_addr` 接口复跑，48 个操作故障用例通过。XNUP 为 25,277,144 字节，SHA-256 为 `bad8489b2cf5e81eace5cbfba164912590f18073a2cc701a43aeededaf82d2e9`，除内核外的 XNUP 条目与追踪候选逐字节一致。

2026-12-12，`hardware-desktop-expanded-a830-post-init-vaonly-01/` 在 7.937 秒到达阶段 13。日志确认 4 KiB ZAP 单页映射已卸载，PAS13 认证与关闭成功。CP 的 BR 指针依次为 `10 → 12 → 23`，GMEM 保护和完整的 4 KiB 电源恢复表校验通过，固定 `MEM_WRITE` 回传 fence `1` 与 scratch `0x08750830`。SMMU 全局及两个上下文无新增故障位，三条流解绑、两个上下文和 GMU 共享内存释放。

同轮确认 PAC 自检、八核、`launchd.darwin` PID 1 和软件渲染主屏幕。XNU 报告 8,959 MiB 内存。运行期 USB 双向各校验 65,536 字节，120 秒定时退出记录 `quiet=1 pages=0 errors=0`。主机约 122 秒后开始取回 883,922 字节日志和 1272 × 2800 截图，随后重启至原 Android 槽 `_a`，ADB 确认 `sys.boot_completed=1`。全程仅临时 RAM 启动。截图中 Wallet 通知弹窗的背景及日历图标仍有绘制缺失。

新增同 SoC 参考为 `references/hakios-arm64e-dada/` 的 `f1ae906fcc43ba8f763663257724ba938fb820ab`。该项目在同一 XNU 版本上用 `RedwoodGPU.cpp` 把 IOSurface 像素缓冲区导入 GPU，并由 `gpu2/` 构建其 Metal 到 Turnip 路线，可用于核对 23G90 用户态和合成器接入。RAM 启动继续使用 Ace 6 的驻留根卷和板级资源回收机制。

### Adreno 830 批量填充、复制和完成栅栏

`ace6_gpu_cp=4` 在模式 3 的整批验证之后，按社区 `A830SelfTest.cpp` 的 PM4 顺序提交八项 `CP_MEM_WRITE` 填充与八项 `CP_MEM_TO_MEM` 复制。两次提交各自执行 `CP_WAIT_MEM_WRITES`，沿用现有 ring 的 `CACHE_CLEAN` 完成栅栏。地址限定在已有的 4 KiB scratch 页，分别使用 `+0x100` 和 `+0x200`。写入 WPTR 前逐字核对已经提交的命令和 ring 剩余空间。回收前再次核对命令、两组数据、scratch 页内的零填充及其余后备内存。阶段 21、22 用于观察填充和复制。当前完成方式为轮询，GPU 中断与桌面硬件合成仍待验证。

`desktop-expanded-a830-transfers/` 包含 25,261,528 字节的 XNUP，SHA-256 为 `9f96cb5fd3ca26097c842b76606e8ef9cf228c3794e9f419e2438e2c6e64618b`。arm64e 链接、PAC 元数据和五个链式修复段通过核验。沿用上一轮的第一阶段镜像、4,638,081,024 字节系统卷、辅助卷、identity、八核和 120 秒定时返回。主机 ASan/UBSan 模型使用社区 `NativeAdrenoRing` 验证 fence `2 → 3`，并拒绝 98 次命令或 ring 填充变动及 2,048 次 scratch 数据变动。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均复核原 SHA-256。

2026-12-12，`hardware-desktop-expanded-a830-transfers-01/` 在启动 8.484 秒后报告阶段 13。内核记录 `fill fence=2 rptr=63 words=8`、`copy fence=3 rptr=119 words=8` 和 `ACE6 CP TRANSFERS PASS`。停机后完整性比对通过，PAS13 关闭，两处 SMMU 上下文释放，三条流解绑，SMMU 全局及两个上下文无新增故障位。

同轮确认 PAC、自举后的八核调度与 `launchd.darwin` PID 1。XNU 报告 8,959 MiB 可用内存。运行期 USB 双向各校验 65,536 字节，定时退出时 `quiet=1 pages=0 errors=0`。主机在启动约 123 秒后取回 939,335 字节日志与 1272 × 2800 截图。截图确认软件渲染主屏幕和 Wallet 通知弹窗，弹窗背景及日历图标仍有绘制缺失。主机发送复位命令后约 27 秒，ADB 确认 Android 在原槽 `_a` 开机。本轮只临时 RAM 启动，分区刷写、擦除、格式化与切槽命令均为零。

小米 15 参考的 `gpu2/build_turnip_ios.sh` 和 `gpu2/build_plugin.sh` 给出 arm64e 的 Turnip 与 Metal 插件构建方式。其 `nativemetal-dada.patch` 针对 23G90 的 `_MTLDevice` 与纹理创建路径增加了适配，并通过 RedwoodGPU 的自定义 IOSurface 导入接口提交。Ace 6 的原生客户端仍使用 NativeAdrenoABI，移植前需要核对 Turnip 的设备查询、缓冲区和 fence 接口，以及 23G90 上插件加载与 IOSurface 生命周期。

### Turnip、Metal 与 IOSurface 合批

`hardware-desktop-expanded-a830-arm64e-turnip-01/returned-log.txt` 记录了上一轮真机基线。Turnip 1.4.354 创建及销毁 Vulkan 实例通过，`_MTLDevice` 的 23G90 实例占 656 字节，IOSurface CPU 侧测试通过 80 项检查。内核 GPU 填充与复制栅栏 `2 → 3` 通过。该基线尚未发布 NativeAdreno 服务，Vulkan 设备枚举返回 `status=-1`。该轮已取得软件渲染主屏幕截图与 859,280 字节日志，Android 恢复到原槽 `_a`。

`desktop-expanded-a830-native-client/` 加入 `ace6_gpu_client=18` 的 NativeAdreno ABI v2 服务，使 Turnip 可经 Ace 6 的 IOKit 传输查询设备、管理缓冲区和提交栅栏。23G90 arm64e 内核已链接，验证了五个链式修复段与符号解析。此内核与同一套 Turnip 探针进入下一个合批候选。

[build-metal-ios26.sh](../../devices/ace6/gpu/build-metal-ios26.sh) 使用 dada `f1ae906` 的两份补丁构建固定的 metal2vulkan `720ef1c` 与 AdrenoMetal `c6d29ca`。Rust 从当前 arm64e iOS 目标定义生成 `pauthtest` 目标，启用调用、返回地址、认证陷阱与内建指令的 PAC 支持。构建产出包括离屏探针、Metal Discovery bundle 以及 `build/metal-source-inputs.json`。来源记录包含补丁及产物摘要、补丁后 Git tree、编译工具版本与 Cargo 锁文件摘要。打包器核对来源记录与探针，将来源写入候选 XNUP 清单。

`desktop-expanded-a830-metal-iosurface/` 在同一份辅助 APFS 中依次运行 Turnip loader、Metal ABI、IOSurface CPU 检查、Vulkan 设备枚举及填充和复制，然后运行 Metal 离屏探针。探针通过 Ace 6 的 NativeAdreno v2 服务打开 Turnip，先验证两个 4 KiB 缓冲区的填充与复制，再将 64 × 64 BGRA 图案写入 IOSurface 纹理。纹理复制回共享缓冲区后，逐字节核对 IOSurface 映射和缓冲区数据。两个 Metal 提交各等待最多 10 秒，分别输出 `ACE6 METAL BLIT` 和 `ACE6 METAL IOSURFACE` 的结果。

桌面继续使用软件合成，Discovery bundle 已交叉链接，系统加载与硬件合成待真机验证。合批候选沿用八核、8.75 GiB 连续 RAM、120 秒内核返回和 150 秒主机等待。以运行期 USB 与返回日志确认服务发布、命令完成、DMA 清理及系统恢复，随后回到原 Android 槽位。V66 回退文件沿用各自的 SHA-256 校验记录。

合批 XNUP 为 37,904,392 字节，SHA-256 为 `428b7f43f7fdf114adb785c576e5602993f6e2ceab9ff93916fccef5cdd65453`。辅助 APFS 已回读，确认探针哈希、执行权限和 `rc.gpu` 顺序。系统卷和 V66 的 IMG、FD、XNUP、ADSP 传输文件均已复核 SHA-256。

2026-12-12，`hardware-desktop-expanded-a830-metal-iosurface-01/` 确认 arm64e PAC 自检、八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1。120 秒定时退出后，通过加载器 USB 取回 910,823 字节日志和 1272 × 2800 截图。截图显示软件渲染主屏幕，部分图标仍缺失。ADB 确认 Android 回到原槽 `_a`。

首轮中，USB 驱动拒绝与 37,904,392 字节 XNUP 重叠的旧 DMA 区。GPU 工作线程运行并安全回收，但三个 Vulkan 设备测试均在 `device-count` 返回 `-1`，Metal 在 `native-service` 停止。Turnip 的 `IOServiceMatching` 按 IOKit 类查找，探针传入的 `Ace6NativeVmDiagnostic` 是 registry 条目名，实际类为 `Ace6NativeVmDiagnosticService`。

`desktop-expanded-a830-metal-iosurface-fix/` 让 23G90 USB 使用已验证的 64 MiB 暂存区末尾 4 MiB，容量检查以 60 MiB 为边界。旧 DMA 布局和 23G90 布局分别通过 32 项 ASan/UBSan 检查。23G90 Vulkan 探针、Metal 探针和 Discovery bundle 均改用实际 IOKit 类名。新 XNUP 为 37,904,456 字节，SHA-256 为 `b02683fc34405002bc438151471f58559dfb9c8b7bd3ea86c1af982c989ac047`，保留 120 秒定时返回。

`hardware-desktop-expanded-a830-metal-iosurface-02/` 的运行期 USB 双向各校验 65,536 字节，阶段值为 `0x100 → 0x101 → 0x102`。USB 退出为 `quiet=1 pages=0 errors=0`，回收 944,945 字节日志和 1272 × 2800 截图，Android 在原槽 `_a` 开机。四个探针连接均成功打开 NativeAdreno 服务，各触发三个内核 GPU 自检作业，栅栏从 2 推进到 13。四个连接均关闭，DMA 资源安全回收。Turnip 在旧传输协议初始化处返回 `VK_ERROR_INITIALIZATION_FAILED`，因此 Vulkan 应用命令和 Metal 提交在该轮尚未执行。

[turnip-ios26-direct-iokit.patch](../../devices/ace6/gpu/patches/turnip-ios26-direct-iokit.patch) 让 23G90 的 Turnip 通过 Ace 6 的 IOKit 服务按 NativeAdreno v2 方法号直接发起结构化调用。内核仍执行既有的调用者、连接类型和方法参数检查。源输入记录包含这份补丁的 SHA-256，改动范围为 iOS 26 的 Turnip 后端。

`desktop-expanded-a830-metal-iosurface-direct/` 的 XNUP 为 37,896,264 字节，SHA-256 为 `ceaeaf6461a8b56d1acdd68cea62a9ff3c92aa9e43ef7d8d12c0cd279f68059e`。候选的六项 SHA-256 和辅助 APFS 回读均通过。系统卷继续使用 4,638,081,024 字节的 `desktop-expanded-audio-route/system-23g90.apfs`。

2026-12-12，`hardware-desktop-expanded-a830-metal-iosurface-03/` 确认 Turnip 1.4.354 识别 Adreno 830，Vulkan 队列的填充、复制及完整回读通过。Metal 的 4 KiB 缓冲区填充和复制、64 × 64 BGRA IOSurface 双路径回读均通过。内核收尾记录八次打开与八次关闭，五次应用提交全部完成，栅栏推进至 30，GPU 安全回收。

同轮验证 PAC、八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1。运行期 USB 双向各校验 65,536 字节，定时退出记录 `quiet=1 pages=0 errors=0`。取回 1,062,109 字节日志和 1272 × 2800 截图。截图确认软件渲染主屏幕，Wallet 弹窗背景、日历图标和部分小组件仍有绘制缺失。ADB 核对 Android 在原槽 `_a` 完成开机。本轮仅临时 RAM 启动。

### 23G90 Metal 框架发现

沿用 dada 的 `IOAcceleratorES → MetalPluginName → NSBundle` 路径。`ace6_metal_discovery=2` 在注册 `IOAcceleratorES` 前写入 `HakiosMetal` 和 `NativeAdrenoMetalDevice`。系统卷已有 `/System/Library/Extensions/HakiosMetal.bundle` 链接，指向辅助卷的 `/hakios/lib/HakiosMetal.bundle`。插件仅向 `ace6-metal-system-probe` 返回设备。探针调用 `MTLCreateSystemDefaultDevice`，核对加速器与设备的 registry ID，随后运行缓冲区 blit、IOSurface 回读和系统 QuartzCore `default.metallib` 加载。

`desktop-expanded-a830-system-metal/` 的 XNUP 为 48,525,464 字节，SHA-256 为 `f50361b496d19c4b1059400470ad620063a8fa8f6ae9dd68045ab7add940d02f`。31 个内核编译单元、五个链式修复段和六项候选 SHA-256 均通过验证。辅助卷回读核对了插件及探针的内容与执行权限。系统卷保留 23G90 原版 QuartzCore 着色器库，并通过原 SHA-256 校验。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件均通过原 SHA-256 校验。

`hardware-desktop-expanded-a830-system-metal-01/` 确认 Metal 框架只打开一次插件，设备与 `IOAcceleratorES` 的 registry ID 均为 `4294967610`。Vulkan 填充及复制、默认 Metal 设备的 4 KiB blit、64 × 64 IOSurface 双路径回读均通过。插件读取到原版 QuartzCore 库的 189 个函数。内核完成五次应用提交并安全回收，运行期 USB 双向各校验 65,536 字节，定时返回取回 1,043,896 字节日志和截图。Android 已回到原槽 `_a`。

首轮日志报告探针与插件各自定义了 `NBObject` 等 Objective-C 类。后续构建将直接加载探针与框架发现探针分别链接。`ace6-metal-system-probe` 仅调用系统框架，桥接实现和 Objective-C 类由插件提供。兼容性检查覆盖七项引导参数和进程名组合，ASan/UBSan 均通过。`desktop-expanded-a830-system-metal-isolated/` 的 XNUP 为 39,137,432 字节，SHA-256 为 `14aba8b4e6de91787ac0e8aab41f83cb98beddc2da9f3343723ce3eef9611780`。内核与系统卷沿用首轮输入，辅助 APFS 与六项候选摘要已复核。

2026-12-12，`hardware-desktop-expanded-a830-system-metal-02/` 复验通过，桥接层的重复类记录从 24 条降到零。日志第 1911–1919 行记录框架发现、Metal blit、IOSurface 回读和 QuartzCore 的 189 个函数。GPU 五次应用提交全部完成，栅栏达到 30，八个连接全部关闭，资源安全回收。PAC、八核、8,959 MiB 可用内存及 `launchd.darwin` PID 1 均通过。USB 双向各校验 65,536 字节，120 秒定时退出时记录 `quiet=1 pages=0 errors=0`。主机约 123 秒后取回 896,132 字节日志与 1272 × 2800 主屏幕截图。ADB 确认 Android 在原槽 `_a` 启动完成。两轮均为临时 RAM 启动。

当前主屏幕仍由软件合成，截图中的 Wallet 弹窗背景和日历应用图标有绘制缺失。离屏纹理回读走 Ace 6 的 NativeAdreno v2 主机内存导入路径，dada 的专用 IOSurface ID hook 和 GPU 面板呈现仍待接入验证。已确认驻留 APFS 中的 `backboardd` 带有 Ace 6 桌面 IOKit 连接检查所需的 `com.apple.backboardd` entitlement。

### 23G90 窗口服务器 Metal 候选

`package-turnip-ios26.py --desktop-metal` 通过 `ace6_metal_discovery=3` 将 `HakiosMetal` 设备开放给系统窗口服务器 `backboardd`。插件使用 23G90 系统卷上的 QuartzCore `default.metallib`，沿用 dada 在窗口服务器停用 framebuffer 压缩的设置，并通过 Ace 6 已有的 `0x43415232` 连接打开 NativeAdreno v2。该连接检查系统卷可执行文件和 `com.apple.backboardd` entitlement。桌面候选跳过占用同一客户端槽的离屏探针。

`desktop-expanded-a830-backboardd/ace6-23g90.xnup` 为 39,096,568 字节，SHA-256 为 `f3905fec3eb679680ce02d61dc32849a7c81b7f333bd35f7849d5c02ade04668`。候选的 arm64e、五个链式修复段、辅助 APFS 回读及六项 SHA-256 均通过，XNUP 低于 60 MiB USB DMA 边界。11 项主机检查覆盖桌面模式、原系统探针、旧桌面模式和拒绝条件。第一阶段和系统卷沿用可回退的 RAM 镜像，V66 的 IMG、FD、XNUP 和 ADSP 传输文件均通过原 SHA-256 校验。

2026-12-12，`hardware-desktop-expanded-a830-backboardd-01/` 确认 `backboardd[33]` 通过系统 Metal 框架打开 Adreno 830，并导入 1206 × 2622 BGRA IOSurface。首个桌面提交返回 `kIOReturnUnsupported`（日志第 1833 行），重启的 `backboardd` 又遇到 `BoAlloc` 返回 `kIOReturnNoMemory`（第 10763 行起）。QuartzCore 将 `default.metallib` 当作 `MTLBinaryArchive` 打开时报告 `InvalidFile`，此前用 `MTLLibrary` 已从同一文件枚举出 189 个函数。

同轮验证八核、8,959 MiB 内存、`launchd.darwin` PID 1 及运行期 USB 双向各 65,536 字节。GPU 安全回收。120 秒定时退出后取回 1,542,819 字节日志和 1272 × 2800 截图，截图停在 UEFI 返回画面，未通过桌面呈现验收。ADB 确认 Android 在原槽 `_a` 启动完成。

`desktop-expanded-a830-backboardd-compat/` 将 dada `base/tools/dada-ios.sh` 的 `CA_DISABLE_FILTER_MERGING=1`、`CA_DISABLE_TILE_SHADERS=1` 和 `CA_DISABLE_INLINE_SDFS=1` 加入桌面候选。同时在窗口服务器的 IOKit 错误日志中记录固定队列现有的拒绝码、位置和细节，以及失败的 BO 分配参数。XNUP 为 39,096,696 字节，SHA-256 为 `6276e6d36f68ac50637c263681c45ec12616ca5e3f0f80799dc68225c3d69904`。31 个内核编译单元、五个链式修复段、辅助卷回读及六项文件摘要均通过。

`hardware-desktop-expanded-a830-backboardd-02/` 确认三项 CoreAnimation 设置生效。第 1846 行报告 `reason=137`、`where=0x0c02c4cc`、`detail=0x56`。`RuntimeSubmissionPlan.h` 的规则 37 拒绝未支持的操作码，Mesa 的 `adreno_pm4.xml` 将 `0x56` 定义为 `CP_SET_PSEUDO_REG`。Turnip 在 GMEM 的 VSC 分箱配置发出此包。现有 `TU_DEBUG=sysmem` 在遇到尚未分配后备内存的临时附件时仍可能选择 GMEM。

本轮运行期 USB 双向各验证 65,536 字节，GPU 工作线程到达已回收阶段 `0x102`，USB 退出为 `quiet=1 pages=0 errors=0`。取回 1,542,924 字节日志和 1272 × 2800 截图。截图显示 UEFI 返回画面。ADB 确认 Android 回到原槽 `_a`。

`desktop-expanded-a830-backboardd-sysmem/` 复用所固定的 UniXNU Turnip 构建已有的 `sheng-tum=s`，令桌面渲染通道为临时附件也使用系统内存。窗口服务器的前四次成功提交和栅栏完成写入日志，便于区分客户端绘制和内核自检。XNUP 为 39,096,728 字节，SHA-256 为 `d64ca4b51049f4e76c53c39c4b7a41a6dae2c12bec444be44d94736704256e05`，31 个内核编译单元、五个链式修复段、辅助卷回读和六项摘要通过。

`hardware-desktop-expanded-a830-backboardd-03/` 在 `backboardd` 连接接受了 fence 8–11，并确认 fence 8 完成。随后提交触发 `reason=161`（`RuntimeSubmissionPlan.h` 第 61 条），对应快照偏移 `0x0c034000` 处的 A8xx GMEM 纹理描述符，记录的行距字段为 `0x1380`。本次日志未包含描述符的高度、基址和层步长，无法确定具体违反哪项范围条件。Mesa 的 `tu_set_input_attachments()` 会同时构建 GMEM 和 SYSMEM 两个描述符及 draw state，尚待确认被拒绝的描述符来自哪条路径。设备丢失后，重启的 `backboardd` 多次请求 64 MiB 非连续 BO 并收到 `kIOReturnNoMemory`。

同轮验证 PAC、八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1，运行期 USB 双向各校验 65,536 字节，GPU 到达已回收阶段 `0x102`。取回 1,219,727 字节日志和 1272 × 2800 截图。截图显示 UEFI 返回画面，硬件桌面呈现未通过。ADB 确认 Android 在原槽 `_a` 开机。

`desktop-expanded-a830-backboardd-block16/` 采用 dada `NativeAdrenoMetalPlugin.mm` 的 16 MiB 窗口服务器分块，在初始化 Vulkan/Metal 桥接层前设置 `M2V_BLOCK_MB=16`。XNUP 为 39,084,616 字节，SHA-256 为 `2a116b2744ca49e183008989ac87164a08a4f6963a2f690d57690b25af781e29`。六项文件摘要和辅助 APFS 回读均通过。用于临时启动的第一阶段是候选目录内的 `ace6-stage1-ramboot.img`，SHA-256 为 `ecee4027bafba3b13bb488b2cb26dbeb0bbc4625f2a5e08f35fcb4a858d3f224`，与上一轮成功进入 XNU 的第一阶段相同。旧工作目录里的独立 IMG 在解压固件卷时失败，设备由操作者手动恢复到 Android。

2026-12-13，`hardware-desktop-expanded-a830-backboardd-block16-04/` 使用候选目录中的第一阶段完成临时启动。PAC、八核、8,959 MiB 可用内存及 `launchd.darwin` PID 1 均通过。启动后 109.687 秒，通过 USB 观察到 GPU 回收阶段 `0x102`。USB 双向各校验 65,536 字节，定时退出记录 `quiet=1 pages=0 errors=0`，取回 1,543,093 字节日志和 1272 × 2800 截图。Android 在原槽 `_a` 完成开机。

本轮日志未见上一轮的 64 MiB BO 请求失败。窗口服务器连接提交 fence 8–11，确认 fence 8 已完成。第 1870 行仍触发 `reason=161`，`where=0x03034000`，`detail=0x1380`。IOSurface 样点均为零，截图为 UEFI 返回页面，窗口服务器硬件桌面未通过。测试脚本现于重启设备前校验 XNUP 清单摘要和候选目录内第一阶段清单摘要。实测错误的独立 IMG 在主机预检即被拒绝。

`desktop-expanded-a830-backboardd-sysmem-state/` 在上述 16 MiB 分块基础上重编了固定版本 Turnip。`ACE6_DESKTOP_METAL=1` 使该进程的渲染 pass 始终选择系统内存，包括由不同线程录制的主、副命令缓冲区。`tu_set_input_attachments()` 对 GMEM draw state 发出禁用组，同时继续生成系统内存输入附件。命令验证器的地址和范围校验保持启用。39,084,792 字节的 XNUP 通过辅助 APFS 回读与六项文件摘要验证，SHA-256 为 `4c6c9ec4071a3e5bcc384855802a29683ae5f3956f6570527ba874801bdcf2bb`。

2026-12-13，`hardware-desktop-expanded-a830-backboardd-sysmem-state-01/` 越过固件卷解压并进入 XNU。返回日志第 1841–1844 行记录 fence 9–11 已接受，保留的日志中无 `reason=161`。第 1885 行记录一次栅栏等待超时，第 1892 行记录 `backboardd` 首次完成 surface 1 的绘制并回读非零像素。帧缓冲日志记录空层与 surface 2 交替呈现，surface 2 的最后 GPU 提交标记为 0。操作者看到苹果标志持续频闪，锁屏和桌面均未出现。

同轮运行期 USB 双向各校验 65,536 字节，GPU 在启动 109.719 秒后报告回收阶段 `0x102`。120 秒定时返回，USB 退出记录 `quiet=1 pages=0 errors=0`。回收 1,543,286 字节日志和 1272 × 2800 截图。截图为 UEFI 返回页。ADB 确认 Android 在原槽 `_a` 开机。

帧交接参照 dada 的 `RedwoodGPU.cpp` 和 Ace 6 V271。Metal 桥接层提交前通过 IOSurface Mach send right 登记渲染目标，GPU 工作完成并同步缓存后释放写入登记。23G90 帧缓冲工作线程在读像素前等待该写入，超时时保留上一帧，日志记录对应的 surface ID 和完成代数。专用连接使用原有 `backboardd` 可执行文件和 entitlement 检查。窗口服务器的栅栏日志记录不同的 fence，并在超时时记录栅栏号和等待预算。桌面候选打包验证内核和插件两侧的交接补丁摘要。

`desktop-expanded-a830-frame-handoff/` 从 `desktop-expanded-usb-runtime-phy` 基线打包。32 个内核编译单元、五个 arm64e 链式修复段、辅助卷回读和六项文件摘要均通过。XNUP 为 39,093,832 字节，SHA-256 为 `624a65cbce9eb9e1243d50ac04336081c04f81070bd9578075966415d2b1bed7`。V66 的 IMG、FD、XNUP 和 ADSP 传输文件均重新通过原 SHA-256 校验。

前两次测试均在主机准备根卷分块时遇到 D 盘空间不足，加载器接受重启并回到 Android 原槽 `_a`。主机脚本现将分块、XNUP 回读和截图原始数据放入系统临时目录，并在重启设备前核对临时目录可用空间。

2026-12-13，`hardware-desktop-expanded-a830-frame-handoff-03/` 完成 4,638,081,024 字节根卷的分块校验和 XNUP 回读。第 1862 行是 fence 13 的零预算轮询超时，第 1867 行确认该 fence 完成。第 1869–1872 行记录 `backboardd[33]` 回读 surface 1 的非零 BGRA 像素、提交交接 token 1，以及显示线程执行 `swap=1 layer=0 surface=1 generation=1`。保留的日志中只有这一组交接和呈现记录，之后数次进程采样的提交、绘制和 pipeline 计数均未推进。回收的 1272 × 2800 截图显示 UEFI 返回页，硬件锁屏和桌面呈现尚未验收。

同轮确认八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1。运行期 USB 双向各校验 65,536 字节，GPU 在启动后 109.828 秒达到已回收阶段 `0x102`。120 秒定时退出记录 `quiet=1 pages=0 errors=0`。USB 取回 1,542,934 字节日志，ADB 随后确认 `sys.boot_completed=1` 和槽位 `_a`。本轮使用临时 RAM 启动。

用 common APFS 工具检查了当前系统卷，并与解包的 23G90 QuartzCore 目录核对。其中的着色器资源是 9,009,456 字节的 `default.metallib`。两处的 QuartzCore 目录均无 V271 所用的 `default.pipelinelib`。首次呈现前，`MTLBinaryArchive` 已对 `default.metallib` 返回 `InvalidFile`。保留的日志中还有大量重复的 `DeviceLost`，原始日志中段因回传缓冲区容量被丢弃，首次 GPU 失败的原因仍待定位。common 源码有 `oem recording`，Ace 6 这轮使用的专用 RAM 固件命令表目前只有 `oem screenshot` 对应的画面回收路径。

同轮清理删除了 `ace6-23g90-resident/system-23g90.apfs` 和 `desktop-exclave/system-23g90.apfs` 两份早期生成卷。原清单内的 SHA-256 留作历史记录，D 盘实测释放 8.319 GiB。清理后按原清单复核了帧交接候选、按键通过的软件桌面、离屏 Metal、`desktop-touch-01` 共用根卷以及 V66 回退，共 25 份文件。

### GPU 帧停滞与设备丢失

`desktop-expanded-a830-device-loss/` 沿用 dada `f1ae906` 的 Metal 前端和上一轮的帧交接内核。Turnip 保存进程内首次设备或队列丢失的原因，Metal 桥接在首个及每 256 个失败的 `commandBuffer` 请求中记录该原因。八线程主机测试验证后续错误不会覆盖首次原因。候选 XNUP 为 39,093,832 字节，SHA-256 为 `a0174bc64f4bbd7e3942a45adc7ce67258f8830a6e39f1d92e0f4216dec99f26`。六项候选摘要、辅助卷回读和第一阶段摘要均通过。

2026-12-13，`hardware-desktop-expanded-a830-device-loss-01/returned-log.txt` 第 1921–1937 行记录两个桌面栅栏完成，GPU 写入 surface 1 和 surface 2，显示线程分别呈现对应的 generation 1。第 2283–2618 行的六次窗口服务器采样中，提交、绘制及 pipeline 计数维持在两次。第 2841 行记录 Turnip `tu_knl_darwin.cc:1449` 的 `submit failed: 0xe00002c7`（`kIOReturnUnsupported`）。该错误在 GPU 诊断窗口末段出现，时间与预设的 105 秒服务窗口接近。窗口关闭日志位于本轮未能保留的日志区段，现有记录尚无法确认该错误是否由清退触发，也未解释更早的两帧后停滞。纹理和无复制缓冲区仍有重复的 `DeviceLost`，本次限流只覆盖 `commandBuffer`。

PAC 自检、八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1 通过。运行期 USB 双向各验证 65,536 字节，启动后 110.609 秒观察到 GPU 阶段 `0x102`，USB 退出记录 `quiet=1 pages=0 errors=0`。在运行命令后约 122.3 秒取回 1,542,931 字节日志和 1272 × 2800 截图。截图为 UEFI 返回页，锁屏与硬件桌面尚未验收。测试只使用临时 RAM 启动，ADB 确认 Android 在原槽 `_a` 启动完成。

### 2026-12-13 D 盘回收

前一轮回收 8.319 GiB，本轮分阶段实测再回收约 8.84 GiB。旧 `system-metal-image-v1/system.apfs` 和 V162 快照里的同一文件共释放 2.31 GiB。其原 SHA-256 与所保留的 `system-with-adsp.bin` 前 2,475,671,552 字节一致。99 个摘要完全相同的重复产物改用 NTFS 硬链接，共用文件数据并保留各历史路径，实测回收 2.15 GiB。397 个旧产物原位无损压缩，压缩前后 SHA-256 一致，再回收 0.60 GiB。

只整理 `UniXNU-Ace6` 发行版内本项目生成的缓存，包括两个已替代 Metal 构建的 Cargo 缓存、LLVM 的 Ninja 构建产物和旧 KVA42 实验的 1,044 个目标文件。两次运行 `fstrim` 并压缩其 VHDX，D 盘实测回收合计 3.79 GiB。以宿主差值结算，Linux 内释放和 `fstrim` 报告的虚拟空间无需另计。压缩后重新启动发行版，确认 23G90 SDK、rootfs、cryptex、当前 Metal bundle 和候选 XNUP 可访问，已安装 clang 能执行。

本轮结束时 D 盘空闲约 17.03 GiB。硬链接去重后，主要剩余占用为项目 WSL VHDX 50.19 GiB、历史构建目录 17.42 GiB、23G90 IPSW 10.73 GiB、23G90 RAM 启动工作目录 10.37 GiB。WSL 内约 21.87 GiB 是解包后的 23G90 rootfs 与 cryptex。Android `super.img` 实际占用约 9.32 GiB，原 iOS 16.5 `20F66` IPSW 占用 5.74 GiB。原始 Android 镜像、IPSW、SDK 和社区参考继续保留。V66 的 IMG、FD、XNUP、ADSP 传输文件，以及软件桌面、离屏 Metal 和当前候选重新通过清单 SHA-256 校验。

### 硬件桌面异步合成

`desktop-expanded-a830-async-metal/` 对照 dada `f1ae906` 的 `base/tools/dada-ios.sh`，在 `--desktop-metal` 下移除软件桌面沿用的 `CA_DISABLE_ASYNCHRONOUS=1`。新候选与 `desktop-expanded-a830-device-loss/` 共用内核、第一阶段和驻留根卷，其余启动参数一致。Metal 桥接将命令缓冲区、纹理和缓冲区等操作的 `DeviceLost` 合并输出，首个错误后至多每五秒输出一次累计次数及 Turnip 的首次原因。窗口服务器在第 2、8、24 次采样输出 dada 已有的提交、调度、回调和资源等待计时。

XNUP 为 39,097,896 字节，SHA-256 为 `99976b78c1b9572a6a002165019e95eda20a46b61e20e49f2c2c24e3c1d61f57`。六项候选摘要、辅助卷回读和 arm64e 内核契约通过。V66 的四份回退文件再次通过原摘要校验。

2026-12-13，`hardware-desktop-expanded-a830-async-metal-01/returned-log.txt` 第 5594–5646 行记录第 3–6 次 Metal 提交完成，显示线程呈现第三帧（surface 1，generation 2）。第 5910 行记录下一次提交的首次拒绝 `reason=109 where=0x0fa34158 detail=0 count=0xb5`，随后 Turnip 报告 `DeviceLost`。GPU 在约 110 秒完成回收。PAC、八核、8,959 MiB 可用内存、`launchd.darwin` PID 1 与运行期 USB 双向各 65,536 字节均通过。约 121.6 秒后取回 1,157,316 字节日志和 1272 × 2800 的 UEFI 返回页截图。Android 回到原槽 `_a`。

### 23G90 GPU 命令验证器

`reason=109` 对应生成版 `Ace6RuntimeSubmissionPlan` 的规则 9。旧版最多登记 512 个命令流节点，失败时 `where` 是触发拒绝的 PM4 地址操作数在命令快照中的偏移，`detail` 取默认值零，`count` 是提交时登记的缓冲区数（181）。23G90 的 IOKit 和 GPU VM 编译单元现直接引用同一份 `RuntimeSubmissionPlan.h`。这份验证器通过哈希表去重节点与重定位记录，使用邻接表检测环，最多验证 8192 个节点、32768 条边及 32768 个重定位，并检查缓冲区所有权、权限和地址范围。12 组 ASan/UBSan 主机用例通过，包含大图容量、环检测、重定位去重和描述符检查。

`desktop-expanded-a830-shared-planner/` 完成 32 个 arm64e 编译单元的构建。XNUP 为 39,049,016 字节，SHA-256 为 `4d414a1af57b065638d4639fbf4cd1c765fa1485db294b4e2de196a8b43beb49`。六项文件摘要、辅助卷回读及五个内核链式修复段通过。候选只更新了 XNUP 的内核条目，继续使用上一轮的第一阶段、Turnip、Metal 插件、驻留系统卷与 120 秒定时返回。

2026-12-13，`hardware-desktop-expanded-a830-shared-planner-01/returned-screen.png` 回传的 GOP 画面可见锁屏壁纸、日期和上滑提示。这张截图没有逐帧渲染来源。GPU 驱动收尾记录 20 次应用提交全部完成，栅栏达到 39，资源安全回收。日志中未再出现 `reason=109`。第 5814 行起出现 25 MiB BO 分配失败，第 5723 行已记录 12.17 MiB IOSurface 分配失败。第 7862 行记录自动上滑，第 7981 行记录重启后的 `backboardd[268]` 在 `tu_cs_end_sub_stream+0xe4` 崩溃。另有 `/private/var` 的 SQLite 写入报磁盘已满及 RunningBoard 结束 SpringBoard 的记录。稳定桌面尚未通过。

PAC 自检、八核、8,959 MiB 可用内存和 `launchd.darwin` PID 1 通过。运行期 USB 双向各校验 65,536 字节，约 121.8 秒取回 1,444,573 字节日志和截图。ADB 确认 Android 在原槽 `_a` 开机。

同轮核对后清理了 `full-userland-v1/system.apfs`，其摘要与 V66 ADSP 传输文件的等长前缀一致。随后清理已替代的 WSL 编译产物并对项目 VHDX 执行 `fstrim` 和压缩，两项合计使 D 盘空闲增加 4.54 GiB，达到约 21.36 GiB。V66、软件桌面、离屏 Metal 和当前候选通过原摘要校验。

### 窗口服务器命令流分配

在上轮 dylib 中，`backboardd` 的返回地址对应 viewport 动态状态。在 `tu_cs_begin_sub_stream_aligned` 返回后，原代码直接进入 `tu6_emit_viewport` 和 `tu_cs_end_sub_stream`，分配失败时可能访问无效子流。[Turnip 补丁](../../devices/ace6/gpu/patches/turnip-ios26-substream-allocation.patch) 沿用 Mesa FDM 邻近路径的 `vk_command_buffer_set_error`，处理动态状态、viewport、scissor 和 shader constants 子流的分配错误，并移除非 FDM 分支中同一状态的重复生成。

`desktop-expanded-a830-allocation/` 合入上述 Turnip 构建与 XNU 分配诊断。可选的 `--allocation-diagnostics` 在 IOKit 记录内核缓冲区的失败阶段，并在相关内核 VM 分配失败时记录错误码、范围及实时物理页计数。候选继续使用同一驻留 APFS、Metal 插件及 120 秒定时返回。34 个内核编译单元、五个 arm64e 链式修复段、辅助卷回读和六项文件摘要通过。XNUP 为 39,057,656 字节，SHA-256 为 `d2f5e0e461c79844822c63b94a7d67c3d456cdaa1c9f95b79403ab3bce625d15`。

`hardware-desktop-expanded-a830-allocation-01/` 的 GPU 完成 94 次应用提交，栅栏推进至 125，资源安全回收。16 KiB BO 分配返回 `kIOReturnNoResources` 后，`backboardd` 在 `tu6_write_lrz_reg` 和 `tu_init_hw` 两处发生空地址崩溃。25 MiB BO 在内核共享数据地址范围分配时返回 `KERN_NO_SPACE`。同轮 `ramfs` 只用了 33,645 个配额页（总计 286,688），已出现页分配失败。其后备 slab 同样申请 `KMA_DATA_SHARED`。运行期 USB 双向各校验 65,536 字节，取回 1,049,232 字节日志及 UEFI 返回页截图，Android 在原槽 `_a` 恢复。

`desktop-expanded-a830-draw/` 合并 [Turnip 分配修复](../../devices/ace6/gpu/patches/turnip-ios26-draw-allocation.patch) 和内核诊断。Turnip 在命令流开头检查预留结果，LRZ 和空顶点参数状态通过现有子流接口分配，绘制入口向上传递记录错误。IOKit 记录失败时的窗口及对象占用，XNU 对共享范围分配失败采样记录容量和最大对齐空洞。沿用上一轮驻留系统卷和 Metal 插件，XNUP 为 39,057,768 字节，SHA-256 为 `816201cdeceec3b70ec90ea18b4c74a9722d1f3dfc6f0522f7f166218d695968`。六项候选摘要均通过。

### 修复子通道分配失败后的窗口服务器崩溃

`desktop-expanded-a830-subpass-01/` 使用固定的 Mesa `85fda3b`、Turnip 补丁 `turnip-ios26-subpass-allocation.patch`（SHA-256 `b66575750baf45fcc898db962f7ee3ea3af1ce8ce02f0d3b6d366c5b4335a2cb`）重新构建，已纳入 `source-pins.json`。修复在发射子通道条件包前预留命令空间，沿用 Mesa 的 `vk_command_buffer_set_error` 传播分配错误。687 项 Ninja 构建完成。XNUP 为 39,054,408 字节，SHA-256 `fd27bfe09508747ce1cd45e352fd11439686a6bf4780fba8a65f339b42cdd9f4`。候选只更换该构建所需的图形辅助 APFS，内核、启动参数、23G90 驻留根卷、Metal AIR 和 NativeAdreno 插件沿用上一轮输入。候选清单六项摘要通过。

2026-12-13，`desktop-expanded-a830-subpass-01/test-run-01/` 通过临时 RAM 启动，PAC 自检 `ROUNDTRIP-OK`、八核、8,959 MiB 内存和 `launchd.darwin` PID 1 均正常。USB 运行期服务通过双向各 65,536 字节校验。2.5 秒收到启动日志快照，30 秒计划点在 31.4 秒回收日志，此后持续回收到 111.1 秒。GPU 阶段到达回收值 258（`0x102`），120 秒定时退出后取回 1,530,631 字节日志与 1272 × 2800 屏幕帧缓冲。Android 自动恢复到原槽 `_a`，`sys.boot_completed=1`。本轮没有刷写设备分区，V66 四份回退文件摘要通过。

关键崩溃签名 `tu_emit_subpass_begin<A8XX>+0x368` 未再次出现，25 MiB 共享 KVA 申请后的该子通道空指针写入得到避开。设备锁屏帧缓冲中可见壁纸、日期和上滑提示。窗口服务器在后续提交里因 GPU 堆内存压力仍无法分配 16 KiB 和 25.5 MB 缓冲区。首先记录 `native-metal: heap refused`、`e00002be` 和 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，随后 `backboardd[33]` 在 `tu_clear_attachments_generic+0x158` 对空地址写入并重启。恢复的 `backboardd[332]` 再次遇到 25,526,272 字节 BO 失败，错误沿命令缓冲区提交路径传播。日志记录当时 GPU 映射窗口 256 MiB、其他对象 71.7 MiB，连续两次 25.5 MB 请求都失败。渲染进程恢复后仍持续呈现锁屏帧，当前主要阻塞已从子通道分配失败转移到通用附件清除路径未完整处理 Vulkan 分配错误，以及 GPU 堆回收不足。桌面上滑和持续稳定性仍未验收。

### 实时帧来源、窗口服务器重启和返回窗口

`desktop-expanded-a830-clear-01/` 修正 Turnip 的附件清除分配检查。运行期日志仍出现 BO 后备申请失败。该轮另一处崩溃的 Turnip 返回地址按实际加载基址换算为 `+0x10860c`，位于 `tu_upload_shader` 的 `memcpy` 之后，前面的 `tu_cs_alloc` 缺少失败检查。

`desktop-expanded-a830-frame-capture-01/test-run-01/` 回收了 19 张 64 × 140 帧样本。每张样本的 `xnu-frames.json` 条目记录 swap、图层、IOSurface、生产者 PID、代次、Metal 完成令牌和翻页请求。GPU 交接标记表示已完成的 Metal 输出被显示线程读取。CPU 写锁完成会清除旧的 GPU 令牌。显示层执行清屏时另记清屏事件。样本取自 XNU 帧缓冲，当前样本均未发出翻页请求，面板锁存状态未得到验证。

该轮第 15–17 帧在约 0.56 秒内记录了非黑、全黑、非黑的 GPU 交接样本。第 33 帧另有显示层主动清屏。`backboardd` 在共享后备申请失败和 256 个对象槽用尽后多次重启。`runtime-log-090.txt` 和 `runtime-log-105.txt` 记录后续的命令流空地址写入。30 秒计划点在 31.5 秒成功回收日志，GPU 退场为 `safe=0`，56 次提交中 55 次完成。ADB 确认 Android 回到 `_a`。

`desktop-expanded-a830-bind-01/` 合入着色器上传、缓存 flush、管线绑定和顶点缓冲绑定的分配检查。XNUP SHA-256 为 `11519135bb9a08fd27d23d467e884711eb9b1bee703ed7e006cc44539c302831`，六项文件摘要通过。真机样本包括 23 张 GPU 交接帧和 9 张 CPU 写锁帧，后者出现在后续 PID 357。第 46 和第 207 帧分别代表两条路径，均呈现黑底加载指示。运行期 USB 双向各 65,536 字节通过，31.5 秒回收预定日志。GPU 退场为 `safe=0`，57 次提交中 56 次完成。UEFI 末尾日志和 GOP 画面未回收，ADB 确认 Android 在原槽 `_a` 启动。

二次发生的 `dyld` `SIGBUS` 按实际装载地址定位。`runtime-log-100.txt` 中 `libhakios26.dylib` 的首个返回地址为 `+0xadf0`，对应 `rw_sample` 调用 `dladdr` 后的指令。桌面 Metal 因此使用 common 已有的 `sample=0`，并通过运行期 USB 继续回收逐帧来源和日志。

`desktop-expanded-a830-capacity-180-01/` 验证了 180 秒 XNU 返回和 USB 退场。该内核用了早期展开的 GPU 源码，服务窗口实为 105 秒。`desktop-expanded-a830-nosample-180-02/test-run-01/` 的新内核确认了 165 秒 GPU 窗口，安全退场时 33 次提交全部完成。主机发出 `run` 后 31.5 秒回收预定日志，85.8 秒收到首批帧。共保存 113 张全黑样本，其中 1 张有 GPU 交接标记、3 张为显示层清屏、109 张来源未知，均未记录翻页请求。日志仍记录 256/256 个 BO 槽已用尽，窗口服务器随后因 SIGSEGV 重启。定时返回后取回 1,542,924 字节最终日志与 1272 × 2800 GOP 帧缓冲，Android 回到 `_a` 并完成启动。

`desktop-expanded-a830-nosample-240-01/` 沿用 180 秒对照轮的内核、辅助卷、设备标识和驻留根卷，仅调整 XNUP 的 `loader_return_after`。180 秒轮次在加载器接受 `run` 前传输 4,638,081,024 字节根卷约耗时 138 秒。这段传输独立于 XNU 返回定时器。为延长慢启动后的观察时间，本轮 XNU 定时返回取 240 秒。内核根据同一参数计算 225 秒的 GPU 服务预算，主机从 `run` 起预留 270 秒等待日志返回。打包桌面 Metal 时可通过 `--desktop-return-seconds 240` 复用该设置。新 XNUP 的 SHA-256 为 `4223df2fca92f9d6d30f7e98f0dafb34011530c89ba8e57e4e493a877dd15c7c`，六项候选文件与 V66 四项回退文件均通过摘要校验。

`desktop-expanded-a830-nosample-240-01/test-run-01/` 的根卷传输及 XNUP 回读约耗时 139 秒。加载器 PAC 自检和 XNU USB 双向 65,536 字节校验均通过。主机在 31.5 秒回收预定日志，并在 85.6 秒收到唯一一张 XNU 帧样本。该样本为 64 × 140 全黑，记录 GPU 交接及 `backboardd[33]` 的 Metal 完成令牌，未请求翻页。SpringBoard 有 15 个不同 PID 因 `SIGBUS` 退出，稳定锁屏与桌面尚未验证。GPU 服务在约 225 秒结束，`safe=1`，6 次提交全部完成。`run` 后约 241.4 秒取回 752,107 字节最终日志，UEFI GOP 截图显示加载器的成功返回信息。测试脚本随后重启设备，Android 在原槽 `_a` 完成启动。整轮仅使用 RAM 启动。

### 23G90 共享缓存分页与 GPU 对象容量

240 秒对照轮的 dyld 共享缓存 slide 为 `0x1a0a0000`。SpringBoard 重复故障指令位于 `.01` 子缓存偏移 `0xea5ac`，对应故障地址位于 `.33.dylddata` 偏移 `0x68a4330`。首次故障地址落在 `.05` 偏移 `0x169f420`。其他进程的故障还涉及 `.48`。用 common 的 APFS 工具从驻留根卷取出四个 decmpfs 类型 4 子缓存，逐文件 SHA-256 和八个故障页均与 IPSW 解包原件一致。

common `f6255b6` 和 dada `f1ae906` 都在 APFS `pagein` 中经 UPL 映射后调用 `apfs_read_file`。候选启用 `--paging-diagnostics`，分别记录 UPL 映射失败和 APFS 读取错误。XNU 用户态缺页分派记录 `KERN_MEMORY_ERROR` 的地址及访问类型。三类信息用于将用户态故障与运行期分页失败对应起来。

`backboardd` 的桌面连接通过 `openSession()` 打开固定 IB 的 automatic 会话。该入口现按桌面连接配置 1024 个 BO 对象槽，普通诊断入口沿用 256。ASan/UBSan 下用模拟 IOKit 和 wide automatic VM 复核两条入口，分别同时持有 1024 和 256 个 BO，超额分配被拒绝，关闭前全部回收。主机桩模拟桌面调用者准入，另有固定 IB 来回提交和 fence 回归通过。设备日志在桌面连接打开时记录 `object-limit`。

`desktop-expanded-a830-paging-240-01/` 的 XNUP SHA-256 为 `6cd70ee1f01611405ffb754e6f778e245dc291571a35bbe29055647d21f1797a`。34 个 arm64e 编译单元完成构建，五个链式修复段、六项候选摘要和四项 V66 回退摘要均通过。候选沿用 4,638,081,024 字节驻留根卷、240 秒 XNU 返回、225 秒 GPU 预算和 270 秒主机等待。`test-run-01/host.txt` 确认加载器接收并校验了 2.5 GiB 根卷，随后记录下一块的准备响应，主机日志没有运行命令。2026-12-14 复查 ADB、fastboot 和 Windows 当前 USB 设备列表，均未检测到 Ace 6。该候选的 XNU 启动、运行期回收和 Android 恢复待真机验证。中断轮日志保留，已清除由该轮留下的 512 MiB 主机临时分块。

社区 Ace 6 的 `MiniFramebufferFlip.inc` 用双缓冲，并以 `CTL_FLUSH` 清零和接口帧计数追踪面板接收。该实现也注明 UEFI 截图读取固定的 A 缓冲。项目保存的 Ace 6 设备树确认连续 splash 保留区为 `0xfc800000` 起 43 MiB。采用双缓冲前仍需通过真机确认当前 DisplayDxe 使用的管线与控制路径。现有 XNU 样本的 GPU 交接、CPU 写入、显示层清屏及未知来源分别记录，面板接收状态独立验收。[社区 Ace 6 显示驱动](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/k90-gpu/iokit/Kernel/MiniFramebufferFlip.inc)

2026-12-14，`desktop-expanded-a830-paging-240-01/test-run-02/` 完成根卷分块校验和 XNUP 回读。PAC 自检通过，XNU 以八核和 8,959 MiB 启动，`launchd.darwin` 为 PID 1。运行期 USB 双向各校验 65,536 字节，2.8 秒收到首份日志，31.7 秒收到 30 秒计划点日志。225 秒 GPU 退场时 12 次提交全部完成，240 秒定时返回后收回 956,489 字节最终日志及 1272 × 2800 GOP 截图。ADB 确认 Android 在 `_a` 完成启动。

上述对照轮执行了两次自动上滑。209 张 64 × 140 XNU 样本均有 GPU 交接标记，其中 208 张非黑，合计三种像素内容，均未记录翻页请求。样本包含苹果标志和锁屏。GOP 截图叠有 UEFI 返回信息，底部仍显示上滑提示，稳定桌面和面板接收尚未验证。日志中没有采到 APFS 或用户缺页诊断事件。SpringBoard 出现不同 PID，现有日志不足以确认先前的 SIGBUS 已修复。

桌面连接的 1024 个 BO 槽在分配失败时实际使用 334 个。IOKit 诊断将故障定位到内核共享数据区的 `KERN_NO_SPACE`，涉及 16 MiB 和 25 MiB 等 BO。该区容量约 1.40 GiB，RAMFS 也在约 30,051 页时出现 slab 分配失败。XNU 为该尺寸级别的 guard object 一次申请四个槽，16 MiB 和 25 MiB 分配的新 chunk 分别需要 64 MiB 和 128 MiB 的连续虚拟地址，超过对照轮报告的约 35.8 MiB 最大空洞。

`desktop-expanded-a830-private-ramfs-240-01/` 在根卷分段传输期间终止。源码复核发现 arm64 XNU 对 `KMA_PAGEABLE | KMA_DATA` 有运行期断言。主机在 `run` 前中止传输，UEFI 收到重启命令，ADB 确认 Android 回到 `_a`。该轮保留主机日志和 XNUP 元数据。

修订版 `--private-ramfs-backing` 使用 dada `f1ae906` 与同机型 23G90 社区分支 `89072c1` 的 `ramfs_page_alloc()` 标志组合 `KMA_KOBJECT | KMA_DATA | KMA_ZERO`，并保留其 `KMA_NOPAGEWAIT` 规则。两个参考均按单页分配，本候选保留 common 的 2 MiB slab。RAMFS 通过复制在 slab 与 vnode UPL 之间传送数据，用户映射使用 UPL 页。slab 的物理页在分配时驻留，空 slab 整体释放。该选项用于验证共享虚拟地址压力，默认仍采用 common 的可分页共享 slab。[同机型 23G90 RAMFS](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/hackios-xnu-kernel/xnu/files/bsd/miscfs/ramfs/ramfs.c)

`desktop-expanded-a830-private-ramfs-240-02/` 使用同一根卷、第一阶段和启动参数。35 个 arm64e 编译单元及五个链式修复段通过验证，非内核 XNUP 条目逐字节一致。XNUP SHA-256 为 `cd9e7721c9c1823e1d6263c5307ace567bf61b7bda9680d59af05ee2103559eb`。构建清单分别记录加速器发现补丁和 RAMFS 补丁的摘要。V66 的 IMG、FD、XNUP 和 ADSP 系统传输文件再次通过原 SHA-256 校验。

修正版真机通过八核启动，XNU 报告 8,959 MiB，PAC 为 `ROUNDTRIP-OK`，`launchd.darwin` 到达 PID 1。USB 双向各核对 65,536 字节，主机在 `run` 后 2.6 秒取得第一份运行期日志，在 31.4 秒取得 30 秒采样点的日志。240 秒定时返回后取回 777,048 字节最终日志和 1272 × 2800 UEFI GOP 截图。USB 退场报告 `quiet=1 pages=0 errors=0`，GPU 已接受的 9 次提交全部完成，Android 在原槽 `_a` 恢复启动。

两次自动上滑都有记录。214 张 XNU 样本均有 GPU 交接标记，其中 213 张是同一种非黑图样，1 张全黑，全部 `flip_requested=false`。桌面稳定显示与面板接收仍待真机确认。最终日志未再记录上一轮的共享 VA `KERN_NO_SPACE`、RAMFS slab 分配失败和 BO 后备分配失败，仍出现 Metal heap `OutOfMemory(Device)`。首次上滑后的提交拒绝为 `reason=146 where=0x03040000 detail=3 count=0x164`，随后出现 `DeviceLost`。该码对应 `RuntimeSubmissionPlan::texture()` 的错误 46，现有日志不足以定位具体子条件。

### 主机主动返回

沿用 common `f6255b626910bede2f147b91f763af359119fd9f` 的 `oem stop` 和 `loader_live.stop` 协议。Ace 6 的运行期 USB 端点 `ACE6XNU01` 在 `OKAY` 的 bulk IN 传输成功后发布请求。内核轮询该标志，通知 GPU 停止服务并等待队列排空，然后由主动返回和定时器共享同一条退场路径。返回由启动核心交接给 UEFI，最终日志经 `ACE6RAM01` 回收，主机随后重启至 Android 并校验原槽。[common 命令处理](https://github.com/oosexgang/hakios-xnu-kernel/blob/f6255b626910bede2f147b91f763af359119fd9f/arch/arm64/boot/src/commands.c)

`test-resident-ramboot.py --runtime-usb --active-return-after SECONDS` 在 `run` 获接受后至少等待指定秒数，取得通过长度及 CRC 校验的运行期日志尾部后发令。加 `--runtime-frames` 会同时要求可用的运行期帧。加 `--active-return-match REGEX` 会等待日志尾部命中本轮所需的事件。发令前的快照保存为 `runtime-log-before-stop.txt`。请求、应答、UEFI 日志出现和 Android 恢复的时间写入 `host.txt`。手动控制可用 `fastboot -s ACE6XNU01 oem stop`。

`desktop-expanded-a830-active-return-01/` 沿用 `240-02` 的根卷、第一阶段、启动参数和 240 秒内核兜底。只替换 XNUP 内核条目，35 个 arm64e 编译单元及五个链式修复段通过验证，XNUP SHA-256 为 `4d28d2272d9f031c3a603ee0f6174c003a72b7228303814bf6e3fea5fc606cca`。主机模拟通过主动返回、旧镜像回退、USB 应答丢失、日志条件未满足及残留 DMA 拒绝验收。V66 的四个回退文件已重新核对原摘要。主动返回候选仍待真机测试。

2026-12-14，`hardware-desktop-expanded-a830-texture-diagnostics-01/` 使用纹理描述符诊断候选临时启动。PAC 和八核路径启动，运行期 USB 双向各校验 65,536 字节。主机在 XNU 运行 116.8 秒时收到帧和日志快照后发送 `oem stop`，XNU 通过主动返回路径退场，USB 报告 `quiet=1 pages=0 errors=0`，GPU 30 次提交全部完成，取回 759,047 字节日志和 1272 × 2800 GOP 截图，Android 在原槽 `_a` 完成开机。运行期 64 × 140 样本按 metadata 标记为 37 张 `gpu-handoff` 和 1 张 `framebuffer-clear`；只有两张 GPU 交接样本非黑。最终 GOP 截图属于 UEFI 返回画面，不能作为 XNU GPU 桌面帧证据。

纹理诊断记录 `reason=146 where=0x0d670000 detail=3`，随后提交因 `DeviceLost` 被拒。新增的 16 个 descriptor dword 显示格式码 `0x62`、尺寸 248 × 136、2048 字节行距和 72 个 4 KiB 层页。对照 Mesa 派生 `a6xx.hpp`，`FMT6_16_16_16_16_FLOAT` 为 98（`0x62`）。`RuntimeSubmissionPlan::texture()` 原来只按 4 字节像素规划 RGBA8 行宽及线性访问范围，因此拒绝了 RGBA16Float 描述符。源码现按格式限定的 4 或 8 字节像素计算行宽和线性范围，并保留 tiled 分配范围检查。独立主机用例覆盖 RGBA16Float 接受、行宽不足拒绝和层范围不足拒绝。

2026-12-14，`hardware-desktop-expanded-a830-rgba16-01/` 使用新链接的 23G90 arm64e XNUP 临时启动。PAC 自检 `ROUNDTRIP-OK`，启动八核并进入 `launchd.darwin`。运行期 USB 双向各校验 65,536 字节，主动返回请求在 101.2 秒获确认，最终日志 828,815 字节，USB 收尾为 `quiet=1 pages=0 errors=0`。Android 回到原槽 `_a` 并完成启动。本轮没有刷写分区。

32 张 XNU 运行期样本均标记为 `gpu-handoff`，只有三组 surface、PID、generation 和 Metal 完成令牌。前两张令牌分别为 1 和 2，像素相同。后 30 张均为令牌 7，像素也彼此相同。所有样本的 `flip_requested` 均为假。GOP 截图来自 UEFI 返回阶段。该轮无法确认 GPU 持续渲染或桌面可交互。

`returned-log.txt` 记录了 35 次 `MiniIOSurface: no memory`。在首次 `OutOfMemory(Device)` 和 `reason=146 where=0x0fb10000 detail=3` 前，已有 12,664,832 和 12,763,136 字节的表面分配失败。随后出现 `DeviceLost`。`rgba16-02` 的构建清单缺少前一轮的私有 RAMFS 和分配诊断选项，现有日志不足以断定这次分配失败的具体原因。

### A830 可变格式纹理和 RAMFS 回归

`returned-log.txt` 第 4666 行的 `0x11f88000` 满足 4 KiB 对齐，`0x800` 偏移只用于合成子视图测试。按 Mesa Turnip `fd6_view.cc` 第 350–365 行的 A8xx 分支，深度在 dword 1，dword 5 的 `0x80000000` 是 `MUTABLEEN`。该纹理为 256 × 192 的 RGBA16Float，行距 2048 字节，整层 96 个 4 KiB 页。提交规划器允许 TILE6_3 使用此标志，校验 BO 页对齐、视图 64 字节对齐和整层归属。首次完成相关提交时输出 `ACE6 DESKTOP MUTABLE RGBA16 COMPLETE`，桌面 GPU 退场时输出 `mutable-rgba16-completed`。

2026-12-14，ASan 和 UBSan 下 13 组提交规划测试通过。`build-env/test-automatic-board-v264.sh` 以固定的 native16 源码和 UniXNU-Adreno830 测试接口运行，4 次连接均关闭，3 次渲染提交和 1 次导入纹理提交全部完成。5 次等待只计 4 次完成，33 个 BO 引用全部释放。此项使用主机模拟 GPU。

`desktop-expanded-a830-mutable-ramfs-01/` 使用 v112 内核、`--private-ramfs-backing --allocation-diagnostics` 和 180 秒定时返回。私有 RAMFS、分配诊断及主动返回补丁的摘要与 `texture-diagnostics-01` 相同。与 `desktop-expanded-a830-mutable-03` 对照，XNUP 仅内核条目变化。36 个编译单元完成链接，五个修复段、六个候选文件、驻留系统卷与 V66 四个回退文件通过校验。XNUP 为 39,108,840 字节，SHA-256 为 `e4760ef8d2998630642889229480789269ff5aa0f3fa958f0979bac271badb75`。该候选待真机验证。

本轮运行脚本使用 `--runtime-usb --runtime-logs --runtime-frames --active-return-after 75 --active-return-seen 'ACE6 DESKTOP (MUTABLE RGBA16 COMPLETE|SUBMIT REJECT|DEVICE LOST)' --screenshot`。主机在最低运行时间前约每 5 秒检查日志尾部，保留已通过 CRC 的匹配记录。达到时间要求后再取实时日志和帧，随后发 `oem stop`。零时限 fence 轮询超时不触发返回。若未命中，保留内核定时返回。`xnu-frames.json` 记录像素摘要、相邻样本像素是否相同及各 GPU 图层是否重复上一次交接。

### A830 单级纹理视图与桌面 GPU 地址窗口

v114 在第二次自动上滑后收到 `reason=102`，要求从纹理视图的基址起保留 `0x46f000` 字节。25 MiB 的 BO 在该基址之后还有 `0x3ce000` 字节。Mesa Turnip `85fda3b` 的 `fd6_view.cc` 用已经计入 `fdl_surface_offset()` 的基址描述视图，并把父纹理的层步长写入 `ARRAY_SLICE_OFFSET`。320 × 672 RGBA8 当级的完整对齐范围为 `0xd2000` 字节。v115 按 `fd6_layout.c` 的 16 行高度对齐校验该范围，同时验证层步长、单 BO 归属及读权限。测试覆盖两份真机描述符和对齐行跨尾，拒绝相邻 BO 拼接。

2026-12-15，v115 完成 4,638,081,024 字节系统卷传输和 XNUP 回读。进入 PID 1，八核运行，XNU 报告 8,959 MiB，USB 双向各 65,536 字节通过校验。收到 10 张 `gpu-handoff` 样本，含苹果标志、锁屏和首次上滑动画中的局部画面。运行期尾日志记录三份可变 RGBA16Float 纹理随 fence 64 完成。随后的 1206 × 2630 纹理出现 `OutOfMemory(Device)`。主机的 `oem stop` 在 97.0 秒获应答，设备直接恢复到 Android 原槽 `_a`。本轮留有通过 CRC 的运行期尾日志和帧，UEFI 最终日志未回收。

v116 对照 UniXNU-Adreno830 的 2 GiB GPU 地址空间布局，给桌面客户端分配从 `0x10000000` 起的 1 GiB IOVA。原 128 MiB 私有命令快照移到 `0x58000000`，探测和租约窗口位于两者之间。首次映射超过旧 512 MiB 界限时输出 `ACE6 DESKTOP VA ABOVE 512M`，退场时输出峰值。主机已验证高地址映射、相邻窗口边界、4 次提交与 33 个 BO 引用回收。XNUP 的 SHA-256 为 `b9c1dff5a2f5fd9154f5fe3a52e4c37aad3e7b59ce5c29f8f257963c17f4f58e`，与 v115 相比只替换内核。 [UniXNU 地址空间分配](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoPublish.h)

`--active-return-desktop` 在验证过的运行期日志中观察 GPU 失败或手势脚本结束。脚本结束后的第一份帧快照记录序号基线。随后采集至少横跨 10 秒的同一进程 GPU 完成和不同像素，以免重复交接触发返回。主机在发送 `oem stop` 前保存日志和帧，180 秒内核兜底仍启用。

v116 完成两次自动上滑，USB 运行期帧捕获到主屏幕、Dock 和第二页应用图标。44 张样本都有 GPU 交接记录，43 个独立进程与完成令牌组合和 39 种像素摘要，其中 3 张为黑帧。GPU 安全退场前完成全部 140 次提交，11 次提交使用了单级 tiled 子视图路径。主机在 XNU 运行 130.609 秒时发起返回，取回 807,830 字节日志及 UEFI GOP 截图，Android 在原槽 `_a` 完成启动。面板时序及实体触控仍待确认。

v116 的 BO 后备分配曾拒绝 25,526,272 字节请求，当时 BO 槽位使用 520/1024。最终日志将同类失败定位到 `KMEM_RANGE_ID_DATA_SHARED`（6），`kr=3` 由 `kmem_find_space()` 返回。该日志同时记录 128 MiB 的表面空隙统计，尚不足以判断单次拒绝的具体搜索约束。GPU 的 IOVA 峰值映射为 513,310,720 字节，窗口容量为 1 GiB。

### A830 桌面 BO 内存池

v117 移植 UniXNU-Adreno830 的启动期预留策略。桌面 GPU worker 在启动上下文前从 512 MiB 尝试连续内存池，失败时逐次减半至 64 MiB。已有的 16 KiB native16 BO 分配器从池内切分、归还并合并空闲区。池容量、缓存属性设置结果及实际分配命中数可从 USB 日志查询。GPU 和 IOKit 退场证明通过后，驱动确认所有 extent 已合并，恢复默认缓存属性，完成并释放描述符。主机 ASan 和 UBSan 验证了缩减、残留 BO 拒绝、描述符失败保留及完整归还。 [UniXNU-Adreno830 启动阶段](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/Adreno830Start.cpp#L1335-L1350)

v117 的 `desktop-expanded-a830-bo-pool-01/` 保留首阶段、辅助卷、驻留 23G90 APFS 和启动参数。XNUP 的唯一变化条目是内核，镜像 SHA-256 为 `40c69b3ed051fe795122d3f4f4b04ed8be8e3a1772519f272ac784e3a6f977b0`。36 个编译单元和 5 个链式修复段通过链接及打包验证，V66 的四个回退文件已按原摘要复核。

v117 的真机测试 `hardware-desktop-expanded-a830-bo-pool-01/` 记录了 512 MiB 池、`wc=1`、865 次命中、3 次回落和 496,680,960 字节使用峰值。退场时 `retire=0 live=0 extents=1`，511 次 GPU 提交全部完成。未记录后备分配失败或 `OutOfMemory(Device)`，仍有 `OutOfMemory(Heap)`。主机在 `run` 后 144.234 秒发送返回命令，`ACE6 RUNTIME EXIT reason=3` 之后才出现 Metal 的 `DeviceLost`，最终日志有完整的 GPU 和 USB 退场记录。Android 恢复于原槽 `_a`。

98 张样本包括 97 次 GPU 交接和 1 次显示层清屏。过程中出现壁纸、主屏幕及 App 资源库。触控控制器报告 `down=8 move=35 up=8`，读写和解码错误均为零。随后首次 SpringBoard 进程因 `SIGBUS` 退出，6 个重启进程在同一地址再次失败。后段帧中 GPU 完成令牌持续增加，像素内容为黑底重载指示器。采集脚本现将 SpringBoard 崩溃作为独立的故障返回条件。

按 v117 共享缓存 slide `0x1f32c000` 核对，首次故障 PC 对应 `.23` 偏移 `0x470d78`，访问地址对应 `.33.dylddata` 偏移 `0x3cca4b0`。重启故障分别对应 `.01` 偏移 `0x114910` 和 `.44` 偏移 `0x1376000`。从驻留系统卷取出的这四个文件的 SHA-256 均与本机 23G90 IPSW 解包件一致。

v118 的 `desktop-expanded-a830-springboard-01/` 加入 APFS 分页诊断，记录 XNU 用户缺页返回的非 `KERN_INVALID_ADDRESS` 异常码。前 16 次逐项记录，后续按二的幂次采样。XNUP SHA-256 为 `0bf32baec45e1019a5fc2a04ab15699f7ef5aa5dab265db44def197ddda22d33`。首次真机测试收到 64 张帧样本，包含带弹窗的主屏幕。141.640 秒发起主动返回并收到应答，Android 在 `_a` 启动。UEFI 最终日志缺失，无法确认 GPU 和 USB 退场。为覆盖这种情况，主机在应答后优先轮询 UEFI，若 3 秒后 XNU 端点仍在线，最多保留首份和最新一份通过长度和 CRC 校验的运行期尾日志。

v118 第二轮 `hardware-desktop-expanded-a830-springboard-02/` 采集到 39 张 GPU 交接帧，包含锁屏、主屏幕、第二页和 App 资源库。触控报告 `down=11 move=45 up=11 bad=0`。返回日志未记录 SpringBoard 崩溃或 APFS 分页错误。缓冲池使用峰值 499,400,704 字节，775 次命中和 5 次回落。主机因 25,690,112 字节 BO 后备分配失败引发的 `OutOfMemory(Device)` 主动返回。日志将错误定位至 IOKit 共享地址区。126 次 GPU 提交全部完成，池已释放，USB 安全退场，取回 1,006,291 字节日志并恢复 Android `_a`。

v119 只改变压缩池的两项启动参数，采用 `--desktop-compressor-mib 2048`。XNU 的 `vm_compression_limit=131072` 指定 2 GiB 的压缩池虚拟地址预留，`kern.compressor_pool_multiplier=6` 使名义输入页预算与 3 GiB × 4 的配置相同。物理 RAM 窗口、内核、辅助卷、设备标识、GPU 池和 23G90 系统卷均不变。压缩池上限缩小对更重负载的影响仍需评估。该对照参考 [K90 的物理窗口及内核区间记录](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/7614461c2b98b233fc40276a2e88d78667c97011/docs/analysis/2026-12-10-k90-memory-window.md) 和 [dada 的压缩池启动参数](https://github.com/superboyyy/hakios-arm64e-dada/blob/f1ae906/base/tools/dada-ios.sh#L35)。XNUP SHA-256 为 `7f6592e8819c2072fda0148fc3382c6cccbf45f1ffba35c422cef6ab2bf67a10`。

v119 的真机测试 `hardware-desktop-expanded-a830-compressor-2g-01/` 完成八核、PAC 和 USB 回环。主屏幕可见壁纸、图标和 Dock，触控收到 7 次按下和 7 次抬起。24 张 GPU 交接样本中有 18 个不同的完成令牌和 13 种像素摘要。第 26 张序号之后的 6 张样本都沿用令牌 61、surface 2 和 generation 26，图像也相同。后续手势没有对应的新显示内容，不能据此判定桌面持续可交互。该轮没有记录 SpringBoard 崩溃、后备分配失败、用户缺页错误或 APFS 分页错误。缓冲池峰值仅 418,349,056 字节，932 次命中且没有回落，负载低于 v118 第二轮。2 GiB 预留仍作为对照选项。

GPU 服务 165 秒预算用尽后开始退场，全部 67 次提交完成，池完整归还。随后出现客户端 `DeviceLost`。主机在 170.453 秒时发令，172.047 秒时 UEFI 日志已可读。最终日志 767,608 字节，USB 报告 `quiet=1 pages=0 errors=0`，Android 在原槽 `_a` 完成启动。主机现在会将 GPU 服务结束后的客户端错误单独分类。手势完成并达到最短采集时间后，如果连续 15 秒没有新的 GPU 交接且像素相同，会记录空闲并请求返回。该规则已通过主机模拟及 v117 至 v119 真机记录回放，尚待下轮真机验证。

### v120 与 v121 的 Metal 回调和主动返回

本轮先检查 [common e0a081a](https://github.com/oosexgang/hakios-xnu-kernel/commit/e0a081abc507a8856b09576efbfb901dfc7497de) 的 BoardGPU 预分配与故障归属、[2d101f8](https://github.com/oosexgang/hakios-xnu-kernel/commit/2d101f8c6bcd4b9871ed94508b1642f27fb90720) 的 CAMetalLayer 阻塞处理，以及 [AdrenoMetal bfb49d4](https://github.com/UniXNU/AdrenoMetal/tree/bfb49d4e7230e03898a51dea0d51c2ba79e69645)。这里的桌面只向 backboardd 发布设备，使用 dada 的 Metal 前端和 NativeAdreno 队列。没有启用 Arcturus 应用层钩子，也没有替换为 BoardGPU 的分配器。

v120 的 `metal-ios26-command-buffer-callbacks.patch` 从 [545f65b](https://github.com/UniXNU/AdrenoMetal/commit/545f65bf3395ad80407faffc13aec7bf98e458d9) 和 [e14b5d0](https://github.com/UniXNU/AdrenoMetal/commit/e14b5d02e8155cc1e16d2bdd83f1619ba18fcbba) 移植私有回调锁、晚注册回调和失败提交的调度通知。dada 专有的 `giveSlot` 同样移出调用方可持有的对象锁。社区的 `test-command-buffer-monitor.py` 在原版实测超时，在移植版通过。运行 `python3 hakios/devices/ace6/gpu/test-metal-callbacks-ios26.py /root/ace6-turnip26/metal-dada-desktop-air-01/nativemetal/NativeBridgeMetalFrontend.mm` 可在 WSL 中重跑上游用例和额外的完成顺序、单次归还测试。用例从本机参考仓库读取上述固定提交。

Metal 每 3 秒记录提交、回调、处理完成及当前等待数。GPU 工作线程每 5 秒记录提交和回收数、环形队列提交和硬件写回的 fence、当前 IOKit 方法及持续时间。零时限轮询未命中单独计数。一次有时限的内核等待到期后，Turnip 仍可以继续下一次等待。

v120 的 `desktop-expanded-a830-callbacks-01/` 使用 XNUP `67a2ec194c79ca21bbad99ca114d5ab13e0c602db00fed05e0ba5754652e9580`。真机 `hardware-desktop-expanded-a830-callbacks-01/` 在 31.7 秒收到了 30 秒计划日志。49 张 XNU GPU 样本包含 49 个令牌、42 种像素摘要。锁屏、主屏幕弹窗、第二页、重新出现的锁屏和主屏幕依次可见。序号 69 后另有 12 个新令牌，首尾相隔 10.55 秒，包含 8 种像素。未记录硬件翻页请求，无法用这些采样确认实体面板的频闪情况。旧版本的锁依赖可在主机上复现，尚不能断定它是 v119 停顿的唯一原因。

主机在 144.578 秒发出一次 `oem stop` 并收到应答。第一个通过 CRC 的退场快照 `runtime-log-after-stop-first.txt` 显示 `reason=3`，176 次 GPU 提交中有 175 次完成，驱动报告 `safe=0`。后续客户端失去服务。手机回到 Android 原槽 `_a`，未收到 UEFI 最终日志。该轮只能确认运行期画面与返回命令收发。

v121 对照 [UniXNU NativeAdrenoUserClient::releaseAll](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoUserClient.cpp) 的先等待再释放顺序。桌面连接使用固定 IB 的 automatic 队列。停止接收新请求后，在撤销视图前以 100 毫秒为单位等待最后的 fence，沿用原来的 3 秒停止预算。超时保留映射并重试，硬件完成或缓存校验失败继续隔离资源。主机 `build-env/test-desktop-fence-v121.py` 用 ASan 和 UBSan 通过延迟完成、禁止新提交、失败保持资源和私有命令快照回归。主机 `test-resident-return.py` 另测 GPU 连接计数、两处 fence 一致性、缓冲池及工作线程退场。实机 v121 镜像 `desktop-expanded-a830-drain-01/` 与 v120 的 XNUP 仅内核条目不同，SHA-256 为 `78cd783805bd0f128f2639f87f4c623d12495e7e5b24e13d4dc6b8d889e1dd91`。

2026-12-15，v121 真机记录保存在 `hardware-desktop-expanded-a830-drain-01/`。根卷分块校验和 XNUP 回读通过。八核、PAC 往返、PID 1 及运行期 USB 双向各 65,536 字节均通过。2.6 秒取到首份日志，31.8 秒取到 30 秒计划日志。XNU 报告 8,959 MiB，可用物理窗口沿用 v119 配置。

`xnu-frames.json` 的 69 张样本包括 68 张由 backboardd 交接的新 GPU 帧和 1 张显示层清屏。GPU 帧有 68 个令牌和 51 种像素摘要，包含苹果标志、锁屏、主屏幕，以及再次出现锁屏和主屏幕的过程。自动手势完成并达到最短采集时间后，序号 69 之后的 18 个新令牌持续 12.20 秒，出现 16 种像素。S3910 触控计数为 `down=6 move=97 up=6 bad=0`，读取和解码错误均为零。没有看到 SpringBoard 或 backboardd 崩溃。所有样本均为 `flip_requested=false`，实体频闪和再次出现锁屏的原因仍待确认。

143.203 秒主机发出唯一一次返回命令。GPU 工作线程的 `reason=3` 之后，最后一笔 fence 188 两次返回超时，第三次检查记录 `status=0 outstanding=0`。DRAIN 和 RETIRE 均为 181/181，连接两开两闭，缓冲池峰值 428,883,968 字节，894 次命中，零回落，退出时 `live=0 extents=1`。工作线程 `safe=1 finished=1`，USB `quiet=1 pages=0 errors=0`。146.328 秒 UEFI 日志可读，取回 709,532 字节最终日志，ADB 确认 Android 在原槽 `_a` 启动。新增的主机退场检查在本轮日志回放中通过。

运行期仍有 12 次正等待预算到期、5 次 BoFree 返回忙，以及自动堆不足后的独立纹理分配。未记录设备内存不足，负载没有达到 v118 第二轮的峰值。DeviceLost 出现在 GPU 退出标志之后。后台仍有 nearbyd 等进程异常。后续性能排查应着重比较提交耗时、硬件完成和 IOSurface 交接，本轮多次采样的 Submit 持续时间已超过 200 毫秒。UEFI 截图独立保留，不参与 GPU 帧统计。

### v122 与 v123 的提交开销和完成回收

对照 [Ace 6 移植](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110) 的 `AnnibaleGPUMemory.inc`、[UniXNU NativeAdrenoVm](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoVm.cpp) 和 [NativeAdrenoSubmit](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoSubmit.cpp)，并复核本项目冻结的 native16 实现。v122 在第一次清空 128 MiB 私有命令镜像后，按上一笔实际写入的上界清空，计入被拒绝的提交。私有 RAM 的比对以 64 字节为组，保持逐字检查。只读且无写入用途的导入缓冲区由 VM 在提交前清理，可写缓冲区保留显式同步。

v122 镜像 `desktop-expanded-a830-submit-cost-01/` 的 XNUP SHA-256 为 `fd9e068ca7d7e85a96c0dcd61a1256ba5c0b267c0040b03b7d96e911ed3fa35c`。对应 `hardware-desktop-expanded-a830-submit-cost-01/` 采到 34 张 GPU 交接样本、29 种像素，能看到锁屏、主屏幕、第二页和设置列表滚动，随后停在令牌 186。触控计数为 `down=16 move=231 up=16 bad=0`。工作线程从 111,029 到 141,029 毫秒始终报告提交 194、回收 193，硬件已写回 fence 201。Metal 仍有一笔回调未完成。主机在 148.234 秒主动返回，关闭连接时回收到 194/194，151.359 秒可读取 UEFI 日志。最终日志 890,778 字节，Android 回到原槽。九个提交阶段的均值之和约 69.51 毫秒。

v123 参考 UniXNU 的 `retireCompletedLocked()`、[NativeAdrenoPublish](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoPublish.cpp) 和 A830 的异步回收。在桌面固定 IB 队列中，由 VM 工作线程或下一笔提交发起零时限检查。未完成时保持忙状态，完成后走原有校验、缓存同步和资源释放路径，保留历史 fence 查询。沿用活动队列的 1 毫秒轮询，没有改动硬件中断。

v123 镜像 `desktop-expanded-a830-auto-retire-01/` 的 XNUP SHA-256 为 `f1c7216dba12436a9d6d1e6723e64096633acc06e94acddffb44c620e3d7d9b3`。对应 `hardware-desktop-expanded-a830-auto-retire-01/` 中，工作线程回收 11 笔，提交前回收 3 笔，连续采样未再观察到同一笔硬件已写回却长期未回收。最后 489/489，fence 502，连接四开四闭，池峰值 514,277,376 字节，19 次回落，退出时完整归还。九个阶段均值合计 56.61 毫秒。95.897 至 136.286 秒共回收 311 笔，期间桌面服务发生重启，无法据此推算稳定帧率。

84 张 GPU 样本中，原 backboardd PID 33 有 45 张，重启后的 PID 405 有 39 张，共 72 种像素。设置列表之后出现黑屏、锁屏、主屏幕和资源库。原进程两次记录 `stage=object-slots`，16 KiB 分配碰到 1024/1024 上限，Turnip 报 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，随后在 `tu_CmdBindIndexBuffer2KHR` 发生 SIGSEGV。手势基线后的 28 张新样本来自重启后的进程。没有面板翻页请求。主机在 144.922 秒发送一次返回命令，148.062 秒 UEFI 日志可读，取回 1,078,773 字节。USB 安全退场，ADB 确认 Android 回到原槽 `_a`。

### v124 的桌面缓冲对象容量

[UniXNU NativeAdrenoVm.h](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoVm.h#L29-L33) 记录了渲染服务在 1024 和 4096 个对象时分配失败并崩溃的案例。[NativeAdrenoPublish.h](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoPublish.h#L290-L296) 为渲染服务分配 16,384 个对象。Ace 6 原有全局 VM 支持 32,768 个对象，桌面客户端和提交规划器分别只支持 1024 和 2048 个。本轮把两者、令牌映射表、CPU 视图和提交记录统一到 16,384。按上游实现将 CPU 视图表改为首次使用时在堆上分配，关闭时检查视图已撤销再释放，满足 XNU 的 IOUserClient 固定分配上限。普通诊断连接仍为 256 个对象，每笔提交仍最多 128 个根 IB。1 GiB GPU 虚拟窗口、512 MiB 后备池、128 MiB 命令镜像和物理内存配置未变。

`build-env/test-runtime-submission-plan-v23.sh` 的 ASan/UBSan 用例覆盖 16,384 个记录、最后一个槽位的纹理引用、重复句柄、地址重叠和超限拒绝。`build-env/test-desktop-fence-v121.py` 通过 10 组测试，新增场景在模拟的 IOKit 环境同时映射 2,058 个 BO，访问令牌 1025 和 2049，验证显式解除映射和关闭时撤销，三笔提交累计归还 6,174 次引用。`test-resident-return.py` 的 6 组测试覆盖运行期异常识别和峰值检查。主机已将 backboardd 崩溃、槽位耗尽和 Vulkan 设备内存不足纳入主动返回条件。`summarize-desktop-run.py` 按进程区分 GPU 令牌，并记录提交时映射数量峰值与窗口占用。

`desktop-expanded-a830-render-slots-01/` 的 XNUP SHA-256 为 `68aca62002ff510b0a31b93edd5d8dff0370438c98512a4f214a8f24011ba17a`。相对 v123 仅内核条目变化，六项文件摘要均通过。

2026-12-15，`hardware-desktop-expanded-a830-render-slots-01/` 的根卷 4,638,081,024 字节逐块验证，XNUP 回读一致。PAC 往返和八核通过，XNU 识别 8,959 MiB。USB 双向各 65,536 字节验证通过，2.5 秒取回首份日志，31.5 秒取回 30 秒计划日志。一次运行期 CRC 查询超时，后续恢复。所有 58 张 GPU 交接样本均来自 PID 33，有 58 个令牌、54 种像素，包含锁屏、主屏幕、资源库、设置列表、子页、返回主屏幕和控制中心。触控记录 `down=17 move=308 up=17 bad=0`。未见 SpringBoard 或 backboardd 崩溃。没有采到面板翻页请求，未验证实体屏幕频闪。`gpu-frame-samples.png` 仅使用 XNU 的 GPU 交接数据。

桌面映射峰值 1,363 个，超过旧上限。映射字节峰值 744,816,640，窗口最高偏移 846,790,656。第一次 `stage=backing` 发生在 1,245/16,384 个对象，池内 473,661,440 字节，其他后备 179,339,264 字节，导入 77,037,568 字节。后续相同尺寸的 16,891,904 字节请求对应 `ACE6 IOKIT KMEM failure=4 stage=virtual-range kr=3 range=6`，Turnip 和 Metal 记录设备内存不足。共享区最大空隙日志不足以解释具体分配限制。512 MiB 池峰值 498,221,056 字节，1,261 次命中，28 次回落。不能从回落次数推断失败次数。

主机识别 Vulkan 错误后于 130.656 秒请求主动返回，132.250 秒 UEFI 日志可用，取回 956,158 字节，Android 在原槽 `_a` 完成启动。工作线程主动回收 3 笔，下一次提交前回收 4 笔，最后 338/338，fence 345，两开两闭，退场 `safe=1`，池无残留，USB `quiet=1 pages=0 errors=0`。九个阶段均值之和 62.14 毫秒。记录到 43 次有时限等待到期。此次故障返回早于手势后持续采样阶段，不具备长时间稳定性结论。

### v125 的 GPU 后备内存对照

参考 [UniXNU 的预留策略](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/NativeAdrenoMemory.cpp#L155-L176) 和 [Adreno830Start](https://github.com/Shad0w23333/Adreno830/blob/1a1321056ffc5428ae925f4680093718b46ca7c2/Adreno830Start.cpp#L1335-L1341)。v124 首次失败时自有 BO 合计约 623 MiB。据此将 Ace 6 首选预留量设为 768 MiB，预留失败保留原 512、256、128、64 MiB 的退路。该数值为板级试验选择，预留更多连续内存也可能给其他内核分配带来压力。提交时间和字节统计现分行输出，分析脚本兼容 v124 的末字段紧接下一条日志的情况。

`desktop-expanded-a830-pool768-01/` 的 XNUP SHA-256 为 `7adbdb98ea50fa291ded003d29de633cec7907a9ef0f63efc4e78c18fb9c5221`。相对 v124 仅内核发生变化，六项文件摘要及内存池源文件摘要验证通过。`python3 build-env/test-desktop-bo-pool-v117.py build-env/artifacts/xnu-ace6-native-client-v125-pool768` 在 ASan 和 UBSan 下验证了分级预留、16,891,904 字节缓冲对象的创建和归还、缓存属性恢复、残留引用拒绝和后备描述符失败路径。7 组主机日志测试通过。实机须核对实际预留量、超过 1,024 对象后的交互、后备分配拒绝及内核内存压力。

`hardware-desktop-expanded-a830-pool768-01/` 实测预留 768 MiB，`wc=1`。峰值 602,931,200 字节，1,288 次命中，零回落，退出时合并成一个空闲区。1,309 个映射、676,462,592 字节的峰值低于 v124 的映射峰值。未见设备内存分配失败，仍有纹理堆分配失败记录。386 笔全部回收，fence 393，工作线程主动回收 5 笔，九阶段均值合计 62.38 毫秒。触控 `down=13 move=176 up=13 bad=0`。63 张 XNU 样本中 62 张来自 PID 33 的 GPU 交接，包含 53 种像素，另外一张为显示层清屏。画面经历主屏幕、资源库、锁屏、主屏幕、重载和锁屏。没有翻页请求。31.7 秒取得 30 秒计划日志。主机捕获 SpringBoard 故障，在 131.609 秒发出主动返回命令，133.203 秒 UEFI 最终日志可读。取回 971,190 字节，USB 正常退场，Android 启动于原槽 `_a`。日志回放新增预留量、峰值和失败下界检查，8 组通过。

### v126 的滑行键盘教程

v125 的 SpringBoard 在 PID 30 和 357 两次抛出相同的 `NSInvalidArgumentException`，`NSArray` 第一个元素为 nil。参考 [common 的 sbtree.py](https://github.com/oosexgang/hakios-xnu-kernel/blob/e0a081abc507a8856b09576efbfb901dfc7497de/darwin/tools/sbtree.py) 和本机 UniXNU 的 `symbolicate-original-user-exception.py`，使用 23G90 同 UUID 的 arm64e 共享缓存和本地符号，按日志 slide `0x1264000` 还原两次完全一致的首次抛出栈。`springboard-throw-symbols.txt` 位于 v125 真机证据目录。调用位置为 UIKitCore 的 `-[UIContinuousPathIntroductionView updateVideoLayerWithNewVideo:]` 加 588 字节，上层包括 `UIKBTutorialModalDisplay` 和 `presentContinuousPathIntroductionView`。

[官方键盘偏好](https://github.com/oosexgang/hakios-xnu-kernel/blob/e0a081abc507a8856b09576efbfb901dfc7497de/userland/userland/var/mobile/Library/Preferences/com.apple.keyboard.preferences.plist) 说明精简镜像未带教程视频时的相同异常。v125 的辅助卷和 `etc/var.skel` 内均没有这份偏好。全量构建和桌面增量打包现在共用 `seed-keyboard-ios26.py`，从 common 读取 `DidShowContinuousPathIntroduction=true`，以 mobile 501:501 的权限在临时 /private/var 中初始化。只跳过首次教程，保留其他键盘设置。

`desktop-expanded-a830-keyboard-01/` 的 XNUP SHA-256 为 `455855e05122e789cd7e680af84a1168b5d0d1bfd0b3b6a33eefb242f7f1a1c9`。回读 XNUP 相对 v125 仅 ramdisk 变化。解出 APFS 核实仅多一个键盘 plist 和一条清单记录，重复打包不重复写入，已有其他键值保留，冲突记录被拒绝。实机验证要包含打开资源库搜索框、唤起键盘和返回主屏幕。

`hardware-desktop-expanded-a830-keyboard-01/` 的 v126 真机记录中两次看到了键盘，未再观察到滑行教程异常。401 笔提交全部回收，fence 408，backboardd 保持 PID 33。57 份 GPU 交接样本有 44 个像素摘要，另有一次清屏。未请求翻页，不能从采样推断实体屏帧率或频闪。约 31.6 秒取到 30 秒计划日志。131.000 秒主机主动请求返回，134.140 秒最终日志就绪，回收 783,448 字节，Android 在原槽 `_a` 启动。

### v127 的 Spotlight 修复与 Direct Metal 批量迁移

v126 中 SpringBoard 两次因 `-[NSURL initFileURLWithPath:]: nil string parameter` 中止。`springboard-throw-symbols.txt` 用 23G90 匹配 UUID 的共享缓存还原到 `SSCoreMLInterface initSpecificModel:error:` 加 100 字节、`PRSModelManager loadCannedModelWithType:error:` 和 `loadCannedModels`。原精简卷漏掉了 SpotlightResources 的编译模型。`mkresident-ios26.py` 在 common 裁剪清单上追加 `spotlight_l2`、`spotlight_l3_ios`、`spotlight_l3_ios_v1`、`usr_model` 四棵 `.mlmodelc` 目录。旧卷找到 0/18 个文件，新卷 18/18 个文件与原始 23G90 内容逐字节相同，共 3,849,102 字节。键盘偏好和 `var.skel` 条目仍在辅助卷。此后未再真机启动，尚未在运行中确认异常消失。

[构建说明](../../devices/ace6/gpu/direct-metal/README.md) 与 [版本清单](../../devices/ace6/gpu/direct-metal/sources.json) 记录同机型和 K90 的配套版本。内核由 common 的 arm64e 链接输入加 35 个编译单元组成。移除原 A6xx、BoardGPU、旧 A830 探针及两项旧显示实现，接入 K90 的 Adreno8、AnnibaleGPU、IOSurface、IOMobileFramebuffer、M2Scaler、背光及 PLQ110 控制台保护。保留 S3910、按键、音量路由和原 USB 运行日志。四个本机固件的来源摘要与 APFS 回读一致。Metal、插件与注册库所需 69 个 AIR 符号均存在，反射头一致。日志计数器改为原子递增，SDK 26.5 编译上游驱动仍有空值标注、Objective-C 声明和弃用接口警告。

`desktop-expanded-direct-metal-02/ace6-23g90.xnup` 共 26,386,088 字节，SHA-256 为 `de1fe2be92ba23a7f4a143c2fd407af0655c4cffb8fb3ea3693ae54ed45102ab`。配套 `desktop-expanded-spotlight-01/system-23g90.apfs` 共 4,640,964,608 字节，SHA-256 为 `5b66f310b2ef55d6b20dede73f6819d0b5f130289be5de6a9bfa695ac55feee5`。XNUP 五个条目、内核五个 ARM64E_KERNEL 修正段、辅助卷权限与内容、候选目录六项摘要及 V66 四项摘要校验通过。`test-resident-return.py` 的 11 项主机用例覆盖重启回 Android 的模拟、主动停止和读写不明的 Direct 栅栏。标记 `hardware_tested=false`，未验证真实 GPU 出图、桌面、频闪或退出。运行时应优先保存 USB 日志，K90 需要复位时不会回到 UEFI 取最终日志。

### v127 Direct Metal 真机性能采集

使用 [K90 frame-split.py](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/tools/k90auto/frame-split.py) 的 `touch_lat=1` 时间线，在 `hardware-desktop-expanded-direct-metal-profile-01/` 和 `hardware-desktop-expanded-direct-metal-profile-02/` 保存真机记录。两次只执行 RAM 临时启动，无分区或槽位变更，均在主动停止之前自行重启。主机分别在 `run` 后 46.343 秒、38.297 秒确认 Android 已在原槽 `_a` 启动。这是主机确认时间，不能当作内核运行时长。

第一轮与原包使用相同内核，运行 USB 未连上。第二轮按 `NativeClientPlatform26.c` 恢复 DWC3 等待，诊断时留 6 秒，分组采集初始化进度。传输系统卷 4,640,964,608 字节，9 段 CRC 检查，135.532 秒，32.66 MiB/s。8 核运行，S3910 和按键报告就绪。1.6 秒取得第一份日志，双向 65,536 字节回环通过。11 份运行快照显示 Adreno8 阶段 1 至 16 均完成，HWSCHED START 应答，363 个映射经软件遍历校验。8.532 秒读到阶段 17，最后日志仅确认进入该阶段。之前未在 18 至 22 之间留采集窗口，无法将复位归因于具体步骤。未获 GPU 服务、设备注册、帧交换或面板锁存证据。`performance.json` 内 FPS 为 null，尚无法评估桌面性能、频闪和 Spotlight 修复效果。

`desktop-expanded-direct-metal-profile-03/` 的 XNUP SHA-256 为 `1774d6cb4bf85e818fcc08ddcc8ae9e3491718607f4de55f01c1341f476a0ea8`。本版在阶段 17 的 OOB 和微码基址回读完成后分别增加日志，并在阶段 17 至 23 之间给 USB 预留采集时间。六项候选文件摘要校验通过。所有诊断暂停均在 `ace6_gpu_trace=1` 下生效，不宜把初始化耗时当常规启动成绩。

第三轮保存了 18 份运行快照。9 段系统卷传输及校验共 135.656 秒，32.63 MiB/s，USB 双向 65,536 字节回环通过。第 17 阶段完成 OOB、寄存器和微码基址回读，收到 RAW CP 初始化应答并进入 idle。10.359 秒首次读到第 18 阶段，随后连接中断。主机在 39.703 秒确认 Android 原槽 `_a` 启动。未收到最终日志，无法从阶段号判定复位原因。无帧交换或锁存数据。

第四版 `desktop-expanded-direct-metal-profile-04/` 使用两份参考仓中一致的 ZAP 解析器及 PAS 调用顺序。对 K90 暂存源应用 `ace6-zap.patch`，按本机 23G90 已验证的内存布局准备独占 16 KiB WC 元数据页，内存设置成功后才通过 common 的固定窗口载入 4 KiB，核对 948 字节载荷及零填充。认证返回后立即关闭该窗口，保留原有失败复位约束。候选 XNUP 共 26,386,376 字节，SHA-256 为 `a1d09c4f5996c633945a7e346061bb235a7cf34cd9c1c6f5be5fa0e436cbcd0c`，六项摘要通过。沿用 K90 的真实 MBN 主机测试并适配窗口开关失败，23G90 单页模型在 ASan 和 UBSan 下通过 48 项故障注入。

第四轮 `hardware-desktop-expanded-direct-metal-profile-04/` 的系统卷传输用时 136.766 秒，32.36 MiB/s。USB 双向 65,536 字节校验通过。PAS 13 认证成功，Adreno8 全部 23 阶段完成，两个标准上下文测试均回读预期结果。AnnibaleGPU 已注册，backboardd、SpringBoard、iconservicesagent 和 MercuryPosterExtension 均记录 `registration device=1`。SpringBoard[232] 在 MPSImage 查找 `default.metallib` 时触发断言，收到 SIGABRT。另见 iconservicesagent 三次信号 6、icloudmailagent 一次信号 5。主机在 52.328 秒发出主动停止，XNU 应答，81.640 秒确认 Android 在 `_a` 启动。只取得运行日志。

实测 19 条 swap，日志存在两处断点。启动期采到 16 个复制间隔、16 个锁存观察间隔，分别为 39.37 和 36.99 FPS。锁存观察间隔 P50 为 16.693 ms、P95 为 83.480 ms，复制平均耗时 5.991 ms。8 份 USB 样本像素摘要相同。缺少稳定桌面数据和逐帧 GPU 写入证明。后续按 K90 `cycle.py` 启用 `gpu_log=1 touch_lat=1`，每秒取一份控制台，运行 USB 在线时减少对加载器的轮询。

## 第五轮 Direct Metal RAM 测试

`desktop-expanded-direct-metal-profile-05` 的 XNUP SHA-256 为 `c8ac053c8696b7e19036ad64cbed78c32d81b17d22f545f6eaeaa9e4d202b877`。系统卷 `desktop-expanded-direct-metal-system-01/system-23g90.apfs` 共 4,654,628,864 字节，SHA-256 为 `c1ad04694d6d07446f9b9e955fb162ec7b05a87e790f63b500a90ed35c55cf07`。使用 common 的 RAM 配置 `METAL=1`，六个系统着色器库与 18 个 Spotlight 文件从 APFS 回读，与原版 23G90 一致。

传输九段用时 135.828 秒，32.68 MiB/s。Adreno8 全部 23 阶段完成，固件认证和服务注册成功。71 份日志中记录 backboardd 7 次、SpringBoard 4 次、iconservicesagent 1 次带栅栏提交。日志含两处缺口，未再次观察到 MPSImage 断言，另有三次 nearbyd 信号 6。最后一份快照在 49.4 秒，随后 USB 读取中断，未发出主动停止。87.032 秒确认 Android 在原槽 `_a` 启动，缺最终日志，复位原因待查。

启动期间捕获 92 个 swap，90 个有效锁存观察间隔平均 18.686 ms，对应 53.52 FPS，P50 16.669 ms，P95 33.430 ms。复制间隔排除长暂停后为 54.31 FPS，含一次 21.178 秒停顿为 3.99 FPS。平均复制耗时 6.036 ms。8 份 USB 样本像素相同，未确认桌面或逐帧绘制来源。原始数据在 `hardware-desktop-expanded-direct-metal-profile-05/`。

第五轮后已将新卷放回 D 盘项目实体目录，复核四项基卷和六项候选文件摘要。已移除 C 盘副本、目录联接、旧 `desktop-expanded-spotlight-01/system-23g90.apfs` 和差分。前四轮设备日志保留，其旧清单仅用于查证。V66 四个文件与 `usb-provenance.json` 和 `adsp-firmware-v56/provenance.json` 复核通过。

## 第六轮 Direct Metal RAM 测试

`desktop-expanded-direct-metal-profile-06` 的 XNUP SHA-256 为 `94abef6bd587f564e1d65bc828fadd97c9696dee9fffab306ee3dba12552d88e`。采用 K90 的 50 ms 空闲调频检查和默认在途上限 4，去掉初始化诊断等待。第 3.750 秒读到阶段 23，日志确认全部 23 个阶段完成。传输用时 135.610 秒，32.73 MiB/s。

58 份快照显示 SpringBoard 完成 4 个命令缓冲区，backboardd 完成 2 个，采到的窗口内错误数为 0。94 个交换、92 个有效锁存观察间隔，启动期 50.25 FPS，P50 16.672 ms，P95 49.984 ms。平均复制耗时 5.411 ms，8 个 USB 样本像素相同。最后记录到 backboardd 开始第 95 次交换，USB 在约 37 秒失联，73.391 秒确认 Android 原槽 `_a` 启动。

末次读数 160 MHz、41.3°C、空闲 25 MiB、文件缓存 2,535 MiB、可用 2,561 MiB，未观察到越过 351 MiB 空闲进程回收阈值。出现 `nearbyd` 的 `ConstructRegulatoryTxPowerTableMap` 断言，K90 的 `2026-11-09-crash-reports.md` 记录过同类 UWB 服务故障。未取得整机复位的终态日志。

## 第七轮 Direct Metal RAM 测试

同机型 `tools/ace6/mac/local/os_ios15_package.py` 与 `os_live_usb.py` 使用原生面板几何。结合 K90 的 `2026-10-31-dada-reference-comparison.md` 和本机 `package-turnip-ios26.py`，保留 Direct Metal，合入 `CA_DISABLE_FILTER_MERGING`、`CA_DISABLE_TILE_SHADERS`、`CA_DISABLE_INLINE_SDFS`。`desktop-expanded-direct-metal-profile-07` 的 XNUP SHA-256 为 `7659280a5fcf82c281ec2c959a1a9358f8fd1aa7cd1a4247d46855d14491d757`。

系统卷 9 段共 134.828 秒，32.92 MiB/s。显示驱动报告 1272×2800 对 1272×2800，行跨度 5088。Adreno8 的 23 阶段全部完成。58 份快照、94 个交换、92 个有效锁存观察间隔，启动期 50.33 FPS，P50 16.674 ms，P95 49.864 ms。平均画面复制耗时 2.676 ms，含 21.273 秒停顿的复制帧率为 4.03 FPS。8 份 USB 画面像素摘要仍相同。

`hardware-desktop-expanded-direct-metal-profile-07/` 中，`gpu-submissions.csv` 记录 16 个带栅栏提交。`metal-timing.csv` 显示 backboardd 完成 7 个命令缓冲区，SpringBoard 完成 4 个，窗口内错误数均为 0。最后记录到 backboardd 的 fence 18。驱动首份 GPU 工作时间报告为 9 笔平均 1290 µs。32 份采样中频率 160 MHz，GPU 温度 34.3 至 44.4°C。末次可用内存 2569 MiB，空闲 25 MiB。日志两处不连续，37.1 秒取回最后一份快照，随后 USB 失联，73.922 秒确认 Android 原槽 `_a`。两轮都在 40 秒主动停止检查前自行重启，尚未验证桌面和解锁。

本轮驱动的长统计行达到 common `hakios_tl` 的 192 字节限制，行末被截断。统计使用的帧数、用时和等待字段在截断前。后续源码已将长统计消息改走 common `hakios_vsay(false, ...)` 的 400 字节缓冲区，35 单元编译和链接通过，尚未用该日志调整上机。

## 第八至九轮 Direct Metal 崩溃定位

第八轮从 PLQ110 89072c19 的 plq110-input.c、plq110-s3910-runtime.inc 引入同机型 osios16 的三处等待修复，SPMI 持锁轮询使用 2 ms 绝对时钟上限。XNUP a758fa7a9a0eda2a995632fba5085cada1b5df3111a7f7053aa6b67b37b55ee8。57 份 USB 快照捕获至 swap 93，启动活跃段锁存观察 50.24 FPS，复制 2.661 ms，含停顿 4.03 FPS。36.4 秒取回最后一份普通日志，71.859 秒确认 Android 原槽。预留 RAM 的 console 在 Android 恢复后缺失。

第九轮参考同机型 LiveLogUsb.c，通过空闲 USB 轮询窗口回收退出日志。XNUP 3a53527f5b0aa22c9158ae539b676062fc149b7228914352c11d7ba4cc257f5d。hardware-desktop-expanded-direct-metal-profile-09/usb-exit.txt 在 46.594 秒收到，尾部与运行期 USB 标记相同。合并得到 106 次交换记录，最后一次完整复制为 121，最大观测提交为 73。启动活跃段锁存观察 51.94 FPS，计入长停顿的复制为 3.86 FPS。77.703 秒确认 Android 原槽。未收到主动停止确认。

退出日志明确报告 Unaligned kernel data abort。按当轮内核用 llvm-addr2line 和 llvm-objdump 核对，PC 0xfffffff007d32e08 是 _bzero+0x48 的 DC ZVA X3，去除 LR 的签名位后调用指令 0xfffffff007cd9364 位于 IOMobileFramebuffer::showLayers，逐行清零宽度乘四字节。K90 MiniFramebufferYuv.inc 的空图层分支会清空整个面板。common 的 MiniIOMobileFramebuffer.cpp 第 2624 行已有对该设备内存异常的说明和对齐写入方法。第六至八轮缺少异常地址，不能据此追认每轮的原因。

## 第十轮 Direct Metal 进入锁屏

XNUP e40c7406ab36ba14060ea69a3065d6f5bc9ec3169231aa5fa02f9710cdc56131。将 common 的对齐写法用于 K90 Rows、Yuv、Flip、DpuScale 共 13 个清零点，按 8 字节对齐写入并处理边缘字节。主机验证起点 8 至 23、长度 0 至 5088 的 81,424 组组合。反汇编核对显示驱动对象仍调用 bzero 的六处均为录制、行状态和用户客户端的普通内存。

hardware-desktop-expanded-direct-metal-profile-10 取得 94 份日志、26 份画面和 13 个不同的像素摘要，确认锁屏。采到 1,319 个交换事件，最后为 1336。锁存观察在活跃段 104.75 FPS，含有效停顿 87.05 FPS，P50 8.326 ms，P95 16.726 ms，平均复制 4.022 ms，GPU 最高采到 1100 MHz、60.6°C。backboardd 的 Metal 统计窗口合计 1,152 次完成。这些窗口未包含致命提交。

runtime-log-054.txt 中 iconservicesagent PID 68 的第 3825 笔已开始，完成至 3824。SMMU 在 0x10c196020 报错 0x8，所属活动 BO 为 0x10c18d000 加 0xd000，1 ms 前预留。随后驱动关闭提交，backboardd 的分配被拒并收到信号 6。54.859 秒发出主动停止并获确认，84.156 秒确认 Android 原槽。保留 GPU 页直到复位，未收到 UEFI 最终日志。

对照 PLQ110 旧 32 位 IOVA 和 K90 大于 4 GiB 的 BO 窗口，adreno8_smmu_tlb_invalidate_range 使用 4096u 推导的 32 位按位取反掩码，导致短区间起止地址均截断。直接编译原代码的边界计算复现 0x10c196020 被定位至 0x0c196000，改用与 K90 bo_word 一致的 64 位掩码后为 0x10c196000。故障页、所属 BO、跨 4 GiB、16 GiB 上界及 64 页区间五项回归通过。

## 第十一轮 Direct Metal 桌面基线

`profile-11` 的 XNUP 为 `f8db102ba8814b52541f6ce7a1c3e7db1e4d7f800c042bd2cd6933e0c921c9ad`。修正 64 位 TLB 失效范围后，23 个 GPU 阶段完成。两次脚本上滑完成，截图确认主屏、搜索键盘、应用及资源库。215 份日志和 169 张画面样本中有 115 个不同像素摘要，记录保存在 `hardware-desktop-expanded-direct-metal-profile-11`。运行日志中未见 GPU 故障、SpringBoard 或 backboardd 崩溃。

- 5,587 次可解析交换，5,535 个有效锁存观察间隔，活跃 76.80 FPS，含停顿 53.91 FPS，P50 8.798 ms，P95 72.003 ms，平均复制 3.106 ms。第一张确认主屏的画面之后，4,552 个有效间隔对应活跃 73.85 FPS、含停顿 50.79 FPS。日志存在 8 处缺口，无法逐帧确认绘制来源。
- 16,015 笔去重提交，最高 fence 16,295。backboardd、SpringBoard、iconservicesagent 的 Metal 窗口分别记录 5,767、735、2,316 次完成，窗口内错误均为零。132 个 GPU 样本覆盖 160–1100 MHz、35.1–62.5°C，最低可用内存 352 MiB。
- 140.109 秒主动停止获确认，169.531 秒确认 Android 原槽 `_a` 启动完成。仅收到运行日志，缺少 UEFI 最终日志。

## 第十二版资源、CPU 调频与八核调度（离线）

`system-01` 缺少 CoreImage 的两份 PortraitFilters 库。第十一轮 cameracaptured 在 PortraitFilters.m 第 23 行触发断言。新卷保留原厂 default.metallib 和 portrait_filters.metallib，分别为 236,372 和 939,888 字节。全部 8 份 Metal 库与 18 份 Spotlight 文件通过 APFS 回读和 23G90 原件比对。该断言是否消失有待真机确认。Photos 的 NSException 和 nearbyd 的 UWB 异常原因仍待定位。

`profile-12` 启用 `cpus=8 cpufreq=1 cpufreq_mhz=3100 ace6_sched=1 ufs=0`。调频器和工作间隔处理取自 K90 内核 80ace494，簇频率上限和 TSENS 阈值取自 PLQ110 89072c19。选核偏好在 common 的 choose_processor 中实现，保留八核及跨簇回退。实机电池温度数据源、频率回读、调度分布和帧率收益待验证。详见 [CPU 调频和多核调度](../../devices/ace6/gpu/direct-metal/README.md#cpu-调频和多核调度)。

- 41 个内核单元编译成功，最终链接未解析符号数为 0，arm64e 链式修正段为 5。主机模拟覆盖双簇升降频、触控与工作间隔、过热、失效传感器、固件拒绝、退出恢复及 131,072 组空闲核选择。性能分析 8 项、返回流程 11 项通过。
- XNUP 大小 26,405,096 字节，SHA-256 为 `881cbcc6f07b7424893b99d9140118dc81bc16b84c210bbebb53480694bbf26d`。`system-02/system-23g90.apfs` 为 4,654,923,776 字节，SHA-256 为 `17113da07e0b739d9123d104c9a60f9cdadb014a7c6a4d8f3b49ca8c41ce4dd1`。新包 6 项与系统目录 4 项校验通过。保留 V66、v126 及已验证桌面的第十一轮组合。

## 第十二轮 Direct Metal 真机调频与调度验证

使用上节同一 XNUP 和 system-02。PLQ110 从 Android 原槽 `_a` 临时启动，USB 双向各 65,536 字节校验通过。两次上滑完成，画面确认锁屏、桌面、控制中心及设置。第 142.234 秒主动停止获确认，第 171.422 秒确认 Android 原槽启动完成。复位后未收到 UEFI 最终日志、截图或 RAM 控制台，因请求了可选 UEFI 截图而以错误码 1 结束。无法确认复位原因或完整退场。运行期记录位于 `hardware-desktop-expanded-direct-metal-profile-12/`。

- 217 份运行日志，8 个重叠缺口，182 张画面样本、91 个不同像素摘要。GPU 完成 23 个阶段，去重提交 17,771 笔，最高 fence 18,020。backboardd、SpringBoard 和 iconservicesagent 的 Metal 窗口各有 7,503、792、2,326 次完成，错误均为零。未观察到 GPU 故障、SpringBoard 或 backboardd 崩溃。画面无法逐帧归属 GPU。
- 全程 6,284 个可解析交换，6,233 个有效锁存观察间隔。活跃 82.79 FPS，含停顿 57.04 FPS，P50 为 8.763 ms，P95 为 85.750 ms，平均复制 3.266 ms。以确认桌面且提示关闭的 swap 1069 为界，之后 5,185 个有效间隔对应活跃 80.34 FPS，含停顿 55.87 FPS，P95 为 98.273 ms。与上轮相比交互内容有差异，未控制工作负载，不能单独归因于调频或调度。
- 八核均在线且有负载。CPU0 到 CPU7 的平均利用率依次为 65.70%、65.11%、62.60%、56.80%、48.57%、43.56%、38.36%、33.69%。132 个采样窗口中 37 个启用前台选核偏好，不能据此确定每个线程的实际落核。SCMI 4.0 两簇各 16 档，264 次有效回读中 5 次与请求不一致，无拒绝样本。CPU0–5 回读 748.8–3072 MHz，峰温 72.2°C，95 个限频样本。CPU6–7 回读 1017.6–3072 MHz，峰温 73.3°C，69 个限频样本。iOS 内电池温度均无效。GPU 采到 160–1100 MHz，峰温 69.5°C，最低可用内存 258 MiB。
- 未再见 PortraitFilters.m 第 23 行断言，cameracaptured 仍有 8 个 PID 收到信号 11，记录中可见 PC 0x1a248912c、FAR 0。Photos 抛出 NSException，nearbyd 的 UWB 断言仍在，另有 DayStreamProcess 和 icloudmailagent 异常。
