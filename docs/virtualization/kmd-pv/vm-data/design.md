# 虚拟机数据：设计

- 文档号：`VRT-KPV-DATA`。

本文件写虚拟机数据这一块的工作原理与设计选择：记录放在哪个对象上、同一个工作者进程再设一次怎么办、工作者进程先于来宾进程销毁时怎么不出错。接口与日志见 [README.md](README.md) 与 [reference.md](reference.md)。

## 概述

虚拟机记录的归属靠"工作者进程对象"这个现成的锚点：一台虚拟机恰好对应一个工作者进程。记录的写入在 `driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData`，读取的唯一入口是 `driver/paging.c` 的 `RkgProcessVmRecord`，Escape 限制、故障归属与虚拟机退出清理都经它取 GUID 与安全位。拒绝计数放在 `driver/ddi_misc.c` 的文件级 `static`，与虚拟机进程权限那两行日志的做法一致：驱动卸载时随映像清零，重启 GPU 设备不清零。

| 数据 | 类型 | 归属对象 | 谁写 | 谁读 |
|---|---|---|---|---|
| `VmRecorded`、`VmGuid`、`VmSecure`、`VmLinux` | `RKG_PROCESS` 的四个字段 | 工作者进程对象 | `RkgDxgkSetVirtualMachineData` | 经 `RkgProcessVmRecord` |
| 拒绝原因的位图与计数 | `driver/ddi_misc.c` 的文件级 `static` | 驱动映像 | `RkgDxgkSetVirtualMachineData` | 同一处 |

## 为什么记录放在工作者进程对象上

- 系统把工作者进程句柄交给驱动的方式只有两处：建来宾进程时的 `hKmdVmWorkerProcess`，与 `SetVirtualMachineData` 本身。两处都指到同一个进程对象，记录放那里，来宾与收下动作天然对上。
- 适配器上（`RKG_ENGINE`）也可以放一份"当前虚拟机"，但多台虚拟机时（每台一个工作者进程）会互相覆盖；放进程对象上一台一份，不需要表。
- 不复制记录到来宾进程对象：来宾进程在建进程时创建，早于或晚于 `SetVirtualMachineData` 都可能；复制要维护两份的一致性。读的时候多一次指针跳转，换来只有一份事实。

## 同一个工作者进程再设一次

SDK 头与微软文档都没写重设的要求 `[SDK: shared/d3dkmddi.h:5572-5579]` `[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvirtualmachinedata]`。本驱动的做法：同一工作者进程对象只收下第一次的记录，之后不改。理由：

- 系统对每台虚拟机调一次这个 DDI；工作者进程随虚拟机建拆，一个工作者进程对象只对应一台虚拟机。
- 读方无锁读记录。记录收下之后不变，读方读到的三个字段不会被另一次写入改写一半；16 字节的 GUID 不能原子地改写，"后设的覆盖"在无锁读下会读到半新半旧的值。
- 只收紧不放宽：保留第一次的安全位，安全虚拟机不会因为之后的调用变成非安全。

再设一次时：

- 记录与第一次相同：不写日志，回 `STATUS_SUCCESS`。
- 记录不同：写一行 `W`，带对象、保留的旧记录与收到的新记录（两份 GUID 与两个标志），保留旧记录，回 `STATUS_SUCCESS`。这一行只写第一次，之后只计数。不返回失败：系统据返回值决定虚拟机能否启动，拒绝的代价大于保留第一次的记录。

## 生存期约束

来宾进程对象要读工作者进程对象上的记录，两个进程谁先销毁系统没有保证。规则按"引用归持有者"写，与虚拟机退出清理共用一套（规则函数是 `driver/vmpolicy.h` 的 `RkgPvVmLifeAction`，[fault-cleanup 的 design.md](../fault-cleanup/design.md) 写四种事件）：

