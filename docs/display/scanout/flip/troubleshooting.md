# 排障

现象一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `W disp.flip: source 0 flip rejected (surface is outside the scanout block): segment 1 addr 00000000dec20000` | 段地址越出光圈段：整面越过光圈尾，或地址落在段内偏移口径、不在光圈基址之上 | 对照 `gpudiag disp` 的 `segment` 与 `seg_counts` 里 `bad addr`；查 `addr form` | 口径不对就查 `AddrForm`，见[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/design.md) |
| `W disp.flip: source 0 flip rejected (address is 0, at or above 4 GiB, not page aligned, or the surface crosses 4 GiB): segment 1 addr 00000000dec20800` | 地址为 0、4 GiB 以上、非页对齐，或整面跨 4 GiB | 看同一行的 `addr` 与 `gpudiag disp` 的 `addr form` | 主表面要页对齐且在 4 GiB 以下；分配侧见[分配与共享](../../../kmd/memory/allocations/README.md) |
| `W disp.flip: source 0 flip rejected (committed mode cannot be scanned directly (format, pitch or size))` 后跟 `W disp.flip: source 0 mode 1920x1080 pitch 7680 fmt 21 cannot be scanned directly` | 提交模式不是 32 位 RGB，或行距装不下一行 | 看第二行的宽、高、行距与格式四个数值 | 改回 A8R8G8B8 或 X8R8G8B8；能力声明见[适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md) |
| `I disp.flip: source 0 flip ignored: no target in the topology (target mask 0)`，而前一行提交记的是 `target mask 0x2` | 复制源记录为 0 而复制没开时，选口把源 0 → 目标 1 当成复制目标去掉 | 看之前有没有 `disp: context created` 而没有 `disp.mode: port 1 off`（重启设备后第二个口一直亮着） | 建上下文时把复制源记成 255，复制没开时不去掉目标 1；忽略行写出源的位图、提交号与复制状态，见 [reference.md](reference.md#日志行) |
| `W disp.flip: source 1 flip rejected (port 1 is not lit yet)` | 系统把源 1 的主表面交了过来，而第二个口没有点亮 | 看 `gpudiag disp` 的 `port mask` 与 `disp.mode:` 的接上、`port 1 start` 行 | 接上入口在 `RkgDispStart` 或热插拔线程里点亮第二个口；没接显示器时这两行不会出现 |
| `W disp.vop2: base write rejected (#1): port 0 pa 0x…` 紧接 `W disp.flip: source 0 flip rejected (base write rejected)` | 写点在 64 位入口又核了一次地址，不合格就一笔不写 | 看 `pa`：0、4 GiB 以上或非页对齐 | 同上面两条；写点归[第一个口接管](../port0-takeover/README.md) |
| `W disp.flip: source 0 flip rejected (mode switch timed out, the old address is confirmed back)` | 慢路径 100 ms 内没读回新地址，旧地址已回写并确认 | 找同一次的 `disp.vop2: switch port 0 -> 0x… TIMEOUT` 与 `rollback -> 0x… confirmed` | VOP2 可能仍在扫描旧地址；查画面是否恢复，必要时重启开发板 |
| 两台扩展后第一个口（源 1）的画面不再更新；`gpudiag disp` 的 `flip`、`present calls` 不变，`vsync`、`isr` 仍然增长，日志里没有拒绝行。之后再改拓扑（拔插第二个口、接触抖动）两边纯黑，`taskkill /F /IM dwm.exe` 返回 `There is no running instance of the task` 而进程还在 | 系统把每帧翻页交给多平面叠加第 3 版入口，而入口只接源 0：源 1 的翻页返回 `STATUS_INVALID_PARAMETER`、一笔不写。系统把这张翻页留在源 1 的翻页队列里，每次垂直同步重发一次，不超时恢复；dwm 下一次在 `DXGCONTEXT::Present` 里冲刷设备时等它做完，线程在内核里不可警报地等下去 | `gpudiag disp` 的 `mpo` 行第 3 版 `reject` 持续增长就是这一条；拒绝在中断同步里，内核日志没有这一行。转储里看 `dx ((rk3588gpu!_RKG_DISP*)<Disp>)->Mpo3Reject`：约为 60 乘以停止响应的秒数；dwm 的栈是 `DxgkPresent → DXGCONTEXT::Present → DXGDEVICE::FlushScheduler → VidSchFlushDevice` | 两版平面核对都接源 0、1（源号越界才拒绝），源 1 的每帧翻页按该源的目标位图写口（该次会话源 1 接目标 0，因此写端口 0）。旧包只能重启开发板 |
| 只用第二台时 Linkr（第一个口）上是源 0 的桌面；第二台换到 2560×1440 后，第一个口是横向重复三遍、带横纹的画面错乱 | 目标 0 离开拓扑后不再写端口 0 的扫描地址，端口 0 停在上一次复制或扩展时源 0 的缓冲上。这块显存仍是源 0 的主表面；换到 2560×1440 后行距 10240 字节，端口 0 仍按 1920×1080、行距 7680 字节扫描，相邻行错开 640 像素 `[推断]` | 看日志里端口 0 最后一次 `switch port 0 -> 0x…` 之后是否切过只用第二台，以及源 0 的 `port 1 bind … at 0x…` 地址 | 目标 0 由有源变为没有源的那次 Commit 把端口 0 换成固件帧缓冲 `FwScanPa`，不改时序；日志 `disp.vidpn: commit: port 0 scan address 0x… -> 0x… (firmware framebuffer) confirmed`。条件见[第一个口接管](../port0-takeover/design.md#目标%200%20离开拓扑)。旧包只能切回扩展或复制 |
| 换到 720×480、720×576、1360×768 一类宽度不是 64 倍数的模式后，画面是横向斜条纹；日志里 `layer 1360x768 pitch 5440` 而 `surf alloc … 1360x768 … pitch 5632`；停止设备的计数行 `downgrade_pitch` 非 0 | 源模式报的行距是宽 × 4，系统给主表面分配的行距按 256 字节取整，两者不等：窗口按宽 × 4 逐行取像素，每行错开一截；每帧翻页还因"分配行距与提交模式不同"被降级、不写硬件，画面停在模式切换那一帧 | `disp.vidpn: commit: … stride …` 与 `std alloc` / `surf alloc` 行的 `pitch`；第二个口看 `disp.vop2: layer: window 2 port 1 plan: … pitch …` | 当前驱动包报分配的行距（`RkgDispCalcPrimaryPitch`），三处行距相同；翻页每帧写整张窗口表，VIR 按送来的缓冲自己的行距写，见 [design.md › 桌面窗口：一份描述、一个写点](design.md#桌面窗口：一份描述、一个写点)。仍见斜条纹时看有没有 `port N window not written (the buffer pitch or length does not hold the window)` 那一行 |

> 注意：端口 1 没点亮时，源 1 接目标 1 的翻页全部拒绝；源 1 接目标 0 时写端口 0，不受影响。点亮之后源 1 的翻页可用；
> 图层由[模式设置](../../topology/mode-set/README.md)
> 在 Commit 成功后绑上，源 1 没有扫描地址时画面是黑的（背景黑），翻页本身仍成功，地址送上后源 1 变可见时补绑。

> 注意：多平面叠加入口的拒绝在中断同步里发生，不进内核日志，也不计入 `FlipReject`。看 `gpudiag disp` 的 `mpo` 行
> （两版的 count / off / reject）；`scan` 行的 `reject 0` 只含每帧翻页。
