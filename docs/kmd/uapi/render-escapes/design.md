# 渲染类 Escape 的设计

- 文档号：`KMD-UAPI-RESC`。

本文件写一次渲染类 Escape 从入口到回写的路径、各码怎样找到操作对象、并发与加锁规则，以及设计选择。码表、字段与返回值见 [reference.md](reference.md)。

## 概述

一次调用共用一块缓冲：32 字节信封，其后是参数结构，再往后是嵌套数组与输出区。信封里的 `code` 决定分发到哪个码，`args_size` 由码表核对，结果写进信封 `status`。

四个微模块的分工：

| 微模块 | 负责的部分 |
|---|---|
| `KMD-UAPI-RESC-ENTRY` | 信封、码表、权限、放行、分发；所有码共用 |
| `KMD-UAPI-RESC-QUERY` | 7 个查询与状态码 |
| `KMD-UAPI-RESC-PBLT` | `0xC41` 的登记 |
| `KMD-UAPI-RESC-ENG` | `0xCC0` 的 3 个子操作与 2 个测试钩子 |

码表与分发 `switch` 由共享头里的同一张 `RKGPU_ESC_TABLE` 投影出来：`RKGPU_ESC_LIST` 生成码的枚举，`RKGPU_ESC_ATTR_LIST` 生成 `RkgEscTable`。表行数与 `RKGPU_ESC_COUNT` 用编译期断言锁住，各码的入出参大小与 `rk3588gpu_uapi.h` 的结构大小也在 `driver/escape.c` 的编译期断言里逐个核对。

## KMD-UAPI-RESC-ENTRY 入口、码表与放行

### 触发条件

用户态发 `D3DKMTEscape`（`Type = D3DKMT_ESCAPE_DRIVERPRIVATE`），dxgkrnl 把私有数据复制成内核缓冲后调用 `DxgkDdiEscape`（`RkgDxgkEscape`）。

### 流程

1. 安全虚拟机的分类先于信封校验：调用方属于安全虚拟机且 `Flags.DriverKnownEscape` 置位时，私有数据的开头是系统定义的类型字段，不是本驱动的信封。本驱动一种都不实现，直接回 `STATUS_NOT_SUPPORTED`，并把类型与长度写进日志（`RkgEscSecureKnownEscape`）。
2. 校验信封：长度、魔数、`abi`、`total_size`、入参 `status`。长度不足 32 字节、超过 1 MiB、不是 8 的倍数、魔数不对、`total_size` 与调用方给的长度不等、入参 `status` 非 0，都回 `STATUS_INVALID_PARAMETER`；`abi` 既不是 5 也不是 4 时回 `STATUS_REVISION_MISMATCH`。
3. 按段计数：0xC00 段记入 `Diag.EscapeBySeg[1]`，按 `code & 0xFF00` 分段（`RkgEscSegIndex`）。
4. 查码表：表里没有这个码时写一行 `escape: unknown code 0x…`，回 `STATUS_INVALID_DEVICE_REQUEST`。表中带 `RKGPU_ESCF_EOPNOTSUPP` 的码返回成功、信封 `status` 写不支持；0xC00 段没有这样的码。
5. 核对入出参：`args_size` 必须等于表里的入参字节数，缓冲装得下参数结构，出参容量（缓冲长度 − 32）不小于表里的最小出参。
6. 核权限：带 `RKGPU_ESCF_DEVICE` 或 `RKGPU_ESCF_ADMIN` 的码必须带 `hDevice`，否则信封 `status` 写访问拒绝；管理级码还要求创建设备的进程是提升的管理员；带 `RKGPU_ESCF_LEVEL2` 的码要求 `Flags.HardwareAccess` 置 1，否则信封 `status` 写参数无效。
7. 虚拟机进程的放行（`RkgEscVmAllowed`）：调用方是虚拟机进程时，只有码表里带来宾属性 `RKGPU_ESCF_GUEST`（`driver/rk3588gpu_wddm.h` 第 2 节）的码继续执行，判定是 `driver/vmpolicy.h` 的 `RkgPvEscGuestAllowed`。全表带这一位的码有七个：渲染段的 `0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`、`0xC41`，与 WDDM 段的 `0xE08`，取自用户态驱动与 mesa 的 kmod Windows 后端实际发出的码。安全虚拟机不带 `DriverKnownEscape` 的码一律拒绝。拒绝时信封 `status` 写访问拒绝，拒绝经分发层的 `RkgEscRefuse` 写出（步骤 `VM guest` 或 `secure VM`），同一步骤与码只写第一次，之后只计数。给码加减这一位前必须重新核对用户态驱动实际发出的码：少一个，来宾无法创建设备。
8. 按 `code & 0xFF00` 分发：0xC00 段交给 `RkgEscRender`，其 `switch` 自带 `default`，回 `STATUS_INVALID_DEVICE_REQUEST`。
9. 回写：`Hdr->status` 写处理结果。10 个码都带 `RKGPU_ESCF_INPLACE`，`args_size` 保持原值。处理失败且不是“不支持”时写一行 `escape <码名> -> 0x…`。DDI 本身一律回 `STATUS_SUCCESS`。

