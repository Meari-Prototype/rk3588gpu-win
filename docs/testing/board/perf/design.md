# 图形性能基准的设计

- 文档号：`TST-BRD-PERF`。

本文件写四个基准程序的计时与核对、运行器的选组与取样、比对与打包的原理，以及设计选择。

## 概述

四个程序共用 `bench_common.h`：场景编号、工作量、期望像素、校准、统计、输出行与参数解析都在那里。各程序只写自己的设备、管线与提交方式。程序输出英文，经 ssh 与日志传回不乱码。

场景按编号次序运行（`fill`、`tex`、`alu`、`geom`、`draws`），`-s` 只决定运行哪些场景，不改变次序。每个程序一个进程，场景之间串行。

`BENCH_VERSION` 写在 `bench_common.h`，形如 `"1"`。场景的工作量、校准或核对有任何改动时加 1：不同版本的读数不能比，比对脚本按它拒绝。

## 为什么自己写基准

现有的测试程序不能代替这组基准：

- `vkperf` 只量 GPU 吞吐，且只有计算项。
- `vkswap`、`d3d11probe -window`、`wgltri` 的帧率是呈现节奏，不是 GPU 吞吐。
- Unigine 的两个基准要可见窗口、要预约，读数还含动画与 CPU 的变化。
- glmark2 只有 OpenGL，vkmark 不支持 Windows；D3D11 与 D3D12 没有开源的低层基准。

四个 API 用同一组场景、同一套计时与核对，读数才能横向比较，也才能看出变慢发生在哪一层。

## 计时与校准

1. 每个场景先以 K = 1 试运行一次，取这次提交的时间。
2. 把 K 换算成 `floor(T ÷ 试运行毫秒)`，下限为 1。
3. K 小于场景表的最小值时提到该值：`fill` 的最小值是 16。
4. 正式测 `-r` 次（缺省 5，上限 64）。每次一个命令缓冲，首尾各一个时间戳；D3D11 的一次提交是一次 `Flush` 加等待完成。
5. 读数取中位数，离散度 spread = (最大值 - 最小值) ÷ 中位数。

`-T` 是单次提交的目标毫秒数，缺省 200，范围 1 至 1000。取整向下使 K×试运行时间不超过目标，不会一次跳进 GPU 超时检测（约 2 s）。

`draws` 不校准：每次提交固定 20,000 次绘制，K 记 1。

读数按时间换算：

| 场景 | 用哪一段时间 | 换算 |
|---|---|---|
| `fill`、`tex`、`alu`、`geom` | GPU 秒；GPU 时间戳不可用时用 CPU 秒 | 工作量 ÷ 秒 |
| `draws` | CPU 秒，从第一次绘制前到等到完成 | 20,000 ÷ 秒；另记 GPU 毫秒 |

## GPU 时间戳不可用时退回 CPU

| API | 判定 | 退回范围 |
|---|---|---|
| D3D11 | `D3D11_QUERY_TIMESTAMP_DISJOINT` 报 `Disjoint` 为 TRUE | 试运行时即为 TRUE：整个程序；正式测量中连续三次为 TRUE：该场景，前面的次数一起重测 |
| D3D12 | `GetTimestampFrequency` 失败或频率为 0；尾时间戳小于首时间戳 | 频率取不到：整个程序；试运行 `fill` 时提交失败或尾时间戳小于首时间戳：整个程序；正式测量中连续三次出现：该场景，前面的次数一起重测 |
| Vulkan | 队列族的 `timestampValidBits` 为 0 或 `timestampPeriod` 为 0 | 整个程序 |
| OpenGL | `GL_TIME_ELAPSED` 不可用或查询结果不可用 | 整个程序 |

退回时程序输出一行 `NOTE api=<api> scene=<场景> timer=cpu reason=<原因>`，`BENCH` 行仍然输出，`BENCH-INFO` 的 `timer` 写 `cpu`。原因写出实际的判定项与取值，例如 `Disjoint` 的值、时间戳频率、`glGetError` 的返回值。

运行器按行判断一个场景的计时来源：在该场景的输出里找以 `NOTE` 开头、含整词 `scene=<场景>` 且含 `timer=cpu` 的行；找到时 `perf.csv` 的 `timer` 列写 `cpu`，否则用 `BENCH-INFO` 的 `timer=`。`scene=` 按整词匹配，`scene=fill` 不命中 `scene=fill2`。

## 读回核对