- 来宾进程在 `CreateProcess` 时把系统给的 `hKmdVmWorkerProcess` 解析成工作者进程对象，取它的一个引用，存进不可变指针 `RKG_PROCESS.VmWorker`。这一步在句柄交回系统之前做，之后指针不再改。
- 这个引用只在来宾对象最终释放（`RkgProcessRelease`）时放。来宾对象存活期间，经 `VmWorker` 读工作者对象的内存恒有效，不存在"复核之后对象被释放"的窗口。
- 工作者进程销毁时 magic 改成 `RKG_PROCESS_MAGIC_DEAD`，但对象仍在；记录收下之后不变，`RkgProcessVmRecord` 照样读得到。"工作者进程是否已销毁"只在需要时看它的 magic。
- 解析失败（句柄不认识、不是工作者进程、工作者已销毁）时 `VmWorker` 留 NULL，`RkgProcessVmRecord` 回"判不出"。取不到记录的调用方按"没有虚拟机记录"处理：Escape 限制按非安全虚拟机、日志写 `unknown`。
- 记录随对象销毁，不需要单独清：工作者对象在它自己的 VM 引用与全部登记来宾的引用都放掉之后释放。

## 并发与 IRQL

- `DxgkDdiSetVirtualMachineData` 在 PASSIVE 调用 `[SDK: shared/d3dkmddi.h:5591]`。
- 发布规则：写方在工作者对象的 `ProcessLock` 内判"是不是第一次"，是第一次就先写 `VmGuid`、`VmSecure`、`VmLinux`，再以 `InterlockedExchange` 把 `VmRecorded`（`volatile LONG`）置 1。`InterlockedExchange` 带完整屏障，三个字段的写入先于 `VmRecorded` 可见。
- 读方不取锁：先以 `ReadAcquire` 读 `VmRecorded`，读到 1 才读其余三个字段（`driver/paging.c` 的 `RkgProcessVmRecord` 与 `RkgProcessVmOwnRecord`，其它模块只经这两个函数读）。获取语义保证之后的读不会被提前到 `VmRecorded` 之前，ARM64 的弱序下也读不到写方写之前的值。
- 两次 `SetVirtualMachineData` 并发时由 `ProcessLock` 串行，只有一次写入。
- 拒绝计数用 `InterlockedIncrement` 与 `InterlockedOr`，任意线程安全。

## 安全虚拟机的 Escape

系统要求：安全虚拟机的驱动只放行带 `DriverKnownEscape` 标志的 Escape `[SDK: shared/d3dukmdt.h:611]`。本驱动的落实分两半：

- **不带 `DriverKnownEscape` 的 Escape 一律拒绝**。判定放在来宾属性判定之前：调用方的安全位取到 1、标志位没有 0x40，信封返回 `STATUS_ACCESS_DENIED`，回法与虚拟机进程的来宾属性拒绝相同（`driver/escape.c` 的 `RkgEscVmAllowed` 安全段）。更早的拒绝路径（管理级码、码表外的码、EOPNOTSUPP 号段）不受影响，结果也是拒绝。
- **带 `DriverKnownEscape` 的按类型分类**。这类 Escape 的私有数据是系统定义的结构，开头是 `D3DDDI_DRIVERESCAPETYPE`（四种），不是本驱动的 `rkgpu_esc_hdr` 信封，因此拦截点在 `RkgDxgkEscape` 的信封校验之前（`driver/escape.c` 的 `RkgEscSecureKnownEscape`）。

### 为什么四种类型都返回 STATUS_NOT_SUPPORTED

本项目的用户态驱动不发这类 Escape，四种 `D3DDDI_DRIVERESCAPETYPE` 都返回 `STATUS_NOT_SUPPORTED` 并写类型与长度。依据：

