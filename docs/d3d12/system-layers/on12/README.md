---
id: D12-LAYR-ON12
title: D3D11On12 与 D3D9On12
paths:
  - mesa/tests/d3d12probe/d3d12probe_on12.h
  - mesa/tests/d3d9probe/d3d9probe.c
  - tools/board/on12-run.ps1
---
# D3D11On12 与 D3D9On12

D3D11 与 D3D9 应用经映射层运行在本项目的 D3D12 驱动的图形路径上。

## 职责

- 记录 D3D11On12 与 D3D9On12 对 D3D12 驱动的要求，以及每项要求在本驱动上的现状。
- 用 `d3d12probe -on12`、`-on12 -share` 与 `d3d9probe -9on12` 验证映射层建出设备、运行绘制与计算、两个方向打开共享纹理。
- 用 `tools/board/on12-run.ps1` 在开发板上依次运行各项，汇总驱动日志里的桩、拒绝行与描述符堆建成行。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 映射层自身的实现 | 系统：`d3d11on12.dll`、`d3d9on12.dll` 与共用的 D3D12TranslationLayer |
| D3D12 前端的各项能力 | 各功能模块，见表见 [design.md](design.md) 的"对驱动的要求" |
| 映射层呈现不可显示源 | [flip 呈现](../../present/flip-present/README.md)（`D12-PRES-FLIP`） |
| 映射层共享资源的兼容标志与绑定位 | [D3D11On12 与 D3D9On12 适配](../../sharing/on12-interop/README.md)（`D12-SHR-ON12`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `tests/d3d12probe/d3d12probe_on12.h` | `-on12` 与 `-on12 -share` 的全部子测试、D3D11 一侧的建与释放、DXBC 着色器 |
| mesa 的 `tests/d3d9probe/d3d9probe.c` | `-9on12` 路线；各项与 `-share` 的组合 |
| `tools/board/on12-run.ps1` | 开发板上的运行与日志汇总 |

D3D9On12 一侧没有本项目编写的代码：`d3d9probe` 的 `-9on12` 路线在映射层的探针工作里已经就位，本模块只加开发板脚本。

## 现状

- `-on12` 六项与 `-on12 -share` 十二项在电脑的 WARP 上全过，末行分别是 `RESULT pass=6 fail=0 exit=0` 与 `RESULT pass=12 fail=0 exit=0`。
- 开发板实测：D3D9On12 的设备建立与共享在 ARM64、x64、x86 三个架构都通过，ARM64 的查询也通过。ARM64 上要呈现到窗口的项在第一次 `Present` 返回 `0x80004005`，原因是映射层交来的资源不是可显示资源，归 `D12-PRES-FLIP`。
- 开发板上尚未运行 D3D11On12 的各项，原因是要先在开发板上取回它建设备的日志。
- 两个映射层都按 `D3D_FEATURE_LEVEL_11_0` 建设备。本驱动的等级缺省上限就是 11_0，满足这一要求；这些项在设 `RK_D3D12_LEVEL=11_0` 的进程里运行，开关只作上限，等级仍是 11_0。

## 测试脚本

`tools/board/on12-run.ps1` 在开发板上依次运行 D3D11On12 与 D3D9On12 的各项探针，并把每个进程的 D3D12 用户态驱动日志里的桩、拒绝行与描述符堆建成行汇总成一行。脚本按探针的 `RESULT` 行给出每项的 `pass`、`fail`、`skip`，不替探针判读子测试。各子测试的含义与判据见[D3D9 探针](../../../d3d9/testing/d3d9probe/README.md)与[图形测试程序](../../../testing/board/graphics-probes/README.md)。

### 运行

探针与脚本放在同一个目录。驱动包把 ARM64 探针放在包根，x64 与 x86 探针放在 `probe-x64\` 与 `probe-x86\`。脚本为每项设置环境变量 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`。

```
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch arm64
```

```
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch x64 -Item on12,9on12share -Verbose -OutDir C:\rock5t\tmp\on12-run-x64
```

