# 固件读取与解析的设计

本文件写固件从文件到 `FW_LOADED` 的过程、数据归属和失败处理。镜像格式与外部规则见 [platform.md](platform.md)，接口与日志见 [reference.md](reference.md)。

- 文档号：`KMD-FW-LOAD`。

## 概述

固件装载有两条数据来源：`StartDevice` 从文件读入，回到 D0 的冷路径从 D3 保留的主机侧镜像副本重装。两条来源都汇入同一条内存装载流程 `GpuOpFwLoad`：解析镜像、分配连续池、建 MCU 页表、逐段拷贝与映射、启用 AS0。解析是纯逻辑代码，驱动与主机自测编同一份。

| 入口 | 谁调用 | 数据来源 |
|---|---|---|
| `GpuFwLoadFromFile` | `StartDevice` 的 bringup | 固件文件 |
| `GpuFwLoadFromImageCopy` | 回到 D0 的冷 bringup | D3 保留的 `Fw.Image` |
| `GpuOpFwLoad` | 上面两条入口的最后一步 | 已在内存的镜像 |

调用者持 `CtlLock`，并在 `PASSIVE_LEVEL` 执行。入口不读 `Parameters`；`FirmwarePath` 在 `StartDevice` 读一次。没有覆盖时，入口另读服务键 `ImagePath` 的目录。

## KMD-FW-LOAD-FILE 读文件与选路径

### 触发条件

当 `StartDevice` 的 bringup 执行到装载一步时，`GpuFwLoadFromFile` 用 `Dev->FwPath` 读固件。`Path` 为空或当前 IRQL 不是 `PASSIVE_LEVEL` 时，入口直接返回 `STATUS_INVALID_PARAMETER` 与步码 `STEP_STATE`。

### 流程

1. 用 `ZwCreateFile` 打开文件：只读、共享读、只允许文件、同步 IO、内核句柄、路径不分大小写。
2. 取 `FileStandardInformation`，文件长必须在 1 字节到 4 MiB 之间。
3. 按文件长在非分页池里分配缓冲，`ZwReadFile` 一次读完，短读按 `STATUS_END_OF_FILE` 处理。
4. 关闭句柄，把缓冲与长度交给 `GpuFwAdoptAndLoad`：缓冲成为设备的镜像副本 `Fw.Image`（已有旧副本时先释放），再调 `GpuOpFwLoad`。

