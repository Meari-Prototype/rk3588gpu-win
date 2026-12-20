# 视频诊断的测试

本文件写主机单测、开发板判据与验证记录。归属与读法见 [design.md](design.md)，Escape 与日志行的格式见 [reference.md](reference.md)。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-PLAT-DIAG etw` | 关键字位（视频位 `0x80` 不与已有的七位重叠，全体位 `0xff` 包含它）；`VideoJobFailed`、`VideoEngineReset`、`VideoMmuFault` 的字段填写各一组正常输入与一组越界输入；失败原因的换算（判定值 0～4 原样进事件，越界折叠成 5） | 11 条，`pwsh -NoProfile -File test\run-core.ps1` |
| `VID-PLAT-DIAG state layout` | `0xE08` `VIDEO_STATE` 的布局：版本 10、1400 字节、公开级只读，逐字段的偏移与长度（`test/hosttest1.c`） | 21 条，`pwsh -NoProfile -File test\run.ps1 -Only uapi` |
| `VID-PLAT-DIAG probe layout` | `0xE07` `VIDEO_PROBE` 的出参布局与快照平铺顺序（`test/hosttest1.c`） | 17 条，同上 |
| `VID-PLAT-DIAG result layout` | `0xE0A` `VIDEO_ENC_RESULT` 的出参布局与码表属性（`test/hosttest1.c`） | 25 条，同上 |

用例按下列输入：

| 用例 | 输入 | 期望 |
|---|---|---|
| `VideoJobFailed`，硬件超时 | `0x380` = `0x00000023`（开发板实测）、判定 `timeout`、栅栏号 42 | `Node` 1；`Reason` = 判定值，名字与日志行的判定名相同；`Fence`、`Vdec0` 原样 |
| `VideoJobFailed`，全部在档判定值 | 判定值 0～4 逐个输入 | `Reason` 与输入相同（与 `RkgVidJobVerdictName` 的名字一一对应） |
| `VideoJobFailed`，越界判定值 | 判定值 5 与 `0xFFFFFFFF` | `Reason` 折叠成 `RKG_ETW_VID_RSN_OUT_OF_RANGE`（5） |
| `VideoEngineReset`，页错误后的第一次复位 | `Soft` 1、`Hard` 1、两组 `STATUS` = `0x00000019`（开发板实测：重开分页之后，分页打开） | 五个字段原样 |
| `VideoEngineReset`，未读到 | 两组 `STATUS` = `0xFFFFFFFF`（`vidMmuSnap` 的"未读到"标记） | 原样进事件（完成行同样输出 `ffffffff`） |
| `VideoMmuFault`，写访问 | `STATUS` = `0x0000003A`（按[页错误测试](../../iommu/page-faults/testing.md)"写访问另置 bit5"的语义推得：板上实测的读档 `0x1A` 加写位，板上原值是读访问的 `0x1A`）、地址 `0x004BF000` 与进程号 `0x2678`（开发板实测）、组号 0、栅栏号 42 | 六个字段原样，`Write` = 1 |
| `VideoMmuFault`，读访问 | `STATUS` = `0x0000001A`（开发板实测）、进程号 `0x26E0`、组号 1（与页错误单测的同一组输入） | `Write` = 0，其余原样 |
| `VideoMmuFault`，越界 | `Write` = `0xFF`、组号 2、`STATUS` = `0xFFFFFFFF` | `Write` 归一成 1；组号与 `STATUS` 原样进事件（事件与日志行同值，不折叠） |

- 栅栏号 42 取自[视频页错误的接口](../../iommu/page-faults/reference.md)第 4 节的同一行日志例句；三个填写函数本身不校验取值范围，越界输入只考了归一与折叠的两处换算。
- 组名与断言在 `test/core/test_vid_diag.c` 的 `TestVidDiagEtw`，字段填写函数在 `driver/etw.h`。

## 开发板判据

驱动 `Parameters` 下 `VideoEnable` = 1（`HwSch` 取缺省即可），重启 GPU 设备后：

1. 按 `docs/kmd/diagnostics/etw/testing.md` 的方法开内核 provider 会话（关键字含新加的视频位），运行 `vdecprobe-arm64.exe -etwfault`，停会话解码：`VideoMmuFault`、`VideoJobFailed`（含一次超时）、`VideoEngineReset` 各至少一个，字段与同时段内核日志行的取值相同。
2. 同样开会话运行 `vdecprobe-arm64.exe -pcm`：`RESULT … fail=0`，三个视频事件都是 0 个。
3. 间隔 60 秒读两次 `gpudiag state`：视频作业计数一行按 `design.md` 写的读法前后一致。
4. 内核日志没有新种类的 `E` 行；`kmtsmoke-arm64.exe -LongMs 3000` 通过。

补充：

- 开会话的关键字写 `0xff`（全体位，含视频位 `0x80`）；写 `0x7f` 时收不到三个视频事件。
- 解码用 `tracerpt <etl> -of CSV`：TraceLogging 的事件自带字段名，输出里事件名与字段名直接可读，不需要 manifest。
- 第 1 条的"含一次超时"指作业失败行的判定名为 `timeout` 的那一条：它只来自单元自己的硬件看门狗（`0x380` 的 bit5，reg032 的下限 1.0 s 到点）。每作业 1.2 秒的软件预算走另一条路（`vdec: job N timed out after … us (budget …)`），**不发** `VideoJobFailed`：两条路径的日志行与事件不同，判据只认带 `failed (timeout)` 的那一行。

切片 `VID-PLAT-DIAG:etw-events`（同目录 `board-checks.psd1`）判第 1、2 条与第 4 条的内核日志一半：从缺省状态运行，不写开关、不重启 GPU 设备，离屏、不需要有人在场。

- 前提：GPU 设备正常，`Parameters` 下 `VideoEnable` 为缺省（没写或 1）；不满足时判 INVALID 或 SKIP，不判 FAIL。
- 两步各开一个临时会话（`logman -ets`，关键字只开视频位 `0x80`、级别 5），运行一次探针，停会话之后在开发板上用 `tracerpt <etl> -of XML` 转出，按字段名认出三个事件，每个事件写一行 `ETW-EV`（地址与 `STATUS` 写成 8 位小写十六进制，进程号写成内核日志里 `pid` 的写法）。会话开不起来、或 XML 里本 provider 的事件没有字段名时是取证手段失效，判 INVALID。
- `quiet` 一步运行 `vdecprobe.exe -pcm`：`RESULT … fail=0`，三个视频事件都是 0 个，这一步的内核日志没有 `E` 行与故障（第 2 条与第 4 条的内核日志一半）。
- `fault` 一步运行 `vdecprobe.exe -etwfault`（与 `-fault` 互斥、单独运行），期望值由同一步的内核日志推出（第 1 条）：每一行页错误行有一个 `VideoMmuFault`（组号、地址、读写、`STATUS`、进程号与栅栏号相同）；每一行作业失败行（`fail` 或 `timeout`）有一个 `VideoJobFailed`（栅栏号、判定名与 `0x380` 的读数相同，`Node` 等于开批读到的解码节点序）；每一行复位完成行有一个 `VideoEngineReset`（软硬复位次数、节点序与 `after: iommu status` 的两个数相同）。三种事件的个数各与对应的日志行数相等，而且页错误、超时失败与复位完成各至少一行。`-etwfault` 的两条用例都过驱动的全部提交检查、直达 VDPU381：A 把 176x144 I_PCM 的亮度基底指到一段只有一页驻留的地址（紧邻的下一页没有映射，`ColmvGpu` 保持原有效地址），单元写完第一页即写穿，IOMMU 报真实写页错（页错误行、`engine reset (page fault)`）；B 把 `main` 段第 0 帧（320x240 单片 CABAC IDR，298 字节）的 slice header 首字节 `0x88` 改成 `0x8B`（`slice_type` 10，非法），reg32 传 1 由驱动抬到 1.0 s 下限，单元看门狗在 1.0 s 置 `0x380` 的 bit5（`failed (timeout)`、`engine reset (decoder error)`）。与它相反，`-fault` 仍只验入口拒收与 reg32 下限：没有映射的地址由驱动在提交入口按原因码 12 拒收，单元不读那一页，因此**不发** `VideoJobFailed`；每作业 1.2 秒的软件预算到点也不发 `VideoJobFailed`（它写 `timed out after … us`）。这两种形态的页错误事件与复位事件都是 0 个，等式 0 = 0 成立。
- 第 3 条（间隔 60 秒的两次 `gpudiag state`）与第 4 条的 `kmtsmoke` 不在本切片。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 30.0.1119.653 | VDPU121 的探测（单元 5）通过：视频单元都不上电时模式 0、1、2 各一次都是 `result 0x00000000`，内核日志没有 `E` 行。模式 1 读到 `0x4DC`、`0x4E8`、`0x500` 都是 0，IOMMU `STATUS` `0x18`，没有 `0xFFFFFFFF`；`0xC10` 读到 0。模式 2 强制复位读 1 次 `DTE_ADDR` 归 0，打开分页后 `STATUS` `0x19`；软复位后 10 次读数第 1 次就是 0；软复位前后 `DTE_ADDR` 相同。`gpudiag state` 在 `VideoLegacy` 不设时没有 `vdpu121` 一项；VDPU121 在运行时打印 `vdpu121 node N max M`。 |
| 2026-11-24 | 30.0.1124.1226 | IEP2 的探测（单元 9）通过：视频单元都不上电时模式 0、1、2 各一次都是 `result 0x00000000`，三次的内核日志都没有 `E` 行、没有挂死。模式 1 读到 `version 0x20075708`（`[31:28]` 为 2），`work`、`status`、`int_sts`、`int_raw` 都是 0；IOMMU `dte 0x00000000 status 0x00000018 int_mask 0x00000000 gating 0x80000003`，没有 `0xFFFFFFFF`。模式 2：强制复位读 1 次 `DTE_ADDR` 归 0；打开分页后 IOMMU `STATUS` `0x00000019`；软复位轮询 1 次 `STATUS` bit0 为 1，之后 IOMMU `STATUS` `0x00000018`、`DTE_ADDR` 不变；CRU 复位之后 `DTE_ADDR` 为 0，版本号仍是 `0x20075708`。 |

VEPU121 四核的探测（单元 6）读数（开发板实测，四核相同）：模式 1 每核读到 `int`（`0x1B4`）`0x00001000`、`enc`（`0x19C`）`0x00000000`、`strm`（`0x0D4`）`0x00000000`，模式 0、2 下三项都为 0，没有 `0xFFFFFFFF` 的挂死读数；清缓存寄存器 `0xC10` 读到 `0x00000000`。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-PLAT-DIAG:etw-events`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/etw.h`、`gpu-win:driver/etw.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `etw-events` | 切片 | `VID-PLAT-DIAG:etw-events` | — |

- `code` 写三个视频事件的字段填写函数（`driver/etw.h` 的三个 `RkgEtwVid*Fill`）与写出函数（`driver/etw.c`）。这两个文件同时是[ETW 事件与诊断报告](../../../kmd/diagnostics/etw/README.md)（`KMD-DIAG-ETW`）的主体，那边的改动同样让本模块的读数变旧。三个挂点所在的 `driver/vdec.c` 是作业执行与复位的主体，探测与视频状态 Escape 所在的 `driver/video_hw.c`、`driver/escape.c`、`driver/rk3588gpu_wddm.h` 与 `tools/gpudiag.ps1` 都由多个模块共用，不写进来。
- `unit` 运行整份核心主机自测，"单元测试"一节的 `VID-PLAT-DIAG etw` 是其中一节；别的节失败时这一项同样不通过。
- `etw-events` 判"开发板判据"一节的第 1、2 条与第 4 条的内核日志一半，读法见该节。
