# 适配器私有信息的设计

- 文档号：`KMD-UAPI-APRIV`。

本文件写 `QueryAdapterInfo` 类型 0 的应答布局、版本怎样协商、无头时为什么回答 `VERSION`、校验顺序与设计选择。字段逐项与日志见 [reference.md](reference.md)。

## 应答布局

一次应答是一块连续内存：20 字节的头，紧跟载荷。

| 段 | 偏移 | 长度 | 谁写 |
|---|---|---|---|
| 头 `RKG_QAI_PRIV_HDR` | 0 | 20 | 驱动写（魔数、版本、子类型回显、查询类型回显、载荷长度） |
| 载荷 | 20 | 176、168 或 152 / 176 / 4～112 | 驱动写；长度由子类型决定，`VERSION` 另按载荷空间协商 |

- 载荷偏移是常量 `RKG_QAI_PRIV_PAYLOAD_OFFSET = 20`，并有编译期断言绑住。
- 不用“头 + 结构”的复合结构：`struct rkgpu_version` 里有 `uint64_t`，嵌套后载荷会因对齐落到偏移 24，用户态按 20 取会错位。
- `PayloadSize` 只报本次实际写出的字节数，不报缓冲剩余空间。

## 版本协商

- 只有一个版本：`RKG_QAI_PRIV_VERSION = 1`。驱动要求请求头里的版本与它相等，否则回 `STATUS_INVALID_PARAMETER`，并把实际看到的魔数、版本、子类型写进日志。
- 没有降级或向前兼容分支：不等就拒绝。用户态与驱动编译同一份共享头，版本不同说明用错了头。
- 应答头的版本恒写 1，与请求头的版本无关：请求头版本不合法时不会走到写应答。
- 共享头里的 `RKGPU_WDDM_ABI_VERSION`（当前 5）只约束 Escape 信封，不参与这条应答。
- 载荷里的版本信息是另一回事：`struct rkgpu_version` 报 panthor 接口号与 uapi ABI 号，与本头版本无关。
- `VERSION` 的载荷按长度扩展，不升头版本：驱动看调用方给的载荷空间，放得下 176 字节就回整个 `struct rkgpu_qai_version`（多出 GPU 号、核掩码、有效标志与适配器 LUID），放得下 168 字节就回到核掩码为止，再放不下就回原来的 152 字节；读方按 `PayloadSize` 判断有没有扩展的字段。理由：系统对这条应答的大小不做固定的校验——dxgkrnl 只把调用方给的缓冲大小交给驱动（`OutputDataSize`），成功后按原大小拷回 `[推断]`；而现有的 D3D12 用户态驱动给 172 字节缓冲并核对 `PayloadSize == 152`，若一律回 168 字节它会得到 `STATUS_BUFFER_TOO_SMALL`。按空间协商对两种用户态都成立，头版本不变也不让旧用户态走"版本不等即拒绝"。

## 请求头从哪来

驱动按下面的顺序取请求头（`RkgQaiUmdPrivate`）：

1. 输出缓冲不足 20 字节时回 `STATUS_BUFFER_TOO_SMALL`，直接返回。
2. 输入数据非空且长度不小于 20 字节时，用输入缓冲的头。
3. 否则把输出缓冲的前 20 字节当头拷贝出来（输出缓冲是 dxgkrnl 给的清零内核缓冲）。
4. 这一份头若全零，按无头处理：填一个 `Type = VERSION` 的头，记一行 `I` 日志，继续回答。