| 参数 | 内容 |
|---|---|
| `-Arch` | 探针目录：`arm64` 用包根，`x64` 用 `probe-x64\`，`x86` 用 `probe-x86\`。缺省 `arm64`。 |
| `-Item` | 要运行的项，逗号分隔或分开写。缺省全部 11 项。 |
| `-Verbose` | 运行前建详细日志开关文件 `C:\rock5t\tmp\rk_d3d12_verbose.txt`，结束时删去。 |
| `-OutDir` | 探针输出与驱动日志副本的目录，缺省 `C:\rock5t\tmp\on12-run-<架构>`。 |
| `-ProbeDir` | 探针所在的基目录，缺省脚本所在目录。 |
| `-TimeoutSec` | 单项超时秒数，缺省 300。 |
| `-X8Run1` | 会话 1 的运行脚本，缺省 `C:\rock5t\tmp\x8\x8-run1.ps1`。 |
| `-SelfTest` | 只用脚本内的样例文本核对抽取与判定函数，末行 `SELFTEST PASS`；不运行探针，不连开发板。 |

### 项

| 项 | 命令 | 画面 |
|---|---|---|
| `on12` | `d3d12probe.exe -on12` | 无窗口 |
| `on12share` | `d3d12probe.exe -on12 -share` | 无窗口 |
| `9on12` | `d3d9probe.exe -9on12` | 会话 1，不出窗口 |
| `9on12share` | `d3d9probe.exe -9on12 -share` | 会话 1，隐藏焦点窗口，不出画面 |
| `9on12clear` | `d3d9probe.exe -9on12 -clear` | 会话 1 的可见窗口 |
| `9on12tri` | `d3d9probe.exe -9on12 -tri` | 会话 1 的可见窗口 |
| `9on12ff` | `d3d9probe.exe -9on12 -ff` | 会话 1 的可见窗口 |
| `9on12states` | `d3d9probe.exe -9on12 -states` | 会话 1 的可见窗口 |
| `9on12tex` | `d3d9probe.exe -9on12 -tex` | 会话 1 的可见窗口 |
| `9on12const` | `d3d9probe.exe -9on12 -const` | 会话 1 的可见窗口 |
| `9on12query` | `d3d9probe.exe -9on12 -query` | 会话 1 的可见窗口 |

- 九项经 `x8-run1.ps1` 在会话 1 运行。`9on12` 与 `9on12share` 虽不出窗口，同样要在会话 1 运行：会话 0 里 D3D9On12 的运行时初始化失败（`TEST runtime FAIL hr=0x8876086a adapters=0`），会话 1 里建成设备。
- 可见画面的七项相邻两项之间至少间隔 2 秒；不出窗口的两项没有画面可保持，不等待。
- x86 只运行 `9on12` 与 `9on12share`，其余项记 `skip`，原因写成 `x86-runs-only-9on12-and-9on12share`。
- `-removed` 与 `-fs` 不在项表里：前者要外部触发 GPU 复位，后者要有人在场所看画面。

### 输出

每项一行：

```
RESULT <项> <pass|fail|skip> result="<探针末行>" stubs=<入口:次数,…> rejects=<行数> log=<日志文件名> [reason="<原因>"]
```

| 字段 | 内容 |
|---|---|
| `result` | 探针末行原文。没有末行时写 `-`，并记 `fail`。 |
| `stubs` | 驱动日志里的 `ddi stub:` 行按 DDI 成员名计数。`not implemented` 与 `format <号> not supported, wrote 0` 两种正文合并到同一成员名。没有日志时写 `-`。 |
| `rejects` | 驱动日志中含 `reject`、`REFUSE` 或 `unsupported:` 的行数。`unsupported:` 行带对象与字段，例如 `pfnPresent: unsupported: source resource … (field phSurfacesToPresent[0].hSurface)`。 |
| `log` | 复制到 `-OutDir` 的驱动日志文件名；该进程没有写日志时写 `none`。 |
| `reason` | 记 `fail` 与 `skip` 的原因：探针报的失败数、退出码、超时，或前置条件不满足。 |

- 探针报 `fail>0`、退出码非 0 或超时记 `fail`；会话 1 没有登录用户时记 `skip`。
- 末行 `RESULT on12-run pass=<n> fail=<n> skip=<n>`，有一项 `fail` 时退出码为 1。
- 描述符堆的建成行与拒绝行另外各打一行 `ON12-RUN: <项> …`，拒绝行至多 10 行，全部行在 `-OutDir` 的日志文件里。

### 判读

- 映射层建设备失败时，先看该项的 `reason`，再查日志里最后一个 `pfnGetCaps` 或建对象的行，以及 `stubs` 列出的桩。
- 着色器可见视图堆建不成或很慢时，看脚本打出的 `pfnCreateDescriptorHeap` 建成行里的描述符个数。
- 原生 D3D11 打开映射层资源、映射层打开原生资源的失败，看 `ON12-RUN: <项> reject:` 行的原文。

### 画面

开窗口的七项各显示静止画面，每相保持约 1.1 秒。`9on12clear` 是 256×256 的窗口整窗红色，窗口出现时即为红色，保持约 2 秒。其余六项在深灰底上逐相换画面：`9on12tri` 是四种着色器各画一次同一位置、颜色各异的三角形；`9on12ff` 是基础、光照、雾与两级纹理四幅固定功能三角形；`9on12states` 二十相，多数是屏幕中央的小三角形或几个点，点精灵相是 64×64 的方块，坐标环绕相是上下各 128×80 的三角形；`9on12tex` 七相，压缩纹理、立方体与体纹理相画标准三角形，渲染到纹理相画盖满视口的三角形，`StretchRect` 相是 (64,96)-(192,224) 的 128×128 矩形；`9on12const` 是六幅小三角形；`9on12query` 是深灰底上一个绿三角形。每幅画面静止，相内没有逐帧变化与整屏换色，相邻两项之间的间隔不小于 2 秒。其余四项不建可见窗口。运行前按[测试画面的防闪烁规则](../../../testing/display-safety.md)核对画面；画面内容变更时先更新 D3D9 探针文档。

## 本目录的文件

- [design.md](design.md)：两个映射层对驱动的要求与现状、建设备的次序、探针与脚本的设计选择。
- [testing.md](testing.md)：探针与开发板脚本的运行方法、结果行、判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：映射层路线上的故障，按现象、原因、怎么查与处理记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）
被依赖：无
<!-- docs-tree:deps:end -->
