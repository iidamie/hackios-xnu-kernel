# Ace 6 PLQ110 的 23G90 Direct Metal 后端

`build.sh` 是 iOS 26 GPU 候选的构建入口，只生成本机使用的 RAM 包，不访问手机。旧 NativeAdreno、metal2vulkan 和 Turnip 的脚本保留给历史版本复现。

## 构建

在 `UniXNU-Ace6` 的 WSL 工作区根目录运行以下命令。输出目录必须是新的，已有的系统卷会被复用。

```bash
bash tools/build-direct-metal.sh out/desktop-expanded-direct-metal
```

脚本沿用此工作区的 common 23G90 XNU 编译数据库、链接输入、SDK 26.5、Darwin 链接器、Meson 虚拟环境、23G90 解包目录、`device-info/gpu-android-v1/firmware` 和本地构建的 USB RAM stage1。构建读取主仓库固定的内核、用户态和 TrollStore 子模块。`DIRECT_BUILD` 默认为 `/root/ace6-direct26/k90`，`DIRECT_BASE` 默认为 `desktop-expanded-direct-metal-system-02`。换用新基础卷目录时会重新生成 APFS，需要额外的工作空间。基础目录里的 XNUP 仅供基础卷构建，使用输出目录的 XNUP 和它清单中 `resident_root` 指向的系统卷。

`ACE6_DIRECT_METAL=1` 会在 common RAM 构建中开启 `METAL=1`。打包时会核对原版 23G90 的 MPSCore、MPSImage、MPSFunctions、RenderBox 的 default 和 archive、QuartzCore 和 PortraitFilters 的 default 与 portrait_filters 共八个库，并把每个摘要写入 `system_metallib_sha256`。旧根卷缺少 MPSImage 时 SpringBoard 会在 `MPSDeviceComputePipelineState.mm:156` 触发断言。

在 UFS Data 候选包上增加 `package.py --ipa-installer` 可启用 Ace 6 TrollStore 子模块。应用、helper 和 launchd 作业随 RAM 辅助卷部署，应用容器由 UFS Data 保存。[Ace 6 IPA 侧载](../../ipa/README.md)

Direct Metal 载荷默认使用 `fb_dcs=4` 控制 AA605 面板亮度，正常范围为 DBV 8–3515。单独启动内核时通过同一参数选择面板写入，`fb_dcs=1` 至 `3` 用于诊断。

## 移植边界