- 在本项目 mesa 源码树全文搜索 `DriverKnownEscape`、`D3DDDI_DRIVERESCAPETYPE`、`TranslateAllocationHandle`、`TranslateResourceHandle`，没有命中（`git grep -i -e DriverKnownEscape -e DRIVERESCAPE -e TranslateAllocationHandle -e TranslateResourceHandle -- src/`）。
- 用户态驱动发 Escape 的两处入口把 `D3DDDI_ESCAPEFLAGS` 整块清零，不带任何系统标志 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod.c:438]`。
- 微软的要求是"只允许带该标志的 Escape"，没有要求驱动实现其中某一种 `[SDK: shared/d3dukmdt.h:611]`。四种类型（TRANSLATEALLOCATIONHANDLE、TRANSLATERESOURCEHANDLE、CPUEVENTUSAGE、BUILDTESTCOMMANDBUFFER）本驱动一种都不实现 `[SDK: shared/d3dukmdt.h:633-644]`；接口版本 2.9 的头文件只定义 0、1 两个枚举值，2、3 按位值自定（`driver/vmpolicy.h` 的 `RKG_PV_KNOWNESC_*`）。

系统没有要求本驱动对安全虚拟机实现某种 `DriverKnownEscape`。

### 拦截位置与回法

| 调用方 | 带 `DriverKnownEscape` | 结果 | 与非虚拟机路径比 |
|---|---|---|---|
| 宿主进程、非安全虚拟机 | 任意 | 仍然走信封校验：合法信封逐码相同，不带合法信封返回 `STATUS_INVALID_PARAMETER` | 相同 |
| 安全虚拟机 | 否 | 信封返回 `STATUS_ACCESS_DENIED`（来宾属性判定之前的拒绝原因） | 只收紧 |
| 安全虚拟机 | 是 | DDI 返回 `STATUS_NOT_SUPPORTED`，日志写类型与长度 | 只收紧 |

私有数据比 32 位类型字段还短、或类型值越界时，同样返回 `STATUS_NOT_SUPPORTED`；日志分别写 `type short` 与 `type out-of-range`，不猜类型。类型字段按字节拷贝读出，不假设对齐。

### 工作者进程的安全位

`RkgProcessVmRecord` 只认带 `VirtualMachineProcess` 的来宾进程，工作者进程对象自己判不出。工作者进程发来的 Escape 也要受安全虚拟机约束，因此安全位判定补一条：调用方进程对象带记录（`VmRecorded` 置位，只在核过工作者标志后写）时按同一发布规则直接读本对象的 `VmGuid`、`VmSecure`（`driver/paging.c` 的 `RkgProcessVmOwnRecord`；Escape 的安全位判定与分配的观测行都调它）。两个来源都判不出、或安全位为 0，按非安全虚拟机处理。

### 开发板上无法搭建安全虚拟机

安全虚拟机要 IoMmu 隔离，本板 GPU 的 DMA 走 Mali 自己的 MMU，无法搭建。上面全部行为仅由单元测试覆盖（`test/hosttest_core.c` 的组 `VRT-KPV-DATA secure-vm`）。

## 设计选择

| 选择 | 取什么 | 理由 |
|---|---|---|
| 拒绝时回什么 | `STATUS_INVALID_PARAMETER` | 参数不合格（句柄、进程、GUID），不是状态问题 `[SDK: d3dkmddi.h:5583-5592 的返回值说明]` |
| 不是工作者进程的进程对象 | 也拒（原因 3） | 句柄必须指到系统建虚拟机时建的那个进程；收下别的进程会让来宾对不上虚拟机 |
| 分类 3（两个标志都置） | 也收下 | 与建进程观测的口径一致：判"是不是工作者进程"看 `VirtualMachineWorkerProcess` 这一位（`driver/vmpolicy.h` 的 `RkgPvSvmdReject`） |
| 不核对工作者进程所属的适配器 | 只核 magic 与标志 | 本机只声明一块 GPU 适配器，硬件 ID `ACPI\RKCP3005`；多适配器时再加核对 |
| 安全位的来源 | 只用 `SetVirtualMachineData` 收下的记录；没有记录时按非安全处理 | 来宾查询（`DXGKARG_QUERYADAPTERINFO.Flags.SecureVirtualMachine`）不带进程句柄，这一位落不到某个进程上，不能作为来源 |
| 重设 | 保留第一次的记录，不同时写一行原因 | 读方无锁，记录不变才不会读到改写一半的值；只收紧不放宽 |
| `DriverKnownEscape` 的四种类型 | 都返回 `STATUS_NOT_SUPPORTED` | 用户态驱动不发这类 Escape；微软只要求"只允许"，不要求实现某一种 |
| `DriverKnownEscape` 的拦截点 | 信封校验之前 | 这类 Escape 的私有数据不是本驱动的信封，过了信封校验只会返回 `STATUS_INVALID_PARAMETER`，分类不到 |
| 工作者进程自己的安全位 | 直接读本对象的记录 | `RkgProcessVmRecord` 只认来宾；工作者进程发来的 Escape 同样要受安全虚拟机约束 |
| `Args == NULL` | 直接返回 `STATUS_INVALID_PARAMETER`，不进分类 | 系统不会这样调；没有对象可写日志时不占"只记第一次"的槽 |
