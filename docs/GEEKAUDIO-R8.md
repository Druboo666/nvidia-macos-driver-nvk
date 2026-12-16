# GeekAudio NullMoth 3.4.1 · 修订 8 / Revision 8

[发布配置 / Release profile](../build/geekaudio-341-r8.json) · [修订 7 / Revision 7](https://github.com/GeekAudio/nvidia-macos-driver/releases/tag/v3.4.1-geekaudio.7-stable)

## 双屏播放与 WindowServer

在 RTX 3080 10 GiB、macOS 26.7.4 上，主屏 3840 × 2160、60 Hz 播放 HEVC Main10 10 位视频，副屏 1920 × 1080、75 Hz 运行持续可见的 WebKit 页面，约每秒重绘 30 次。使用 AVPlayerLayer 原速播放本地素材，按全片累计丢帧。WindowServer 占用按进程 CPU 时间差计算，一个逻辑核心为 100%。

| 实机项目 | 入队帧数 | 队列丢弃 | 逐帧绑定 | WindowServer |
|---|---:|---:|---:|---:|
| 更新插件前，2 × 75.205 秒 | 9,008 | 4 | 9,004 | 40.67% |
| 更新插件后，2 × 75.205 秒 | 9,008 | 0 | 9,008 | 37.68% |
| 连续 374.75 秒，第一轮 | 22,485 | 0 | 22,485 | 35.95% |
| 连续 374.75 秒，第二轮 | 22,485 | 0 | 22,485 | 39.90% |
| 连续 749.50 秒 | 44,970 | 0 | 44,970 | 33.76% |

三次长测合计 89,940 帧，队列驱逐、解码丢帧、解码输出迟到和 GPU 超时均为 0，WindowServer 按计量时长加权为 35.83%。CoreMedia 汇总记录 89,937 帧已显示。每轮最后一帧通过源时间戳、IOSurface 标识和写入版本匹配到 WindowServer 的双平面纹理绑定。全部 89,940 帧顺序完整。这属于软件层验证。

长片采用相同的 4,497 个连续 HEVC 样本重复 5 次和 10 次，每个播放项目从头到尾连续播放。通过 AVAssetReader 核对码流大小、解码时间和显示时间。CPU 取短测中间 3 × 22 秒和长测中间 3 × 122 秒或 3 × 247 秒。短测合计 CPU 从 81.08% 降至 77.93%，每次显示翻转消耗的 WindowServer CPU 时间从 3.242 ms 降至 3.100 ms。后台负载和副屏实际翻转数有波动。

实机使用本地校准的主屏时序和已有用户设置。通用包采用标准显示模式。包中 NVRM 和 Metal 主程序与这次实测的签名文件逐字节一致。通用 NVRMFB 使用[发布配置](../build/geekaudio-341-r8.json)中的编译选项，硬件垂直同步过滤默认关闭。结果适用于上述设备和负载。

### 调度和兼容性

- WindowServer 发现至多三个前序任务已提交、事件与拷贝依赖均满足时，可由当前线程直接提交。跨队列回调保留顺序检查。
- 单一 IOSurface 写入可直接保存标识和显存标记结果。多写入者、标记失败和追踪场景保留各自的同步与交接检查。
- P010 在双池配置下延长活跃映射的复用时间，在锁外释放退休映射。窗口内容改变时先检查表面版本。着色器缓存最多四个固定采样器，每次录制仍恢复应用自己的采样状态。
- ANGLE 默认允许 Metal。QQNT 图片查看器及匹配的图形助手保留应用自带的后端选择，解决翻页箭头局部缺块。显式设置 `NVMTL_ANGLE_METAL=1` 仍可选择 Metal。

## BAR1 与 ReBAR

在驱动选中的 NVIDIA PCI 设备上读取以下 IORegistry 属性。窗口大小按 MiB 表示。

| 属性 | 含义 | RTX 3080 实测 |
|---|---|---:|
| `nvrm-bar1-mb` | 驱动最终读取的实际窗口 | 8192 |
| `nvrm-bar1-firmware-mb` | 驱动接管时、调整前的窗口 | 64 |
| `nvrm-rebar` | 接管时的窗口状态 | `off` |
| `nvrm-rebar-max-mb` | 硬件支持位图对应的最大窗口 | 16384 |

支持 ReBAR 的设备以接管时的窗口大小分类，大于 256 MiB 为 `on`，其余为 `off`。可确认无对应能力时为 `none`。读取失败时省略接管窗口、状态与最大值。引导阶段可能已经调整过窗口。当前生效值应读 `nvrm-bar1-mb`。例如本次启动接管时为 64 MiB，驱动最终将窗口扩到 8192 MiB。物理显存大小和硬件支持上限是另外两个量。

## 安装与恢复

完整包为 `nvidia-macos-driver-3.4.1-nvk.tar.gz`，适用于 Intel macOS 15.5+ 和 macOS 26。包内附带 NVIDIA 620.70.06 的四个固件文件。保留可启动的旧版和恢复入口，按[安装指南](COMBINED-INSTALL.md)核对开机条件。校验后解压，运行 `pkgroot/Install.command`，保存工作并重启，然后运行 `pkgroot/Verify.command`。更新时保留安装器管理的用户设置区。如果启动失败，请按[恢复步骤](COMBINED-INSTALL.md#recovery-removal)操作。

同页另附 [Wine 和 CrossOver](../nvk/wine-macos/README.md) 运行库与[ARM 应用转译脚本](../tools/arm-apps/README.md)。下载三个归档和 `SHA256SUMS` 到同一目录后，用 `shasum -a 256 -c SHA256SUMS` 核对。

## English

Revision 8 builds on the GeekAudio Revision 7 package and HighDelay NVK 3.4.1 through `945ebefc`. The release enables ready-queue submission and a compact single-surface handoff for WindowServer, retains active P010 mappings, and caches up to four static samplers. ANGLE allows Metal by default. QQNT and its matching GPU helpers retain their bundled backend selection to fix incomplete navigation arrows in the image viewer.

The four BAR properties above report the active window, the window at driver takeover, its state, and the maximum size supported by the hardware. The takeover state can reflect bootloader changes. On the tested 10 GiB RTX 3080 the initial 64 MiB window was classified as `off`. The active window was 8192 MiB and the hardware maximum was 16384 MiB.

On macOS 26.7.4, three continuous 4K60 HEVC Main10 runs lasted 374.75, 374.75 and 749.50 seconds. A visible WebKit window on the 1080p 75 Hz secondary display redrew at about 30 Hz. All 89,940 frames were bound in order with zero queue drops, evictions, decoder drops or GPU timeouts. CoreMedia reported 89,937 displayed frames. The final frame in each run was verified separately at WindowServer texture binding. The paired short runs measured 40.67% and 37.68% WindowServer CPU before and after the plugin update, with one logical core at 100%. The long-run weighted average was 35.83%.

These measurements used a locally calibrated primary display and local settings. The distributed NVRM and Metal executables match the tested files. The universal framebuffer uses standard display timings. Verify the three archives against `SHA256SUMS`, keep a working driver backup, and follow the [installation](COMBINED-INSTALL.md) and [recovery](COMBINED-INSTALL.md#recovery-removal) guides.