正式测量之后读回渲染目标，逐点比场景表的期望值，每通道允许表里的容差。第一个不符的点写进 `BENCH` 行：

```
check=fail at=<x>,<y> got=<r>,<g>,<b>,<a> want=<r>,<g>,<b>,<a>
```

该场景计失败。读回取不到像素时记这个点为不符，读到的四个通道按 0 比。

- `fill` 的期望表只在该场景的 K 不小于 16 时成立：8 位量化后叠到第 8 层收敛，表里的值按 K ≥ 16 计算。K 由校准得出后提到 16，表因此总适用。
- `draws` 的两个核对点在第 0 个与第 19999 个方块的左上角，颜色分别是这两次绘制传入的值。
- OpenGL 的 `glReadPixels` 第 0 行在下方，程序按左上角原点换算后再核对；着色器里的 y 同样翻转。

## 每个 API 的实现差异

| API | 设备与上下文 | 常量与提交 | 计时 |
|---|---|---|---|
| D3D11 | 按适配器规则选 DXGI 适配器；渲染目标 `R8G8B8A8_UNORM`，另建同格式的 `STAGING` 纹理读回 | 每次绘制的颜色经 `Map(WRITE_DISCARD)` 写 16 字节常量缓冲 b0；`alu` 的 a、b 取自 b1 | `Begin(DISJOINT)`、首尾 `TIMESTAMP`、`End`，`GetData` 等到完成，上限 5 s |
| D3D12 | 一个根签名：b0 的 4 个 32 位常量、b1 的常量缓冲视图、t0 的 SRV 表与静态采样器 | 每次绘制的颜色经 `SetGraphicsRoot32BitConstants`；上传堆写入纹理与顶点 | `EndQuery` 两次、`ResolveQueryData` 到回读缓冲，等栅栏，上限 5 s |
| Vulkan | 按设备规则选物理设备；渲染目标为颜色附件 | 每次绘制的颜色经 `vkCmdPushConstants`；`alu` 的 a、b 也经推送常量 | 每个命令缓冲首尾各写一个时间戳，等栅栏，上限由 `-t` 给出，缺省 10000 ms |
| OpenGL | 系统 `opengl32.dll` 经 ICD、zink 到 PanVK；隐藏窗口取 3.3 核心上下文，画在 FBO 上 | 每次绘制的颜色经 `glUniform4f`；`alu` 的 a、b 同样 | `glBeginQuery(GL_TIME_ELAPSED)`、`glEndQuery`、`glFinish`，取纳秒 |

D3D12 的渲染目标在交出列表之前转回 `COMMON`，每段列表都从 `COMMON` 开始，状态不在提交之间累积。读回另起一段列表：转到 `COPY_SOURCE`、`CopyTextureRegion` 到按 `GetCopyableFootprints` 布局建出的回读缓冲、再转回 `COMMON`。

### 适配器与设备的选择

D3D 两个程序的缺省做法：先排除 `IndirectDisplayDevice` 为 1 与 `RenderSupported` 为 0 的适配器，再按说明含 `RK3588` 且厂商号为 `0x50434b52` 挑，多个候选时取序号最小的。开发板上存在说明、厂商号与设备号都与本 GPU 相同的间接显示设备，只按这些字段选会选中它（开发板实测）。`-a` 给出的是 DXGI 序号，`-luid <高>:<低>` 按 LUID 指定，`-warp` 用 WARP，只在电脑上核对时用。

Vulkan 程序排除驱动名为 Dozen 的兼容包映射层设备，优先驱动名含 `panvk` 的设备，其次说明含 `Mali` 的设备，再次独立显卡、集成显卡。`-d` 给出设备序号时只按序号取。选中的设备输出一行 `BENCH-DEVICE`，每个候选设备各输出一行驱动名与 LUID。

## 选组

选组由公共库 `tools/lib/test-select.ps1` 完成。运行器读入组表后调用 `Get-SelectPlan`，本模块不另写一份判定。库只认四个键：

| 键 | 内容 |
|---|---|
| `Groups` | 每组的 `Name`、`Modules`（压到的中模块号）、`Needs`（要的开关名）、`Threshold`（比对时允许的比值差，缺省 0.05） |
| `ModulesAll` | 这些大模块号的改动落在各 API 的公共层，选中全部组 |
| `PathRules` | `Match`（路径正则）、`Select`（`all`、`none` 或组名通配的列表）、`Reason` |
| `PathDefault` | 一条规则都不命中时的组与理由 |

