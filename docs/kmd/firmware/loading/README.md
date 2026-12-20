---
id: KMD-FW-LOAD
title: 固件读取与解析
paths:
  - driver/fw.c
  - driver/fwpath.h
  - driver/csffw.c
  - driver/csffw.h
  - driver/mem.c
  - driver/mmu.c
  - driver/mcupt.c
---
# 固件读取与解析

本模块把 Mali CSF 固件文件读进内存，解析成段表，再把每个要装载的段拷进连续内存池、建 MCU 页表项，最后使能 AS0。MCU 的启动与接口握手见 [MCU 启动与全局接口](../mcu-boot/README.md)。

## 职责

- 负责：读取镜像文件、校验大小、选择固件路径。
- 负责：解析镜像的文件头、entry 区、段头与段标志，得出段表、共享段下标与 build info。
- 负责：为每个要装载的段在连续内存池里分配页、拷贝初始数据、按段属性写页描述符，并启用 AS0。
- 负责：创建并释放主机侧镜像副本 `Fw.Image`；副本的保留与重装见 [固件重载](../reload/README.md)。
- 不负责：连续内存池的分配策略、MCU 页表格式与 PTE 编码，归 [固件地址空间](../address-space/README.md)。
- 不负责：MCU 启动、全局接口、共享段控制区校验、PING 与门铃寄存器，归 [MCU 启动与全局接口](../mcu-boot/README.md)。
- 不负责：固件文件装在哪里、驱动按什么顺序找它、用哪个注册表值覆盖，归[固件随驱动库目录](../../../install/hot-update/firmware-store/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 读文件与选路径 | `KMD-FW-LOAD-FILE` | 打开固件文件、校验大小、读入非分页池；没有覆盖时先找驱动库目录，读不出再退回旧路径 | `driver/fw.c` 的 `GpuFwReadImage`、`GpuFwLoadFromFile`；`driver/fwpath.h` 的 `RkgFwPathSame`、`RkgFwPathSibling` |
| 镜像解析 | `KMD-FW-LOAD-PARSE` | 按 CSF 格式逐条校验文件头、entry 与段头，填段表、共享段下标与 build info；检查要装载段的 VA 是否重叠 | `driver/csffw.c` 的 `CsfFwParse`、`CsfParseSection`、`CsfParseBuildInfo` |
| 段装载与 AS0 使能 | `KMD-FW-LOAD-MAP` | 按段表分配页、拷贝初始数据、写页描述符，汇总日志后启用 AS0，推进到 `FW_LOADED` | `driver/fw.c` 的 `GpuOpFwLoad`、`GpuFwRelease` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/fw.c` | 读文件 `GpuFwReadImage`、选路与装载入口 `GpuFwLoadFromFile`、内存装载 `GpuOpFwLoad`、释放 `GpuFwRelease`；停机与重载的入口归别的模块 |
| `driver/fwpath.h` | 由服务键 `ImagePath` 推出固件路径的两条纯函数 `RkgFwPathSame`、`RkgFwPathSibling`，内核与主机自测编同一份 |
| `driver/csffw.c` | 纯逻辑：镜像解析、非缓存内存的 4/8 字节对齐清零与拷贝、共享段校验、`req` 助手、超时换算 |
| `driver/csffw.h` | 格式常量、`CSF_FW_SECTION`、`CSF_FW_INFO`、解析错误码、全局与 CSG/CS 接口结构 |
| `driver/mem.c`、`driver/mmu.c`、`driver/mcupt.c` | 连续池、页表与 PTE 属性，见 [固件地址空间](../address-space/README.md) |

## 依赖

- 依赖设备生命周期：`StartDevice` 读出 `Parameters\FirmwarePath`，bringup 用该路径调用 `GpuFwLoadFromFile`。
- 依赖内核日志：读文件的每一步写日志；找路径失败时写出试过的路径与状态码。
- 依赖内核日志的注册表助手：读服务键 `ImagePath` 用 `GpuRegQueryServiceString`。
- 依赖硬件访问：装载段本身不访问寄存器；AS0 使能那一步才写 AS 寄存器。
- 依赖显存管理提供的池与页表：`GpuPoolAlloc`、`GpuPoolAllocPages`、`GpuMmuInit`、`GpuMmuMap`、`GpuAs0Enable`。
- 被显存管理反向依赖：池上的清零与拷贝用本模块的 `CsfNcZero`、`CsfNcCopy`。

## 本目录的文件

- [design.md](design.md)：读文件与装载流程、数据结构与所有权、失败与状态、并发规则、设计选择。
- [reference.md](reference.md)：注册表 `FirmwarePath`、装载接口与结果结构 `RK3588GPU_FW_LOAD_OUT`、解析错误码、日志行。
- [platform.md](platform.md)：本模块的解析做法、本板镜像实测值、非缓存内存的访问约束；镜像格式见外部文档。
- [testing.md](testing.md)：主机自测的命令与判据、开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：常见日志与处理。
