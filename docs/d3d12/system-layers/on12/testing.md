# D3D11On12 与 D3D9On12 的测试

本文件写探针与开发板脚本的运行方法、结果行、判据与验证记录。要求与设计见 [design.md](design.md)，探针的每一项的输入与明细行见[图形测试程序](../../testing/probe-graphics/README.md)的"`-on12` 的步骤"。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源码目录>
```

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d12probe,d3d9probe -Src <mesa 源码目录>
```

结果：末行 `BUILD-TESTS PASS arch=<架构> programs=<n> warnings=0 machine=<X64|ARM64>`。

## `d3d12probe -on12`

```
mesa\tests\out\x64\d3d12probe.exe -on12 -warp
```

开发板上：

```
.\d3d12probe.exe -on12
```

- 环境：`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`。
- 明细行前缀是 `D12P-ON12`，每项一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。
- 判据：`on12_device` 的 `fl=0xb000`；`on12_clear`、`on12_wrapped`、`on12_compute` 的 `diff=0`；`on12_draw` 的 `center=51,102,153,255`、`corner=0,0,0,255`；`on12_query` 在 5 秒内返回。
- 前一项失败时依赖它的项记 `SKIP reason=<前一项名>`；`-core` 时整组记 `SKIP reason=core_level`。
- 电脑上 WARP 的末行是 `RESULT pass=6 fail=0 exit=0`。

## `d3d12probe -on12 -share`

```
mesa\tests\out\x64\d3d12probe.exe -on12 -share -warp
```

- 六项共享子测试 `on12s_rt_nt`、`on12s_rt_kmt`、`on12s_keyed`、`on12s_uav`、`on12s_mips`、`on12s_from11`，每项先建、取句柄、打开、比对；连同 `-on12` 的六项，末行 `RESULT pass=12 fail=<n> exit=<n>`。
- 判据：每项的 `diff=0`；`on12s_keyed` 的 `lock11_hr=0x00000000`、`unlock11_hr=0x00000000`；末行 `RESULT pass=<n> fail=<n> exit=<n>`。
- 打开被运行时拒绝（`hr=0x80070057`，驱动日志没有对应的打开行）时，该项记 `SKIP reason=runtime_open hr=<hr>`；原生 D3D11 设备建不成时记 `SKIP reason=no_d3d11`。
- 电脑上 WARP 的末行是 `RESULT pass=12 fail=0 exit=0`。

## 开发板脚本

```
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch arm64
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch x64 -Item on12,9on12share -Verbose
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch x86
```