组表的其余键（`Command`、`Env`、`Runs`、`Metric`）由运行器自己使用，库不读。

判定次序，从上到下第一条命中即定：

1. 给了 `-Groups`：只选这些组，理由 `requested`；有不认识的组名时退出码 1，只输出 `RESULT: FAIL (unknown group: <名,…>)`。
2. 给了 `-All`，或 `-Modules`、`-Changed`、`-ChangedFile` 都没给：全选，理由 `all`。
3. 每个改动的路径按 `PathRules` 从上到下第一条命中定下组与理由；都不命中时用 `PathDefault`。路径先换成 `/` 并去掉前导 `./`。
4. 每个文档号：第一段在 `ModulesAll` 里时全选，理由 `shared layer`；只有一段时选模块集合里有第一段与之相同的模块号的组，理由 `module prefix <段>-`；其余取前两段成中模块号，选模块集合含它的组，理由 `module <中模块号>`。
5. 第 3、4 步的结果取并集；同一个组的理由按出现次序去重后以 `; ` 接起来。
6. 组的 `Needs` 不为空、运行器没有给出对应的开关名时不选，输出 `SKIP <组> (skipped: needs <名>)`。
7. 一个组都没选上时不运行任何程序，末行 `RESULT: PASS (nothing selected)`，退出码 0。

输出行：

| 行 | 内容 |
|---|---|
| `PATH <路径> -> <组名,…> (<理由>)` | 每个改动的路径一行，按给出的次序；选中全部组时箭头后写 `ALL`，一个都不选时写 `none` |
| `PLAN <组> (<理由>)` | 选上的组，按组名排序 |
| `SKIP <组> (skipped: needs <名>)` | 要开关而没有给的组 |
| `RESULT: PASS (nothing selected)` | 一个组都没选上 |

组表是 `tools/board/perf-bench-groups.psd1`，23 组。23 组的 `Threshold` 都是 0.05，`Needs` 都为空，因此现在的组表不产生 `SKIP` 行；`vk.compute`、`vk.bandwidth`、`vk.submit` 的 `Runs` 是 5，其余组是 1。`d3d12.*` 五个组给子进程设 `RK_D3D12=1`，其余组不设环境变量。

| 组 | 命令 | 读数项 | 压到的中模块 |
|---|---|---|---|
| `d3d11.fill` | `d3d11bench.exe -s fill` | `fill` | `D3D-PIPE`、`D3D-GAL` |
| `d3d11.tex` | `d3d11bench.exe -s tex` | `tex` | `D3D-RES`、`D3D-SHD`、`D3D-GAL` |
| `d3d11.alu` | `d3d11bench.exe -s alu` | `alu` | `D3D-SHD`、`D11-SM5` |
| `d3d11.geom` | `d3d11bench.exe -s geom` | `geom` | `D3D-PIPE`、`D3D-GAL` |
| `d3d11.draws` | `d3d11bench.exe -s draws` | `draws` | `D3D-GAL`、`D3D-PIPE`、`D3D-LOAD` |
| `d3d12.fill` | `d3d12bench.exe -s fill` | `fill` | `D12-PSO`、`D12-RT`、`D12-DRAW`、`D12-PVK` |
| `d3d12.tex` | `d3d12bench.exe -s tex` | `tex` | `D12-TEX`、`D12-BIND`、`D12-DXIL`、`D12-PVK` |
| `d3d12.alu` | `d3d12bench.exe -s alu` | `alu` | `D12-DXIL`、`D12-SM6`、`D12-PVK` |
| `d3d12.geom` | `d3d12bench.exe -s geom` | `geom` | `D12-DRAW`、`D12-PSO`、`D12-PVK` |
| `d3d12.draws` | `d3d12bench.exe -s draws` | `draws` | `D12-CMD`、`D12-BIND`、`D12-QUE`、`D12-PVK` |
| `vk.fill` | `vkbench.exe -s fill` | `fill` | `VK-CMD`、`VK-RAST` |
| `vk.tex` | `vkbench.exe -s tex` | `tex` | `VK-CMD`、`VK-DEV` |
| `vk.alu` | `vkbench.exe -s alu` | `alu` | `VK-CMD` |
| `vk.geom` | `vkbench.exe -s geom` | `geom` | `VK-CMD`、`VK-RAST` |
| `vk.draws` | `vkbench.exe -s draws` | `draws` | `VK-CMD` |
| `vk.compute` | `vkperf.exe -t compute` | `gflops` | `VK-CMD` |
| `vk.bandwidth` | `vkperf.exe -t bandwidth` | `gbs` | `VK-DEV`、`VK-CMD` |
| `vk.submit` | `vkperf.exe -t submit,dispatch` | `submit_per_s`、`dispatch_per_s` | `VK-DEV`、`VK-CMD` |
| `gl.fill` | `glbench.exe -s fill` | `fill` | `GL-ZINK`、`VK-CMD`、`VK-RAST` |
| `gl.tex` | `glbench.exe -s tex` | `tex` | `GL-ZINK`、`VK-CMD`、`VK-DEV` |
| `gl.alu` | `glbench.exe -s alu` | `alu` | `GL-ZINK`、`VK-CMD` |
| `gl.geom` | `glbench.exe -s geom` | `geom` | `GL-ZINK`、`VK-CMD`、`VK-RAST` |
| `gl.draws` | `glbench.exe -s draws` | `draws` | `GL-ZINK`、`VK-CMD` |

