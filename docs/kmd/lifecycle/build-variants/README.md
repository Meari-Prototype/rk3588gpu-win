---
id: KMD-LC-VAR
title: 构建变体
paths:
  - driver/rk3588gpu.inf
  - driver/rk3588gpu-mcdm.inf
  - driver/rk3588gpu.vcxproj
  - driver/rk3588gpu.rc
  - tools/build.ps1
  - tools/install-gpu.ps1
  - tools/install-resident.ps1
  - tools/run-stage2-t4b.ps1
---
# 构建变体

同一份 `driver/` 源码编出两个变体：普通 WDDM 变体与只计算变体（MCDM）。两者的差别在编译开关、INF 与设备类；驱动代码只有几处按开关分叉。

## 职责

- 定两个变体的编译属性与输出目录。
- 定各自的 INF：设备类、服务名、装哪些文件、注册哪些值。
- 定安装时要满足的系统前提，例如普通变体要先打开全局开关。
- 不写驱动行为。按开关分叉的代码写进 [design.md](design.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| `DRIVERCAPS` 各字段的取值 | [适配器能力报告](../adapter-caps/README.md) |
| 显示 DDI 的行为与开关 | [显示输出](../../../display/README.md)、[驱动入口与 DDI 表](../driver-entry/README.md) |
| D3D 用户态驱动的编法 | [D3D 用户态驱动](../../../d3d-umd/README.md) |
| Vulkan 包的编法与 ICD 注册 | [Vulkan 驱动](../../../vulkan/README.md) |
| 装包、换包与回退的步骤 | `tools/README.md` |
| 旧显示路径的 HDMI 显示驱动 `rk3588disp.sys`：已退役，新驱动包不再出 `disp\` | — |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/rk3588gpu.inf` | 普通 WDDM 变体。Display 类，装 UMD 与 Vulkan ICD，带固件 |
| `driver/rk3588gpu-mcdm.inf` | 只计算变体。ComputeAccelerator 类，只装 `.sys` 与固件 |
| `driver/rk3588gpu.vcxproj` | `/p:RkgMcdm` 的输出目录与 `RKG_MCDM` 定义 |
| `driver/rk3588gpu.rc` | 版本资源的描述串按变体分两句 |
| `tools/build.ps1` | 两个变体编两遍，打包到 `out\<时间>\wddm\`、`mcdm\` |
| `tools/install-gpu.ps1` | `-Variant wddm`（缺省）或 `mcdm`，显式强制换包 |
| `tools/install-resident.ps1` | 常驻配置只装普通变体 |
| `tools/run-stage2-t4b.ps1` | 回归按 `-Variant` 判设备类与探针参数，缺省 `mcdm` |

## 依赖

- 依赖[驱动入口与 DDI 表](../driver-entry/README.md)：编译期看到 `RKG_MCDM` 后改变挂表。
- 被 `tools/build.ps1` 依赖：用同一条 MSBuild 命令编两遍。
- 被 `tools/install-gpu.ps1`、`tools/run-stage2-t4b.ps1` 依赖：按设备类与 INF 名判断装的是哪个变体。

## 测试

变体没有主机单测：差别在编译开关、INF 与安装脚本，只能靠构建与上板核对。

| 项 | 内容 |
|---|---|
| 构建 | `pwsh -NoProfile -File tools\build.ps1`：同一份源码编两遍，`/p:RkgMcdm=0` 与 `/p:RkgMcdm=1` |
| 构建判据 | 两个变体各一行 `msbuild (wddm\|mcdm) ok: 0 errors, 0 warnings`；末行 `SELFTEST: PASS` |
| INF | 两份 INF 各过一次 `infverif`，再 `inf2cat` 与签名；ASCII 检查在盖章时做，非 ASCII 即停 |
| 产物 | `out\<时间>\wddm\` 与 `out\<时间>\mcdm\` 各含 `.sys`、INF、`.cat`、固件；`SHA256SUMS` 覆盖两个子目录 |
| 安装 | `install-gpu.ps1 -Variant wddm` 或 `-Variant mcdm`，退出码 3010 表示需要重启 |
| 安装判据 | 设备状态 OK、问题码 0；设备类分别是 `Display` 与 `ComputeAccelerator`；`DriverInfPath` 指向新包；`DriverVersion` 等于包版本；服务键 `Type = 1`、`Start = 3`、`Group = Video` |
| 板上读数 | `kmtprobe enum` 的 `computeonly=0`（普通变体）或 `computeonly=1`（只计算变体）；`loaded` 行在只计算变体上带 `MCDM variant` |
| 回归 | `run-stage2-t4b.ps1 -Variant mcdm`（缺省）或 `-Variant wddm`；只计算变体的探针一律带 `-All`，因为缺省枚举不含它 |

- 普通变体还核 `UserModeDriverName`：三条都是新包 `FileRepository` 目录下的 `rk3588gpu_umd.dll`。只计算变体不写这一项，探针的 `qai_umdrivername` 期望按 `ComputeOnly` 分流：为 1 时期望查询失败或空串。
- 换变体必须显式强制换绑：两个 INF 报同一个硬件 ID，系统不会自动挑对。
- 回归脚本按 `VariantInfo` 表取 INF 路径与设备类，判据是设备类等于表里的值。装错变体时第一步就失败。
- 常驻配置只装普通变体，`install-resident.ps1` 不带 `-Variant`。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 为什么拆成两个 INF、同硬件 ID 的切换约束、`RKG_MCDM` 影响哪些路径、设计选择 |
| [reference.md](reference.md) | 两个变体的逐项差别、INF 的关键设置、安装时要写的注册表值、装完能用的图形接口 |
