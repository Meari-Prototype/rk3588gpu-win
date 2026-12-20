# 桌面窗口管理器 dwm

- 文档号：`EXT-DWMC`。

本目录记录桌面窗口管理器（dwm）对本项目驱动的用法：它读哪些能力、按什么条件把一个应用的交换链缓冲提升为直接翻转（独立翻转），以及出问题时事件与拒绝原因各表示什么。dwm 的判定在用户态组件里，没有公开源码；本目录的事实来自开发板上同版本映像的反汇编与事件跟踪。

## 组件分工

| 组件 | 做什么 | 与驱动的关系 |
|---|---|---|
| `dwmcore.dll` | 合成引擎：合成树、输出与候选、直接翻转与叠加的判定、呈现 | 经运行库调用户态驱动的直接翻转询问；经 `D3DKMTQueryAdapterInfo` 查适配器 |
| `udwm.dll`、`dwmapi.dll` | 窗口管理与对应用的接口 | 不参与直接翻转的判定 |
| `dcomp.dll` | 合成表面与应用的呈现 | 把应用的交换链缓冲交给 dwm；未查到直接翻转的判定代码 |

- 下文说的 dwm 指判定链所在的 `dwmcore.dll`。`dcomp.dll` 只把应用的交换链缓冲交给 dwm，判定不在它里面；它的结论只按字符串与导入表核对，未逐函数反汇编。

## 映像版本

| 项 | 值 |
|---|---|
| `dwmcore.dll` | 10.0.26100.9278，ARM64，取自开发板 `System32` |
| `udwm.dll`、`dwmapi.dll`、`dcomp.dll`、`dwmredir.dll` | 同一版本，取自开发板 `System32` |

- 本目录的结论按上表版本得出。换系统版本后要重新核对。本目录的条件以事件号与行为为判据，不写二进制内的地址。
- 事件号与字段名取自同版本 Windows 的事件清单（`wevtutil gp Microsoft-Windows-Dwm-Core /ge:true`）。

## 重启 GPU 设备时的黑屏实时转储

结论：重启 GPU 设备时 `C:\Windows\LiveKernelReports` 下多出的一份 0x1A8 转储是 dwm 请求的，不是驱动故障。

- 开发板实测：`pnputil /restart-device` 重启 GPU 设备时，显示约有 0.4 秒没有输出。这段空档里，dwm 进程中的 DispBroker
  请求一次实时内核转储 LiveKernelEvent 0x1A8，`C:\Windows\LiveKernelReports` 下多一份转储。
- 0x1A8 在 SDK 里的名字是 `VIDEO_DXGKRNL_BLACK_SCREEN_LIVEDUMP` [SDK: shared/bugcodes.h:4126-4132]。它是实时转储，
  不是蓝屏，系统继续运行。
- 应用程序日志里对应一条 WER 事件（事件号 1001，事件名 `LiveKernelEvent`，P1 为 `1a8`）。
- 判读：只有 0x1A8 一份、时刻与设备重启相同、同一时段内核日志没有 `tdr:` 行，就是这一种。同时出现别的代码
  （例如 0x141、0x117），或时刻不在设备重启时，按[超时检测与恢复](../../kmd/recovery/tdr/README.md)另查。

## 本目录的文件

- [direct-flip.md](direct-flip.md)：候选到转变的判定链、事件与拒绝原因、驱动侧的参与与未隔离的变量。
- [screen-capture.md](screen-capture.md)：桌面复制、Windows.Graphics.Capture 与 GDI 截屏怎样取得画面，dwm 交帧经 D3D 运行时与 dxgkrnl 到驱动的调用链，独立翻转令牌的通知。