`vkperf` 的四个读数项：

- `gflops`：取 `type=fp32`（也认 `fma32`）且 `wg=256` 的 `RESULT compute` 行的 `gflops` 字段。
- `gbs`：取 `test=copy`、且 `flags` 的 bit0 为 1（设备本地内存）的 `RESULT bandwidth` 行的 `gbs` 字段。
- `submit_per_s`：取 `cmdbufs=1` 的 `RESULT submit` 行的 `avg_us`，换算成每秒次数（1e6 ÷ `avg_us`）。
- `dispatch_per_s`：取 `barrier=0` 的 `RESULT dispatch` 行的 `avg_us`，换算成每秒次数（1e6 ÷ `avg_us`）。

路径规则按次序如下。`Select` 为 `all` 时选中全部组，为 `none` 时一个都不选，为列表时取各通配命中的组的并集。

| `Match` | `Select` | 理由 |
|---|---|---|
| `(^\|/)mesa/tests/gfxbench/d3d11bench\.c$` | `d3d11.*` | `bench program` |
| `(^\|/)mesa/tests/gfxbench/d3d12bench\.c$` | `d3d12.*` | `bench program` |
| `(^\|/)mesa/tests/gfxbench/vkbench\.c$` | `vk.fill`、`vk.tex`、`vk.alu`、`vk.geom`、`vk.draws` | `bench program` |
| `(^\|/)mesa/tests/gfxbench/glbench\.c$` | `gl.*` | `bench program` |
| `(^\|/)mesa/tests/gfxbench/` | `all` | `bench common code` |
| `(^\|/)mesa/tests/vkperf/` | `vk.compute`、`vk.bandwidth`、`vk.submit` | `bench program` |
| `^src/.*/tests/` | `none` | `host unit test only` |
| `^src/panfrost/d3d12/` | `d3d12.*` | `D3D12 driver` |
| `^src/gallium/(frontends/d3d10umd\|drivers/panfrost)/` | `d3d11.*` | `D3D10/11 driver` |
| `^src/gallium/(drivers/zink\|frontends/wgl\|targets/wgl)/` | `gl.*` | `OpenGL over zink` |
| `^src/(panfrost/vulkan\|vulkan)/` | `vk.*`、`gl.*`、`d3d12.*` | `Vulkan driver (also under OpenGL and D3D12)` |
| `^(src/panfrost/(lib\|compiler\|libpan\|genxml\|shared)/\|src/compiler/\|src/util/\|src/gallium/auxiliary/\|driver/\|subprojects/)` | `all` | `shared code` |

`PathDefault` 的 `Select` 是 `none`，理由 `outside the benchmarked stacks`。组表里指向不存在的组名的通配按错误处理：库抛出异常并写出那个通配与组表的组数，不静默地少测。

## 固定时钟、预热与取样

### 为什么要固定时钟

驱动按负载选档：每 50 ms 取一次忙比例，高于 45% 选上限档，忙比例低时按比例降档，GPU 空闲的一个周期就降到最低档 198 MHz（规则见 [调频与调压的设计](../../../kmd/power/dvfs/design.md) 的“选档”一节）。基准程序每次都是新进程：起进程、建设备、编着色器的这段时间 GPU 空闲，时钟降到 198 MHz；程序先以 K = 1 试运行一次、再正式测 `reps` 次，前一两次正式测量落在 198 MHz，GPU 忙满一个周期后才升到 594 MHz，其余几次在 594 MHz。因此：

