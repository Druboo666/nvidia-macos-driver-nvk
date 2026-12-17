# GeekAudio NullMoth 3.4.1 · 修订 9 / Revision 9

[发布配置 / Build profile](../build/geekaudio-341-r9.json) · [修订 8 / Revision 8](GEEKAUDIO-R8.md) · [English](#english)

## 传感器工具

完整包在 `/Library/GPUBundles/nvmtl/bin/nvmtl-smi` 安装只读工具。可直接运行 `/Library/GPUBundles/nvmtl/bin/nvmtl-smi 0` 获取第一张卡的常规读数。需要指定设备时，用 `--sensors` 加当前启动会话的 NVAccel 十进制注册表 ID。详细字段和采样约定见[传感器协议](NVMTL-SMI-SENSORS.md)。

工具一次返回所选 GPU 的时钟、温度、分路风扇、瞬时与平均功率、P-State、利用率和显存信息。读数取决于设备和固件。首次读到 0 RPM 无法区分未接风扇和停转，显存温度无有效来源时省略。显存活动字节数和驱动页分配器用量分开显示。新工具随运行库安装、备份与卸载，无需另装 SMC 插件。

本次重打包沿用已发布的 BAR1 版本内核组件和 Metal 插件。只需要菜单栏读数且已安装上一份含 BAR1 的 r9 时，更新带有该工具的 [NVControl v2.1.5](https://github.com/GeekAudio/NVControl/releases/tag/v2.1.5) 即可。

## BAR1 地址与 Above 4G

修订 9 已补齐两项 PCI 读数。已安装早期修订 9 的用户需要重新下载完整包并更新驱动，重启后再读新字段。当前完整包以发布页的 SHA-256 为准。NVRM 的 UUID 为 `41531A75-37B2-378F-AEF0-5493A2B424EF`。

| 所选 GPU 的 IOPCIDevice 属性 | 单位与含义 |
| --- | --- |
| `nvrm-bar1-addr` | BAR1 最终生效的 CPU 物理基址，64 位无符号字节地址。窗口无效时省略。 |
| `nvrm-above-4g` | `yes` 表示至少一个有效 PCI 窗口的物理基址达到 4 GiB。`no` 表示完成扫描且只看到低地址。证据不足时省略。 |

驱动先检查当前 GPU，再按需检查系统里其他活动 PCI 设备。使用未经过 IOMMU 转换的物理地址。结果描述驱动启动时能观察到的路由，无法据此判断 BIOS 菜单选项或显卡是否独占高地址。原有的接管前窗口、当前大小、ReBAR 状态与硬件上限独立记录。无 ReBAR 能力或读取失败也能提供有效的地址和路由证据。

仅增加遥测。BAR 分配、窗口缩放、DMA、休眠唤醒与显示策略保持不变。下文播放记录来自同版初次构建。此次新 NVRM 在两条分支通过优化和地址与未定义行为检查构建的 77 项 BAR1 与 16 项地址及路由检查，分别通过独立的辅助内核集合链接验证。

## AppleVTD 自动优化

WindowServer 启动时，Metal 插件读取 AppleVTD 服务和驱动配置。检测到服务时，为缺失的七个 Metal 选项和一个 NVK 栅栏选项提供条件值 `applevtd`。服务缺失、查询失败或配置文件无法读取时不自动补充。保留显式设置，包括关闭、原有用户覆盖和进程限定。检测不会改写配置、固件或启动项。可在 NVControl 2.1.5 中统一选择自动或关闭。启动记录表示配置选择，具体提交仍须满足输入范围、依赖与队列条件。[策略表与测试](VTD-AUTOMATIC.md)

通用包保留标准显示时序。主屏专用 EDID、校时参数、启动配置和详细跟踪设置均留在测试环境。WindowServer 使用紧凑的资源记录并推迟部分首次访问。显存预清零池优先保留显示尺寸的可用块。Tahoe 在原有 12 次重试后，只有满足剩余时限和图像检查的请求才可追加最多两次尝试，达到 6 毫秒即停止发起新尝试。4K 双平面上传在原 128 MiB 预算内可保留第五份符合条件的直接映射。NoCopy 输出写入限定在可写范围内。

## 双屏验证

RTX 3080 10 GiB，Intel macOS 26.7.4，AppleVTD 已启用。主屏 3840 × 2160 60 Hz 播放本地 HEVC Main10，副屏 1920 × 1080 75 Hz 显示约每秒更新 30 次的 WebKit 图表。主屏经过本机校准。CPU 以一个逻辑核心为 100%，合计涵盖 WindowServer、播放器和副屏相关进程。对照均为同一台机器的研发版本。

| 采样组 / Group | 帧 / Frames | 丢弃 / Drops | WindowServer | 合计 / Combined |
| --- | ---: | ---: | ---: | ---: |
| 初始短测 / Initial short runs | 18,016 | 3 | 34.75% | 74.82% |
| 新版全部短测 / All new short runs | 54,048 | 3 | 25.20% | 62.94% |
| 其中连续复验 / Confirmation subset | 18,016 | 0 | 25.35% | 63.80% |
| 前版双段跟踪 / Earlier traced pair | 44,970 | 0 | 31.13% | 69.86% |
| 新版双段跟踪 / New traced pair | 44,970 | 0 | 26.87% | 64.91% |
| 新版完整负载加长片 / Extended run | 44,970 | 0 | 23.03% | 58.30% |

两段 374.75 秒和一段 749.5 秒合计 24 分 59 秒。89,940 帧均按顺序绑定，零队列丢弃、驱逐、解码丢帧、拷贝过期和 GPU 超时。每段末帧均独立检查过双平面绑定。两段跟踪中有 27 次 34.4 至 34.6 毫秒的回报间隔，后续帧均已提前绑定。面板实际出光未逐帧测量。

另一次 749.5 秒加长片的副屏可见性中断，缺少 8 帧，其中 7 帧早于首次不可见采样。四段合计 134,910 帧，缺失 8 帧。后台活动和翻转数量会影响结果。两段跟踪合并，WindowServer 每次翻转耗时从 2.408 降至 2.310 毫秒。长测视频未走混合输入快捷路径，不能据此推断该路径或开启 VT-d 的单项收益。

## 安装与恢复

下载完整包 `nvidia-macos-driver-3.4.1-nvk.tar.gz`。保留可启动的旧驱动和恢复入口，按[安装指南](COMBINED-INSTALL.md)核对前置条件。校验后解压，运行 `pkgroot/Install.command`，保存工作并整机重启，然后运行 `pkgroot/Verify.command`。若无法进入桌面，按[恢复步骤](COMBINED-INSTALL.md#recovery-removal)移除。可选 NMXAudio 首次安装默认关闭，保留安装器管理的既有选择。

## English

The refreshed archive installs the read-only [sensor helper](NVMTL-SMI-SENSORS.md) at
`/Library/GPUBundles/nvmtl/bin/nvmtl-smi`. Index mode remains available. The
`--sensors` mode checks the selected accelerator and PCI parent, reports
per-slot fan data, power, clocks and memory, and omits unavailable sensors.
No additional SMC extension is needed. This package retains the kernel and
Metal binaries from the previous BAR1 refresh.

Revision 9 includes two readings on the selected GPU's PCI provider.
`nvrm-bar1-addr` is the final 64-bit CPU physical base in bytes when available.
`nvrm-above-4g` reports whether the driver observed a physical PCI aperture
at or above 4 GiB on the system. A complete low-only scan reports `no`.
Inconclusive readings are omitted. This observation is independent of the
firmware menu and of the ReBAR capability. Earlier Revision 9 users can
download the updated archive, install it and reboot for these readings.
Playback results below
come from the first Revision 9 build.

At WindowServer startup the Metal plugin checks AppleVTD and supplies conditional defaults for seven Metal settings and one NVK fence setting. Existing overrides take precedence. A missing service, failed query or unreadable configuration suppresses automatic additions. The selection does not change boot entries or firmware. [Policy and tests](VTD-AUTOMATIC.md)

Revision 9 reduces compositor bookkeeping, preserves display-sized allocations and bounds additional copy attempts on Tahoe. Eligible UHD uploads can retain a fifth source within the existing 128 MiB budget. NoCopy output respects the writable extent of the mapping.

The table covers a locally calibrated RTX 3080 system running Intel macOS 26.7.4 with AppleVTD, HEVC Main10 on a 4K60 primary and a visible WebKit workload updating about 30 times per second on a 1080p75 secondary. The universal package keeps standard timings. CPU percentages use one logical core as 100%. The comparison measures driver iterations on the same computer.

Two 374.75 s runs and one 749.5 s run bound all 89,940 frames in order without queue drops, evictions, decoder drops, expired copies or GPU timeouts. All 27 report intervals near 34.5 ms had the next frame bound already. Binding confirms compositor input. Panel output was not captured frame by frame. A separate 749.5 s run with interrupted secondary visibility missed eight frames, seven before the first hidden sample. Across all four runs, eight of 134,910 frames were missing. Flip counts and background activity varied. These results do not isolate the effect of enabling VT-d.

Keep a bootable fallback. Follow the [installation guide](COMBINED-INSTALL.md), run `pkgroot/Install.command`, reboot and run `pkgroot/Verify.command`. See [Recovery removal](COMBINED-INSTALL.md#recovery-removal) if the desktop cannot start.
