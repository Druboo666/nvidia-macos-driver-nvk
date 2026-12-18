# GeekAudio 3.4.1 修订 10 · 帧路径诊断

在 NVControl 2.1.7（构建 37）中打开「帧路径 → 实时 → 详细计时」。当 WindowServer 确实通过专用路径处理了 P010 纹理绑定，并且同一条 Metal 命令进入提交，插件会记录两次真实采样之间的间隔。不再要求该命令进入等待提交分支。普通提交不会被算成 CPU 等待、GPU 完成或已显示帧。旧版日志仍可按旧规则读取。

横线表示当前没有合格的样本。可用本地 HEVC Main10 片段通过 AVPlayerLayer（如 QuickTime Player）对照；素材是 10 位并不保证 WindowServer 收到 P010 或走专用绑定路径。详细计时只用于短时诊断，可能增加日志开销。

GPU 显示拷贝仍只统计完成的专用显存拷贝，翻转确认也只统计缓冲拷贝路径。没有计数器、当前路径未启用和计数为零是不同状态。普通直翻不计入这些数字。修订 10 不会启用缓冲拷贝，也不修改用户配置。

仅重建 Metal 插件，沿用修订 9 的内核扩展、运行库及可选组件。[构建记录](../build/geekaudio-341-r10.json)列出源提交、校验和及配套 App 版本。已通过主机回归和包校验；未安装、未重启，未做本版 3080 或 4060 真机回归。

## English

With NVControl 2.1.7 (build 37), open Frame flow, select Live flow, and enable Detailed timing. When WindowServer handles a P010 texture binding and the same Metal command enters commit, the plugin records the actual interval. Ordinary commits no longer need a wait-submission event. A binding timing is not a GPU completion or a displayed frame. The app also accepts legacy logs.

A dash means no qualifying sample was observed. A local HEVC Main10 clip in an AVPlayerLayer player, such as QuickTime Player, can be used for a comparison; a 10-bit source alone does not guarantee the compositor received P010 or used this binding path. Detailed timing can add logging overhead.

Display-copy and buffered-flip counters retain their original scope. Direct flips do not count as buffered copies. The revision neither turns on that path nor changes user settings. Only the Metal plugin was rebuilt; the kernel extensions, runtimes and optional components are unchanged from Revision 9. Host tests and packaging checks were run; Revision 10 was not installed or boot-tested on an RTX 3080 or RTX 4060.