- 组内离散度偏大：同一场景在 198 与 594 MHz 下的读数约差 3 倍，离散度 = (最大 - 最小) ÷ 中位数，混入一次低档测量即可到 0.6 左右。开发板实测各组离散度 0.20～0.65。
- 中位数仍然稳定：5 次里多数在 594 MHz，同一次开机的两遍读数相差约 0.1%（D3D11 约 2%）。
- 组前、组后的取样都在空闲时，读到的总是 198 MHz，不代表测量时的频率；结束于 297 MHz 的一次是取样恰好落在降档途中（594 → 297 → 198）。
- 只在整轮开始时预热没有用：开发板上预热约 2 s 升到 594 MHz，到第一组起进程时已经降回 198 MHz。

驱动的选档与 Linux devfreq 的 simple_ondemand 相同，持续负载下一直停在上限档（开发板上 `vkperf -t compute` 期间六次取样都是 594 MHz），不是调频的缺陷，而是每个读数都从冷启动开始测。

### 稳定功耗状态

运行器在预热之前打开稳定功耗状态：调用 `D3DKMTSetStablePowerState`，`hAdapter` 是按类型位选出的本 GPU，`Enabled` 为 1 `[SDK: shared/d3dkmthk.h:5294-5298、6042]`。D3D12 的 `ID3D12Device::SetStablePowerState` 是同一用途的接口，供性能分析时排除动态调频的影响，只在开发者模式下有效 `[参考: ext-src/ms-learn/d3d12-setstablepowerstate.html:801、:817]`。本驱动的 `DxgkDdiSetStablePowerState` 收到后把 GPU 固定在上限档（注册表 `GpuClockMHz`，缺省 594 MHz），不再按负载调档，温控上限档仍然生效。

- 打开后每 100 ms 取一次节点频率，最多等 2 s，直到等于 `MaxFrequency`；结果写一行 `stable power: enabled (luid <LUID>, AllowDevelopmentWithoutDevLicense=<值>); node 0 at <f> of <max> MHz after <n> ms`。
- 打开时取得的适配器句柄留到关闭时再关；全部组运行完之后（异常结束时在收尾处）用同一个句柄传 `Enabled` 0 关闭，写一行 `stable power: disabled`。
- 系统调用失败时不停运行，写一行 `note: stable power: not enabled: D3DKMTSetStablePowerState status 0x<NTSTATUS>; …; AllowDevelopmentWithoutDevLicense=<值>; readings are taken under the load governor`，读数照取；打开了但 2 s 内没有到最大频率（例如温控上限档低于上限档）时同样写一行 `note:`。
- `-NoStablePower` 不打开，用于对照调档本身的影响。
- 开发板已打开开发者模式（开发板手册的“开发者模式”一行）。`D3DKMTSetStablePowerState` 本身是否要求开发者模式没有本机原文，按与 D3D12 的接口相同处理 [推断]，以开发板上的返回值为准。

### 预热

正式运行前预热：循环运行 `vkbench -s alu -T 200 -r 1`，直到节点频率连续 2 次采样都等于 `MaxFrequency`，或满 `-WarmupSec`（缺省 10 s，范围 0 至 600）。驱动没有报频率（取样为空）时不算等于。预热的结果行写出取样序列、最大频率与停止原因；到时仍未到最大频率时写 `freq not at max (<f> of <max> MHz)`。预热的输出存 `warmup.txt`，不进结果。找不到 `vkbench.exe` 时跳过并记一行原因，其余组仍然运行。稳定功耗状态打开时时钟已在上限档，预热在两轮之内结束。

### 取样

每组在第一次运行之前与最后一次运行之后各取一次样，取节点 0 的 `Frequency`（MHz）与适配器的 `Temperature`（摄氏度）。取样用的适配器按类型位选：`RenderSupported` 为 1、`SoftwareDevice` 为 0、`IndirectDisplayDevice` 为 0，不按名称或序号 0。温度以 0.1 摄氏度报出，除以 10 写入。两次取样不都等于 `MaxFrequency` 时，该组的结果行在频率之后写 `freq not at max (<较低的一次> of <max> MHz)`；取样为空时写 `freq not reported (…)`。

取样失败不停运行：`perf.csv` 的对应格子留空，原因写进 `run-info.txt`。同一个原因只写第一次，其后只计数，末了按次数汇总。温度报 0 表示驱动不报温度，与查询失败一样留空格子。

## 输出文件