路径没有覆盖时，先读服务键 `ImagePath` 所在目录里的 `mali_csffw.bin`。判断"没有覆盖"的规则是路径等于旧缺省路径 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin`；`INF` 不再写这个值，升级时用 `DelReg` 删除旧包留下的值。驱动库目录那份读不出时，驱动写一行警告，再按 `Dev->FwPath` 读一次。`FirmwarePath` 是别的值时只读它。

### 并发与加锁

- IRQL：`PASSIVE_LEVEL`，读文件会等待。
- 持有的锁：调用者持 `CtlLock`；本函数不加锁。

## KMD-FW-LOAD-PARSE 镜像解析

### 触发条件

当 `GpuOpFwLoad` 取得镜像缓冲后，`CsfFwParse` 对整份镜像做一次只读解析。解析不分配内存、不访问硬件。

### 流程

1. 校验文件头：长度不小于 20 字节、魔数 `0xC3F13A6E`、主版本为 0、entry 区结束偏移不超过文件长度。
2. 从偏移 20 解析到 entry 区结束：每条 entry 的长度必须是 4 的倍数且不小于 4，内容不得越过 entry 区。
3. IFACE entry 按段头解析：校验 `data.end ≥ data.start`、`va.end ≥ va.start`、数据在文件内、VA 按 4 KiB 对齐、flags 只带支持的位。PROT 段与空段标记为跳过。
4. 位于 MCU VA `0x04000000` 的段必须带 SHARED 位；找不到这样的段时解析失败。
5. BUILD_INFO entry 的元数据以 `git_sha: ` 开头且以 NUL 结尾时，取其后字符串作 build info；格式不符只忽略，不算错误。
6. 解析结束后，把每个要装载段的 VA 区间两两比对，重叠即报错，错误偏移指向后一个段。

解析结果为 `CSF_FW_INFO`：段表 `Section[16]`、段数、共享段下标、要装载的字节数、版本与 build info 偏移。每解析完一条 entry，解析器通过回调让驱动输出一行 `D` 日志。

### 并发与加锁

- IRQL：与调用者相同，实际都在 `PASSIVE_LEVEL`。
- 持有的锁：无。只读输入缓冲与输出结构。

## KMD-FW-LOAD-MAP 段装载与 AS0 使能

### 触发条件

当硬件状态为 `ON` 且 `Fw.Image` 非空时，`GpuOpFwLoad` 从 `Fw.Image` 进入装载。条件不满足时写一行 `E`（硬件状态与副本地址），返回 `STATUS_INVALID_DEVICE_STATE` 与步码 `STEP_STATE`。

### 流程

1. 调 `GpuFwRelease` 清一遍旧的段表与页表结构；镜像副本保留。
2. 借用 `Fw.Image` 与 `Fw.ImageSize`：此后任何失败都只由 `GpuFwRelease` 收回 GPU 侧，副本不释放。
3. 解析镜像，填版本、段表、共享段下标与 build info。
4. 分配连续池；分配策略见 [固件地址空间](../address-space/README.md)。
5. 池归零，初始化 MCU 页表结构。
6. 逐个要装载的段（段数按出参段表的上限计，`CSF_FW_MAX_SECTIONS` 与 `RK3588GPU_FW_MAX_SECTIONS` 由 `C_ASSERT` 保持相等）：按 `va.end - va.start` 分配页（分配时整页清零）、拷贝初始数据、按段 flags 算 PTE 属性、写映射。共享段的池内地址与长度记进 `Fw.Shared`、`Fw.SharedSize`、`Fw.SharedPa`。
7. 输出汇总日志：页描述符数、表页数、池用量与池属性。
8. 屏障后启用 AS0，写 `AS_TRANSTAB`、`AS_MEMATTR`、`AS_TRANSCFG` 并发送 `AS_COMMAND UPDATE`。

成功后 `Fw.Loaded` 为真、`Fw.Ran` 为假，硬件状态转为 `FW_LOADED`，出参给出页表根物理地址与池用量。每个段的池内 CPU 地址与物理地址记进 `Fw.SecCpu[]`、`Fw.SecPa[]`。

段在池里的用量按 `va.end - va.start` 计算。解析保证段 VA 按 4 KiB 对齐，因此页数没有余数。每段的名字 `fw-sec<N>` 只用于池的分配日志，不是固件内容。

### 并发与加锁

- IRQL：`PASSIVE_LEVEL`。连续内存分配只允许在这个级别调用 `[推断]`。
- 持有的锁：调用者持 `CtlLock`，装载与拆除不会并发。
- 装载期间共享段指针只写进 `Fw`，接口未就绪（`Fw.IfaceReady` 为假），中断处理不读它。
- 池上的清零与拷贝只做对齐的 4/8 字节 `volatile` 写；长度不是 4 的倍数时，尾部做一次 32 位读-改-写。不用 `memset`、`memcpy`，也不下原子指令。

## 数据归属

| 字段 | 内容 | 生命周期 |
|---|---|---|
| `Fw.Image`、`Fw.ImageSize` | 主机侧镜像副本，非分页池，GPU 从不访问 | `StartDevice` 读文件时取得，装载只借用，`GpuFwRelease` 不动它；唯一的释放点见 [固件重载](../reload/README.md) |
| `Fw.Info` | 解析结果（段表、共享段下标、build info 偏移） | 随 `Fw` 归零 |
| `Fw.SecCpu[]`、`Fw.SecPa[]` | 每个已装载段的池内 CPU 地址与物理地址 | 随 `Fw` 归零 |
| `Fw.Shared`、`Fw.SharedSize`、`Fw.SharedPa` | 共享段的池内地址与长度 | 随 `Fw` 归零 |
| 池内页、页表页 | 由池统一管理，`GpuFwRelease` 只把池的游标归零 | 段与页表不单独释放 |

镜像副本由本模块创建，是 GPU 从不访问的普通非分页池，与池里的段分开管理。

## 失败与状态

- 任何装载失败都经过 `GpuFwRelease`：停接口、清 `Fw`（副本两个字段除外）与 `Mmu`、池游标归零。副本保留，下一次装载仍然可用。
- 解析失败返回 `STATUS_INVALID_IMAGE_FORMAT` 与步码 `STEP_FW_PARSE`。
- 池分配失败返回 `STATUS_INSUFFICIENT_RESOURCES` 与步码 `STEP_FW_ALLOC`。
- 页表初始化或映射失败按状态码分步：资源不足归 `STEP_FW_ALLOC`，其余归 `STEP_FW_MAP`。
- AS0 使能超时先导出寄存器现场，再尝试把 AS0 置回 `UNMAPPED`。置返回成功则回收内存并停在 `ON`；置返回失败进入 `BROKEN`。
- `BROKEN` 状态下设备释放时只释放镜像副本，池与页表故意保留。
- 读文件失败时，分配失败归 `STEP_FW_ALLOC`，其余归 `STEP_FW_PARSE`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 解析写成不分配、不访问硬件的纯逻辑 | 驱动与主机自测编同一份源码，解析规则可以离线与 Python 工具逐行比对 | 在驱动代码里直接解析并分配 | 代码 |
| 读文件与内存装载分成两个函数 | 首次装载与 D0 从副本重装共用同一条内存装载路径 | 各写一份装载代码 | 代码 |
| 段页分配时整页清零，不再按 `ZERO` 位补清尾部 | 结果与只清尾部相同，代码更短 | 按 `ZERO` 位只清尾部 | 维护者决定 |
| 装载前检查段 VA 是否重叠 | 报错能给出出错 entry 的偏移，便于对照镜像 | 等映射失败时再报错 | 代码 |
| 读文件失败大多数记为 `STEP_FW_PARSE` | 步码表没有"读文件"一项，改表要动 UAPI；资源不足仍归 `STEP_FW_ALLOC` | 新增读文件步码 | 代码 |
| 段拷贝不做大小端转换 | 固件是小端，ARM64 也是小端；解析按字节拼 32 位，可容忍未对齐 | 用未对齐指针直接读 | 代码 |
| 解析结果限制为 16 个 IFACE 段 | 本板镜像只有 8 个 IFACE 段，16 项足够；固定的段表让 `Fw` 无需动态分配 | 按段数动态分配 | 开发板实测 |
