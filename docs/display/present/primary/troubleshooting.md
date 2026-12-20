# 主表面的排障

现象一列按日志原文写。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 用户态日志每轮出现 `CreateResource present/primary` → `_SetDisplayMode` → `SetDisplayMode ok` → `DestroyResource`，内核日志同轮出现 `alloc … scanout primary: segment 2 only …` 后又 `freed in destroy`；dwm CPU 很高但桌面全黑 | 主表面建好了，系统却没有调 `SetVidPnSourceAddress`：源不处于活动状态。每帧的 `SetDisplayMode` 因目标模式的刷新率分母为 0 返回 `0xC000000D`，CDD 的模式设不上 | 看 `gpudiag disp` 的 `flip`、`reject` 与 `present` 计数；内核日志里只有 `disp.vidpn: visibility: source 0 -> visible 0`、约 16.7 ms 一条，说明扫描地址没有新的写入 | 交接路径在 dxgkrnl 的会话归属里，驱动侧没有可改的活动字节；驱动侧只有 `PresentationCaps.DriverSupportsCddDwmInterop` 一个开关可试。目标模式与监视器源模式不再报 `D3DKMDT_FREQUENCY_NOTSPECIFIED`。位块 Present 的问题见 [blit 与颜色填充类 Present 的排障](../blt-present/troubleshooting.md) |
| 连续两条 `disp.vidpn: visibility: source 0 -> visible 0`，随后分配 #1 出现 `close` 与 `freed in destroy`；此前是 `visible 1` | 直接动作是 `SetVidPnSourceActive(FALSE)`，它经 `SetVidPnSourceVisibility` 调到驱动的可见性 DDI；谁调的这一步没有板上数据 | 看停用前后的分配序号与两条 `visible 0`；分辨触发要开 `Microsoft-Windows-DxgKrnl` 的事件 494（关键字 `0x4000000040000000`），窗口要覆盖停用时刻 | 交接路径在 dxgkrnl 里，驱动没有接口写 `SESSION_ADAPTER`；要试只能把 `DriverSupportsCddDwmInterop` 置 0 |
| `I disp: SetPointerPosition: no hardware cursor yet, nothing to do -> STATUS_SUCCESS` 与第一条 `visible 0` 只差几微秒 | 不是触发。`ADAPTER_DISPLAY::SetVidPnSourceVisibility` 的隐藏路径先调 `DdiSetPointerPosition`，不看返回值，随后才调 `DdiSetVidPnSourceVisibility`；活动字节在这之前已经写好。这个 DDI 返回非 0 会让 DDI 包装记一条非法 NTSTATUS 的 triage，而返回值本来就被丢掉 | 看两条日志是否只差几微秒，以及同一次可见性调用是否继续走完 | 不做动作、返回成功；硬件光标能力由 `QueryVidPnHWCapability` 全 0 声明 |
| `W ddi: Present #1 context … (null) flags 0x1 … -> STATUS_NOT_SUPPORTED (no blit; …)`，整个加载只有一两次 | 内核态位块呈现（空上下文即 GDI 上下文）被拒；它与源被停用没有因果关系 | 看行里的 `kind` 与源、目的分配的段号，再对照 `visible 0` 的时刻 | 位块 Present 单独处理，见 [blit 与颜色填充类 Present 的排障](../blt-present/troubleshooting.md) |
| `W disp.vidpn: target 0 has no takeover mode yet: using the VP2 timing 1920x1080` | 接管前没有目标模式，按读回的时序造一条；启动路径上会出现几十次 | 只在第一次 `disp.vidpn: commit` 之前出现 | 不是故障 |
| `W ddi: BuildPagingBuffer -> 0xc01e0001` 很多条 | `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`：让 VidMm 提交后再调，是正常的握手 | 行数随分页操作增长 | 不是故障 |

> 注意：主表面在段 2、行距 7680、格式 21 时，`alloc` 与 `disp.vidpn: commit` 行本身都正常。判断有没有上屏只看 `disp.flip:` 与 0xE03 的 `flip` 计数，不看 `SetDisplayMode ok`。
