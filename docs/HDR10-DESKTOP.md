# 4K HDR10 与 30 位桌面 / 4K HDR10 and 30-bit desktops

## 使用条件

r13 按 [Bruce Law 的 PR #799](https://github.com/nullmoth/nvidia-macos-driver/pull/799) 和 [eoncn 的颜色通路修复](https://github.com/nullmoth/nvidia-macos-driver/pull/797) 适配现有显示栈。该实验默认关闭。请保留可启动的原配置和驱动包，在单独的测试启动项中操作。

1. 使用直连 DisplayPort 的外接 3840 × 2160 屏幕，先确认原配置的 SDR 桌面可以正常显示。显示器的 EDID 需包含有效的 PQ 静态元数据。
2. 保留显示驱动原有的 `nvfb=1`，同时加入 `nvfb10bit=1 nvfbhdr=1 nvfb30bitexp=1` 并重启。HiDPI 沿用 `nvfbhidpi=1`。测试期间使用自动色深、色彩格式和范围，关闭环绕和混合显卡输出覆盖。
3. 在系统设置的显示器页面选择相应刷新率和 HDR。候选包括 30、50、60、100、120、144、160 Hz 及相邻的分数刷新率。实际列表取决于屏幕时序、空间、链路、DSC 和 NVKMS 试提交结果。内部面板、MST、旋转或缩放后的物理时序不参与此实验。2× HiDPI 可使用原生 4K 输出时序。
4. 测试 1×、2× 桌面切换、红蓝色块、灰阶、视频播放、返回 SDR 和睡眠唤醒。若出现黑屏或颜色异常，先从原配置启动，移除本次添加的三个参数。仅排查兼容类时可加 `nvfb6compat=0`。

## 核对输出

```sh
ioreg -r -c NVRMNVDAFramebuffer -l | grep -E 'NVRMExp|NVRML10rFlipEnabled'
sysctl debug.nvaccel_iop_flip debug.nvaccel_iop_flips debug.nvaccel_iop_l10r_flips debug.nvaccel_iop_30bit debug.nvaccel_iop_l10r
```

HDR 模式提交成功后，目标显示头应报告 `NVRMExpHDRActive=1`、`NVRMExpScan30=1` 和 `NVRMExpDesktopBpc=10`。桌面深度索引 `NVRMExpDesktopDepth` 可以是 0 或 1。两者在 HDR10 对应模式下均描述 RGB10。桌面像素格式和 HDR 元数据分别判断，显示器端请另行核对 HDR 和链路状态。

播放时比较两次计数器读数。符合条件的原始 `l10r` 直翻会增加 `nvaccel_iop_l10r_flips`，普通 BGRA 翻页沿用 8 位布局。计数器跨显示头累计。若没有可用的最新显存表面或直翻条件不满足，驱动保留受同步保护的拷贝路径。单凭应用的 HDR 按钮、深度索引或累计翻页次数无法确认显示器的实际输入格式。

## English

This opt-in port targets the display behavior in [#799](https://github.com/nullmoth/nvidia-macos-driver/pull/799) at `1f2e0d6f`. Use a separate boot entry with the existing `nvfb=1` plus `nvfb10bit=1 nvfbhdr=1 nvfb30bitexp=1`. Keep automatic color settings. Use a direct DisplayPort connection to an external 4K PQ display. Native timings must pass NVKMS validation. The supported timing bands center on 30, 50, 60, 100, 120, 144 and 160 Hz. DSC timing fields are retained. A 2× HiDPI desktop can still use a native, unscaled output timing.

Check both desktop depth indices on an HDR10 twin, red and blue test patterns, SDR transitions and wake. Use the commands above to compare the committed state with the monitor's own status and to check direct flip counters. The raw 10-bit path uses the primary layer input matrix for channel order. The fallback converts two pixels per integer operation group using the existing kernel build constraints. Keep a working boot entry and the previous driver. Remove the three new arguments to leave the experiment. Use `nvfb6compat=0` to isolate compatibility matching.