一次运行写一个工作目录，缺省是 `<套件目录>\runs\<驱动版本>-<yyyyMMdd-HHmmss>`。

### perf.csv

一行一个读数项，列固定为 17 列，无 BOM 的 UTF-8，行尾 LF。

| 列 | 含义 |
|---|---|
| `group` | 组名 |
| `metric` | 读数项名 |
| `value` | 读数：运行多次时取中位数，只运行一次时取那一次的值 |
| `unit` | 单位，取自程序那一行 |
| `gpu_ms` | GPU 毫秒的中位数 |
| `cpu_ms` | CPU 毫秒的中位数 |
| `k` | 最后一次的 K |
| `reps` | 最后一次的 `reps` |
| `spread` | 只运行一次时取程序自己报的 `spread=`；运行多次时取各次读数的极差 ÷ 中位数 |
| `check` | 全部次数都通过核对时为 `pass`，否则 `fail` |
| `timer` | 基准场景写 `gpu` 或 `cpu`；`vkperf` 的读数行自称 CPU 时写 `cpu`，否则留空 |
| `freq_start_mhz` | 组开始前的节点频率 |
| `freq_end_mhz` | 组结束后的节点频率 |
| `temp_start_c` | 组开始前的适配器温度 |
| `temp_end_c` | 组结束后的适配器温度 |
| `exit` | 最后一次运行的退出码 |
| `reason` | 该组失败的原因；通过时留空 |

### run-info.txt

与屏幕输出逐行相同，依次是：

- 套件目录、工作目录、组表路径。
- 驱动版本、名称与设备实例号；取不到时写 `(unknown)` 与原因。
- 开机时刻与系统版本。
- 预热时长、`gl.*` 组的环境（不设 `GALLIUM_DRIVER`）、内核日志路径。
- 选组计划（`PATH`、`PLAN`、`SKIP` 行）。
- `KIT.txt` 全文，逐行缩进写出。比对脚本从这里取 `BENCH_VERSION` 与各文件的 SHA-256，不读套件目录。
- 取样适配器的 LUID、当前频率与最大频率；内核日志的起始偏移与起始的 E 行种类数。
- 稳定功耗状态的结果（打开、打开后的节点频率，或打不开的原因）。
- 预热的结果：轮数、用时、起止频率、取样序列与停止原因。
- 全部组运行完后一行 `stable power: disabled`（打开过时）。
- 每组的命令行与次数，`[PASS]` 或 `[FAIL]` 一行结论；程序的输出逐行加 `    | ` 前缀，标准错误加 `    ! ` 前缀。
- 内核日志段的判定：通过时一行 `  [PASS] klog — …`，失败时每项一行 `  [FAIL] klog …`；新写的一段本身存 `klog-segment.txt`。
- 末行 `PERF-BENCH: done groups=<n> pass=<n> fail=<n> workdir=<目录>`。

### 其它文件

| 文件 | 内容 |
|---|---|
| `<组>-<次数>.txt` | 该组这一次运行的完整输出，包括标准错误 |
| `warmup.txt` | 预热的输出，不进结果 |
| `klog-segment.txt` | 全部组运行完之后内核日志新写的一段 |

组判失败的条件：超时、退出码非 0、读数行缺失或核对失败。命中的原因全部写在该组的 `[FAIL]` 行与 `perf.csv` 的 `reason` 列。超时时结束整个进程树，原因写 `timeout after <n> s`。

