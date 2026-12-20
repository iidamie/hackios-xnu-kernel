# Ace 6 PLQ110 UFS 启动、APFS Data 与 NVRAM

2026-12-16 的实机验证使用 `desktop-expanded-direct-metal-ufs-scan-03` 和第十二轮的 `desktop-expanded-direct-metal-system-02/system-23g90.apfs`。运行日志位于同级 `hardware-desktop-expanded-direct-metal-ufs-scan-03`。RAM 根下 XNU 成功唤醒链路，读取 LUN 0 的 124135424 个 4096 字节块的容量，校验主备 GPT，确认 32 个条目中有 15 个分区且无 darwin，恢复原请求列表。没有挂载 UFS 卷、写入分区或验证 APFS 切根。

首轮 scan-01 只读到控制器信息。按 [K90 的 UHXS 定义](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_intr.inc#L18) 使用 IS 位 5 判断退出 Hibern8，实测 IS 为 0x420。原厂 GPT 为 32 条目，备份表实际占 1 块，起点在末尾预留的 4 块空间之首。按 [PLQ110 备份头指针](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/plq110-ufs-gpt.h#L145) 读取，先检查整个表位于可用区以外且不会越过备份头。

## 32 GiB 实机分区结果

2026-12-16 在原 Android A 槽完成一次 32 GiB 在线缩容。重启后 LUN 0 共 18 个分区，sda15 的 F2FS 有 111144207 个 4 KiB 块和 216499 个主区段。sda16 为 darwin（16 GiB），sda17 为 darwin_var（约 15.97 GiB），sda18 为 darwin_nvram（32 MiB）。scan-03 的 15 个分区记录来自缩容前。后续以 18 个分区验证只读扫描，不能重复缩容。

本机记录保存在工作区的 `device-info/ace6-ufs-backup-20261216/carve-32g/post-reboot.json`。重启后主备表与已提交候选一致，原文件系统 UUID、加密样本和两槽十个启动相关分区校验通过。尚未实测反向扩容。

## 分区后的只读实测

使用 `desktop-expanded-direct-metal-ufs-read-05` 和 system-02 的 RAM 根。实机日志在同级 `hardware-desktop-expanded-direct-metal-ufs-read-05/runtime-log-head.txt`。XNU 识别 18 个分区，darwin、darwin_var、darwin_nvram 的起点与长度分别为 115746816+4194304、119941120+4186107、124127227+8192，单位为 4 KiB 块。六个样本均与 128 KiB 全零块的 CRC32 一致。相同内容无法独立区分采样地址，分区地址另由实际 GPT、Android sysfs 和模拟控制器检查。此轮只验证读取，未测试带有真实资源的 APFS 容器。

使用 `package.py --profile --ramlog --ufs-read-test` 打包，对应 `ace6_ufs_ro=3`。先按 PLQ110 的分区名和 [K90 分区工具](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/tools/userdata-dual-carve.py) 的类型 GUID 检查三个范围，再分别读取首尾 32 块。每次读之前用不同的非零值预填八页 RAM 缓冲区，避免未传输的页被误判为空块。只输出边界和校验值，结束后恢复原请求列表。任何分区缺失、类型不匹配或不足 64 块时跳过全部正文读取。

返回 Android 后运行 `python -B hakios/devices/ace6/ufs/verify-reads.py --serial SERIAL device-info/ace6-ufs-backup-20261216/carve-32g/post-reboot.json RUN_DIR`。SERIAL 为本机 ADB 序列号，RUN_DIR 为该轮含 performance.json 的运行目录。命令以只读方式核对实际主备 GPT、块设备和分区节点，再与 XNU 样本比较。

## 32 GiB 离线评估

在工作区根目录运行 `python -B hakios/devices/ace6/ufs/check-storage-plan.py device-info/ace6-ufs-backup-20261216`。它校验备份摘要，复用 K90 和 PLQ110 共用的 userdata-dual-carve.py，随后用同机型 gpt_inspect.py 交叉校验。候选表仅存在于主机临时目录，输出为 JSON。按 [一加 F2FS 源码](https://github.com/OnePlusOSS/android_kernel_common_oneplus_sm8750/blob/oneplus/sm8750_b_16.0.0_ace_6/fs/f2fs/gc.c#L2188-L2298) 分开计算主区段末尾和整个文件系统长度，本机差 271 个 4 KiB 块。

该工具只重放分区前的备份。它只能证明原 GPT 的四个块可以复原候选分区表。备份不含个人数据。禁止直接将主机补零的模拟缓冲区写回手机。

## 实现与边界

- [PLQ110 的 osufsp2、osufsro6 与 osufsro7 实测](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/HANDOFF.md#L312) 给出了 UFSHCI 4.0 时钟门控、Hibern8 唤醒、设备 W-LUN 唤醒和只读块设备验证顺序。控制器地址 0x1d84000 与本机设备树一致。
- [prepare_ufs.py](prepare_ufs.py) 从固定版本的 plq110-ufs-probe.inc、plq110-ufs-launchd.inc、plq110-ufs-capacity.h 和 plq110-ufs-gpt.h 取出硬件探测、命令、散列表、只读 BSD 和 GPT 校验代码。只生成构建副本。控制器请求列表切换与交还参考 [K90 的 ufshc_switch_out](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc.c#L650)。
- [Ace6Ufs.c](Ace6Ufs.c) 要求板名 ace6，common 邮箱路径保持 `ufs=0`。未提供 `ace6_ufs_ro` 时跳过控制器。传输描述符放在一个独立 16 KiB 页中，最多八个 16 KiB 数据页，一次最多传输 32 个 4096 字节物理块。默认命令集包含 SSU 唤醒、TUR、READ CAPACITY(10)、READ(10)。Data 模式额外开放范围受限的 WRITE(10) 和 SYNCHRONIZE CACHE(10)。
- `ace6_ufs_ro=1` 只查 LUN 0 容量和主备 GPT，校验磁盘 GUID、头和表的 CRC、位置、分区范围、重叠及名称。允许 32 或 128 项、每项 128 字节。不会读取分区正文或建立设备节点。探测完成恢复原列表并回读。交还失败或 DMA 未结束时不允许加载器重用内存。
- `ace6_ufs_ro=2` 检查 darwin 的 GPT 类型、NXSB 魔数、块大小、容器长度和 Fletcher 校验。打包时通过 ace6_nx_crc 传入 System 首块 CRC32，防止小启动卷误配其他 System。通过后注册只读 /dev/ufs_darwin，范围限定在 System 容器内。目标卷缺失时使用完整 RAM 回退包。整卷内容由部署和返回后的 SHA-256 回读核对。

## 离线构建

在 UniXNU-Ace6 WSL 工作区根目录，复用本机 Direct Metal 构建输入。以下命令均只操作主机。每次打包选择尚不存在的输出目录。

```bash
board=hakios/devices/ace6
metal=$board/gpu/direct-metal
resident=hakios/ios26-work/ace6-23g90-resident
python3 -B "$board/ufs/test-ufs.py"
python3 -B "$metal/build-kernel.py" /root/ace6-direct26/k90/kernel
python3 -B "$metal/package.py" --profile --ramlog --ufs-scan "$resident/ufs-scan-local"
```

主机模拟使用驱动实际生成的命令、GPT 和 BSD 代码，替换 MMIO、DMA 和 XNU 平台接口。运行日志由 performance.py 汇总到 performance.json 的 ufs 字段。gpt_verified、darwin_bytes、restored 和 node_registered 分开判断。darwin_bytes 为零表示校验成功且没有相应分区，null 表示证据不足。仅凭桌面正常不能确认 UFS。

## 系统卷与小启动卷

沿用 common 的 root26-darwin.sh 和 init/init.c 的 flash_root。小启动卷挂载 md1 后由 init 以只读方式挂载 System 并切根，单独使用 --ufs-root 时 /private/var 使用 RAMFS。RAM 窗口限制适用于小启动卷，System 的容量上限为 darwin 的 16 GiB。以下构建入口生成主机镜像。

```bash
base=$resident/ufs-system-local
ACE6_STORAGE=ufs-ro ACE6_RAM_PROFILE=expanded RETURN_AFTER=180 \
  TAP_SCRIPT="$resident/desktop-touch-01-taps.txt" \
  RAMBOOT_KERNEL=/root/ace6-direct26/k90/kernel/mach.development.bcm2837 \
  bash "$board/build-23g90-resident.sh" "$base"
python3 -B "$metal/package.py" --profile --ufs-root --base "$base" "$resident/ufs-root-local"
```

实机使用的 desktop-expanded-direct-metal-ufs-system-01 含 4 MiB Boot 和 8,516,542,464 字节 System（2,079,234 块，220,297 个文件）。打包核对 Boot 与 System 的 stage0、23G90 版本、18 个 Spotlight 模型和 Direct Metal 资源。darwin_var 使用 K90 的 mkapfs.py 生成空 APFS Data 容器，4,186,107 块，初始元数据在前 512 MiB。darwin_nvram 预留。部署记录见本机 carve-32g/ufs-deployment-01.json。

### 23G90 完整资源卷

同机型 PLQ110 使用未裁剪的 23G90 OS、SystemOS 和 AppOS。Ace 6 的 `ACE6_STORAGE=ufs-ro` 从同一版本的解包树汇合原版只读文件、目录和符号链接，保持 common 的单容器、Preboot/Cryptex 和原生 arm64e 切根路径。staged_system_apps 归到 `/Applications`，ExclaveOS 随 System 打包。覆盖全部语言目录、词典、Metal 库、模型和媒体。保留板级启动任务、stage0 和现有壁纸默认配置，省略宿主生成的索引、dyld 调试符号和由 Data 管理的可写 `/private/var`。RAM 入口沿用原裁剪策略。构建时可以通过 `APFS_SPOOL_DIR` 将临时压缩数据放到有空间的卷。参考 [PLQ110 完整卷与运行记录](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/HANDOFF.md#L304)。

对照上一个 System 执行离线资源审计。报告记录各类缺失、逐项内容与权限验证结果、资源清单摘要和整个新镜像的 SHA-256。完整审计需要在能访问原版解包树的 WSL 中执行。

```bash
python3 -B "$board/ufs/audit-system.py" /root/hakios26-23g90 \
  "$resident/desktop-expanded-direct-metal-ufs-system-02/system-23g90.apfs" \
  --system "$base/system-23g90.apfs" --report "$base/resource-audit.json"
```

经授权部署时，[deploy-system.py](deploy-system.py) 检查 Android 槽、主备 GPT 和 darwin 的物理范围，核对现有 System 与回退镜像，再通过本机 ADB 服务将新 System 分成 256 MiB 段直接传入 sda16，每段等设备确认刷盘。中断后可凭已保存的部署收据通过 `--resume` 从头重写。完整块设备回读匹配后更新部署收据。打包使用 `--ufs-root --ufs-data` 并指向该收据所在目录，词典从新 System 读取。

system-03 的 APFS 为 11,275,714,560 字节，共 2,752,860 个 4 KiB 块。离线回读覆盖 245,422 个原版文件、233,176 个目录和 2,709 个符号链接，审计差异为零。system-02 缺少 24,710 个原版文件，其中本地化 16,724 个、词典和语言数据 536 个、编译模型资源 61 个、媒体 2,797 个、Metal 库 6 个。完整分类与镜像摘要见 system-03 的 `resource-audit.json`。

## 23G90 原生 arm64e 切根实测

root-06 在启动 launchd.darwin 时报告找不到 libSystem.B.dylib。common 的 native_cryptexes() 将共享缓存放在 /private/preboot/Cryptexes/OS，旧 RAM 根挂上 /private/preboot 后遮住了缓存。打包时仅为 --ufs-root 编译源自 Ace 6 用户态仓库的辅助盘 init。它在合并 System 上创建临时挂载点 /private/ramboot，切根后绑定 /private/ramboot/hakios 到 /hakios，再通过系统链接读取 dyld 缓存头。

desktop-expanded-direct-metal-ufs-root-07 复用同一份 System 和 Boot。对应的 hardware-desktop-expanded-direct-metal-ufs-root-07/runtime-log-004.txt 记录了只读挂载、镜像 ID、切根成功和缓存读取。USB 帧覆盖锁屏、主屏和设置页。最后一次采样累计 89,089 个请求、2,025,332,736 字节、0 个错误。SpringBoard 和 backboardd 均有 Metal 提交。nearbyd 和 cameracaptured 有崩溃记录。主机在 152 秒主动停止，Android 随后在 A 槽启动完成。退出阶段只收到停止确认，缺少控制器交还日志。

root-07 返回 Android 后的复核记录在同一日志目录的 ufs-verification.json。直接回读整个 System 容器的 SHA-256 与打包清单一致。Data 前 512 MiB 和预留 NVRAM 的 32 MiB 均与部署记录一致。主备 GPT、F2FS 两份超级块、UUID 和 A/B 两槽十个启动分区均通过检查。

返回 Android 后用下列命令复核启动包与实盘。RUN_DIR 为本轮日志目录，PACKAGE_DIR 为对应启动包目录。root_switched 取自内核返回值或 init 的成功检查。root_switch_errno 仅在捕获内核原始返回值时有值。last_io 是 USB 最后采到的累计值。restored 仅适用于 RAM 根下的探测或采样。

```powershell
python -B hakios/devices/ace6/ufs/verify-reads.py --serial SERIAL --root-manifest PACKAGE_DIR/ace6-23g90.xnup.json device-info/ace6-ufs-backup-20261216/carve-32g/post-reboot.json RUN_DIR
```

## 持久化 /private/var

在上面的 WSL 环境中打包已部署的卷，参数目录来自本机缩容和部署记录。

```bash
base=$resident/desktop-expanded-direct-metal-ufs-system-02
deployment=device-info/ace6-ufs-backup-20261216/carve-32g
python3 -B "$metal/package.py" --profile --ramlog --ufs-root --ufs-data "$deployment" \
  --base "$base" "$resident/ufs-data-local"
```

打包器核对 post-reboot.json、proposed-head.bin、当前部署收据和 darwin-var-empty-apfs-512m.gz 中首块的 SHA-256。System 更新后使用 ufs-deployment-current.json，首次部署只有 ufs-deployment-01.json。更新收据中的 System 摘要必须来自整卷回读，Data 仍使用首次部署记录。容器 UUID 在后续提交中保持稳定。内核在 System 验证后核对 GPT 表 CRC、三个分区类型与邻接关系、Data 范围、NXSB 校验和、容量及 UUID 的 CRC。满足条件时注册 0600 的块设备 /dev/ufs_darwin_var。辅助盘的 init 直接挂载预制卷。单独使用 --ufs-root 时 /private/var 使用 RAMFS。

写命令取自 [K90 的 UFSHCI 实现](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc)。WRITE(10) 使用 FUA，按 4 KiB 对齐，每次最多 128 KiB。构造 CDB 前与提交前均检查范围。Data 写入或同步出错后本次启动停写。System 始终只读。

data-08 首次挂载记录 reused=0 marker=1，手势测试到主屏和设置页。主机在 157.1 秒收到停止确认，215 秒内未取得退出日志，之后确认 Android A 槽启动完成。回读检查点 XID 从 1 增至 10453。Data 已分配 750501888 字节，USB 采到的累计写入为 23419670528 字节。两者分别表示卷内分配和驱动发送的总量。

从 data-09 起，APFS 源码采用了 [K90 apfs_data_flush](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/miscfs/apfs/apfs_vfsops_write.inc#L668) 的退出顺序。每个可写 APFS 挂载点获取一次忙引用，同步脏页、提交一次并释放引用，避免用户态持续修改时反复遍历。last_apfs.direct_bytes 统计经 APFS 直接设备接口提交的字节，last_io.bytes 统计整个 Data 块设备的写入。exit_sync 为 null 表示未捕获退出同步结果。

返回 Android 后复用上面的 verify-reads.py 命令。除整卷核对 System 外，还会校验 Data 最新检查点、块零副本、活动映射及卷对象树中的 /.hakios-var-moved。复挂时应同时看到 reused=1 和上一轮的 committed_xid 等于本轮 initial_xid。

data-09 实测从 XID 10453 重挂，reused=1 marker=1。回传帧覆盖主屏与设置页。主机在 105.7 秒主动停止，30.75 秒后确认 Android A 槽启动完成。退出日志缺失，最终同步状态和控制器交还仍待独立验证。返回后 Data 检查点为 13294，已分配 729317376 字节，共 5410 个文件。两轮检查点复核分别保存在 hardware-desktop-expanded-direct-metal-ufs-data-08 和 hardware-desktop-expanded-direct-metal-ufs-data-09 下的 ufs-verification.json。

本轮最后一次 USB 写计数为 6810230784 字节，5664 次同步，错误 0。对齐第 5632 次同步的两组计数，APFS 直接写入为 388816896 字节，Data 块设备累计写入为 6501675008 字节。后续应优先定位普通文件的页缓存写回量。显示锁存采样中活动帧率 89.24 FPS，含停顿 45.88 FPS。SpringBoard 和 backboardd 分别采到 241 和 4343 次提交。nearbyd 多次以信号 6 退出。

## Data 写回和系统语言

data-10 起按 K90 和 PLQ110 的启动任务清单移除缺少 UWB 功率表的 nearbyd。旧 System 使用辅助盘的 xpc 缓存覆盖。data-10 和 data-11 均未再采到 nearbyd 崩溃。data-10 的 lsd 逻辑写入约 6.5 MiB，重复提交约 462.7 MiB。data-11 按 common 的 UFS 写路径改用只读方式映射提交给设备的源页，避免写回时再次标脏。

| 实测 | Data XID | 累计写入字节 | 同步次数 | 首帧秒数 | 活动 / 含停顿 FPS |
| --- | --- | ---: | ---: | ---: | ---: |
| data-10 | 13294 → 16333 | 10771730432 | 5344 | 33.268 | 100.93 / 77.97 |
| data-11 | 16333 → 20172 | 993542144 | 7648 | 33.049 | 86.75 / 61.65 |

两轮采样窗口均约 106 秒，负载有差别。第 5120 次同步时累计写入从 10057.1 MiB 降至 553.3 MiB。读写错误均为零。data-11 有一次 cameracaptured 信号 11，服务重新启动。两轮均已返回 Android A，整卷 System、主备 GPT、F2FS、十个启动分区和 NVRAM 核验通过。缺少退出阶段的最终同步和控制器交还日志。

system-01 的两份全局偏好均已保存 zh-Hans-001 优先。common 的文件过滤与 english_lprojs() 只保留英文和 Base，导致 CoreFoundation 无法通过目录发现 .loctable 中的中文。system-02 起 [mkresident-ios26.py](../mkresident-ios26.py) 在 UFS 镜像中复制已选 bundle 的简繁中文 .lproj 目录及其中的文件，包含空目录和映射到 /Applications 的 staged_system_apps。打包前检查设置、SpringBoard、语言与地区、UIKitCore 的中英目录和指定词条。语言顺序继续由用户设置管理。

system-02 为 8,524,046,336 字节，2,081,066 块，221,267 个文件，首块 CRC32 为 179806b6。含 Cryptex 在内共有 3303 个 zh_CN.lproj 和 3 个 zh-Hans.lproj，1128 个独立中文资源文件与原版一致。仅更新 sda16，完成后及返回 Android A 后均已整卷核对。system-01 和 system-02 的本地 System 镜像已在分场景性能测试后清理，历史日志和部署记录仍可用于回查。当前保留的本地 UFS System 镜像为 system-03。

data-12 从 XID 20172 复用 Data，重建 LaunchServices 索引。该次辅助盘临时在 SpringBoard 中通过 CFBundleCopyLocalizedString 读取四个原版词条。runtime-log-031.5.txt 起记录 ace6-locale，四个 bundle 均选中 zh_CN。按控制台的 7 位输出和回车过滤比对 UTF-8，匹配“通用”“电池电量不足”“建议语言”“文本居中”。USB 缩略图覆盖锁屏、主屏和设置页。首帧 30.106 秒，活动 / 含停顿 76.82 / 57.07 FPS。105.8 秒确认主动停止，29.23 秒后 Android A 启动完成。Data 提交到 XID 24916，累计写入 1091891200 字节，9456 次同步，错误 0。两份语言偏好仍为简体中文优先。

## Data-13 至 Data-15 退出验证

三轮均从上一次提交的 Data 检查点复挂。各轮 runtime-log-after-stop-ufs.txt 中的页面写回、事务提交和 UFS 刷新返回值均为 0，控制器请求列表恢复。Android A 槽启动后，ufs-verification.json 的 committed_xid 与对应的退出 XID 一致。各轮负载与停顿时间不同，帧率来自连续面板锁存采样。

| 实测 | Data XID | 累计写入字节 | APFS 退出同步耗时（微秒） | 首帧秒数 | 活动 / 含停顿 FPS |
| --- | --- | ---: | ---: | ---: | ---: |
| data-13 | 24916 → 27650 | 659165184 | 31796 | 33.069 | 78.14 / 58.15 |
| data-14 | 27650 → 30491 | 716513280 | 20871 | 37.588 | 69.43 / 49.69 |
| data-15 | 30491 → 33062 | 685989888 | 23152 | 42.033 | 68.11 / 27.77 |

data-13 退出时出现 GPU 地址空间故障。data-14 和 data-15 使用修订后的 GPU 退出顺序，两轮日志均未观察到 GPU fault。两轮打包时额外指定 `--boot-dictionaries`，通过 RAM Boot 卷提供 158 个原版 23G90 词典文件，两轮均未再采到 kbd 崩溃。

data-13 和 data-14 退出时 CPU 恢复验证失败。data-15 复用了 data-14 的 System、词典卷、图形库和启动参数。两簇 SCMI 设频均返回 0，首次回读仍为 2400 和 2649.6 MHz。延迟 1 ms 后回读分别为启动档 1996.8 和 1017.6 MHz。两簇各采集 85 个有效频率样本，峰值均为 3072 MHz。USB 帧覆盖锁屏和主屏。90.8 秒确认主动停止，30.0 秒后确认 Android A 启动完成。System 全卷 8524046336 字节 SHA-256 和主备 GPT 均匹配，Data 共 5143 次同步，读写错误均为 0。

data-11、14、15 均采到 cameracaptured 信号 11，去除各次共享缓存偏移后的故障地址均为 0x19e01d12c。用 23G90 dyld 共享缓存与本地符号表核对 data-15 的 runtime-log-075.5.txt，CMCapture 在 FigCapturePreloadShadersInternal 中预热着色器，故障点为 CoreImage 的 `CIKernelReflection::consolidate + 0x90`。服务从 PID 136 重启为 287。K90 和 PLQ110 的 inject_media.c 对 BWCoreImageFilterRenderer 的人像预热有专门适配，该入口与本次调用栈的关系仍待验证。

data-16 成对更新 K90 Direct Metal 和 AIR 的着色器反射实现。相机预热越过原先的 Core Image 崩溃点，随后因 System 缺少 MPSNeuralNetwork 的 `default.metallib` 以信号 6 退出。USB 帧覆盖锁屏、主屏和控制中心，活动帧率 86.73 FPS，含停顿 62.98 FPS。Android A 回读确认 system-02 摘要匹配，Data 从 XID 33062 推进到 36231。此次采集缺少最终同步与控制器交还日志。

data-17 从 system-03 启动，USB 画面覆盖锁屏、主屏和设置页。首帧 31.593 秒，面板锁存活动 / 含停顿帧率为 77.14 / 43.98 FPS。`cameracaptured` 有 323 次 Metal 提交，采集期间未见先前的着色器崩溃或 GPU fault。主机主动发出停止请求，Data 退出同步与 UFS 缓存刷新均返回 0，控制器请求列表交还成功。Android A 回读 Data XID 40132，与退出日志一致。整卷 System、主备 GPT、A/B 两槽十个启动分区和预留 NVRAM 摘要均已核对。记录位于 `hardware-desktop-expanded-direct-metal-ufs-data-17`。

## darwin_nvram 持久化

`package.py --ufs-root --ufs-data DEPLOYMENT --ufs-nvram` 启用 sda18 开头的两个 8 KiB CHRP bank。Ace 6 使用 PLQ110 原生 UFS 路径在 IOKit 解析 `/chosen` 前读取两个 bank，校验 Apple 头、`common` 分区头和 Adler-32，并选取最新的完整代数。空卷使用 common 现有的空代理镜像。任一 bank 读取失败时使用原有易失代理，避免覆盖无法确认的旧状态。磁盘格式与写入顺序沿用 [K90 的持久化 NVRAM](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/analysis/2026-11-16-persistent-nvram.md)。

Data 和 GPT 身份验证通过后，IOKit 注册 [Ace6NvramController](Ace6NvramController.cpp)。普通 NVRAM 同步和主动返回均沿用 XNU 的变量 API。驱动持有 UFS 队列锁，依次写入备用 bank 的后 4 KiB、刷新、写入头部 4 KiB、再次刷新。写入范围限定在 Data 和已验证 NVRAM 分区的前 16 KiB。NVRAM 传输失败后停止本轮 NVRAM 写入并将错误传回 CHRP，另一份已提交 bank 可在下次启动使用。模拟测试覆盖空卷、代数回绕、损坏校验、短分区、分区读取失败，以及两个写阶段和两次刷新失败。

`nvram-01` 与 `nvram-02` 用同一个内核和 23G90 System 做了两次临时 RAM 启动。第一次用系统自带的 `nvram` 从空卷写入测试变量，同步提交 bank 1 第 2 代，主动退出又提交 bank 0 第 3 代。Android 回读两个 bank 均通过校验。第二次冷启动选择 bank 0 第 3 代，`nvram` 读回原值并删除，退出提交 bank 1 第 5 代。Android 选择的最新有效 bank 已无测试变量，旧 bank 仍提供上一次完整快照。sda18 后续 8188 个块的摘要与测试前一致。

两轮均在约 53 秒由主机请求退出，Data 同步及 UFS 刷新返回 0，控制器交还成功。最终从 Android A 回读 Data XID 44168，与 XNU 退出日志一致。System 全部 11,275,714,560 字节、主备 GPT 与两槽十个启动分区的摘要均匹配。实测记录在 `hardware-desktop-expanded-direct-metal-ufs-nvram-01` 和 `hardware-desktop-expanded-direct-metal-ufs-nvram-02`。正式包 `desktop-expanded-direct-metal-ufs-nvram-01` 使用相同内核和引导参数，实测探针位于独立的 RAM 辅助卷。

## 持久 Data 临时目录回收与 APFS 释放队列

PLQ110 的 23G90 System 03 在 XID 722313 只剩 105,845 个 4 KiB 空闲块，约 413 MiB。128 个区域的分配位图与空闲计数一致。历史临时批次在 `/private/var/dirs_cleaner` 占用约 10,219 MiB，其中音频服务缓存约 9,683 MiB。应用包占用 380,684 块，约 1,487 MiB。

launchd 会归档旧临时目录。打包式 var_store 会排除这些目录，持久 APFS 会跨启动保留。用户态 init 确认已有持久卷迁移标记后，在启动 launchd 前回收已退役批次。回收范围限于受保护根目录下同设备的两位字母数字目录，逐层打开目录时禁止跟随符号链接，每删除 512 项和结束时同步。出错保留未处理项，下一次启动可继续。

`interactive-04` 清理 68 批、3,073 项后卷转只读，启动失败。XID 722330 的 IP 释放队列只有一个节点，留有 78 条记录，下一代还需要释放至少 103 个位图块和 2 个 CIB。旧异步写入路径在确认持久化时只移动 XID，下一次构造检查点时会把两代记录放入同一队列。相同容量的稀疏测试卷在第 3 次跨区域提交时复现 ENOSPC。更早的 `interactive-03` 缺少首个失败事务的记录，起因仍待核实。

[APFS 写入器](../../../common/fs/apfs/apfs_w.c) 现在在同步或异步提交的最终刷新成功后，按已持久化 XID 回收两条队列。写入失败保留队列，回收错误传至挂载层并触发只读保护。Direct Metal 构建直接编译仓库中的写入器并使用对应的头文件。

宿主使用 [apfs-wtest](../../../common/tools/apfs/apfs-wtest.c) 的 `queues` 模式在 4,186,107 块的稀疏卷上连续完成 8 次跨 128 个区域的提交，并检查写失败路径。同步、异步各 3,000 次随机操作回读一致。第 30 次模拟中断后可重新打开并连续提交。临时目录回收通过 Clang、GCC 的 ASan 和 UBSan 检查，覆盖跨设备、符号链接、损坏记录、多页目录、失败重试及重复执行。

| 已完成的真机轮次 | 回收批次 | 删除项 | Android 回读 XID | 空闲块 | 空闲容量 |
| --- | ---: | ---: | ---: | ---: | ---: |
| interactive-05 | 788 | 45,148 | 726488 | 2,705,205 | 10.32 GiB |
| interactive-06 | 4 | 257 | 730236 | 2,711,423 | 10.34 GiB |

两轮复用 System 03，回收错误码为 0，自检均为 40/40。05 由主机请求返回，06 通过五指返回。Data 页面写回、提交和 UFS 刷新均返回 0，控制器交还成功。Android 只读复核两轮的 128 个位图、文件系统节点校验、块重叠及误标空闲均无异常，应用包仍占用 380,684 块。06 退出后新增 4 批约 91.54 MiB 的临时目录。
