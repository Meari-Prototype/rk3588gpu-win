---
id: D11-VAL-PSM5
title: 着色器模型 5.0 的探针
paths:
  - mesa/tests/fl11probe/fl11probe.c
  - mesa/tests/build-tests.ps1
---
# 着色器模型 5.0 的探针

fl11probe 的着色器模型 5.0 子命令：位运算、导数、插值位置、比较收集、接口与 `[call]` 分支在本项目设备与 WARP 参照设备上各运行一遍，读回比对。

## 职责

- 负责：fl11probe 的 `-sm5` 六项子测试（`sm5_bits`、`sm5_deriv`、`sm5_eval`、`sm5_gather`、`sm5_iface`、`sm5_call`）。
- 依赖：`D11-VAL-PFW`（探针公共框架与 WARP 比对）。子测试建在它的公共函数上：`run_both` 两边同时运行并读回缓冲、`urun_both` 两边同时运行并读回纹理、`readback_tex_compact` 紧凑读回、`cmp_bytes_tol`、`compile_hlsl`。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。被测的指令翻译先要实现，比对才有结果；翻译没接上的项在被测侧表现为无法创建着色器或结果不同，见"实测基线"。
- 不负责：框架本身（参数、适配器选择、设备创建、`TEST`/`RESULT` 行格式、看门狗），见[探针公共框架与 WARP 比对](../probe-framework/README.md)。那边定下：每项一行 `TEST <名> PASS|FAIL|SKIP <细节>`；末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n> fl=<得到的等级> ref=WARP adapter="<被测适配器描述>"`。
- 不负责：计算着色器与可读写资源的子测试，见[计算与可读写资源的探针](../probe-compute/README.md)。

## 用法

```
fl11probe -sm5 [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>]
```

- `-sm5` 只换判据项，不换框架：适配器选择、设备创建与输出格式同公共框架（`mesa/tests/fl11probe/fl11probe.c`）。
- 给了 `-sm5` 时框架的三项 smoke 不运行，改为运行 `compare_selfcheck`（比较函数自检，不用设备）、`device_created` 与六项子测试。
- 可与 `-cs`、`-uav` 叠加，几组依次执行（`compare_selfcheck` 与 `device_created` 只运行一次）。
- 参数 `-fl`、`-warp`、`-luid`、`-swdll`、`-t` 的含义见[探针公共框架与 WARP 比对](../probe-framework/README.md)的"用法"一节。

## 六项子测试

每项的负载先在被测设备上运行一遍并读回，再在 WARP 参照设备上运行同一负载并读回；两边先互比，再对 CPU 计算的固定期望值比一遍（`sm5_gather` 的固定期望按多重集合比，理由见下）。像素着色器的结果画进 64×64 的 `R32G32B32A32_FLOAT` 离屏目标，浮点存储没有格式换算。

| 名 | 负载 | 读回什么 | 判据 |
|---|---|---|---|
| `sm5_bits` | 计算着色器 64 个线程、一组：每线程由线程号计算两个 32 位数，算 `countbits`、`firstbithigh`（无符号与带符号各一）、`firstbitlow`、`reversebits`、位域提取（`ubfe`、`ibfe`）、位域插入（`bfi`）、`f16tof32`、`f32tof16`、`msad4`，共 32 个字写进结构化缓冲 | 2048 字的结构化缓冲 | 逐位一致。取值都是整数与精确可表示的半精度数，期望值由 CPU 按 D3D 语义算 |
| `sm5_deriv` | 像素着色器把像素位置换算成线性属性，四个通道分别写 `ddx_fine`、`ddx_coarse`、`ddy_fine`、`ddy_coarse` | 整幅 RGBA32F | 容差 1e-5；期望值是常量 3/64 与 5/64（属性的斜率） |
| `sm5_eval` | 4 倍多重采样目标上画盖住整个视口的大三角，像素着色器写 `EvaluateAttributeSnapped`（偏移 (0,0)，即像素中心）、`EvaluateAttributeCentroid`、`EvaluateAttributeAtSample`（采样 1）与 `SV_Coverage` | 解析到单采样目标后的整幅 RGBA32F | 通道 0 与 WARP 比（1e-5）再对期望值 (x+0.5)/64 比；通道 1、2 与 WARP 比（容差 1/64）；通道 3 不与 WARP 比，只按固定期望判：落在 0..15 且不是 15 的像素不超过两条对角线 |
| `sm5_gather` | 像素着色器对 64×64 的 `R32_FLOAT` 源纹理做 `GatherCmpRed`，偏移是寄存器值 `int2((int)p.x & 1, (int)p.y & 1)`，比较采样器的比较函数 `LESS_EQUAL`、比较值 2000.5 | 整幅 RGBA32F，四个分量是四次比较结果（0 或 1） | 四个分量排序后与 WARP 比；对期望值也按多重集合比（四个分量在 v 方向的次序由实现定） |
| `sm5_iface` | 一个接口两个实现（红、绿），同一张带类链接的像素着色器用两个类实例各画一次：`PSSetShader` 带类实例时运行时调 `*SetShaderWithIfaces` | 两幅 RGBA32F，分别应是红与绿 | 逐位一致（0 与 1 精确可表示）；被测侧目标停在清屏色时记 SKIP（见下） |
| `sm5_call` | 带 `[call]` 的函数与两条分支（`p.x < 32`），写回分支负载的结果 | 整幅 RGBA32F | 逐位一致；取值是精确可表示的浮点 |

`sm5_bits` 的算式与 CPU 期望一一对应，覆盖 D3D 的边界：`ubfe`、`ibfe` 的偏移与位宽各取低 5 位、位宽 0 得 0、带符号提取按最高位扩展；`bfi` 的位宽 0 得底值；`f16tof32` 覆盖正规数（`0x3C00`、`0xBC00`）、次正规数（`0x0001` 是 2^-24）与 +Inf（`0x7C00`），另加两个由线程号计算出的数，-Inf 与 ±0 不测；`f32tof16` 按 D3D 向零舍入（`1 + 3×2^-11` 得 `0x3c01`，65504 得 `0x7bff`，1e-8 得 0）；`msad4` 按 D3D 文档的示例（参考 `0xA100B2C3`、源 `0xD7B0C372` 与 `0x4F57C2A3`、累计 `{1,2,3,4}` 得 `{153,6,92,113}`）比 `.x` 与 `.w`，另按线程号计算出的一组值比全部四个分量。

`sm5_gather` 的源纹理值是 `x + y*64`，比较值 2000.5 与任何纹素都不相等：相等时两边对严格性的处理不同，探针不测那个点。比较方向与 GL 的影子采样一致（参考值在左、纹素值在右，`LESS_EQUAL` 即"参考值 ≤ 纹素值"）。采样器必须用比较过滤器 `D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT`：用非比较过滤器时 WARP 的 `SampleCmp` 与 `GatherCmp` 恒回 0（电脑实测），探针照这条写。

## 容差

| 负载 | 容差 | 理由 |
|---|---|---|
| `sm5_bits` 的全部 32 个字 | 逐位一致 | 整数运算与半精度转换都是确定值，取值避开 NaN 与未定义域 |
| `sm5_deriv` 的四个通道 | 绝对值 ≤ 1e-5 | 线性属性的两种导数都是常量 3/64 与 5/64；插值出来的属性有 1e-8 级舍入 |
| `sm5_eval` 的 snapped 通道 | 绝对值 ≤ 1e-5，再对期望值比 | 偏移 (0,0) 就是像素中心，插值结果是 (x+0.5)/64，二进制精确 |
| `sm5_eval` 的 centroid 与 sample 1 通道 | 绝对值 ≤ 1/64（一个像素的属性梯度） | 采样点的位置由实现定，两边可以差一个像素以内 |
| `sm5_eval` 的覆盖通道 | 不与 WARP 比；只要求 0..15 且部分覆盖的像素不超过两条对角线 | 大三角盖满视口要靠裁掉视口外的部分，裁出的多边形再三角化时留下内部边，边上的像素按块各写自己那一部分采样（`SV_Coverage` 逐图元），解析后不是 15；WARP 实测在主对角线上有 64 个这样的像素（值 7.5），NVIDIA 与 Intel 驱动那里都是 15，两边都在允许范围内 |
| `sm5_gather` 的四个分量 | 四个分量排序后与 WARP 比；对期望按多重集合比 | 结果是精确的 0 与 1；四个分量在 v 方向的次序由实现定（WARP 实测与 D3D 文档的书写顺序不同），排序后次序不作为判据 |
| `sm5_iface`、`sm5_call` 的四个通道 | 逐位一致 | 取值都是 0、1 与整数倍的精确浮点 |

## 软件屏与桩做不到时记 SKIP

- 八份字节码（1 份 `cs_5_0`、5 份 `ps_5_0`、2 份 `vs_5_0`）有一份编不出（`d3dcompiler_47.dll` 无法获得或编译失败），六项整组记 SKIP，原因在编译错误行。
- 组开始前在被测与 WARP 两边各建一次计算着色器（`sm5_bits` 的字节码）：任一侧建不成，只有 `sm5_bits` 记 SKIP，细节写哪一侧与返回码。
- 同样在两边各建一次像素着色器（`sm5_deriv` 的字节码）：任一侧建不成，五项 `ps_5_0` 子测试记 SKIP。
- `sm5_eval` 在被测与 WARP 两边各建一次 4 倍多重采样 `R32G32B32A32_FLOAT` 渲染目标：任一侧建不成，这一项记 SKIP，细节写哪一侧与返回码。本项目设备现在不支持这个格式的多重采样（电脑实测 `E_INVALIDARG`，`0x80070057`）。
- `sm5_iface` 的负载先只运行被测侧，两类 SKIP 分开写。负载没有启动（类链接、带接口的着色器或画建不起来）时，细节带阶段名与 HRESULT。负载运行完但两幅目标都停在清屏色时，说明 PS 没绑上（`PsSetShaderWithIfaces` 未生效或槽 14 的布局不符），记 SKIP 并写细节，绑定与布局的排查看用户态驱动的日志。
- 设备没建成时，六项连同三项 smoke 一起记 SKIP（`no device`）。

`sm5_call` 的 `[call]` 属性：本机 fxc（10.0.26100.0）只给 `warning X3554: unknown attribute call` 并把它内联，编出来的是两条分支各自的 `ret`，没有 `call`/`callc`。探针按实际编出的分支负载运行，并在标准输出打一行 NOTE 说明。带真 `call`/`callc` 的形状由着色器单测的手写 token 流核（见[测试基座与语料](../../sm5/test-corpus/README.md)）。

## 实测基线

电脑上（Windows 10.0.26100，WARP、NVIDIA GeForce RTX 4070 SUPER 与 Intel(R) UHD Graphics 770）：

- `fl11probe -warp -sm5`：六项全 PASS，`RESULT pass=8 fail=0 skip=0 exit=0 fl=11_0`。
- 硬件上 `fl11probe -luid 0:0x140fe -sm5`（NVIDIA）与 `-luid 0:0x1532b -sm5`（Intel）：两次都是 `pass=8 fail=0 skip=0 exit=0 fl=11_0`；`sm5_eval` 的部分覆盖像素两次都是 0（硬件把大三角盖满视口，没有 WARP 那样的内部边）。
- `fl11probe -warp`（缺省三项 smoke）仍是 `pass=5 fail=0`；`fl11probe -warp -cs -uav` 是 `pass=21 fail=0`；`fl11probe -warp -cs -uav -sm5` 是 `pass=27 fail=0 skip=0`。
- x86 版 `fl11probe -warp -sm5` 同上；arm64 版只编译（本机不是 ARM64，上板运行）。

本项目的设备在电脑上（x64 用户态驱动 DLL 经软件屏，进程设 `RK_UMD_FL11=1`，`-swdll`）的现状：

| 项 | 现状 |
|---|---|
| `sm5_bits` | PASS：2048 个字与 WARP、CPU 期望逐位相同，含 `msad4` 的四个分量 |
| `sm5_deriv` | PASS |
| `sm5_eval` | SKIP：本项目设备无法创建 4 倍多重采样 `R32G32B32A32_FLOAT` 渲染目标（`hr=0x80070057`） |
| `sm5_gather` | FAIL：(0,0) 排序后第 3 个元素本项目 1、WARP 0。这是软件屏的限制：软件屏用 `tgsi_exec` 直接执行前端发出的 TGSI，不认比较形式 gather 的载体（带阴影目标的 `SAMPLE_C`），按普通比较采样给出 (比较结果, 比较结果, 比较结果, 1)，且寄存器偏移只取 2x2 像素组第 0 个像素的值。开发板经过 `tgsi_to_nir` 与 panfrost，不受这条限制。原因见[采样、导数与插值的设计](../../sm5/sample-eval/design.md)的"四点收集与缓冲尺寸"一节 |
| `sm5_iface` | PASS：`CRed`、`CGreen` 两个类实例各画一次，两张 64x64 与 WARP 逐位相同 |
| `sm5_call` | PASS：两半各 64x64 与 WARP、CPU 期望逐位相同 |

开发板上（ARM64 用户态驱动，panfrost）三项的结果取决于两处翻译：

- `sm5_bits` 的 `msad4` 依赖 `msad` 按字节码的逐分量语义翻译，见[位运算与类型转换的设计](../../sm5/bits/design.md)。
- `sm5_call` 的 x 分量（`SV_Position.x * 2`）与 `sm5_gather` 的坐标（`SV_Position.xy / 64`）依赖片元位置的像素中心：panfrost 只原生给整数像素坐标，差的 0.5 由 `tgsi_to_nir` 补，见[TGSI 到 NIR 的补充的设计](../../sm5/t2n/design.md)的"插值、覆盖输入与属性"一节。

开发板上的运行条件：给探针进程设 `RK_UMD_ALLOW=fl11probe.exe` 与 `RK_UMD_FL11=1`（规则见[功能等级上报](../../feature-level/reporting/README.md)），判 `RESULT` 行 `fail=0` 且 `fl=11_0`。每个驱动包的结果记在 [testing.md](testing.md) 的验证记录。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/fl11probe/fl11probe.c` | `-sm5` 八份 HLSL 源码（宏）、位运算与半精度的 CPU 期望、建资源与画全屏三角的负载、比较与多重集合比、六项判据；入口 `t_sm5_all`，整组与分阶段的 SKIP 探测也在其中 |
| `mesa/tests/build-tests.ps1` | 三架构编译；x86 白名单里有 fl11probe |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