- 参考 [PLQ110 的内核适配](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/ram/launchd_kernel.py) 和 [用户态打包](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/ios_volumes.py)。复用 [K90](https://github.com/iola1999/hackios-redmi-k90-annibale/tree/6356a5a01bd401c6b66f2792350189247134e3cb) 锁定的 [内核和 Metal](https://github.com/iola1999/hackios-xnu-kernel/tree/80ace494a74bba8ea6f76c5cafd75cf1da564b60) 及 [AIR 和 DRM](https://github.com/iola1999/hackios-xnu-userland/tree/51595b4ae0d0dd581d6006370e5013ff966d9711)。
- `AnnibaleMetalDevice` 通过 `libannibaleair.dylib` 使用 AIR、NIR、IR3、Gallium freedreno 和 annibale-drm。`AnnibaleGPU` 管理 A830 BO、GPU 映射、上下文、HFI 和 HWSCHED。`gpu=0` 关闭 common 旧入口，`adreno8=23` 选择 K90 服务，`metal=1 metal_native=1` 发布插件。Mesa 的 Vulkan 驱动列表为空。
- Data-16 接入 K90 的可拼接函数反射。启动时 Metal 从 AIR 的 `air.stitching_info` 填充 Core Image 需要的参数和返回类型。用户态提交固定 Metal 和 AIR 的源码，打包时核对两份反射头文件一致，并检查驱动导入及 AIR 库导出。离线验证覆盖 23G90 的三份 Core Image 可拼接着色器库，其中 1,019 个函数能构造反射，4 项涉及 imageblock 参数，仍需扩展解析。参见 [K90 的 Metal 实现](https://github.com/iola1999/hackios-xnu-kernel/commit/7a5f113838d48cbfb7b39284238eff1dfbd7651c) 和 [AIR 实现](https://github.com/iola1999/hackios-xnu-userland/commit/3b33f37545ece83102a58a774d26643a8dde10ba)。
- 同机型的进程注册范围为 SpringBoard、backboardd、iconservicesagent 和 MercuryPosterExtension。23G90 构建版本检查保留。库路径使用 `/hakios/lib`，输入和键盘继续使用 common 的 RAM 初始化。`fw/` 下的四个固件按来源摘要核对且不压缩。保留现有 8 核、38 位 VA、8.75 GiB 连续 RAM 窗口、2 GiB 压缩池和 S3910。GPU 与触控共享 common 的 RSC 锁。Direct Metal 构建由一个 CPU 工作线程独占 SCMI 调频通道。
- 第七轮按 PLQ110 的 `os_ios15_package.py` 使用 1272×2800 和 455 ppi，面板几何取自 GOP。`fb_flip=2` 请求双缓冲，K90 会检查实际流水线和 DT 的 43 MiB splash 范围。当时使用 `fb_dcs=0` 保留固件面板亮度，120 Hz 为配置目标。
- 基础载荷允许四笔在途提交，联合性能配置允许八笔。GPU 服务就绪后，`DirectPlatform.c` 的工作线程每 50 ms 尝试检查 GPU 状态。触摸间隔达到 300 ms 后，下一次触摸同时唤醒 CPU 和 GPU 调频线程。GPU 的常规变频等待 EOP 和 CX 都空闲时执行，收到 HFI 应答后更新档位。启用 `touch_lat` 时，每 20 个定时周期记录一次请求频率、GPU 温度、交换数与内存计数。
- A830 每个硬件上下文独立排队。在途提交达到上限后，队首等待最早一笔提交完成，后继按到达顺序接替。排队和等待完成共用 5 秒预算。`test-gpu-submit.py` 覆盖多进程争用、超时交接和关停。

## CPU 调频和多核调度

默认启动参数为 `cpus=8 cpufreq=1 cpufreq_mhz=3100 ace6_sched=1`。先核对 PLQ110 的 6+2 MPIDR 表、两簇固件档位和设置权限。每簇上限取 3100 MHz、固件持续频率和用户指定上限中的较低者，向下取已有档位。`cpufreq=2` 只读，`ace6_sched=0` 关闭选核偏好。调频器每 50 ms 按簇内最忙核心估算需求，触控提供 300 ms 加速窗口，负载下降持续 200 ms 后降档。K90 的工作间隔补丁 14、58、59 接入帧开始、更新、结束，以及 XNU 的完成通知和高优先级线程时间片用尽事件。[K90 调频器](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_cpufreq.c) · [PLQ110 频率与温度限制](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/devices/ace6/xnu26/k90-gpu/bsd/dev/annibale/annibale_cpufreq.c)

簇温达到 70°C 后，每簇每 50 ms 最多降一档，达到 75°C 或整簇读数失效时立即降至最低档。单传感器缓存最多 200 ms，持续低于 65°C 后每 200 ms 恢复一档。电池温度可用时，42°C 和 45°C 分别限制至加速档和最低档。正常退出时由原工作线程尝试恢复启动档并核实，温控限制优先。恢复失败或线程未退出时走复位路径。

`DirectSchedule.inc` 在 XNU 的空闲核选择和上次执行核提示两处生效。普通分时线程基础优先级 32–47 优先选空闲的 CPU6–7，20 及以下优先 CPU0–5。候选受推荐核与迁移避让掩码约束。绑定线程、实时线程、平台已有偏好、目标簇忙或热限制生效时沿用原调度路径。八核均可参与负载分配。

运行 `python3 -B hackios-xnu-kernel/devices/ace6/gpu/direct-metal/test-cpu.py`，用 CPUCP、时钟和 TSENS 模拟器编译正式驱动源码。`--profile` 的 CSV 均以 XNU 的微秒时钟与帧时间线对齐。

- `cpu-cores.csv` 每约一秒记录八核分窗口利用率和偏好掩码。缺失的核心样本留空。
- `cpu-samples.csv` 每簇记录采样时最近一轮最忙核的利用率、请求与固件回读档位、有效上限、温度和拒绝状态。回读表示 SCMI 档位对应的 kHz。回读失败或温度未知时留空。
- `cpu-changes.csv` 按时间和簇记录固件接受的变频请求。触摸、工作间隔和超期加速分别对应位 1、2、4。`performance.json` 的 `cpu` 字段汇总有效回读、限频样本和各核平均及峰值利用率。
- data-15 起，退出时仅在 SCMI 设频成功且首次回读为有效的其他档位时等待 1 ms，再回读一次。每簇最多发出一次设频请求。设频失败、回读失败或温控拦截时保留复位路径。`cpu.restore_verified` 取自工作线程的最终确认，缺少确认时为 null。`cpu.restore_lines` 保留各簇的原始诊断，first 和 final 为 0 表示该次回读缺失或无效。

## 内置扬声器

已部署 UFS System 的候选包可增加 `--speaker-firmware`。打包器接受本地 PLQ110 `adsp-firmware.tar` 或 `adsp-fw.bin`，把经 SHA-256 核对的容器放入新生成的 RAM Boot APFS，并回读验证。启动参数 `speaker=1` 启用这条路径。

启用扬声器时同样传入 `--wifi-firmware`。当前由 PCIe 初始化确认 Apps SMMU 可访问，扬声器从加载器预留的低地址 DMA 内存末端单独取得 128 KiB。SMMU 只向 LPASS 映射其中的 64 KiB PCM 缓冲区。PLQ110 的 LPASS 发出非特权访问，页表按该权限映射。

前期在 PLQ110 23G90 上校验了固件容器内的 58 个文件，初始化两路 TFA9866，AudioReach 播放图完成了 4 个静音 PCM 缓冲。此前的退出试验确认播放图停止、DSP 侧解除缓冲映射、GLINK 音频通道关闭、SSCTL 就绪。主 ADSP 的 PAS 调用在 509 毫秒超时，内核保留 AP 侧 SMMU 和 DMA。

内核复用 K90 的 `adsp_apps` GLINK/GPR、48 kHz 双声道 AudioReach 图和异步 PCM 完成处理，继续使用现有 `HakiosAudio.driver` 与 `/dev/hakios-audio`。PLQ110 的 secondary MI2S 使用 GPIO121–124。两路 TFA986x 接在 I²C4 的 0x34 / 0x35，复位 GPIO 为 164 / 2，供电为 1.8 V `ldob15`。AudioReach 使用独立的 SMMU 映射，ADSP 确认停止后再释放 DMA。[K90 音频源码](https://github.com/iola1999/hackios-xnu-kernel/tree/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale) · [PLQ110 板级配置](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/ram/k90_board_kernel.py)

启动阶段为 LCX、LMX、XO 和 `rproc_ddr` 提交代理请求，在 SMP2P 通知 ADSP 接管时撤销。PAS 启动和关停期间另行申请 `crypto_ddr` 带宽。两条路径各自维护 RPMh 请求，共用的互连由 RPMh 汇总。[OnePlus PAS 驱动](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/remoteproc/qcom_q6v5_pas.c) · [Sun 互连拓扑](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/interconnect/qcom/sun.c)

内核通过 K90 的 IPCRTR/QRTR 路径向 ADSP 的 SSCTL 实例发送关停请求。只有 PAS 完成后才收回 DSP 仍可能访问的内存和 SMMU 映射。[K90 IPCRTR](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_adsp_ipcrtr.inc) · [OnePlus SysMon](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/remoteproc/qcom_sysmon.c)

音频 feeder 收到 HAL 的首个音量状态前保持 PCM 静音，冷启动校准使用零幅 PCM。音量衰减在 PCM 路径执行，静音切换会核对两路 TFA9866 的寄存器操作。任一路切换失败即停止播放，并请求两路功放下电。宿主回归覆盖仅更新衰减、静音与解除静音、任一路写失败，以及总线不可用。

PLQ110 System03 的 RAM 镜像完成低音量扬声器播放，用户确认实际出声。HAL 记录此次播放持续 110.01 秒，向 `/dev/hakios-audio` 写入时未丢帧。AudioReach 提交和完成各 5,557 个 PCM 周期，排空时积压、在途和完成错误均为零，随后功放下电。运行态 USB 双向各 65,536 字节校验通过。带 Wi-Fi 的 77 个和无 Wi-Fi 的 61 个内核编译单元及链接均通过。音频验收期间定时返回关闭，设备留在 iOS。PAS 关停超时沿用现有失败及资源保留处理，本轮未触发退出。

## AOSS、RPMh 和 SCM 公共平台层

| 组件 | 协议与资源生命周期 | 硬件覆盖 |
| --- | --- | --- |
| AOSS | WLAN PDC 与现有 ADSP 诊断复用 QMP 握手、邮箱边界和消费确认。CNSS PDC 使用 64 字节帧，ADSP `load_state` 使用 100 字节帧。PDC 错误向上传播。超时保留原消息，等 AOP 清空长度后回收。成功配置 WLAN 后，通道由本次启动的共同客户端继续使用。 | 独立公共层镜像上 AOP 消费了 14/14 条 WLAN PDC，通道保持打开。开发树第 66 轮在同一通道上验证了 ADSP 请求。 |
| RPMh | CMD_DB 校验条目长度、边界、地址对齐和资源类型。RSC 按硬件容量校验 active TCS，核对命令 issued/completed 状态。多项 BCM 投票按 VCD 编组，最后一条提交。超时时保留已发送请求与聚合状态。 | WLAN 上电和 A830 启动通过。当前所有权范围仅限 active TCS。wake/sleep TCS 的客户端汇总和低功耗切换顺序仍待验证。 |
| SCM | A830 和现有 ADSP 诊断共用串行标准调用，保留 A6 续调用、`EBUSY` 重试、扩参缓冲和未结束会话。`WAITQ_SLEEP` 和 `WAITQ_WAKE` 使用 `GET_WQ_CTX`、恢复和应答，资源在未确认时继续由原调用持有。 | A830 到达阶段 23，SpringBoard 有实际 Metal 提交与完成。WAITQ 的宿主脚本已覆盖，实际 SCM IRQ 投递和 WAITQ 硬件路径待验。 |

源码对照为 OnePlusOSS SM8750 的 `affd9c73e846c6a0e4c8d564f5baedd448a65570`。[AOSS](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/soc/qcom/qcom_aoss.c) · [RPMh RSC](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/soc/qcom/rpmh-rsc.c) · [BCM voter](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/interconnect/qcom/bcm-voter.c) · [SCM](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8750/blob/affd9c73e846c6a0e4c8d564f5baedd448a65570/drivers/firmware/qcom_scm-smc.c)

宿主回归覆盖 QMP 迟到应答、TCS 命令确认和回收、BCM 聚合、SCM 续调用、WAITQ 和 PAS 返回码。Wi-Fi 开关两种 Direct Metal 配置分别完成 72 和 54 个单元的编译与链接。PLQ110 System03（23G90）RAM 启动确认 USB 双向各 65,536 字节、WLAN 无线接口注册、UFS System 只读切根、APFS Data 读写挂载，以及退出时 WLAN 复位、Data 刷新并恢复控制器请求列表。设备随后回到 Android A 槽，主机只有 XNU 的运行及退出阶段日志，UEFI 最终日志和实际复位原因未取得。

ADSP PAS 关停超时仍未解决，专项设备试验暂停。公共层验收使用 System03 的原有功能配置，扬声器开发路径未启用。调查记录见主仓库的 [ADSP PAS 关停调查](https://github.com/iidamie/hakios-oneplus-ace6/blob/main/docs/progress/adsp-pas-shutdown.md)。

## 日志与退出

Direct Metal 的触控和按键源码保存在 `xnu26/files/bsd/dev/board`。其中 SPMI 事务和 S3910 短延迟沿用 PLQ110 实现，锁内用绝对时钟轮询，超时 2 ms。参见 [osios15 和 osios16 实机记录](https://github.com/SUlTlUS/hackios-oneplus-ace6-plq110/blob/89072c191cee1c3472084d6248ee64d522401175/tools/ace6/mac/local/HANDOFF.md#L440)。

亮屏时同时短按电源键与任一音量键，然后松开。两键须在约 120 毫秒内按下，组合按住 500 毫秒会交回系统的长按处理。驱动把短按组合转换为发往 SpringBoard 的 HID Snapshot 按键。第十五轮在 23G90 上验证了两组按键，用户已打开相册核对截图画面。

需要追踪截图时，可用 `package.py --trace-screenshot` 采集 SpringBoard、backboardd 和 ScreenshotServicesService 日志。内核选项 `build-kernel.py --trace-screenshot-ipc` 记录 QuartzCore 显示渲染和捕获请求、回复状态，以及显示渲染请求中的显示名称和处理线程上 IOSurface 端口查询的结果。

第八轮确认请求传入内屏的 UUID，主 IOSurface 端口有效，辅助端口为空。backboardd 将这个 UUID 登记为内屏 `LCD` 的系统标识。第九至十一轮的用户态候选均未改变发出的请求，也未生成截图。复核 23G90 的 MIG 布局后，将诊断中的渲染模式和选项改为从请求尾部读取。第八至十一轮旧日志的 `options` 一栏来自另一参数，无法用于判定显示查找方式。

第十二轮确认两组按键的原始请求均使用内屏 UUID、模式 `0` 和选项 `0x1002`，返回 `KERN_FAILURE`。第十五轮中，原生快照为空时，`ScreenshotSurface.inc` 用 `LCD`、选项 `0` 和行距为 5120 字节的 1272×2800 BGRA IOSurface 重试。渲染返回成功，生成的 UIImage 交由系统预览和保存。

`package.py --profile --ramlog` 额外启用 PLQ110 退出日志。主机启动前用 Android root 只读核对设备、ramoops 参数和预留区。内核在 `ufs=0` 时预映射 `0x880000000` 起的 256 KiB 控制台，退出时保存一次 panic 前缀与实时日志尾部。使用同机型 PLQ1LOG5 格式，24 份各 8 KiB。Android 恢复后核对 FNV-1a 和 USB 启动标记，成功时写入 `ramoops-exit.txt`。硬件复位可能清空这段 RAM。

第九轮起，主核在停止副核后尝试接管空闲的 DWC3 轮询，最长 3 秒。只处理日志及其读取所需的查询，主机收到带退出标记的包时另存 `usb-exit.txt`，避免把重复的尾部片段计入帧率。USB 工作线程忙、正在执行停止命令或已关闭控制器时跳过该窗口。

性能记录包括 `hardware-samples.csv`、`memory-samples.csv` 和 `metal-timing.csv`。内存报告的可用量包含可回收的文件页。Metal 每个活跃进程的计数按 K90 的 `annibalemetal_timing.inc` 聚合，按进程、PID 和时间去重。命令缓冲区的完成与内核提交、面板交换各自计数。温度无效时留空。启动后第 15 至 90 秒每半秒采一次控制台。

UFS 根配合 `--profile` 时，`joint-windows.csv` 和 `performance.json` 的 `joint_windows` 用同一内核时钟对齐 CPU 簇负载与回读频率、GPU 频率与观测到的提交、面板锁存 P95，以及 UFS 读写、刷新和 DMA 队列等待。每个窗口由相邻 UFS 快照界定，吞吐量使用实际窗口长度。命令耗时累计成功传输的提交到完成时间。排队耗时累计各等待者，多个线程可同时等待，数值可能超过窗口长度。缺少 CPU、GPU 或锁存样本的字段留空。GPU 提交计数以捕获到的日志为准。

`--ufs-queue-mutex` 启用 XNU 互斥锁交接，供 UFS 根使用。运行时的块传输、Data 缓存刷新和 NVRAM 提交共用这把锁。直接复位和有时限的控制器交还继续使用原有的原子互锁。A/B 以缺省轮询包和互斥锁包分别测试，均从同一 23G90 System 及 Direct Metal 用户态启动。锁的用法参考 [K90 `annibale_ufs.c`](https://github.com/iola1999/hackios-xnu-kernel/blob/80ace494a74bba8ea6f76c5cafd75cf1da564b60/xnu/files/bsd/dev/annibale/annibale_ufs.c)。

`package.py --profile` 开启 K90 的 `gpu_log=1 touch_lat=1`，`--trace-init` 另开 USB 初始化阶段诊断。`test-resident-ramboot.py` 采集后自动写入 `performance.json`，也可执行 `python -B performance.py 运行记录目录` 回放。`test-performance.py` 的主机用例覆盖无帧、日志重叠、采样缺口、长停顿和稀疏采样。

`--fast-touch` 显式选择 S3910 GPIO 报告时序校验，要求载荷已启用 `ace6_perf` 自适应轮询。启动身份读取及报告使能保持 10 µs 半周期，读报告前通过只读应答核对更快时序。配合 `--profile` 查看 `profile_counters.touch_spi` 与 `touch-spi.csv` 中的当前半周期、成功读包及解码累计耗时、最大耗时与拒收数。累计耗时覆盖启动后的全部成功报告，切换时序时继续累计。该路径已通过宿主回归并取得本轮真机样本。[实现依据与验证范围](PERFORMANCE.md#plq110-interactive-08-on-23g90-system-03)

`gpu_depth` 和完整场景下的 `gpu.depth` 统计等待同一栅栏的跨进程重叠组数及同时等待的进程峰值。`gpu_depth.contended` 从 `tl: admission` 提取排到队首的耗时、含 EOP 等待的总耗时和准入失败次数。旧日志缺少该记录，耗时字段为 null。`dpu.timed_out` 和 `dpu.refresh_failures` 分别统计等待锁存超时和恢复刷新失败造成的丢帧。

`first_frame` 记录内核时钟读数，含进入 XNU 前已经走过的时间。`gestures` 使用 K90 的手势窗口，只有前后两个时间点都在窗口内才纳入统计。`gpu-submissions.csv` 记录实际收到的 Q 事件，包括进程、时间、栅栏和命令字数。`missing_overlap_before` 列出日志断点。提交记录只代表发起工作，不能判定最后显示的像素由谁写入。

统计沿用 K90 的 90 ms 动画间隔阈值。`software_copy` 记录显示驱动开始复制的间隔。`latch_observation` 只使用连续 swap 且面板计数增量有效时的硬件锁存观察时间，可能晚于物理锁存。每组同时输出含停顿与排除长停顿后的帧率，缺数据时为 null。`frame-timing.csv`、`frame-windows.csv`、`gpu-windows.csv` 与 `draw-samples.csv` 仅在有相应记录时写出。`gpu_log=0` 时逐笔 Q 记录可能缺失，不能从日志条数推断总提交量。

USB 的 `gpu-batch-stage` 显示 Adreno8 当前阶段，23 只表示已进入该阶段。验证时要分别查看 `AnnibaleGPU registered with A830 BOs`、`sbmetal26: backboardd` 的设备注册结果、GPU 提交及实际帧变化。`AC6F` 标志位 2（掩码 4）代表 Direct Metal 路径，`direct_surface_fence` 同时覆盖读写，不能据此认定某帧由 GPU 绘制。AC6F 根据实际扫出源的行距和尺寸取样，l10r 先转为 BGRA，再打包为 RGB565。启用 QSEED 时取样点在硬件缩放之前。`test-resident-ramboot.py` 的 Direct 分支不按旧版完成令牌判断 GPU 活跃。

### 显示性能与 DPU 合成

按 [Hardware-First Performance](PERFORMANCE.md#hardware-first-performance) 评估有效吞吐、搬运量和同步开销。PLQ110 的提交队列默认使用 `fb_queue=2`。可在 `performance.json` 的 `dpu.queue_depth_samples` 核对运行时深度，在 `frame-windows.csv` 查看队列满、替换及显示失败次数。日常载荷使用原生双缓冲，以下三项 DPU 试验通过 `package.py --dpu` 互斥选择。[扫描输出与缩放](PERFORMANCE.md#plq110-dpu-scanout-and-scaling)

- `--dpu triple` 选择 `fb_flip=3 fb_rows=0`。显示线程可以在前一帧等待锁存期间准备下一帧。核对 `fb dpu: slots=3` 确认第三槽已映射。无法满足几何、管线或保留区要求时使用两个槽。双 VIG 左右各取 636 列且布局匹配时，`offscreen=5120` 表示 B、C 槽采用原生 IOSurface 行距，A 槽始终按 5088 字节取行。
- `--dpu scale` 选择 `fb_flip=2 fb_dpu_scale=1` 和内核默认的逐行检测。启动行的 `qseed=1` 表示双 VIG 布局符合要求。逐帧 `mode dpu` 记录缩放路径，原生尺寸 BGRA 直接走普通翻转。视频与控件继续由合成器处理。
- `--dpu mix` 选择 `fb_flip=4 fb_rows=0`。按 SwapEnd 合并后的独立图层、格式和几何选择合成路径。横向铺满且位于面板内的 420v/420f 视频与全屏 BGRA 界面由 VIG、QSEED、DMA 和 LM 合成，记录为 `blend_dpu`。[视频合成](PERFORMANCE.md#plq110-two-layer-hardware-composition)

`interactive-18` 还支持原尺寸全屏底层和独立 RGB 前景。双 VIG 读取底图，双 DMA 读取预乘前景，LM0/1 完成混合。两层前景矩形能完整装入辅助缓冲区时记录为 `rgb_dpu`。中间层和超出容量的部分由 CPU 分块合成，记录为 `rgb_hybrid`。单层画面沿用单层扫描输出。第 18 轮在 PLQ110、23G90 System03 上记录了 947 帧视频双层合成，全部观察到锁存。独立 RGB 前景只通过了宿主测试，真机采集中两条 RGB 多层路径均为 0 帧。[范围和验收方法](PERFORMANCE.md#plq110-interactive-18)

配合 `--profile` 核对启动行 `fb dpu: mix=1`、逐帧 `mode` 和 `dpu.by_mode` 下各模式的 `observed_latches`。`display-staging.csv` 按五秒窗口和路径记录逻辑写入字节、部分更新、行距匹配、硬件与软件混合面积。USB 缩略图和内核录屏按两层重建，验收色彩和分屏接缝需查看面板。

`mix` 模式允许单层 RGB 整帧借用空闲的视频缓冲区。启动时 `slots=3` 表示映射成功，`dpu.prepared_while_pending` 统计整帧准备完成后仍需等待上一帧锁存的次数。常规双层路径由显示辅助线程按行分摊 BGRA、Y 和 UV，全部完成后由显示线程发布。

`interactive-19` 在连续视频合成时检查辅助平面空位。满足容量和几何条件时，显示线程在上一帧锁存前暂存 NV12，读完即释放该层的读取预留，主画面在锁存后并行复制。`dpu.early_video` 单独统计提前暂存、释放与 UI 开始时间，`producer-blocks.csv` 分别记录最长睡眠和最后一次唤醒的来源。PLQ110、23G90 System03 真机采到 614 次提前暂存，1,539 帧硬件视频合成均观察到锁存。横滑仍有 17/228 个间隔跨越至少三次刷新，最终退出日志缺失。[实现和验收范围](PERFORMANCE.md#plq110-interactive-19)

`interactive-17` 在 PLQ110、23G90 System03 上记录到 2,528 次提前准备和 1,006 帧 DPU 双层合成。`gpu-display-reuse.csv` 按同一采集片段内的表面编号和读写时序配对，`producer-blocks.csv` 记录同线程复用等待覆盖的最长睡眠。五指返回后已确认 Android A 槽，最终退出握手缺失。[验收数据与剩余长帧](PERFORMANCE.md#plq110-interactive-17-on-23g90-system-03)

`interactive-08` 已记录 726 帧硬件混合，其中 721 帧有锁存记录。触摸成功读包与解码平均 1.708 ms，累计 2,432 份有效报告、拒收 0。`scheduler-samples.csv` 以 SwapBegin 为采样点，保留发起线程的累计运行、可运行时间和最近派发状态。用户已确认本轮由五指手势返回，目测所测场景均正常。该轮采样窗口在 119.2 秒结束，完整同步与控制器交还日志仍缺失。详情见[本轮结果与采集限制](PERFORMANCE.md#plq110-interactive-08-on-23g90-system-03)。

`interactive-10` 已完成本轮输入桥实机运行和日志采集，记录 1,129 帧 DPU 双层合成及对应锁存，2,688 份有效触摸报告、拒收 0。五指返回、Data 同步及 UFS 恢复已有现场记录，完整 RAM/UEFI 退出包仍缺失。新增 `input-service-phases.csv`、`input-batches.csv` 和带时间及线程 ID 的稀疏线程栈供后续定位使用。[本轮验证范围与数据](PERFORMANCE.md#plq110-interactive-10-on-23g90-system-03)

主动停止之前先收取运行日志，USB 回复完成后才请求结束。180 秒定时器和主机命令共用退出流程。GPU 初始化未结束、仍占用内存、需要冷复位或屏幕恢复不确定时，禁止 UEFI 重用内存。K90 在正常启用 A830 后也会设置需要复位的标记，因此要预期直接重启，可能没有 UEFI 最终日志或截图。主机只把确认停止后重回 Android 记作仅有运行日志，无法据此证明复位原因或完整退场。镜像、identity 和设备固件留在本机。

显示绘制工作已统一接入按至多 64 行领取的任务分配，覆盖全脏 BGRA、l10r、缩放复制、软件视频合成及 DPU 三平面暂存。宿主并发回归入口为 test-rows.py，实际像素与 DPU 生命周期回归入口为 test-dpu.py。display-workers.csv 保留工作线程耗时、完成时的 CPU 及完成分段数。本轮完成宿主验证和完整内核构建，真机性能收益待综合验证。[实现依据与验证范围](PERFORMANCE.md#display-worker-batching-after-interactive-10)

软件视频合成已补齐裁剪边缘和不同行距下的对齐向量处理，并在四个界面像素均不透明时跳过被遮挡视频的采样与转换。两种编译器各通过 2,688 个新增像素回归用例，性能解析器的 44 项测试及旧记录回放通过。输入投递与 Begin 的关联结果和待验证范围见[专题记录](PERFORMANCE.md#software-video-alignment-and-input-delivery-analysis)。