第 3、4 步存在的原因是 dxgkrnl 在本类型下不把用户态的输入传进来，见 [dxgkrnl 的能力查询约束](../../../external/dxgkrnl/adapter-startup.md#能力查询的其它约束)。因此输出缓冲里已有非零数据时按“头不合法”拒绝，而不是硬回答 `VERSION`。

## 校验顺序与就绪门槛

| 顺序 | 条件 | 返回 |
|---|---|---|
| 1 | 输出缓冲不足 20 字节 | `STATUS_BUFFER_TOO_SMALL` |
| 2 | 魔数或版本不符 | `STATUS_INVALID_PARAMETER`，记 `W` 行 |
| 3 | 子类型为 `DEVICE_INFO` 或 `DEV_QUERY`，且设备未启动或引擎对象不存在 | `STATUS_DEVICE_NOT_READY` |
| 4 | 子类型为 `DEV_QUERY`，且查询类型不是 0～3 | `STATUS_INVALID_PARAMETER` |
| 5 | 载荷空间不足该子类型的结构大小 | `STATUS_BUFFER_TOO_SMALL` |
| 6 | 子类型为 `DEV_QUERY`，且引擎不是 `READY` | `STATUS_INVALID_DEVICE_STATE` |
| 7 | 子类型不是 1、2、3 | `STATUS_INVALID_PARAMETER` |

- `VERSION` 不访问硬件，启动设备之前也能回答，这是适配器识别的必要前提：枚举发生在设备启动之前。
- 顺序 3 在 5 之前：`DEVICE_INFO`、`DEV_QUERY` 先判引擎是否就绪，再判载荷空间——就绪问题不会因为缓冲大小被掩盖。
- 顺序 4 在 5、6 之前：`DEV_QUERY` 先核查询类型，再核载荷空间与引擎状态（`RkgEngineQueryInfo`）。
- 失败时不写应答头，输出缓冲保持 dxgkrnl 给的清零状态。
- `VERSION` 一支里的 AFBC 两位（`RKGPU_ADAPTER_HW_F_AFBC_KNOWN`、`RKGPU_ADAPTER_HW_F_AFBC_SCANOUT`）在设备已启动且显示上下文存在时置 `KNOWN`：两位的含义是"每个口的桌面窗口都是 Cluster 窗口"（判定是 `dispout_calc.c` 的纯函数 `RkgDispCalcAfbcScanout`，与 10 位源模式的门控同一个 Cluster 判定），窗口记录在建立显示上下文时定值、第一个口的换窗在 `StartDevice` 里完成，早于它用户态还没有可判的记录。载荷空间不足 168（`hw` 不出缓冲）时答案仍然计算、日志仍然写，只有应答里没有这两位。答案与上一次不同才写一行 `qai: afbc scanout …`（不同才写，防重复）。

## 谁填谁读

| 参与者 | 做什么 |
|---|---|
| 用户态驱动、工具 | 申请缓冲（工具与 mesa 都是 256 字节），在自己的缓冲里只填 `Magic`、`Version`、`Type`，`QueryType` 留 0；dxgkrnl 在 WDDM 2.6 下不转交这些字段 |
| dxgkrnl | 分配并清零内核输出缓冲，调用 DDI，成功后把缓冲拷回用户态；不解释内容 |
| 驱动 | 取头、查子类型、调载荷生产函数、写应答头；只读自己的状态，不改任何全局量 |
| 用户态驱动（识别） | 只核应答头的魔数，不看载荷；识别失败就换下一个适配器 |

## 载荷从哪来

| 子类型 | 载荷 | 大小 | 生产者 | 就绪门槛 |
|---|---|---|---|---|
| `VERSION` | `struct rkgpu_qai_version`（载荷空间不足时只回前 168 或 152 字节） | 176、168 或 152 | `RkgIo_VERSION` 加 `RkgQaiAdapterHw` 加 `Dev->AdapterLuid` 加 `RkgDispCalcAfbcScanout` | 无；启动设备之前硬件事实不带有效标志，LUID 不带 `RKGPU_ADAPTER_HW_F_LUID`，AFBC 两位不带 `RKGPU_ADAPTER_HW_F_AFBC_KNOWN` |
| `DEVICE_INFO` | `struct rkgpu_device_info` | 176 | `RkgIo_DEVICE_INFO` | 引擎对象非空 |
| `DEV_QUERY` | 四种查询结构之一 | 112 / 24 / 24 / 4 | `RkgEngineQueryInfo` | 引擎 `READY` |

- `0xC40`、`0xC80` 直接复用 `RkgIo_VERSION`、`RkgIo_DEVICE_INFO`；`0xC00` 的 `RkgIo_PANTHOR_DEV_QUERY` 只做请求内的拷入拷出，应答内容同样由 `RkgEngineQueryInfo` 给出，两条通道字节一致。
- `DEV_QUERY` 的四种查询与 `0xC00` 的四种相同，出口形态不同：这里把结构平铺在载荷里，Escape 那版按请求内偏移写。

## 并发与 IRQL

- DDI 在 PASSIVE 调用 `[SDK: d3dkmddi.h:3696-3705]`。
- 每次调用把请求头拷贝到栈上，不保留用户态指针；载荷直接写进调用者给的输出缓冲，调用期间不释放。
- 计数用 `Interlocked` 累加，与其他 DDI 计数同一套机制。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 定长 20 字节头，载荷紧跟 | 用户态一次拷贝就能按常量偏移取载荷 | 用“头 + 结构”的复合结构（载荷会落到 24） | 代码 |
| 魔数加版本都要相等才认 | 别的适配器也返回成功并清零缓冲，只看返回码会把它们识别成本驱动 | 只核 `NTSTATUS` | 代码 |
| 无头时回答 `VERSION` | WDDM 2.6 下本类型是纯输出，硬要头会让识别永远失败 | 无头即拒绝 | 维护者决定 |
| 子类型查询改经 Escape | 纯输出的通道无法按子类型提问；Escape 能带输入且能回大数据 | 继续用类型 2、3 走 `QueryAdapterInfo` | 维护者决定 |
| 适配器 LUID 接在硬件事实之后，同样按载荷空间协商长度 | D3D9 用户态驱动的适配器回调给不出 LUID，打开适配器时只有这条查询可用；只认 168 的旧读者照旧得到 168 | 由用户态按适配器名枚举去找（板上同时有虚拟显示器与基本显示适配器，会取错） | `[SDK: d3dumddi.h:3399-3419、4633-4639]` |
| GPU 号与核掩码放在 `VERSION` 载荷末尾，按载荷空间协商长度 | 打开适配器时只有这一条查询可用（不建设备、不发 Escape）；旧用户态给的空间只够 152，照旧得到 152 | 把字段加进 `struct rkgpu_version`（会改 Escape `0xC40` 的入出参大小）；一律回 168（旧的 D3D12 用户态驱动读失败）；升头版本（旧用户态全部拒绝） | 代码 |
| 头里留 `QueryType` 与 `Reserved` | 与 Escape 版头字段对齐，加子类型不用改布局 | 只放 `Type` | 代码 |
