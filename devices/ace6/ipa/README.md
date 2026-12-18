# Ace 6 IPA 侧载

Direct Metal 打包器的 `--ipa-installer` 选项在 PLQ110 的 iOS 26.6.2（23G90）UFS Data 启动包中加入 K90 的 TrollStore。打包复用 K90 锁定的提交 `0aa937c4` 和 `build_k90.sh`，同时生成 `TrollStore.app` 和 `trollstorehelper`。该构建使用 Hakios 自定义 XNU 的 ad-hoc 签名路径。[K90 使用说明](https://github.com/iola1999/hackios-redmi-k90-annibale/blob/6356a5a01bd401c6b66f2792350189247134e3cb/docs/user-guide.md) · [TrollStore 源码](https://github.com/iola1999/TrollStore/tree/0aa937c4a0cf3a0cf043f099f7bb5c2c67dae964)

## 打包

在 WSL 中给工作区当前的 Direct Metal UFS 打包命令加上 `--ipa-installer`。必须同时提供 `--ufs-root` 和 `--ufs-data`，使用已部署到 PLQ110 的 System 卷及其 Data 部署记录。可在同一个包里使用现有的 `--wifi-firmware` 选项，以便通过 Safari 把 IPA 下载到「文件」。[Direct Metal 打包说明](../gpu/direct-metal/README.md)

打包优先读工作区 K90 参考仓库中该提交的 Git 对象。缺少本地检出时，在构建临时目录获取固定提交。Ace 6 补丁把 K90 的路径适配到 `/hakios`，并检查可执行文件签名里的 ad-hoc 标志。iOS launchd 在启动作业后约 25 秒运行 root watcher。清单的 `trollstore` 字段记录上游提交、补丁和 RAM 卷内文件的 SHA-256。

## 安装和管理

启动后，helper 通过 MobileContainerManager 将 TrollStore 放进 UFS Data 中的应用容器，再通过 LaunchServices 注册。打开主屏的 **TrollStore**，点 **+ → Install IPA File** 选择 IPA 或 TIPA。也可以从「文件」的分享菜单打开。**Apps** 页提供启动及卸载已装应用。

在 iOS launchd 域的 root 终端里，可直接调用 K90 helper。

```sh
/hakios/bin/trollstorehelper install custom /path/to/App.ipa
/hakios/bin/trollstorehelper list
/hakios/bin/trollstorehelper open org.example.app
/hakios/bin/trollstorehelper remove org.example.app
```

## USB 安装

使用带 `--ipa-installer` 的启动包。运行 `test-resident-ramboot.py` 时加上 `--runtime-usb --runtime-logs --stay-running`，脚本校验运行态 USB 后会留在 Hakios。在系统运行期间，串行执行 USB 安装和其他 Fastboot 命令。

```powershell
python hakios/devices/ace6/ipa/install-usb.py --fastboot /path/to/platform-tools/fastboot.exe --probe --hold-return App1.ipa App2.ipa
```

`--probe` 检查 2 MiB 分块和损坏数据回滚。`--hold-return` 随后暂停本次启动的定时返回。启动包原有的 180 秒设置下一次启动时生效。五指同时长按屏幕 1.5 秒可发起有序返回，也可以使用 `fastboot -s ACE6XNU01 oem stop`。两种方式都进入同一退出流程，等待 UFS Data 同步。

传输按块核对 CRC32。设备在 root 专用的 `/private/var/tmp/ipa/` 写入暂存文件，完整校验 SHA-256 后原子重命名交给 K90 watcher。脚本等待 watcher 的逐包结果。helper 将失败文件保留为隐藏的 `.failed` 文件，返回码可从控制台查看。

IPA 须包含可运行的未加密 ARM64 可执行文件。归档解包只接受普通文件和目录。TrollStore 及已安装应用的容器保存在 UFS Data 中，卸载应用会移除其应用数据。

## 真机验证

2026-12-17，PLQ110 的 23G90 RAM 启动验证了 TrollStore 注册与进程启动，以及 K90 watcher 对本地样例的安装。样例安装返回 0，启动后确认进程存在。第二轮辅助卷未携带样例 IPA，从同一 UFS Data 卷再次启动样例，然后卸载成功。测试通过临时 launchd 作业把样例放入 watcher 的目录，覆盖签名、安装、启动、重启保留和卸载。

酷安和 QQ 的用户提供包均通过 USB 整包校验、安装及容器检查，真机启动时均在 `libobjc.A.dylib` 的 `class_data_bits_t::safe_ro` 触发指针认证异常。QQ 主程序和小组件的故障字段分别映射回各自 Mach-O 的 `__objc_data` 和 `__data`。酷安的故障字段与目标匹配随包附带的 `libavdevice.framework/libavdevice`，位于 `__objc_data` 和 `__objc_const`。三例均观察到未经签名的类元数据指针。酷安、QQ 主程序和 QQ 小组件的启动验收仍待通过。

第八轮在未重新安装的情况下复现了三个进程的同一启动异常。归档中的三个主可执行文件均为普通 `arm64`。酷安使用 iOS 27.2 SDK，最低目标为 iOS 17.0。QQ 主程序及小组件使用 iOS 27.1 SDK，最低目标为 iOS 15.0。最低目标均在 23G90 之下，SDK 版本差异本身不能判定为闪退原因。

第十三轮尝试从崩溃进程的 dyld 镜像表确认故障字段的归属。两次 RAM 启动均通过运行态 USB 校验，但随后在取得应用启动日志前回到 Android。Android 原槽完成启动，pstore 为空，退出原因未确定。新增的镜像表扫描已从源码撤回，保留第十二轮使用的异常诊断。

第十四、十五轮分别复现了主程序和 QQ 小组件的类元数据异常。第十六至十八轮同步普通 arm64 进程的用户态返回、共享区域和 dyld 装载行为。两款应用均进入图形界面。第十七轮起未再观察到酷安的可写类数据异常，第十八轮起未再观察到 QQ 的 libunwind 异常。第十五轮记录到截图服务收到 1272×2800 画面，两组按键和相册画面已由用户确认。

第十八轮 QQ 有九次 SIGABRT，涉及 OpenGLES 和 AppleMetalGLRenderer。第十九轮补齐 14 种 ASTC HDR 格式、Metal 资源归属接口及命令缓冲区错误码后，未再观察到此前的 SIGABRT 和 WebKit.GPU 异常。QQ 有五次 SIGTRAP，均在 23G90 的 libsystem_malloc 空闲块检查处终止，去除共享缓存滑移后的地址为 0x18ec761c0。五指退出时 Data 回写成功，xid 为 282526。

第二十轮统一按纹理块计算读回行数和行宽，按缓冲区的实际长度检查直接映射和镜像，处理带行间填充的纹理和带切片间距的三维传输。宿主对照测试覆盖 119 种格式、38,080 组尺寸和步幅组合。第十九轮有 20,856 组改写预期范围外的字节，第二十轮为零。该测试只验证传输边界。内核构建参数 `--trace-malloc` 可为上述 23G90 终止点记录分配路径及寄存器比较结果。

第二十一轮对颜色附件翻转写回后，秋秋人整体倒置。第二十二轮改用 GLD 的 `UPPER_LEFT` 视口配置，角色回到底座，局部纹理仍错位。SpringBoard 的 171392 和 52224 字节缓冲区均恢复直接映射，只有内核映射长度向上取整到 4 KiB。用户确认桌面滑动恢复。五指退出时 Data 回写成功，xid 为 311151。QQ 的 SIGBUS 出现在 Data 卸载之后。

第二十轮 QQ 的 SIGSEGV 栈与同轮驱动的 `dispatchThreadgroups:`、`recordDispatchGroups:`、`recordWork:` 和 `retainResources` 四处返回地址吻合。最后一处在持有计算缓冲区时调用 `objc_retain`。第二十三轮让计算和绘制编码器在绑定时就持有资源，替换或编码结束时释放，已记录的命令独立持有资源。另补齐旧式 LLVM STORE 记录 24。用 QQ 9.3.95 的 MetalCNNKernels.metallib 做宿主 air2nir 对照测试，转换通过数由 23/33 提升至 33/33。