完整信封规则、两种参数风格与四个权限级别的定义见[诊断类 Escape 的设计 › 信封与校验顺序](../../diagnostics/diag-escapes/design.md#信封与校验顺序)。

- 引擎门槛用 `Eng->Rundown` 与引擎状态一起判，判定是纯函数 `RkgPsEntryGate`（`driver/pwrsave_calc.c`），与 `ENGINE` 属性、QAI 查询共用同一份：状态不是 `READY` 报状态，状态是 `READY` 而 rundown 已收掉报 rundown（`RkgEscEngineEnter`）。不满条件回 `STATUS_INVALID_DEVICE_STATE`，不等待。
- rundown 由引擎挂起收掉，由启动或恢复重开。rundown 已收掉时，`0xC00`、`0xC0B`、`0xC0C` 回 `ENODEV`，直到启动或恢复重开它；此时 Vulkan 与 D3D 无法创建设备，见[温断电与温重启](../../hibernate/warm-power/README.md)。
- 进程与 VM 用 `RkgProcessFromHandle` 取，调用期间不另加进程引用：本进程持着 `hDevice`，`DestroyProcess` 不会释放它。VM、组、堆池在调用期间各持一个引用，用完即放。

### 并发与加锁

- 入口与全部 10 个码都在 PASSIVE。`RKG_LOCK` 是 `KMUTEX`，只能在 PASSIVE 获取（`driver/rk3588gpu.h`）。
- 渲染段没有无界等待：不排队等复位结束，也不等事件。Level 0 的 Escape 在 dxgkrnl 侧可重入，这是不许等待的理由。
- 虚拟机进程的拒绝与分发层的其它拒绝一样，按（步骤，码表下标）用 `InterlockedIncrement` 计数，只进日志。

## KMD-UAPI-RESC-QUERY 查询与状态

7 个码的数据来源与对象定位：

| 码 | 引擎门槛 | 对象定位 | 数据来源 |
|---|---|---|---|
| `0xC00 PANTHOR_DEV_QUERY` | 要引擎 `READY` | 无对象 | 引擎启动时缓存的 GPU 参数与 CSIF 参数 |
| `0xC04 VM_GET_STATE` | 不碰引擎 | `hDevice` → `RKG_DEVICE.hKmdProcess` → `RKG_PROCESS.Vm` | VM 簿记，状态恒为可用 |
| `0xC0A GROUP_GET_STATE` | 不碰引擎 | `hContext` → `RKG_CONTEXT` 的 `Group` 字段，核魔数与设备 | 组的 `Timedout`、`FatalQueues`、`Innocent` |
| `0xC0B`、`0xC0C TILER_HEAP_*` | 要引擎 `READY` | `hDevice` → 进程 → VM | 该 VM 的堆池 |
| `0xC40 VERSION` | 不碰引擎 | 无对象 | 编译期常量与驱动版本字符串 |
| `0xC80 DEVICE_INFO` | 不碰引擎 | 无对象 | 引擎与设备的计数 |

- `0xC00` 的四种查询用 `UreqSetObj`、`UreqGetObj` 写读参数区：输出结构允许调用方给短，驱动写两者中较短的长度、多出的部分清 0，小于该类最小尺寸回 `EINVAL`；输入结构允许给短，其余补 0，多出的字节非 0 回 `E2BIG`（`driver/ureq.c`）。
- 时间戳查询要读寄存器：持 `HwGate` 共享（与复位互斥），`GPU_TIMESTAMP` 按高、低、高读，`TIMESTAMP_OFFSET` 与 `CNTFRQ` 同一次读回，是有界操作（`RkgQueryTimestamp`）。
- 组状态的三个位在 `Eng->SchedLock` 下读，读出前整个结构清零（`RkgGroupEscGetState`）。
- `0xC0B` 的 `handle` 是进程内的 heap id（每个池的槽号），不是 `vm_id` 与 heap id 的组合。chunk 在池锁外分配，分配期间池被销毁回 `EINVAL`。

## KMD-UAPI-RESC-PBLT 呈现拷贝登记

### 触发条件

D3D 用户态驱动在创建渲染上下文之后，把预先编好的 GPU 拷贝模板流登记给交帧用的那个上下文。

### 流程

1. 用户态填 `RKG_PRESENT_BLT_REG`：固定的魔数与版本、源后备缓冲的格式、一个工作组的调用数、队列号、各段模板流的 GPU 地址与长度。第 2 版的 `Reserved` 复用为第三段“10 位转换”模板流的长度，地址按 `SwapVa` 加 `SwapSize` 向上对齐 64 字节派生。
2. 内核按 `hContext` 取 `RKG_CONTEXT`，核对魔数与所属设备。不是普通上下文（系统上下文、空上下文）回 `EINVAL`，原因分别是 `system-context`、`null-context`；`hDevice` 所属的引擎对象已收起时回 `ENODEV`。
3. 两段长度都为 0 时按清除处理，只核魔数与版本 1。
4. 其余载荷先过 `RkgDispCalcPBltRegCheck`：魔数、版本、`Flags`、队列号（小于交帧上下文的队列条数）、工作组尺寸、两段模板流的地址与长度、源格式；第 2 版另核第三段长度，并接受 10 位色深的源格式。
5. 通过后在 `PBltLock` 下整块拷贝 48 字节到 `RKG_CONTEXT` 的 `PBltReg` 字段，置 `PBltValid`。已有副本时计一次覆盖。
6. 交帧时 `DxgkDdiPresent` 的 GPU 拷贝路线读这份副本，决定这一帧走不走拷贝，见 [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)。
7. `DestroyContext` 清掉副本并写一行 `released its present blt registration`。副本在 `RKG_CONTEXT` 里，随上下文一起还池，没有单独的分配要释放。

- 登记只记录模板流的地址与长度，内核不读模板流的内容、不核着色器与描述符。
- 拒绝原因分四类：`context`（没带句柄、句柄不属于这个设备）、`system-context`、`null-context`、`fields`（载荷不合格，日志再写字段级原因）。全回 `EINVAL`，用户态不需要分辨。

### 并发与加锁

- 登记副本由 `RKG_CONTEXT` 的 `PBltLock` 护（`KSPIN_LOCK`，叶子锁）。临界区只做 48 字节的整块拷贝，日志与计数都在锁外（`RkgEscPresentBltReg`）。`RkgContextDestroy` 清副本时取同一把锁。
- 登记计数用 `InterlockedIncrement` 加在 `Eng->WStat` 的 `PBlt*` 字段上；读侧是停设备时的快照，逐项读、无锁。

## KMD-UAPI-RESC-ENG 引擎启停

### 触发条件

管理级进程带 `hDevice`、置 `Flags.HardwareAccess`，发 `0xCC0`。

### 流程

`op` 决定子操作：

| `op` | 子操作 | 实现在 |
|---|---|---|
| 1 | 启动引擎 | `driver/engine.c` 的 `RkgIo_ENGINE_CTL` |
| 2 | 停止引擎，可带 `FORCE` | 同上 |
| 3 | 手动复位全部任务组 | 同上 |
| 4 | 注入一次引擎故障，等系统 TDR | `driver/escape.c` 的 `RkgEscRender` |
| 5 | 推迟调度线程读到的下一个 CS 致命错误 | `driver/escape.c` 的 `RkgEscRender` |

- `op` 不是 1～5、`flags` 带 `FORCE` 以外的位、`flags` 非 0 而 `op` 不是停止，都回 `EINVAL`。
- 启动、停止、复位在 `RkgIo_ENGINE_CTL` 里做；`flags` 只有停止能用；停止不论是否带 `FORCE` 都先让所有组失效再停，`FORCE` 只写进日志。
- `timeout_ms` 在 Escape 层先夹到 4000：0 或超过 4000 都按 4000。复位在 `RkgIo_ENGINE_CTL` 里另有一条 60000 的夹取，因先夹过而达不到。
- 启动、停止等 `CtlLock` 用带超时的获取，上限是 `timeout_ms`；获取不到回 `EBUSY` 并写一行日志。复位流程在调度线程里自己获取 `CtlLock`，调用线程只等有界时间。
- 故障注入要求 `flags` 为 0、`reason` 在 1～6 之间、引擎 `READY`；只调 `RkgResetRequest` 置引擎故障并停报完成，不自己复位，`reason` 原样回显。
- 致命错误推迟要求 `flags` 为 0、`timeout_ms` 在 1～500 之间、引擎 `READY`；推迟只作用于下一个 CS 致命错误，一次性，设备停止或整卡复位时清掉。

### 并发与加锁

- 整段在 PASSIVE。启动、停止、复位都持 `Dev->CtlLock`；复位由调度线程获取这把锁。
- 各子操作结束时把引擎状态、硬件状态与耗时写回参数结构。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参数结构沿用 panthor 的 UAPI，只给名字加前缀 | 用户态驱动与 mesa 的 kmod Windows 后端读同一套结构，后端不必改字段 | 为 Windows 重新定义一套字段 | 代码 |
| 参数结构里的指针换成请求内偏移 | Escape 只有 dxgkrnl 复制好的一块系统缓冲；偏移让嵌套数组与输出区落在同一块里，内核不解引用用户地址 | 直接传用户指针，再逐项探测地址 | 代码 |
| 渲染段只留 panthor 的 8 个存活查询码，另加 1 个自有的登记码与 1 个呈现时长查询码 | 电源与固件生命周期归启动设备与电源状态回调，不经 Escape；登记与呈现时长查询只在这个号段有意义，不占第 1 段的功能号 | 保留 0xC00 段全部 17 个码；或为登记单开一个号段 | 维护者决定 |
| 对象由 `hDevice`、`hContext` 定位，不建句柄表 | WDDM 变体没有文件对象，句柄表无处挂 | 照第 1 段用 `RKG_FILE` 的句柄表 | 维护者决定 |
| 引擎启停走 `0xCC0`，要求管理员与 Level 2 | 启停会打断同一台机器上所有渲染进程 | 放进渲染级，或开机时自动启动引擎 | 维护者决定 |
| 每个码的入出参大小写进码表，内核与工具同源 | 表与分发 `switch` 由同一张 X 宏投影，不会不一致 | 各处分头写常量 | 代码 |
| 登记副本存在 `RKG_CONTEXT` 里，不另建对象 | 生命期与上下文一致，随上下文销毁一起还池，没有单独的引用计数 | 另建登记表或按句柄查表 | 代码 |
| 登记的任何字段不合格都回 `EINVAL` | 一个码一种失败返回，用户态不必分辨；具体原因写在日志里 | 按字段回不同的 `NTSTATUS` | 代码 |
| 登记加第 2 版，`Reserved` 复用为第三段长度 | 加载项已有的 48 字节布局不能改：第三段地址由前两段派生，长度只需一个字段 | 扩大结构、抬高共享头的 ABI 版本 | 代码 |
| 虚拟机进程只能发码表里带来宾属性的码（渲染段六个，全表七个） | 虚拟机里的用户态驱动只发查询与登记；管理级与调试码不该从虚拟机进入宿主；放不放行写在码表的逐码属性里，与码的定义在一处 | 虚拟机进程与宿主同权 | 维护者决定 |
| 安全虚拟机带 `DriverKnownEscape` 的 Escape 一律返回不支持 | 这类私有数据是系统定义的结构，本驱动一种都不实现；返回不支持后系统按约定处理 | 挑一种实现，把私有数据当本驱动的信封解析 | 维护者决定 |
| 清理与覆盖都在 `PBltLock` 下整块拷贝 | 副本只有 48 字节，整块替换不需要拆字段；读侧只在交帧时取一次 | 用引用计数或读写锁 | 代码 |
