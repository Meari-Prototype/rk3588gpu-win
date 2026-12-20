---
id: D11-VAL-PCS
title: 计算与可读写资源的探针
paths:
  - mesa/tests/fl11probe/fl11probe.c
  - mesa/tests/build-tests.ps1
---
# 计算与可读写资源的探针

fl11probe 的计算子命令：计算着色器的九项与可读写资源的十项负载在被测设备与 WARP 参照设备上各运行一遍，读回比对。

## 职责

- 负责：fl11probe 的 `-cs` 与 `-uav` 子测试。
- 依赖：`D11-VAL-PFW`（探针公共框架与 WARP 比对）。子测试建在它的公共函数上：`run_both` 两边同时运行并读回、`readback_buffer` 读结构化缓冲、`cmp_bytes_tol` 逐字节比、`cmp_set_u32` 多重集合比、`compile_hlsl` 动态取 d3dcompiler_47.dll 编译。`-uav` 另用自己的一层多输出读回（`urun_both`，见下）。
- 依赖：`D11-CS`（计算着色器）与 `D11-UAV`（可读写资源）。被测功能先要实现，比对才有结果。
- 不负责：框架本身（参数、适配器选择、设备创建、`TEST`/`RESULT` 行格式、看门狗），见[探针公共框架与 WARP 比对](../probe-framework/README.md)。那边定下：每项一行 `TEST <名> PASS|FAIL|SKIP <细节>`；末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n> fl=<得到的等级> ref=WARP adapter="<被测适配器描述>"`。

## 用法

```
fl11probe -cs [-uav] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
fl11probe -uav [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
```

- `-cs`、`-uav` 只换判据项，不换框架：适配器选择、设备创建与输出格式同公共框架（`mesa/tests/fl11probe/fl11probe.c`）。
- 给了 `-cs` 或 `-uav` 时，框架的三项 smoke 不运行，改为运行 `compare_selfcheck`（比较函数自检，不用设备）、`device_created` 与对应组的子测试。两个模式可叠加：`-cs -uav` 两组依次执行（`compare_selfcheck` 与 `device_created` 只运行一次），互不依赖。
- 参数 `-fl`、`-warp`、`-luid`、`-swdll`、`-t` 的含义见[探针公共框架与 WARP 比对](../probe-framework/README.md)的"用法"一节。

## `-cs` 的九项子测试

每项的负载先在被测设备上运行一遍并读回，再在 WARP 参照设备上运行同一负载并读回；两边先互比，再对 CPU 计算的固定期望值比一遍——两边同错时第二遍抓得住。

| 名 | 负载 | 判据 |
|---|---|---|
| `cs_ids` | `numthreads(8,8,1)`、网格 (3,2,1)；每个线程把 `SV_DispatchThreadID`、`SV_GroupID`、`SV_GroupThreadID`、`SV_GroupIndex` 四个线程编号写进结构化缓冲（384 个元素，每个 10 个 32 位字） | 与期望值逐字节一致（线程编号是确定的） |
| `cs_1024` | `numthreads(1024,1,1)` 与 `(32,32,1)` 各派发一次，线程号写进 2048 字缓冲的前后两半；预填哨兵值，漏写的线程会露出来 | 逐字节一致 |
| `cs_tgsm` | 一个 1024 线程的组把 32 KiB `groupshared` 填满（每线程 8 字），`GroupMemoryBarrierWithGroupSync` 后倒序读出写进输出 | 逐字节一致 |
| `cs_indirect` | 组数 (3,2,1) 写在参数缓冲里，参数缓冲带 `D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS`（`DispatchIndirect` 的运行时要求），经 `DispatchIndirect` 派发 16 线程 × 6 组 | 逐字节一致 |
| `cs_cb_offset` | 32 个常量的缓冲按 `CSSetConstantBuffers1` 的 `first=16 num=16` 绑进 b0，着色器按线程号逐条静态读 c0..c15，把 `asuint` 写回 | 着色器必须看到缓冲的常量 16..31；常量取值是小整数浮点，无舍入。常量缓冲用静态下标：软件屏的 TGSI 解释器不接受常量缓冲的动态下标，动态常量索引由翻译批另行覆盖。`first` / `num` 必须取 16 个常量（256 字节）的倍数，否则运行时把整个调用悄悄丢掉，与 [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)的"11.1 签名变化的接法"一节同一结论 |
| `cs_srv` | 结构化 SRV（8 个 `uint4`）、字节地址 SRV（8 个字）逐位读出；8×8 `R8G8B8A8_UNORM` 纹理经 `SampleLevel` 读 R 通道 | 整数字段逐位一致；采样字经 UNORM 往返（见容差表） |
| `cs_zero` | `Dispatch(0,1,1)`，缓冲预填 `0xA5A5A5A5` | 派发后 64 字不变 |
| `cs_chain` | 第一次派发写 b1（`i*7+3`），把 b1 从 UAV 槽解下改绑 SRV，第二次派发读它写 b2（`+1000`） | b2 = `i*7+1003`，逐字节一致；派发之间的写可见性由此核对 |
| `cs_stats` | `D3D11_QUERY_PIPELINE_STATISTICS` 包住一次 1024 线程的派发 | 只打印两边 `CSInvocations`，不判（查询建不了时这一项记 SKIP） |

结构化缓冲的绑定按[可读写资源的声明与读取](../../sm5/uav-load/README.md)（`D11-SM5-ULOAD`）的槽位约定：结构化与原始 SRV 建成 `R32_UINT` 缓冲采样视图（原始视图用 `R32_TYPELESS` 加 `RAW` 标志），输出 UAV 接图像槽 0。

## `-uav` 的十项子测试

每项的运行方式与 `-cs` 相同：两边各运行一遍读回，先互比再对 CPU 计算的固定期望值比。差别有两处：负载的输出除了缓冲还有 2D、2DArray 与 3D 纹理，`-uav` 用自己的多输出读回层（`urun_both`，一个负载最多交 4 个读回资源；纹理经 STAGING 同形状拷回后逐层逐行拷成行距压实的连续内存，两边行距不同不影响比对）；追加、消耗与带返回值的原子执行次序不定，按多重集合比。

| 名 | 负载 | 判据 |
|---|---|---|
| `uav_raw` | `RWByteAddressBuffer`（`R32_TYPELESS` + `RAW` 标志的缓冲 UAV）按字节偏移读写：每线程两个单字 `Store`（8 字节间隔、跨字偏移）与一个 16 字节对齐的 `Store4`，再加一条读改写——`Load` 读预填哨兵字、异或 `0xC3` 写回（字 128..191）；缓冲 512 字，字 192..255 保持预填哨兵核对没有越界写 | 逐位一致 |
| `uav_structured` | 步长 16 的 `RWStructuredBuffer`，128 线程各写一个 `uint4` 元素；漏写的元素露出预填哨兵 | 逐位一致 |
| `uav_typed` | 九个变体依次运行，各是 8×8 的 `RWTexture2D`、每线程一个像素：只写 `R32_FLOAT`、`R32_UINT`、`R32_SINT`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT` 五个格式；三种 R32 读改写与一个 `R8G8B8A8_UINT` 读改写（`Load` 原值、变换、`Store` 回去；四分量整数视图四个字节都写回）。只写变体的纹理预填哨兵，漏写的像素露出来 | R32 与 `R8G8B8A8_UINT` 逐位一致；`R8G8B8A8_UNORM` 与 `R16G16B16A16_FLOAT` 按容差表 |
| `uav_3d_array` | `RWTexture3D<uint>` 4×4×4（UAV 的 `WSize` 覆盖全部 W 切片）与 `RWTexture2DArray<uint>` 四层，各自派发 | 逐位一致（顺序确定） |
| `uav_atomics` | 10 种 `Interlocked*` 同时打在结构化缓冲与 `R32_UINT` 纹理上：无返回值与带返回值的 `Add`、`Exchange`、`CompareExchange`、`Min`、`Max`、`And`、`Or`、`Xor`、`Increment`、`Decrement`（HLSL 没有 `InterlockedIncrement` / `InterlockedDecrement` 内建函数，带返回值的加一减一经 `InterlockedAdd(+1 / -1)` 写）。每线程把返回值记进返回值区（缓冲 11 行、纹理 64×11，行号 = 运算种类） | 最终值逐位一致；返回值按行多重集合比对期望与 WARP |
| `uav_append` | 64 线程各 `Append` 一项（`t*3+1`），`CopyStructureCount` 记 64；消耗着色器 64 线程各 `Consume` 一项写进结果缓冲，`CopyStructureCount` 记 0。计数落在同一个 16 字缓冲的 0 与 4 偏移 | 计数字逐位一致；追加缓冲内容与消耗结果按多重集合比对期望集 `{t*3+1}` 与 WARP |
| `uav_initial_count` | 8 元素追加缓冲，同一条两线程的追加着色器派发两次：先以初始计数 3 绑定（分配号从 3 起），解绑后以 `0xFFFFFFFF`（保持）重绑再派发；每次派发后 `CopyStructureCount` 记计数 | 缓冲槽 3、4、5、6 落值且其余保持哨兵（分配号单调，槽位归属确定），计数 `5 → 7` 逐位一致 |
| `uav_clear` | `ClearUnorderedAccessViewUint` 清原始缓冲（每 32 位字取第一个值）与 `R32_UINT` 纹理；`ClearUnorderedAccessViewFloat` 清 `R8G8B8A8_UNORM` 与 `R32_FLOAT` 纹理。清除不要求绑定 | 全部逐位一致（清色取非半格值与精确可表示的浮点，见容差表） |
| `uav_ps` | 像素着色器经 `OMSetRenderTargetsAndUnorderedAccessViews`（1 个渲染目标、UAV 起始槽 1）画离屏全屏三角并写 `RWTexture2D<uint>`（值 = `x + y*64 + 1`）。渲染目标只让像素管线启动，PS 不写 `SV_Target`，渲染目标的内容不进判据；全屏三角要 `CULL_NONE` 光栅状态与视口 | 4096 纹素逐位一致。先只运行被测侧做哨兵探测：RWTexture2D 全是预填哨兵说明 OM 的 UAV 绑定没生效，这项单独记 SKIP（见下） |
| `uav_fmt` | 打印六个格式（上面各格式加 `R32_TYPELESS`）经 `CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2)` 得到的 `D3D11_FORMAT_SUPPORT2` 里 UAV 相关位（原子五类、有类型读、有类型写） | 只打印，不与 WARP 比；全部查询调用成功即 PASS |

原子子测试的取值设计：所有线程对同一计数器的贡献取同一常量（`Exchange` 与 `CompareExchange` 除外，用每线程独立槽位），返回值的多重集合因此与执行次序无关，CPU 可算期望；`Min` / `Max` / `And` / `Or` / `Xor` 的最终值也与次序无关。`InterlockedAdd` 返回运算之前的值（`Increment` 的返回值集合是 0..63，`Decrement` 是 64..1）。原始与结构化 UAV 的槽位约定（`u#` 接图像槽 `#`、原始与结构化是 `R32_UINT` 缓冲图像）按[可读写资源的声明与读取](../../sm5/uav-load/README.md)（`D11-SM5-ULOAD`）。

## 容差

| 负载 | 容差 | 理由 |
|---|---|---|
| `-cs` 九项的全部整数字段与位样 | 逐位一致（`cmp_bytes_tol` 容差 0） | 整数运算与 `asuint` 的小整数浮点没有舍入 |
| `cs_srv` 的采样字（每 4 个字的第 2 字） | 每字节差的绝对值 ≤ 1 | UNORM 解码到 float 再乘 255 的舍入，实现间可有 1 级差 `[推断]` |
| `-uav` 全部最终值与整数字段（含原子的最终值、清除结果） | 逐位一致 | 取值设计排除了次序与舍入的影响：原子贡献值统一、清色非半格、`R32` 存储无格式换算 |
| 带返回值的原子、追加与消耗 | 按多重集合比（`cmp_set_u32`），重复个数也要一致 | 执行次序不定；期望集合也由 CPU 计算，两边同错抓得住 |
| `uav_typed` 的 `R8G8B8A8_UNORM` 写 | 每字节差的绝对值 ≤ 1 | float 往返 UNORM 编码的舍入，实现间可有 1 级差 `[推断]`；取值不落半格点 |
| `uav_typed` 的 `R16G16B16A16_FLOAT` 写 | 每通道 16 位差的绝对值 ≤ 1（半精度 1 LSB） | float 到 half 的存储换算 `[推断]`；取值都是精确可表示的半精度数 |

## 软件屏做不到时记 SKIP

`-cs` 开始时先做一次可用性探测：把 `cs_ids` 的字节码在被测与 WARP 两边各建一次计算着色器。

- 任一侧建不成，九项整组记 SKIP，细节写哪一侧、哪个调用、返回码。被测驱动没有计算着色器 DDI 时，建计算着色器回 `E_OUTOFMEMORY`（`0x8007000e`），电脑上 `-swdll` 经过整条运行时 → DDI 链时就是这样；这不算失败。计算着色器 DDI 可用时，这一探测通过，九项正常执行。
- 十份 `cs_5_0` 字节码有一份编不出（`d3dcompiler_47.dll` 无法获得或编译失败），九项整组记 SKIP，原因在编译错误行。
- 设备没建成时，九项连同三项 smoke 一起记 SKIP（`no device`）。
- `cs_stats` 的统计查询建不了时只有这一项记 SKIP。

`-uav` 的 SKIP 规则与 `-cs` 同构，探测的是 UAV 入口：

- 组开始前在被测与 WARP 两边各建一个 16 元素结构化缓冲及其 UAV。任一侧、哪一步（`CreateBuffer` 或 `CreateUnorderedAccessView`）失败，十项整组记 SKIP，细节写哪一侧、哪个调用、返回码。被测侧建不成结构化缓冲或 UAV 视图时（例如回 `E_OUTOFMEMORY`，`0x8007000e`），电脑上 `-swdll` 走整条链时探测停在该调用。
- 十八份字节码（16 份 `cs_5_0`、1 份 `ps_5_0`、1 份 `vs_5_0`）有一份编不出，十项整组记 SKIP，原因在编译错误行。
- 设备没建成时，十项连同三项 smoke 一起记 SKIP（`no device`）。
- `uav_ps` 不依赖计算 DDI，但要 `OMSetRenderTargetsAndUnorderedAccessViews` 的 11.0 入口。该入口可用时，`uav_ps` 与 WARP 比对；未接上时由哨兵探测单项记 SKIP：负载先只在被测侧执行一遍，RWTexture2D 全是预填哨兵（值 `0xDEADBEEF`）说明 UAV 写没有落地，这一项记 SKIP 并写明原因；有写入才与 WARP 比对。
- `uav_fmt` 只用 `CheckFeatureSupport`，不需要 UAV，但归本组，随组 SKIP。

开发板上运行 `-cs` 或 `-uav`：给探针进程设 `RK_UMD_FL11=1`（放行按缺省策略，未列在 `rk_umd_deny.txt` 的进程都放行；测试开关的规则见[功能等级上报](../../feature-level/reporting/README.md)），判 `RESULT` 行 `fail=0` 且 `fl=11_0`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/fl11probe/fl11probe.c` | `-cs` 九项与 `-uav` 十项的 HLSL 源码（宏）、建资源与派发的负载函数、期望值计算与判据；`-cs` 入口 `t_cs_all`、`-uav` 入口 `t_uav_all`，两组的 SKIP 探测也在其中。`-uav` 的多输出读回层（`urun_both`、`readback_tex_compact`）与原子布局表也在这个文件 |
| `mesa/tests/build-tests.ps1` | 三架构编译；x86 白名单里有 fl11probe |

## 测试

- 三个架构 `build-tests.ps1` 全过、0 警告（电脑实测；产物在 `mesa/tests/out/x64`、`arm64`、`x86`）。
- 电脑上 `-warp -cs`：

  ```
  RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"
  ```

- 电脑上 `-warp -uav`：

  ```
  RESULT pass=12 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"
  ```

- `-cs -uav` 叠加运行：两组依次执行，`RESULT pass=21 fail=0 skip=0 exit=0 fl=11_0`（电脑实测）。
- 电脑上本机显卡对 WARP（`-luid` 选适配器）：NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 各一次，`-cs` 十一项与 `-uav` 十二项全 PASS，`RESULT … fail=0`（电脑实测）；x86 版 `-warp -uav` 十二项全 PASS（电脑实测）。arm64 版只编译（本机不是 ARM64，上板运行）。
- 电脑上 `-swdll` 整链（x64 驱动 DLL，进程设 `RK_UMD_FL11=1`）：`device_created PASS`（运行时认下 11_0）；`-cs` 十一项运行完成并打印 `RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="swdll:libgallium_d3d10.dll"`（电脑实测）。不设 `RK_UMD_FL11` 时建 11_0 设备失败（`device_created FAIL dut hr=0x887a0004`），`RESULT pass=1 fail=1 skip=13 … fl=none`（电脑实测）。
- 查明的运行时事实，负载接法照它写：绑非 `NULL` 的追加 / 消耗 UAV 时初始计数数组给 `NULL` 会把隐藏计数清成 0；把槽位解绑成 `NULL` 不清 0，计数保持原值。消耗前要显式把计数摆回追加后的值（或绑定时给该值），WARP 实测消耗全部返回 0 与计数 `0 - 64` 的差异都来自这里（`mesa/tests/fl11probe/fl11probe.c`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
