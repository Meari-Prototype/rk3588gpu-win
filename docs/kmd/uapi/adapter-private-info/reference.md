# 适配器私有信息的接口

- 文档号：`KMD-UAPI-APRIV`。

本文件写 `QueryAdapterInfo` 类型 0 的请求与应答字段、子类型、返回码、日志行和计数。布局理由与校验顺序见 [design.md](design.md)。

## 请求与应答

DDI 是 `DxgkDdiQueryAdapterInfo`，`Type` 为 `KMTQAITYPE_UMDRIVERPRIVATE`（0）`[SDK: d3dkmddi.h:3696-3705]`。请求头 `RKG_QAI_PRIV_HDR` 20 字节：

| 偏移 | 类型 | 字段 | 谁填 | 含义 |
|---|---|---|---|---|
| 0 | `uint32` | `Magic` | 双方 | `RKG_QAI_PRIV_MAGIC` = `'QKGR'` = `0x514B4752` |
| 4 | `uint16` | `Version` | 双方 | 1；不等即拒绝 |
| 6 | `uint16` | `Type` | 请求方填，驱动回显 | 子类型 `RKG_QAI_*` |
| 8 | `uint32` | `QueryType` | 请求方填，驱动回显 | 仅 `Type` = 3 时有效 |
| 12 | `uint32` | `PayloadSize` | 驱动填 | 头之后实际写出的字节数 |
| 16 | `uint32` | `Reserved` | 请求方 | 驱动不读、不校验，写 0 |

- 魔数与头大小在编译期核过：`sizeof(RKG_QAI_PRIV_HDR) == 20`、`RKG_QAI_PRIV_MAGIC == 0x514B4752`。
- 载荷从偏移 20 起，长度 = `PayloadSize`；驱动按子类型结构大小校验空间，不够回 `STATUS_BUFFER_TOO_SMALL`。`VERSION` 另有长度协商，见下面一节。
- 工具、kmod 与 D3D 用户态驱动用 256 字节缓冲，够装 20 + 176；D3D9 用户态驱动取 LUID 时用 196 字节（20 + 176）；D3D12 用户态驱动用 188 字节（20 + 168），读到硬件事实为止。

## 子类型

| `Type` | 名称 | 载荷 | 大小 |
|---|---|---|---|
| 1 | `RKG_QAI_VERSION` | `struct rkgpu_qai_version`（`RKG_QAI_VERSION_OUT`）：`struct rkgpu_version` 加 `struct rkgpu_adapter_hw` 加适配器 LUID | 176；载荷空间不足时 168 或 152 |
| 2 | `RKG_QAI_DEVICE_INFO` | `struct rkgpu_device_info` | 176 |
| 3 | `RKG_QAI_DEV_QUERY` | 下表四种结构之一 | 4～112 |

载荷全部由驱动写，用户态只读：驱动先整体清零，再逐字段填。

