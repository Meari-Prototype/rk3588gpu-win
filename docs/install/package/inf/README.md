---
id: INS-PKG-INF
title: INF 与用户态驱动注册
paths:
  - driver/rk3588gpu.inf
  - driver/rk3588gpu-mcdm.inf
  - tools/build.ps1
  - tools/install-gpu.ps1
---
# INF 与用户态驱动注册

GPU 内核驱动的两份 INF 负责安装。普通变体装内核驱动、固件、D3D 用户态驱动、Vulkan 与 OpenGL 的多架构 ICD 集、OpenCL 四件与拒绝名单文件，并写用户态驱动与图形接口的注册值。只计算变体只装内核驱动与固件。

## 职责

- 装内核驱动 `rk3588gpu.sys`，建服务 `rk3588gpu`（`driver/rk3588gpu.inf` 的 `Gpu_Device.NT.Services`）。
- 把固件 `mali_csffw.bin` 与 `.sys` 一起装进驱动库 `%13%`：两份文件同目录，驱动按服务键 `ImagePath` 的目录找它。
- 把 D3D 用户态驱动的四个 DLL 与拒绝名单 `rk_umd_deny.txt` 装进驱动库 `%13%`（`Gpu_CopyFiles`）。
- 把 Vulkan 与 OpenGL 的 ICD 十件装进 `%13%`：注册名的两个 ARM64X 垫片、Vulkan 与 OpenGL 各三份架构实体（`_arm64`、`_x64`、`_x86`，共六份）与两份 ICD 清单。
- 把 OpenCL 四件装进 `%13%`：注册名的 ARM64X 垫片与三份实体。
- 往适配器软件键写 `UserModeDriverName`、`UserModeDriverNameWow`、图形接口的八个值与 OpenCL 的两个值（`Gpu_Software_AddReg`）。
- 往服务键的 `Parameters` 写 `LiveLog` 一个值，并用 `DelReg` 删掉旧包留下的 `FirmwarePath`（`Gpu_Service_AddReg`、`Gpu_Service_DelReg`）。
- 只计算变体只装 `.sys` 与固件、不装 UMD 与 ICD，服务名 `rk3588gpuc`（`driver/rk3588gpu-mcdm.inf`）。
- 设备由硬件 ID `ACPI\RKCP3005` 绑定，两个变体用同一个 ID。

每一节装了什么，见 [reference.md](reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 两个变体的逐项差别、同硬件 ID 的换包约束 | [构建变体 › 两个变体的差别](../../../kmd/lifecycle/build-variants/reference.md) |
| 固件文件从哪来、驱动怎样读它 | [固件文件](../firmware-file/README.md)、[固件读取与解析](../../../kmd/firmware/loading/README.md) |
| 固件为什么装在驱动库、驱动按什么顺序找它 | [固件随驱动库目录](../../hot-update/firmware-store/README.md) |
| 注册值在运行时怎么被读、垫片与三个架构 | [转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/reference.md) |
| 拒绝名单的条目格式、判定次序与停用 | [拒绝名单](../../../d3d-umd/loading/allowlist/README.md)、[恢复脚本](../../setup/recovery/README.md) |
| Vulkan 与 OpenGL 的注册值 | [图形接口注册迁移](../api-registration/README.md)、[系统 opengl32 使用 GPU](../../../opengl/loading/system-icd/README.md) |
| OpenCL 的注册值与加载器 | [ICD 注册](../../../compute/opencl-reg/icd/README.md) |
| 编包、盖 `DriverVer`、签名、写 `SHA256SUMS` | [构建与打包](../build/README.md)、[签名](../signing/README.md) |
| 把 INF 装进系统、升级与回退 | [首次安装](../../setup/first-install/README.md)、[常驻安装与升级](../../setup/resident/README.md) |
| 设备节点、寄存器窗口与中断 | [GPU 设备节点](../../acpi/gpu-node/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/rk3588gpu.inf` | 普通变体：Display 类，装 `.sys`、固件、四个 UMD、ICD 十件、OpenCL 四件与拒绝名单，写两个用户态驱动值、八个图形接口值与两个 OpenCL 值 |
| `driver/rk3588gpu-mcdm.inf` | 只计算变体：ComputeAccelerator 类，只装 `.sys` 与固件 |
| `tools/build.ps1` | 按变体选 INF、盖 `DriverVer`、把 INF 与文件放进 `wddm\`、`mcdm\`，再运行 `infverif` 与 `inf2cat` |
| `tools/install-gpu.ps1` | 用 `pnputil /add-driver <inf> /install` 装包，同硬件 ID 时显式强制换绑 |

## 依赖

- 被编包依赖：`tools/build.ps1` 要两个 INF 与它们列出的文件都在包目录里。
- 被装包依赖：`tools/install-gpu.ps1` 按变体找 INF 与 `.cat`。
- 被 GPU 内核驱动依赖：`StartDevice` 读 `Parameters\FirmwarePath`，没有覆盖时用服务键 `ImagePath` 所在目录的固件（`driver/device.c`、`driver/fw.c` 的 `GpuFwLoadFromFile`）。
- 被 D3D 用户态驱动依赖：它在自己所在目录找 `rk_umd_deny.txt`，不看注册表。

## 本目录文件

- [reference.md](reference.md)：普通变体每一节装了什么，适配器软件键与服务键的值，拒绝名单文件的来源与安装位置。
