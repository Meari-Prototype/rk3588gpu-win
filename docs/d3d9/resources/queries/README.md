---
id: D9-RES-QRY
title: 查询
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Query.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Query.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Query_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
---
# 查询

D3D9 的事件、遮挡与时间戳查询，翻成 gallium 查询由 GPU 计数或栅栏给出结果。支持的类型是五类：事件、遮挡、时间戳、时间戳间断、时间戳频率；其余类型 `pfnCreateQuery` 回 `E_NOTIMPL` 并记一次原因。

## 职责

- 负责：`pfnCreateQuery`、`pfnIssueQuery`、`pfnGetQueryData`、`pfnDestroyQuery` 的查询对象管理、向 GPU 提交与数据读回；能力表里放行的查询类型清单。
- 不负责：渲染目标读回（探针比对用的读回经 `pfnBlt`），归[位块传输与填充](../blt/README.md)（`D9-RES-BLT`）。

## 机制

| D3D9 查询 | gallium 查询 | 怎么实现 | 结果 | 代码 |
|---|---|---|---|---|
| `EVENT` | `PIPE_QUERY_GPU_FINISHED` | `IssueQuery(End)` 时 `pipe->flush` 带 `PIPE_FLUSH_ASYNC` 拿栅栏，存进查询对象 | `GetQueryData` 用 0 超时轮询栅栏，完成回 `TRUE`。不阻塞 | `D3D9Query.cpp` |
| `OCCLUSION` | `PIPE_QUERY_OCCLUSION_COUNTER` | 硬件遮挡计数通道，`D3DISSUE_BEGIN`/`D3DISSUE_END` 围出统计段 | 通过深度测试的采样数，按 `DWORD` 收（超过 32 位截断） | `D3D9Query.cpp`、panfrost |
| `TIMESTAMP` | `PIPE_QUERY_TIMESTAMP` | `IssueQuery(End)` 后 GPU 写一次时间戳（panfrost 换算成纳秒） | `UINT64` 时间戳 | `D3D9Query.cpp`、panfrost |
| `TIMESTAMPDISJOINT` | `PIPE_QUERY_TIMESTAMP_DISJOINT` | 同一条时间戳间断查询 | 不连续位，`BOOL`。panfrost 没有跳变检测来源，恒回假 | `D3D9Query.cpp` |
| `TIMESTAMPFREQ` | `PIPE_QUERY_TIMESTAMP_DISJOINT` | 复用同一种 gallium 查询，只用它判完成；频率不取它的频率字段 | 每秒计数，`UINT64`，恒回每秒 10 亿：gallium 规定 `PIPE_QUERY_TIMESTAMP` 的单位是纳秒，频率与 `TIMESTAMP` 同一单位。不连续查询的频率字段各驱动口径不一，不用 | `D3D9Query.cpp`；出参写法在 `D3D9Query.h` 的 `WriteQueryResult` |

- 类型翻译、哪种类型吃 `D3DISSUE_BEGIN`、结果布局字节数是纯判定（`D3D9Query.h`），单测逐值核对（`D3D9Query_test.cpp`）。机制与 D3D10/11 前端的查询模块同款（`d3d10umd/Query.cpp`，对照 [D3D 查询](../../../d3d-umd/pipeline/queries/README.md)的说明；注意那边 `TIMESTAMPDISJOINT` 是 D3D10 的"频率＋不连续"结构，D3D9 的频率走单独的 `TIMESTAMPFREQ` 类型）。
- 出参只写结果布局的字节数（事件、遮挡、不连续位 4 字节，时间戳与频率 8 字节），出参以外的字节不访问。
- 程序要先对 `TIMESTAMPFREQ` 发 `D3DISSUE_END` 再取结果。没发过时运行时的 `GetData` 不调驱动就回 `S_OK`，出参不写（电脑上截运行时与驱动之间的调用实测：只有 `CreateQuery`，没有 `IssueQuery`、`GetQueryData`）。
- `GetQueryData` 不阻塞：查询结果未写完时回 `S_FALSE`，此时不写 `pData`。应用再轮询，写完后回 `S_OK` 并给出结果。没发过 `D3DISSUE_END` 的事件查询、以及 gallium 句柄没建出来的查询，按已完成处理回 `S_OK`（后者的原因见"日志"）。`pData` 为空时只判完成（运行时的探测用法）。
- DDI 的取结果入口不带 flush 标志（`D3DDDIARG_GETQUERYDATA` 只有句柄与指针）：API 层 `D3DGETDATA_FLUSH` 由运行时处理，驱动侧只轮询不提交命令。
- 查询对象经 `D3D9CreateObject` 的 payload 存 gallium 句柄与栅栏（`D3D9Private.h` 的 `D3D9QueryData`）。
- 事件查询完成判定靠栅栏：panfrost 对 `PIPE_QUERY_GPU_FINISHED` 是空操作，不接栅栏的话每次取结果都恒"已完成"，与 D3D10/11 前端同一个坑。

## 能力表