`VERSION` 的载荷前 152 字节是 `struct rkgpu_version`，由 `RkgIo_VERSION` 整体填。字段逐项与取值见[渲染类 Escape 的 0xC40 VERSION](../render-escapes/reference.md#0xC40%20VERSION)，本模块不重复。其后 16 字节是适配器的硬件事实 `struct rkgpu_adapter_hw`（`driver/rk3588gpu_uapi.h` 第 5 节），由 `driver/qai.c` 的 `RkgQaiAdapterHw` 填，用户态在打开适配器时不建设备就能读到：

| 字段 | 应答缓冲偏移 | 载荷偏移 | 宽度 | 取值来源 |
|---|---|---|---|---|
| `gpu_id` | 172 | 152 | 4 | `GPU_ID` 寄存器原值：引擎启动过时取引擎读的 `GPU_INFO.gpu_id`（与 `DEV_QUERY` 的 `gpu_info.gpu_id` 同值），否则取启动设备上电时读的值（`Dev->GpuId`）。架构号在第 28～31 位 |
| `flags` | 176 | 156 | 4 | `RKGPU_ADAPTER_HW_F_VALID`（0x1）= `gpu_id` 与 `shader_present` 是从硬件读到的值；读到的 `GPU_ID` 为 0 或全 1（设备尚未启动）时不置，这两个字段为 0。`RKGPU_ADAPTER_HW_F_LUID`（0x2）= 下面两个 LUID 字段是系统在 `StartDevice` 给的值。`RKGPU_ADAPTER_HW_F_AFBC_KNOWN`（0x4）= 驱动报告了下一位；没有它时用户态按原来的缺省处理。`RKGPU_ADAPTER_HW_F_AFBC_SCANOUT`（0x8）= 每个口的桌面窗口都是 Cluster 窗口，dwm 主表面可以按 AFBC 建（置位条件见下一节）。`RKGPU_ADAPTER_HW_F_AFBC_OVL_KNOWN`（0x10）= 驱动报告了下一位与两个字段；没有它时用户态对所有可显示资源按 `AFBC_SCANOUT` 判。`RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT`（0x20）= 每个有叠加池的口，池的第一层叠加窗口都是 Cluster 窗口（没有池的口不设条件；池按窗口布局算、不看当前拓扑），应用的可显示缓冲可以按 AFBC 建。有 `OVL_KNOWN` 没有 `OVL_SCANOUT` 时 bit 7..6（`RKGPU_ADAPTER_HW_AFBC_OVL_PORT_*`）是第一个不满足的口号，bit 11..8（`RKGPU_ADAPTER_HW_AFBC_OVL_WIN_*`）是它的第一层叠加窗口编号（`RKG_DISP_WIN_*`）；其余情况两个字段为 0、不读 |
| `shader_present` | 180 | 160 | 8 | 着色核掩码 `SHADER_PRESENT`：引擎的 `GPU_INFO.shader_present`，否则启动设备上电时读的 `Dev->ShaderPresent`。本板是 `0x50005`（4 个核，开发板实测，与 `driver/regs.h` 的 `GPU_EXPECT_SHADER_PRESENT` 相同） |
| `luid_low` | 188 | 168 | 4 | 适配器 LUID 的 `LowPart`：`DXGK_START_INFO.AdapterLuid` `[SDK: dispmprt.h:1842]`，`StartDevice` 之前为 0 |
| `luid_high` | 192 | 172 | 4 | 适配器 LUID 的 `HighPart` |

D3D9 用户态驱动的适配器回调只有 `pfnQueryAdapterInfoCb`、`pfnGetMultisampleMethodListCb` 与 `pfnQueryAdapterInfoCb2`，`D3DDDICB_QUERYADAPTERINFO` 只带私有数据缓冲 `[SDK: d3dumddi.h:3399-3419、4633-4639]`，没有一条能取得适配器 LUID；LUID 因此放进这条私有应答。

长度协商（`driver/rk3588gpu_wddm.h` 第 7 节的 `RkgpuQaiVersionBytes`）：

| 调用方给的载荷空间（输出缓冲减 20） | 驱动写出 | `PayloadSize` |
|---|---|---|
| 不小于 176 | 整个 `struct rkgpu_qai_version` | 176 |
| 不小于 168、小于 176 | 写到 `struct rkgpu_adapter_hw` 为止 | 168 |
| 不小于 152、小于 168 | 只写 `struct rkgpu_version` | 152 |
| 小于 152 | 不写，返回 `STATUS_BUFFER_TOO_SMALL` | — |

用户态读硬件事实的办法：输出缓冲至少 188 字节（20 + 168），清零后查询；应答头魔数是 `'QKGR'`、`PayloadSize` 不小于 168、`flags` 带 `RKGPU_ADAPTER_HW_F_VALID` 时，从偏移 172 按字节拷出 `struct rkgpu_adapter_hw`（`shader_present` 在 180，不按 8 对齐）。`PayloadSize` 是 152 表示驱动或缓冲是旧的一种，按"没有硬件事实"处理。只认 152 字节的旧用户态（给 172 字节缓冲、核对 `PayloadSize == 152`）照旧得到 152 字节，不受影响。

用户态读适配器 LUID 的办法：输出缓冲至少 196 字节（20 + 176）；`PayloadSize` 不小于 176、`flags` 带 `RKGPU_ADAPTER_HW_F_LUID` 时，从偏移 188 按字节拷出 `luid_low`、从 192 拷出 `luid_high`。`PayloadSize` 是 168 表示驱动是没有 LUID 的旧一种。

用户态读 AFBC 扫描能力的办法：与 LUID 同一次应答，`PayloadSize` 不小于 168、`flags` 带 `RKGPU_ADAPTER_HW_F_AFBC_KNOWN` 时按 `RKGPU_ADAPTER_HW_F_AFBC_SCANOUT` 判。没有 `KNOWN` 位（旧驱动，`flags` 只有 0x1、0x2）或载荷不足 168 时按内核没有报告处理，用户态保持原来的缺省。D3D10/D3D11 用户态驱动在打开适配器时发这一次查询（`Adapter.cpp` 的 `AdapterQueryAfbcScanout`），建资源时按它与环境变量合判（`UmdPolicy.h` 的 `AfbcPrimaryWanted`）；D3D9 前端打开适配器时取的是同一份应答，但它的呈现分配恒按线性建，不用这两位。

- `desc` 的实际字符串是 `"RK3588 GPU, rk3588gpu.sys (WDDM 3.0)"`：中间的 WDDM 名按编译的 DDI 级别取 `ddilevel.h` 的表（2.7/2.9/3.0/3.1/3.2），缺省级别 30 报 `3.0`；共享头里该字段的注释写 `(KMDF)`，用户态按驱动填写的值处理，不看注释。只计算变体的同一字符串末尾多 `MCDM`。
- 同一 `struct rkgpu_version` 经 Escape `0xC40` 报出，与这条应答的前 152 字节相同；Escape 不带硬件事实（码表的入出参大小是 152）。
- `struct rkgpu_version` 的 `caps` 第 5 位 `RKGPU_CAP_HISTORY_BUFFER`（`1ull << 5`）：历史缓冲的分配、类型 10 报精度 64 与 `DxgkDdiFormatHistoryBuffer` 三项都实做时恒置，与系统特性无关。用户态在打开适配器读到这一位后才建带时间标记的命令列表的历史缓冲；没有这一位的旧内核按改动前处理。规则见[历史缓冲的布局与分配](../../diagnostics/perf-data/reference.md)。
- `struct rkgpu_version` 的 `caps` 在 3.0 档起另按 `StartDevice` 查询系统的结果置两位：`RKGPU_CAP_KMD_CPU_EVENT`（bit 6）与 `RKGPU_CAP_SHARE_BACKING_STORE`（bit 7），分别表示系统允许打开 `KMD_SIGNAL_CPU_EVENT`、`SHARE_BACKING_STORE_WITH_KMD` 两个特性。`StartDevice` 之前两位为 0；2.7 档没有对应的槽位、不查询，两位恒为 0。其余位仍为 0（驱动没有 syncobj，`VM_BIND_ASYNC`、`FLUSH_ID_PAGE`、`BO_WB_MMAP` 也不置）。

`DEVICE_INFO` 报引擎计数：硬件状态、引擎状态、`gpu_id`、CSG 槽总数与占用、用户地址空间总数与占用、渲染文件数（恒 0）、组数、VM 数、syncobj 数、映射数、BO 个数与字节数、提交与完成数、整卡复位次数、单引擎复位次数、最近一次复位的原因、看门狗周期、作业超时、孤儿映射数。字段逐个（偏移、宽度、来源）见[渲染类 Escape 的 0xC80](../render-escapes/reference.md#0xC80%20DEVICE_INFO)，本模块不重复。

`DEV_QUERY` 的四种查询：

| `QueryType` | 名称 | 输出大小 | 内容 |
|---|---|---|---|
| 0 | `GPU_INFO` | 112 | GPU 参数：产品号、版本、着色器与 tiler 掩码、纹理与线程特性等 |
| 1 | `CSIF_INFO` | 24 | CSG 与 CS 槽数、CS 寄存器数与其中未保留的数量、scoreboard 槽数 |
| 2 | `TIMESTAMP_INFO` | 24 | 时间戳频率、当前值、偏移 |
| 3 | `GROUP_PRIORITIES_INFO` | 4 | `allowed_mask` 恒为 `LOW` 与 `MEDIUM`（0x3），不报 `HIGH` 与 `REALTIME` |

- `QueryType` = 3 只报 `LOW` 与 `MEDIUM`：报 `HIGH` 会让未过特权门的进程也去请求 `HIGH`。
- 四种查询与 Escape `0xC00` 的同名查询数据相同，出口形态不同：这里平铺在载荷里，那边按请求内偏移写。

## 返回码

| 返回 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 正常应答 |
| `STATUS_INVALID_PARAMETER` | 魔数或版本不符；子类型不是 1、2、3；`QueryType` 不是 0～3 |
| `STATUS_BUFFER_TOO_SMALL` | 输出缓冲不足 20 字节；载荷空间不足该子类型大小 |
| `STATUS_DEVICE_NOT_READY` | `DEVICE_INFO` 或 `DEV_QUERY` 在启动设备之前，或引擎对象不存在 |
| `STATUS_INVALID_DEVICE_STATE` | `DEV_QUERY` 的引擎不是 `READY`（复位中、已丢失、已挂起） |

- 类型号既不是 0，也不是 `DRIVERCAPS`、`QUERYSEGMENT4` 等其余类型时，DDI 回 `STATUS_NOT_SUPPORTED`，并把类型号记进诊断未知表；这条路径归[适配器能力](../../lifecycle/adapter-caps/README.md)。
- 失败时输出缓冲保持 dxgkrnl 给的清零状态，不写半个应答头。

## 日志

| 日志 | 级别 | 含义 |
|---|---|---|
| `qai: type 0 (UMDRIVERPRIVATE) in %u out %u -> 0x%08x` | `I` | 每次调用一行，`in` 与 `out` 是 dxgkrnl 给的大小原值，末项是返回码 |
| `qai:   UMDRIVERPRIVATE sub-type %u (%s) query type %u, magic 0x%08x version %u, payload out %u bytes, started %u` | `I` | 请求带了头时的细节：子类型名、查询类型、魔数、版本、写出的载荷字节、设备是否已启动 |
| `qai:   UMDRIVERPRIVATE: no private header (input %p, %u bytes, need %u)` | `I` | 输入缓冲为空或不足 20 字节 |
| `qai:   UMDRIVERPRIVATE: no header from dxgkrnl (In %p %u bytes, Out zeroed): answering VERSION ...` | `I` | 无头且输出缓冲全零，按 `VERSION` 应答。WDDM 2.6 下这是常态 |
| `qai:   UMDRIVERPRIVATE: bad header magic 0x%08x version %u type %u (from %s; In %p %u bytes, Out %p %u bytes)` | `W` | 头不合法；`from` 说明头取自输入还是输出缓冲 |
| `qai: afbc scanout <0\|1>: port <n> desktop window <w> is <not >a cluster window; user mode creates the dwm primary surface <afbc\|linear>` | `I` | `VERSION` 一支判定的 dwm 主表面 AFBC 扫描能力（`RkgDispCalcAfbcScanout`）：答案、第一个不是 Cluster 窗口的口的口号与该口桌面窗口的记录值；答案与上一次不同才写一行 |
| `qai: afbc overlay scanout 0: port <n> overlay window <名字> (<编号>) is not a cluster window; user mode creates application displayable buffers linear (…)`；许可时 `qai: afbc overlay scanout 1: port 0 first overlay <名字>, port 1 first overlay <名字>: …` | `I` | `VERSION` 一支判定的应用缓冲 AFBC 许可（`RkgDispCalcAfbcOverlayScanout`，池取自 `RkgDispMpoPoolOverlay`）：不许可时写第一个不满足的口与它的第一层叠加窗口，许可时写两个口的第一层叠加窗口（没有池写 `none (no pool)`）；答案与上一次不同才写一行 |
| `ddi: QueryAdapterInfo -> 0x%08x (type %u %s, in %u out %u, started %u)` | `W` | 任何失败都会多一条，带类型名与大小 |

- 日志行级别固定，不随注册表开关变化；限频只用于类型 24、25、26。
- 系统带 `VirtualMachineData` 或 `SecureVirtualMachine` 查询时另记一行，每种类型只写第一次（`RkgQaiLogVirtual`）。

## 计数

| 计数 | 位置 | 含义 |
|---|---|---|
| `qai[0]` | `0xE01` 计数块的 QAI 表 | 类型 0 查询的次数 |
| DDI 计数 | 同一块的 DDI 表 | `QueryAdapterInfo` 入口被调次数 |

- 计数只在内存里，读出的办法见[诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md)。
- 本模块没有注册表开关。
