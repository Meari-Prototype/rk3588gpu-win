---
id: KMD-LC-UPG
title: 接口版本升级与特性接口
paths:
  - driver/ddilevel.h
  - driver/rk3588gpu.vcxproj
  - driver/ddi.c
  - driver/ddi_ctx.c
  - driver/ddi_misc.c
  - driver/qai.c
  - driver/alloc.c
  - driver/feature.h
  - driver/feature_calc.c
  - driver/feature.c
  - driver/device.c
  - driver/paging.c
  - driver/rk3588gpu.h
  - tools/build.ps1
  - test/hosttest_core.c
---
# 接口版本升级与特性接口

本模块管驱动向系统声明的 WDDM 接口版本，以及版本带出来的三件事：表尾新增的槽位、3.2 的特性接口、按级别分叉的分配规则。级别决定初始化表与能力结构的布局，报错时系统会按另一套布局读表。

## 职责

- 按编译期级别声明接口版本。五个级别是 27、29、30、31、32，对应 WDDM 2.7、2.9、3.0、3.1、3.2。`Init.Version` 取 `DXGKDDI_INTERFACE_VERSION`。
- 按同一级别填两处 `WDDMVersion`：`DRIVERCAPS` 与 `WDDMDEVICECAPS`。
- 级别决定四处按级别分叉的行为：表尾新增槽位是否存在、查询类型 34～46 是否按已知类型回答、用户态主表面是否报 `CpuVisible`、适配器能力是否不论开关都报多平面叠加（3.2 档起）。
- 3.2 的特性接口：系统在 `StartDevice` 之前经 `DxgkDdiQueryInterface`（`GUID_WDDM_INTERFACE_FEATURE`）取驱动的 `DXGKDDI_FEATURE_INTERFACE`。驱动只答 1 版（48 字节），其它版本返回 `STATUS_NOT_SUPPORTED` 并写原因。
- 特性表与两个查询：`QueryFeatureSupport`、`QueryFeatureInterface` 按纯函数的特性表回答。特性表有 13 个驱动类特性（0～5、31～37），只有 `HWSCH` 与 `NATIVE_FENCE` 会按开关报支持。
- 系统侧的特性查询：`StartDevice` 拿回调表后经 `DxgkCbQueryServices(DxgkServicesFeature)` 取系统的 `DXGK_FEATURE_INTERFACE`，之后用它的 `IsFeatureEnabled`。取不到时按编译级别退回 `DxgkCbQueryFeatureSupport`（2.9 起）或 `DxgkCbIsFeatureEnabled`（2.7）；每次查询记一行带路名的日志。
- 内核建上下文标志 `DXGK_CREATECONTEXTFLAGS.TestContext` 属于内核态测试特性，`d3dkmddi.h` 只在接口 3.2 起定义这个位，因此只在 3.2 档检查。遇到时拒绝并写清设备、实时上下文、字段与取值。系统把用户态的 `TestContext` 原样放进这一位交给驱动；3.0 档的驱动按 `Reserved` 不检查，按普通上下文建成。
- 编译期核对布局：每档锁 `DRIVER_INITIALIZATION_DATA` 的大小与该档新增槽位的起点；`DRIVERCAPS` 每档锁 584 或 592 字节。
- 在 `loaded` 行、`add device` 行与 `start device:` 行输出级别名字，上板日志能直接看出装的是哪一档。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 级别与按级别的取值 | `KMD-LC-UPG-LEVEL` | 级别到接口版本、`WDDMVersion`、名字的对照；按级别分叉的分配规则 | `driver/ddilevel.h` 的 `RkgDdiLevelInfo`、`RkgDdiLevel*`、`RkgDdiLevelAllocCpuVisible`；`driver/alloc.c` 的调用点；`driver/ddi.c` 的 `C_ASSERT` |
| 新级别槽位与记录桩 | `KMD-LC-UPG-SLOT` | 十个槽位的存在性与挂不挂；桩的行为与计数 | `driver/ddilevel.h` 的 `RkgDdiNewSlotInfo`、`RkgDdiNewSlotExists`、`RkgDdiNewSlotHooked`；`driver/ddi.c` 的 `RkgNewDdi*`、`RkgNewDdiStubsReadSwitch` |
| 特性表与两个查询 | `KMD-LC-UPG-FEAT` | 13 个驱动类特性的表；两个查询的回答；1 版接口的填法与交法 | `driver/feature_calc.c`、`driver/feature.h`、`driver/feature.c` 的 `RkgFeatureProvideInterface`、`RkgFeatureQuerySupport`、`RkgFeatureQueryInterface` |
| 系统侧特性查询 | `KMD-LC-UPG-OSQ` | 取系统特性接口、三条查询路的选路与答复整理、`FeatureProbe` 开关 | `driver/feature.c` 的 `RkgFeatureGetSystemInterface`、`RkgFeatureQueryOsEnabled`；`driver/feature_calc.c` 的 `RkgFeatureRoute`、`RkgFeatureProbe` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 接口版本之外的能力取值（内存段、页表格式、`MiscCaps` 各位） | [适配器能力报告](../adapter-caps/README.md) |
| 哪些 DDI 挂上、表分几段 | [驱动入口与 DDI 表](../driver-entry/README.md) |
| 硬件调度是否打开、特性握手的判定 | [硬件调度 › 版本与特性](../../hw-scheduling/version-feature/README.md) |
| `tools\build.ps1` 的其它参数与产物目录 | [打包与构建](../../../install/package/build/reference.md) |
| 分配进哪个段、`CpuVisible` 的段规则 | [分配与共享](../../memory/allocations/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/ddilevel.h` | 级别到接口版本、`WDDMVersion`、名字的对照与三个取值函数；`RKG_DDI_LEVEL` 的缺省值，以及拦下不认识的级别；按级别的分配规则；十个槽位与"挂不挂"的判定；34～46 的回答方式 |
| `driver/rk3588gpu.vcxproj` | 属性 `RkgDdiLevel` 与 `RkgDdiLevelMacro`；编译宏 `DXGKDDI_INTERFACE_VERSION`、`RKG_DDI_LEVEL`；级别不认识时的 `RkgCheckDdiLevel` 目标 |
| `driver/ddi.c`、`driver/ddi_ctx.c`、`driver/ddi_misc.c` | 版本值与初始化表大小、偏移的 `C_ASSERT`、`loaded` 行、十个记录桩、开关 `NewDdiStubs` 的读取与挂表（`ddi.c`）；`TestContext` 的拒绝（`ddi_ctx.c`）；`GUID_WDDM_INTERFACE_FEATURE` 的分流（`ddi_misc.c`） |
| `driver/qai.c` | 两处 `WDDMVersion`；`DRIVERCAPS` 与两个查询输出结构的大小 `C_ASSERT`；新级别能力位的显式 0 |
| `driver/alloc.c` | 建分配时按级别改报 `CpuVisible` 的调用点 |
| `driver/feature.h` | 特性号、接口版本与大小的常量，特性表项与两个查询的声明；系统侧三条路的选路、答复整理与路名 |
| `driver/feature_calc.c` | 特性表与 `RkgFeatureSupport`、`RkgFeatureInterfaceQuery`、开关归一、`RkgFeatureRoute`、`RkgFeatureProbe`；不引用内核头，主机单测编同一份 |
| `driver/feature.c` | 读 `Parameters\FeatureProbe`；回答 `QueryInterface`；两个查询的日志与去重；取系统特性接口与三条路的查询（各档都编，3.2 的结构只在 32 档） |
| `driver/device.c` | `add device` 行与 `start device:` 行的级别名字；取系统接口、硬件调度握手与 `NATIVE_FENCE` 探查的调用点 |
| `driver/paging.c` | 未知分页操作的日志带操作号与名字 |
| `driver/rk3588gpu.h` | `Diag.NewDdi[]` 与 `RKG_DIAG_NEWDDI_SLOTS`：十个记录桩的计数格 |
| `tools/build.ps1` | `-DdiLevel` 参数、`/p:RkgDdiLevel`、汇总行里的级别 |
| `test/hosttest_core.c` | 组 `KMD-LC-UPG ddilevel`、`KMD-LC-UPG new DDI slots`、`KMD-LC-CAPS new query types`、`KMD-LC-UPG feature interface`、`KMD-LC-UPG feature probe`、`KMD-LC-UPG alloc cpuvis 3.0` |

## 依赖

- 依赖 `d3dukmdt.h` 的接口版本常量（2.7 = `0xC004` … 3.2 = `0x11007`）与 `d3dkmddi.h` 的 `DXGKDDI_WDDMv*` 枚举（2.7 = `0x2700` … 3.2 = `0x3200`）。
- 依赖 `dispmprt.h` 的 `DXGKDDI_FEATURE_INTERFACE` 与 `d3dkmddi.h` 的两个特性查询参数结构。
- 被[驱动入口与 DDI 表](../driver-entry/README.md)依赖：初始化表的布局与记录桩的挂点按这个级别编。
- 被[适配器能力报告](../adapter-caps/README.md)依赖：两处 `WDDMVersion` 与新查询类型的回答方式。
- 被[分配与共享](../../memory/allocations/README.md)依赖：`CpuVisible` 的按级别规则。
- 被[硬件调度 › 版本与特性](../../hw-scheduling/version-feature/README.md)依赖：特性协商与系统侧查询走同一个入口。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 四个微模块的流程、为什么只答 1 版、特性表为什么写成纯函数、三条查询路、设计选择 |
| [reference.md](reference.md) | 五个级别的取值、怎么选级别、编译期检查、十个槽位与记录桩开关、3.2 特性接口、系统侧三条路、`FeatureProbe` 开关、启动与特性日志 |
| [testing.md](testing.md) | 含 `KMD-LC-UPG` 与 `KMD-LC-CAPS` 的各节单测；按级别生成驱动包的命令与判据；上板读数；验证记录 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `KMD-LC-UPG`、`KMD-LC-CAPS` 的各节 | 见 [testing.md](testing.md) | `pwsh -NoProfile -File test\run-core.ps1` |