`pfnGetCaps` 的 `D3DDDICAPS_GETD3DQUERYCOUNT`/`GETD3DQUERYDATA` 回五类：`EVENT`、`OCCLUSION`、`TIMESTAMP`、`TIMESTAMPDISJOINT`、`TIMESTAMPFREQ`（`D3D9Caps.h` 的 `QUERY_TYPES`）。能力表决定运行时放行程序建哪些查询；其余 SDK 类型（`VCACHE`、`RESOURCEMANAGER`、`VERTEXSTATS`、`DDISTATS`、六种计时、D3D9Ex 的 `MEMORYPRESSURE`、设备相关计数器）不列，程序建时回 `E_NOTIMPL`。

| 项 | 取值 | 依据 |
|---|---|---|
| 类型值 | `D3DDDIQUERYTYPE` 的 8～12，与 API 的 `D3DQUERYTYPE` 同值 | [SDK: um/d3dumddi.h:825-829]、[SDK: shared/d3d9types.h:1872-1876] |
| 出参宽度 | 每项 4 字节（枚举），五项共 20 字节；开发板实测运行时给 `GETD3DQUERYDATA` 的出参正是 20 字节 | `D3D9Adapter.cpp` 的 `static_assert(sizeof(D3DDDIQUERYTYPE) == sizeof(unsigned))` |
| 运行时接不接受 | 电脑实测 WARP（x64 `d3d10warp.dll` 10.0.26100.9711）在 0x4002 档报的也是这五种。反汇编查到的运行时停用 HAL 的规则都针对格式表与 `D3DCAPS9`，`d3d9.dll` 里停用驱动或 HAL 的调试串也没有查询类型一项，没有逐个读调试串以外的校验代码 [推断] | [能力与格式表](../../loading/caps/README.md#运行时的整表校验) |

板上排查运行时停用 HAL 时，退回开关 `RK_UMD_D3D9_CAPS_R1=query` 让能力表只报 `EVENT`、`OCCLUSION` 两种（查询对象的实现不变，程序建时间戳查询会被运行时拒绝），用法见[能力与格式表](../../loading/caps/README.md#退回开关%20RK_UMD_D3D9_CAPS_R1)。

## 日志

| 日志（原文） | 含义 | 代码 |
|---|---|---|
| `CreateQuery unsupported query type owner=d3d9-device type=<名> value=<取值> -> E_NOTIMPL` | 不支持的查询类型，只记第一次 | `D3D9Query.cpp` |
| `CreateQuery out of memory type=<名>` / `CreateQuery pipe create failed type=<名>` | 查询对象或 gallium 查询无法创建来 | `D3D9Query.cpp` |
| `GetQueryData without pipe query owner=d3d9-device type=<名> reason=query-object-not-created` | 句柄没建出来（建查询时上下文缺席或分配失败），按已完成回 0，只记第一次 | `D3D9Query.cpp` |
| `d3d9ddi: GetQueryData TIMESTAMPFREQ owner=d3d9-device freq=1000000000 bytes=8 unit=ns pipe_frequency=… pipe_disjoint=…` | 第一次回时间戳频率，`pipe_frequency` 是 gallium 不连续查询自报的频率，只作对照 | `D3D9Query.cpp` |

每次进出仍有 `d3d9ddi: CreateQuery/IssueQuery/GetQueryData` 的 Trace 行（详细开关打开才输出）。

## 验证状态

- 本机单测：`D3D9Query_test.cpp`（纯判定逐值，含枚举外取值；出参按字节核写入宽度与取值，未写的字节按开发板实测的未写形态 0xdd 填充）。
- 探针 `-query`（事件完成、已知三角形的遮挡计数、时间戳递增与频率）见 [d3d9probe](../../testing/d3d9probe/README.md)：电脑 `-warp` 为 `RESULT pass=12 fail=0`，缺省模式（NVIDIA）为 `RESULT pass=10 fail=0`，两者 `q_ts_freq` 都读到 `freq=100000000`。开发板上探针的设备落在本驱动上时才有本驱动的实收值；设备建在 0 号适配器的 WARP 上时 `q_ts_freq` 读到 0xdddddddddddddddd（开发板实测）。
- 开发板实测：探针 `-query` 的设备建在本驱动上，三个架构 `RESULT pass=10 fail=0`（六个查询建成且结果布局字节数对、事件 5 秒内完成、遮挡计数与视口外计数）；结果布局的口径标注见 `D3D9Query.h`（`TIMESTAMPDISJOINT` 回 `BOOL` 是[推断]，本机 SDK 头只有 issue 标志注释）。
- 时间戳的间隔计算：gallium 结果已是纳秒、频率恒每秒 10 亿，两者相除得秒（panfrost 的口径，见 [D3D 查询的排障表](../../../d3d-umd/pipeline/queries/README.md)）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Query.cpp` | 四个查询入口与类型名 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Query.h` | 类型翻译、issue 标志、结果布局的纯判定（单测同源） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Query_test.cpp` | 纯判定的 PC 单测 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h` | 查询对象的 gallium 私有数据 `D3D9QueryData` 与入口声明 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h` | 能力表的查询类型清单 `QUERY_TYPES`（`D3D9Adapter.cpp` 的 `D3D9GetCaps` 应答） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

只有本文件。