- 脚本为每项设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`。
- 每项一行 `RESULT <项> <pass|fail|skip> result="<探针末行>" stubs=<入口:次数,…> rejects=<行数> log=<日志文件名> [reason="<原因>"]`，末行 `RESULT on12-run pass=<n> fail=<n> skip=<n>`。
- 判据：该项的探针末行 `fail=0` 且退出码 0；`9on12share` 的 D3D11 两项记 `SKIP reason=d3d9on12-shared-handle-not-d3dkmt` 为正常。
- 脚本自检：

```
pwsh -NoProfile -File tools\board\on12-run.ps1 -SelfTest
```

结果：末行 `SELFTEST PASS`。自检只用样例文本核对抽取与判定函数，不运行探针，不连开发板。

## `9on12states` 的深度偏移、W 缓冲与双源混合

`d3d9probe -9on12 -states` 的二十一相里，下面四相的结果取决于 D3D9On12 的转换（规则见 [design.md](design.md) 的"D3D9On12 对三项渲染状态的转换"）。

| 相 | 判据 | 正常的 `SKIP` |
|---|---|---|
| `st_draw8`、`st_read8`（深度偏移） | `DEPTHBIAS=-0.25`，`(128,145)` 读回绿 `0x0000ff00` | 设备不报 `D3DPRASTERCAPS_DEPTHBIAS` 时记 `SKIP`，记录行 `st: SKIP st_read8 reason=no-D3DPRASTERCAPS_DEPTHBIAS` |
| `st_draw19`、`st_read19`（W 缓冲） | 设备报告 `D3DPRASTERCAPS_WBUFFER` 时 `(128,145)` 读回红 `0x00ff0000` | D3D9On12 不报该能力位，记 `SKIP`，记录行 `st: SKIP st_read19 reason=no-D3DPRASTERCAPS_WBUFFER` |
| `st_draw20`、`st_read20`（超大深度偏移 `biasmax`） | `DEPTHBIAS=-1000`，驱动收到 `DepthBias=-2.14748365e+09`（`INT_MIN`）。`(128,145)` 读回绿 `0x0000ff00`，右侧对照点 `(192,145)` 读回蓝 `0x000000ff`，`(24,40)` 是底色 | 同深度偏移相 |
| `st_draw21`、`st_read21`（双源混合） | 绘制与 `Present` 都回 0，`(128,145)` 读回 `0x00489080` | 能力位没报时 `reason=no-D3DPBLENDCAPS_SRCCOLOR2`；`-9on12` 下 `Present` 回 `0x80070057` 时 `TEST st_draw21 SKIP reason=d3d9on12-dual-source-rejected-by-d3d12-runtime`，`st_read21` 同 |

- 能力行 `st: caps raster_depthbias=<0|1> raster_wbuffer=<0|1> src_blend_caps=<十六进制> dest_blend_caps=<十六进制> srccolor2=<0|1>` 写出三项的能力位。开发板上的期望末行：`RESULT pass=<n> fail=0`。
- 双源混合相的 `SKIP` 只看 `Present` 的返回码，上板时还要核对 D3D12 用户态驱动日志，两条都满足才算"运行时在驱动之前拒绝"成立：日志里没有任何一行 `pfnCreateBlendState` 的 `SrcBlend`、`DestBlend`、`SrcBlendAlpha`、`DestBlendAlpha` 取 16～19（`D3D12_BLEND_SRC1_COLOR`、`INV_SRC1_COLOR`、`SRC1_ALPHA`、`INV_SRC1_ALPHA`），也没有该相的 `dual=1` 管线状态建成行与拒绝行。日志里有这样的 `pfnCreateBlendState` 行时，混合状态已经交到驱动，`E_INVALIDARG` 来自驱动之后的步骤，不能记 `SKIP`，要按驱动日志查。其他相的混合状态仍然有 `pfnCreateBlendState` 行，不算。
- 双源混合相必须排在最后：`-9on12` 下它的管线状态被拒之后，D3D9On12 在同一设备上之后的绘制都不再出结果（电脑上 NVIDIA 的 D3D12 驱动实测：把超大深度偏移相排在它之后时，三个读回点都是底色）。

### 深度偏移相读回底色的原因

现象（开发板实测，ARM64 与 x64 相同）：深度偏移相 `st_read[7] depthbias` 在 `(128,145)` 读回底色 `0x00404040`，连不带偏移的红三角也不在；驱动收到 `DepthBias=-4194304, DepthBiasClamp=0, SlopeScaledDepthBias=0`。同一进程里同样带偏移的超大深度偏移相 `st_read[19] biasmax` 读回绿与蓝。缺省、`PANVK_DEBUG=nofpk`、`PANVK_DEBUG=sync` 各 5 次，深度偏移相读回底色 5、5、4 次，超大深度偏移相 15 次都通过；内核没有页错误与超时恢复。因此原因不是前向像素剔除，也不是提交与读回的同步。

原因（开发板确认）：两个渲染通道之间缺附件写入屏障。两相在驱动一侧的差别是清除与绘制之间有没有屏障；驱动在每个通道结束后录附件写入屏障之后，深度偏移相读回绿。

- D3D9On12 对 `Clear` 交 `ClearDepthStencilView`，带一个覆盖整幅的矩形；驱动开一个 `LOAD` 的小通道清深度与模板后结束，绘制再按同一深度模板视图开新通道（日志行 `depth stencil view 256x256 cleared with a single-attachment pass: aspects 0x6, 1 rect(s), load load`，随后 `rendering pass opened: color slots 1, depth stencil 1`）。
- 深度偏移相是整个进程里第一次用这张深度纹理，两面都可写，D3D9On12 在清除与绘制之间不插屏障。超大深度偏移相与双面模板相的 DSV 带只读标志（`flags 0x2`、`0x1`），D3D9On12 在清除之后插一次布局转换（日志行 `layouts 0x4->0x5`，合成 `stages 0x300->0x300`），这条屏障排在两个通道之间。
- D3D12 对同一视图上先后的清除与绘制不要求屏障；Vulkan 的两个渲染通道之间没有隐含次序，PanVK 在 CSF 上把两个通道的分块作业排进同一条片元队列而不等前一个完成（mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `collect_cs_deps`：只有源与目的都含片元阶段的屏障让片元队列等待自己之前的作业）。两个通道之间没有屏障时，绘制通道预载深度可能读到清除写回之前的内容。

推断：这张深度纹理是 AFBC 压缩的 `Z24_UNORM_S8_UINT`，第一次用之前的内容是建资源时清零的内存；预载读到的深度不大于 0.5，`LESS` 测试让红、绿两个三角形都被丢掉 `[推断]`。超大深度偏移相即使预载到旧内容也读回绿：旧内容是前面各相留下的深度，绿偏移后钳制到 0，`LESS` 总能通过 `[推断]`。

结论：两个通道之间有附件写入屏障时，深度偏移相读回绿（开发板实测，5 次都是 `RESULT pass=45 fail=0`）。因此原因是缺屏障，不是"第一次以 `LOAD` 预载从未写过的 AFBC 深度纹理会读错"。

改正：每个渲染通道结束之后按它的附件录一条附件写入屏障，做法同 vkd3d-proton 在分块 GPU（含 PanVK）上的做法，规则见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)的"通道结束后的附件写入屏障"。

开发板判据（会话 1，静止画面）：`d3d9probe -9on12 -states` 的 `9on12states` 末行 `fail=0`，深度偏移相 `st_read[7]` 在 `(128,145)` 读回绿 `0x0000ff00`；W 缓冲、双源混合两相带原因 `SKIP`。带 D3D12 用户态驱动详细日志时，核对屏障：

- 窗口：深度偏移相的 `pfnClearDepthStencilView: … clear rendering pass opened: color slots 0, depth 1, stencil 1` 一行与之后的第一行 `d3d12_cmd_pass_open_for_draw: … rendering pass opened`。窗口里要有 `d3d12_cmd_pass_end: … attachment writes ordered before the next pass: stages 0x300->0x300, access 0x400->0x600`。
- 屏障行排在 `pfnClearDepthStencilView: … depth stencil view 256x256 cleared with a single-attachment pass` 一行之前。原因：`d3d12_cmd_pass_end` 在结束小通道时写屏障行；`ClearDepthStencilView` 的入口在小通道结束之后才写这一行汇总。从汇总行开始的窗口包不住屏障行，不能用作判据。
- 掩码按所在通道的附件区分，不取日志里的第一条屏障行。只有深度模板附件的通道是 `stages 0x300->0x300, access 0x400->0x600`（`EARLY_FRAGMENT_TESTS|LATE_FRAGMENT_TESTS`，`DEPTH_STENCIL_ATTACHMENT_WRITE` → `DEPTH_STENCIL_ATTACHMENT_READ|WRITE`）；只有颜色附件的通道（例如 `pfnClearRenderTargetView: … clear rendering pass opened: color slots 1, depth 0` 之后的）是 `stages 0x400->0x400, access 0x100->0x180`（`COLOR_ATTACHMENT_OUTPUT`，`COLOR_ATTACHMENT_WRITE` → `COLOR_ATTACHMENT_READ|WRITE`）。规则见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)的"通道结束后的附件写入屏障"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.255 | `RESULT pass=45 fail=0`，5 次相同；深度偏移相 `st_read[7]` 在 `(128,145)` 读回绿 `0x0000ff00`；日志里该相的 `clear rendering pass opened: color slots 0, depth 1, stencil 1` 之后依次是 `rendering pass ended`、`attachment writes ordered before the next pass: stages 0x300->0x300, access 0x400->0x600`、`cleared with a single-attachment pass`，再是绘制通道的 `rendering pass opened`；原判据（从 `cleared with a single-attachment pass` 到下一个 `rendering pass opened`）报没有屏障；掩码一项取到日志里第一条屏障 `stages 0x400->0x400, access 0x100->0x180`，属颜色清除的小通道。深度偏移相读回绿，两个通道之间有附件写入屏障；原判据的窗口没有包住屏障行。判据改为从清除小通道的开通道行开始，掩码按所在通道的附件核对 |
| 2026-11-28 | 30.0.1128.908 | `RESULT pass=44 fail=1`：深度偏移相（`DEPTHBIAS=-0.25`，驱动收到 `DepthBias=-4194304`）读回底色 `0x00404040`，三种设置分别 5、5、4 次；超大深度偏移相 15 次都读回绿与蓝；内核没有页错误与超时恢复；日志里深度偏移相的清除小通道与绘制通道之间没有屏障，其余用深度模板视图的相有 D3D9On12 的布局转换屏障。原因在驱动一侧：两个渲染通道之间缺附件写入屏障（"深度偏移相读回底色的原因"）。驱动改为每个通道结束后录附件写入屏障；改后的包按"深度偏移相读回底色的原因"的开发板判据核对 |
| 2026-11-28 | 未取 | 三种方式 `st_read[19] biasmax` 都读回绿 `0x0000ff00`、蓝 `0x000000ff`、底色；`-9on12` `RESULT pass=45 fail=0`（双源混合相 `SKIP`，原因 `d3d9on12-dual-source-rejected-by-d3d12-runtime`）；超大深度偏移相排在双源混合相之后时，`-9on12` 下三点都读回底色。`DepthBias=INT_MIN` 在参考驱动上得到规范的结果；双源混合相必须排在最后 |
| 2026-11-28 | 未取 | `RESULT pass=44 fail=0`；能力行 `raster_depthbias=1 raster_wbuffer=0 srccolor2=0`；`st_read8` 在 `DEPTHBIAS=-0.25` 下读回绿；`st_read19`、`st_read20` 按能力位记 `SKIP`。探针新判据在电脑上通过。双源混合在 `-9on12` 下被拒的一支要上板核对 |
| 2026-11-27 | 30.0.1127.1827 | `RESULT pass=43 fail=4`：深度偏移相（`DEPTHBIAS=-1000`）读回灰底 `0x00404040`，连不带偏移的红三角也不在，驱动收到 `DepthBias=-2.14748365e+09`（`INT_MIN`），探针输出 `present ok`；同一输入在开发板上读回绿；`st_read19` 读回绿，该相 `depth stencil=0`；双源混合相的 `Present` 回 `0x80070057`，驱动日志里没有用 SRC1 系列因子的 `pfnCreateBlendState` 行。深度偏移：`INT_MIN` 是合法的 D3D12 `DepthBias`，按规范偏移 -128 后钳制到 0，应读回绿；读回灰底是驱动一侧的错，根因未定（两次的驱动日志逐行相同，差别在 GPU 的执行），原因见"深度偏移相读回底色的原因"。探针的深度偏移相取 D3D9 取值范围内的 -0.25，另加超大深度偏移相保留 `INT_MIN` 这一输入。W 缓冲是 D3D9On12 不支持；双源混合被 D3D12 运行时拒绝 |
| 2026-11-27 | 30.0.1127.640 | `RESULT pass=12 fail=0 exit=0`；驱动日志 7 行 `pfnGetCaps: Type=1078 DataSize=16 answer=unsupported (zeros)`；内核日志 `E` 行 0。通过。`ddi stub:` 行没有基线可比 |
| — | 30.0.1127.640 | 未运行：脚本没有复制到开发板 |
| 2026-11-26 | 未取 | `RESULT pass=6 fail=0 exit=0`；`on12_device` 的 `fl=0xb000`。通过 |
| 2026-11-26 | 未取 | `RESULT pass=12 fail=0 exit=0`；六项 `diff=0`。通过 |
| 2026-11-26 | 未取 | `SELFTEST PASS`。通过 |
| 2026-11-25 | 30.0.1124.2311 | `-9on12` 三个架构都是 `RESULT pass=6 fail=0`；`-9on12 -share` 都是 `RESULT pass=9 fail=0`；ARM64 的可见各项在第一次 `Present` 返回 `0x80004005`。建设备、查询与共享通过。呈现失败由 `pfnPresent` 拒绝不可显示源引起，归 `D12-PRES-FLIP` |
| — | 未取 | 未验证：要上板运行脚本，并取回 D3D11On12 建设备的日志 |

## 开发板切片

`D12-LAYR-ON12:d9on12-groups`（同目录 `board-checks.psd1`）在会话 1 依次运行 `d3d9probe -9on12` 带可见画面的七组（`-clear`、`-tri`、`-ff`、`-states`、`-tex`、`-const`、`-query`），每组之前停 2 秒；每组末行 `RESULT … fail=0 exit=0`、退出码 0、内核日志干净才通过。`-tri` 的诊断行只记录、不进判定：`tri.display` 记 `tri_display:` 一行（活动路径数、主显示器与窗口所在显示器的 DPI），`tri.late` 记 verdict 不是 `on-time` 的 `tri_late[n]:` 行（`late` 是晚到，`never-prev`、`never` 是这一幅始终没上屏，`lost` 是上了又丢）。`-tri` 另有一个前提 `tri_live`（d3d9probe 2.17 起）：第一帧 `Present` 之前窗口角点是类画刷的深灰，`tri_screen_pre:` 行写 `live=1`，即桌面合成在工作；读不到时只出一行 `INVALID tri.premise.tri_live`，`tri.result` 与 `tri.exit` 不判，屏上取点全黑不算呈现回归；合成正常而帧没上屏时 `tri_scr_*` 照旧让 `tri.result` 判 FAIL。`tri.pre` 原样记下那一行。别的六组只读后备缓冲、不在屏上取点，不加这个前提。出处是 2026-12-26 的开发板实测：同批前一片 `VID-ENG-RST:slow-reset-decode` 的手动整卡慢复位留下 dwm 的死组，桌面合成停到下次重启 GPU 设备，这一次 `-tri` 四幅读回全对、屏上 8 个点全是 0,0,0。回归自测 `tools/ci/test/test-d9on12-tri-premise.ps1`。