全部组运行完后等 15 s 读内核日志。驱动按大小轮转：当前文件改名为 `<日志>.1`，再新建一个文件。运行器按开始时的长度取新写的一段，处理轮转。出现超时恢复、页错误或新的 E 行种类时，各记一行 FAIL。超时恢复与页错误逐行由公共库 `tools/lib/kernel-faults.ps1` 的 `Get-KernelEventKind` 判，与截屏、应用测试的板上脚本同一份判法：只认 W、E 两级、以驱动报这两类事件时的前缀开头的行，前缀表见[截屏与录屏的测试 › capture-check.ps1 的判读](../../../d3d-umd/present/screen-capture/testing.md#capture-check.ps1%20的判读)。日志读不到时也记一行 FAIL 并写出原因。

## 比对规则

输入是两个工作目录，各含 `perf.csv` 与 `run-info.txt`。组表由 `-Groups` 给出，缺省是本仓库的 `tools/board/perf-bench-groups.psd1`。`perf.csv` 必须含运行器写的全部 17 列，缺列、字段数与表头不符、同一组的读数项重复、读数不是数、上一包的读数不为正、组名不在组表里、`KIT.txt` 里没有该程序的 SHA-256，都按输入有错处理。

每组每个读数项按下面次序判定，第一条命中即定：

1. 两边的 `BENCH_VERSION` 不同，或该组程序的 SHA-256 不同：`incomparable`，原因写出哪一项不同。
2. 这一次的 `check` 不是 `pass`（含 `FAILED`）：`broken`。
3. 两边的结束频率不同（任一边为空时不判这一条）：`incomparable`，原因 `clock <旧> MHz vs <新> MHz`。
4. 这一次的离散度大于离散度上限：`unstable`，原因 `spread <离散度> is greater than <上限> (<来源>)`。上限取组表该组的 `MaxSpread`（来源 `group table`），没有这一项时取 0.15（来源 `default`）；`MaxSpread` 不是正数时按输入有错处理。0.15 没有标定出处，按同一包、同一次开机连续运行的标定读数再定。
5. 阈值 thr = max(组表的 `Threshold`（缺省 0.05）, 2 × max(旧离散度, 新离散度))；r = 新 ÷ 旧。r < 1 - thr 为 `slower`，r > 1 + thr 为 `faster`，其余 `same`。

这一次的读数为空时记 `broken`（原因 `value empty`），在判频率与离散度之前判定；上一次的读数为空、这一次通过时记 `incomparable`（原因 `old value empty`），在判离散度之后判定。离散度为空按 0 计算。

读数一律按越大越好。只在一边有的组记 `missing`，不算失败；两边都没有的组不输出。每个读数项一行：

```
<组> <读数项> <旧> -> <新> <单位> r=<比值> thr=<阈值> <结论> (<原因>)
```

比值与阈值写 4 位小数；`r` 与 `thr` 算不出时写 `-`。末段汇总：

```
COMPARE-PERF: slower=<n> broken=<n> faster=<n> same=<n> unstable=<n> incomparable=<n> missing=<n>
```

退出码：0 = 没有 `slower` 与 `broken`（只有 `incomparable`、`unstable`、`missing` 时为 0）；2 = 有；1 = 输入有错，末行 `COMPARE-PERF: FAIL (<原因>)`，原因写出文件、组、字段与取值。

## 套件的打包

打包脚本读五个程序（`d3d11bench.exe`、`d3d12bench.exe`、`vkbench.exe`、`glbench.exe`、`vkperf.exe`）、板上运行器、组表、选组库与内核日志判法库，写 9 个文件加 `KIT.txt`，共 10 个。选组库拷成 `<套件>\lib\test-select.ps1`，判法库拷成 `<套件>\lib\kernel-faults.ps1`，运行器从那里找；运行器在运行任何一组之前找这两个库，缺一个即以 2 退出并写出找过的位置。`BENCH_VERSION` 只从 `bench_common.h` 读，不另存一份，改版本时两边不会走样。

套件版本取日期与 git 短散列（`yyyyMMdd-<短散列>`），同一天、同一份源码重打包得到同一个版本。`KIT.txt` 依次写：

- 一行说明本套件的内容。
- `BENCH_VERSION <版本>`。
- `KIT_VERSION <套件版本>`。
- `GIT_HEAD <40 位散列>`。
- 每个文件一行 `<sha256>  <套件里的相对路径>`，路径用 `/` 分隔。

拒绝的条件：

- 输入文件缺失；缺失时列出全部缺的文件。
- 五个程序的 PE 机器类型不是 `0xAA64`；不符时写出文件名、实际取值与来源路径。
- 输出目录非空且其中没有 `KIT.txt`；写出目录、前 5 个条目与条目总数。

脚本不编译，也不改产物目录以外的文件。末行 `PACK-PERF-KIT: OK files=10 kit=<目录>`，退出码 0；拒绝时末行 `PACK-PERF-KIT: FAIL (<原因>)`，退出码 1。

### 与驱动包分开的原因

基准程序要在前后两个驱动包之间保持不变，读数才可比。跟着驱动包每次重编时，编译器与源码的任何变化都会混进读数。因此套件单独打包、单独复制到开发板，不改 `tools/build.ps1`，也不进驱动包。

## 依赖的原因

- 依赖四个 API 的驱动栈：D3D11 经 D3D 运行时与本项目的 D3D 用户态驱动（gallium 的 d3d10umd 前端建在 panfrost 上），D3D12 经本项目的 D3D12 驱动（建在 PanVK 上，子进程设 `RK_D3D12=1` 才打开），Vulkan 经加载器与 PanVK，OpenGL 经系统 `opengl32.dll`、zink 与 PanVK。驱动栈不可用时对应程序建设备失败，退出码 2 或 6。
- 依赖[安装与恢复](../../../install/setup/README.md)（`INS-SET`）：读数属于某一个驱动包，装包与重启之后才有意义。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 四个程序自己写 | 现有程序只量计算或呈现节奏；Unigine 要可见窗口，glmark2 只有 OpenGL，vkmark 不支持 Windows，D3D11 与 D3D12 没有开源的低层基准 | 用第三方基准 | — |
| 四个 API 用同一组场景、同一套计时与核对 | 同一场景的读数差反映各自那一层的开销，读数可以横向比较 | 每个 API 各写一组适合本 API 的场景 | — |
| 五个场景都做像素读回核对 | 画错时读数会虚高；逐点核对能把这类错误挡住 | 只报时间，不核对结果 | — |
| 套件与驱动包分开 | 基准程序在两个包之间保持不变，读数才可比；随包重编会把编译器与源码的变化混进读数 | 把基准程序放进驱动包 | — |
| `draws` 的读数用 CPU 秒 | 这一场景压的是驱动的 CPU 开销，GPU 毫秒另记 | 与其余四个场景一样用 GPU 秒 | — |
| GPU 时间戳不可用时退回 CPU 时间 | 没有时间戳时无法得到 GPU 时间；退回后仍有读数，并在行里写 `timer=cpu` 供判读 | 该场景记失败 | — |
| `fill` 的 K 不小于 16 | 8 位量化后叠到第 8 层收敛，期望表按 K ≥ 16 的值给出；K 小于 16 时表不成立 | 只按目标时间校准，不设下限 | — |
| 适配器按类型位与名称、厂商号选 | 开发板上存在与本 GPU 同名、同厂商号、同设备号的间接显示设备，只按这些字段选会选错 | 取 0 号适配器；只按名称匹配 | 开发板实测 |
| 测量期间打开稳定功耗状态，把 GPU 固定在上限档 | 每个基准程序都从空闲起进程，前几次正式测量落在最低档，组内离散度 0.20～0.65；Windows 为性能分析规定的接口就是稳定功耗状态，本驱动已实现 | 每组前再预热一次（起进程的空闲已足以降档，开发板上整轮预热到 594 MHz 后第一组仍从 198 MHz 开始）；在基准程序里加预热（改基准程序与 `BENCH_VERSION`）；用本项目的诊断 Escape 设档（不是标准接口） | 开发板实测；`[参考: ../ext-src/ms-learn/d3d12-setstablepowerstate.html:801]` |
| 预热到上限频率或满 10 s | 稳定功耗状态打不开时，至少让第一组之前的时钟在上限档 | 不预热，直接测量 | — |
| 离散度上限可由组表逐组给出，缺省 0.15 | 0.15 没有标定出处；各场景的天然离散度不同，标定之后按组给出 | 全表一个固定值 | — |
| 每组前后各取样一次 | 前后频率不同时读数不可比，比对按结束频率拒绝 | 只在运行开始时取一次 | — |
| 取样失败留空格子并写原因 | 驱动可能不报频率或温度；一格取不到不应中断整轮运行 | 取样失败即停止 | — |
| 比对先判可比性，再判读数 | 版本、程序散列、频率不同时，读数的差没有意义 | 直接按比值判快慢 | — |
| 阈值含 2 倍最大离散度 | 离散度大的读数，比值的小变化说明不了问题 | 固定 5% 阈值 | — |
| 套件版本取日期与 git 短散列 | 同一天、同一份源码重打包得到同一个版本，套件目录与记录能对上 | 每次打包取时间戳 | — |
| 打包时核对 PE 机器类型为 `0xAA64` | 别的机器类型的程序装到开发板上运行不了，应在打包时停下 | 到板上运行时才发现 | — |
| 覆盖已有套件目录前要求其中有 `KIT.txt` | 避免把别人的目录或手工放的产物冲掉 | 无条件覆盖 | — |
| 选出的组为空时退出码 0 | 没有改到被测的栈，没有要测的组，不是失败 | 按失败处理 | — |
| 四个程序全部离屏 | 经 ssh 运行时在会话 0，没有桌面；全部离屏后没有可见画面，也没有闪烁画面的问题 | 建可见窗口 | — |
