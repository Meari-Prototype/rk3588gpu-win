---
id: KMD-UAPI-APRIV
title: 适配器私有信息
paths:
  - driver/qai.c
  - driver/rk3588gpu_wddm.h
  - driver/engine.c
  - driver/rk3588gpu_uapi.h
  - tools/kmtprobe.c
  - tools/gpudiag.ps1
  - tools/install-gpu.ps1
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
---
# 适配器私有信息

本模块应答 `QueryAdapterInfo` 的类型 0（`KMTQAITYPE_UMDRIVERPRIVATE`）。用户态驱动和工具靠这条应答识别适配器归本驱动，并取驱动版本、适配器的 GPU 号与着色核掩码（打开适配器时不建设备就能读到）与引擎计数。应答是 20 字节的头加紧跟的载荷。

## 职责

- 定义头 `RKG_QAI_PRIV_HDR`：魔数 `'QKGR'`、版本、子类型、查询类型、载荷长度、保留字段。头固定 20 字节（`driver/rk3588gpu_wddm.h` 第 7 节）。
- 应答三个子类型：`VERSION`（1，176 字节的 `struct rkgpu_qai_version`：`struct rkgpu_version` 加 GPU 号、核掩码与适配器 LUID；载荷空间不足时只回前 168 或 152 字节）、`DEVICE_INFO`（2，176 字节的 `struct rkgpu_device_info`）、`DEV_QUERY`（3，四种查询之一）（`RkgQaiUmdPrivate`）。
- 提供适配器识别：用户态只核应答头的魔数（`kmtprobe` 另核版本与载荷），对上了才把这个适配器交给本驱动（`pan_wddm_kmod.c`、`tools/kmtprobe.c`）。
- 校验请求头，不合法时回状态码，不写半个应答。
- 每次调用记一行日志，并把类型号计入 `0xE01` 计数块的 `qai[0]`。
- 载荷生产函数：`RkgIo_VERSION`、`RkgIo_DEVICE_INFO` 由 Escape `0xC40`、`0xC80` 直接复用；`0xC00`（`RkgIo_PANTHOR_DEV_QUERY`）只做请求内的拷入拷出，内容取自同一个 `RkgEngineQueryInfo`，数据源与结构相同、字节一致。

## 边界

- 其余 `QueryAdapterInfo` 类型（`DRIVERCAPS`、`QUERYSEGMENT4`、`GPUMMUCAPS`、`PAGETABLELEVELDESC` 等）的应答归[适配器能力](../../lifecycle/adapter-caps/README.md)。
- 内存段、页表与分配规则见[内存管理](../../memory/README.md)；本模块只管这条私有信息的格式。段号与页表层级由 `QUERYSEGMENT4`、`PAGETABLELEVELDESC` 回答，不在这里。
- 同样四类数据还有一条 Escape 路：`0xC40 VERSION`、`0xC80 DEVICE_INFO`、`0xC00 DEV_QUERY`，出口在[渲染类 Escape](../render-escapes/README.md)。用户态实际经 Escape 取这些数据，`QueryAdapterInfo` 这条只用于识别适配器。
- 类型号被计入计数表之后怎样读出（`0xE01` 块、各工具）归[诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md)。
- 未知类型号进诊断未知表的行为不在这里，属同一张 `QueryAdapterInfo` 分发表，写法见 [reference.md](reference.md#日志)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/qai.c` | `RkgQaiUmdPrivate`（应答主体）、`RkgQaiAdapterHw`（GPU 号与核掩码）、`RkgQaiPrivTypeName`、`RkgQaiTypeName`、`RkgQaiLogCall`、`RkgDxgkQueryAdapterInfo` 的类型分发表 |
| `driver/rk3588gpu_wddm.h` 第 7 节 | 头 `RKG_QAI_PRIV_HDR`、魔数、版本、子类型号、载荷偏移，以及三个编译期断言 |
| `driver/engine.c` | 载荷生产：`RkgIo_VERSION`、`RkgIo_DEVICE_INFO`、`RkgEngineQueryInfo` |
| `driver/rk3588gpu_uapi.h` | 载荷结构 `rkgpu_version`、`rkgpu_adapter_hw`、`rkgpu_qai_version`、`rkgpu_device_info`、四种 `DEV_QUERY` 结构 |
| `tools/kmtprobe.c` | 自测项 `qai_umdriverprivate`；枚举时按应答魔数认适配器 |
| `tools/gpudiag.ps1` | 自动识别适配器；列适配器时带 GPU 号与核掩码（`Get-QaiHw`） |
| `tools/install-gpu.ps1` | 装包后检查每个“回答 `QKGR`”的适配器的 UMD 是否来自本包 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod.c` | 用户态读写方：枚举时查询一次，只核应答头的魔数 |

## 依赖

- 依赖设备已启动（`Dev->Started`）与引擎对象（`RkgEng(Dev)`）：`DEVICE_INFO`、`DEV_QUERY` 在启动设备之前回 `STATUS_DEVICE_NOT_READY`。
- 依赖引擎状态：`DEV_QUERY` 经 `RkgEngineQueryInfo` 持引擎 rundown，引擎不是 `READY` 时回 `STATUS_INVALID_DEVICE_STATE`。
- 不依赖任何注册表开关；`VERSION` 任何时候都能回答。
- 被 WDDM DDI 表依赖：类型 0 走 `RkgDxgkQueryAdapterInfo` 的第一个分支。
- 被外部组件依赖：dxgkrnl 在本类型下不传输入，见 [dxgkrnl 的能力查询约束](../../../external/dxgkrnl/adapter-startup.md#能力查询的其它约束)。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 应答布局、版本怎样协商、无头时为何回答 `VERSION`、校验顺序、设计选择 |
| [reference.md](reference.md) | 头逐字段、三个子类型、四种查询、返回码、日志行与计数 |
| [testing.md](testing.md) | 工具自测项、开发板判据与验证记录 |
| [troubleshooting.md](troubleshooting.md) | 无法识别适配器、头不合法、启动设备之前查询 |
