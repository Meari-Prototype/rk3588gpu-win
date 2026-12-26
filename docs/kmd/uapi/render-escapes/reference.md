# 渲染类 Escape 的接口

- 文档号：`KMD-UAPI-RESC`。

本文件逐项写 0xC00 段 10 个码：谁填字段、谁读回、驱动怎样校验、失败回什么。流程与加锁规则见 [design.md](design.md)。

## 调用方式

用户态发 `D3DKMTEscape`，参数如下：

| 参数 | 取值 |
|---|---|
| `Type` | `D3DKMT_ESCAPE_DRIVERPRIVATE` |
| `pPrivateDriverData` | 缓冲起点，收发同一块 |
| `PrivateDriverDataSize` | 等于信封的 `total_size` |
| `Flags.HardwareAccess` | 该码带 `RKGPU_ESCF_LEVEL2` 时必须置 1，目前只有 `0xCC0` |
| `hDevice` | 带 `DEVICE` 或 `ADMIN` 属性的码必须给 |
| `hContext` | `0xC0A` 与 `0xC41` 用；后者填交帧用的那个上下文 |

缓冲布局：

| 区间 | 内容 |
|---|---|
| 从 0 起 32 字节 | 信封 `rkgpu_esc_hdr`：`magic` `'RKG2'`、`abi`、`total_size`、`args_size`、`status`、`code`、`user_tag` |
| 从 32 起 `args_size` 字节 | 顶层参数结构，10 个码都入出同一块 |
| 其后到 `total_size` | 嵌套数组与输出数据区，8 字节对齐 |

- 结果：信封合法时调用成功，真正的结果在信封 `status`（`RKGPU_ST_*`，NTSTATUS 数值）。
- 信封不合法回 `STATUS_INVALID_PARAMETER`，`abi` 既不是 5 也不是 4 回 `STATUS_REVISION_MISMATCH`，码表里没有的码回 `STATUS_INVALID_DEVICE_REQUEST`。这三种情况调用失败，缓冲不保证回写。
- 安全虚拟机带 `DriverKnownEscape` 的 Escape 回 `STATUS_NOT_SUPPORTED`，信封不参与解析。
- dxgkrnl 侧的复制与回传规则见 [dxgkrnl 的 Escape 一节](../../../external/dxgkrnl/other.md#Escape)。

## 版本号怎样协商

| 层 | 常量 | 谁写 | 谁读 | 不匹配时 |
|---|---|---|---|---|
| 信封 ABI | `RKGPU_WDDM_ABI_VERSION` = 5，入口另认版本 4 | 用户态，取自共享头 | 驱动逐次比较 | 不是 5 也不是 4 → `STATUS_REVISION_MISMATCH`，调用失败 |
| 码 | `RKGPU_ESC_*`，多数码沿用第 0、1 段的功能号；`0xC41`、`0xC42` 是新码 | 用户态 | 驱动查码表 | 表里没有 → `STATUS_INVALID_DEVICE_REQUEST` |
| 参数区 UAPI | `RKGPU_UAPI_ABI_VERSION` = 1，panthor 版本 1.6 | 驱动在 `0xC40` 里报出 | 用户态 | 本树内没有调用方读它 |
| 结构大小 | 各码的 `sizeof` | 用户态填 `args_size` | 驱动按码表核对 | 不等 → `STATUS_INVALID_PARAMETER` |
| 登记载荷 | `RKG_PRESENT_BLT_REG_VERSION` = 1，另有第 2 版 `RKG_PRESENT_BLT_REG_VERSION_2` = 2 | 用户态填 `Version` | 驱动在 `0xC41` 里核 | 不是 1 或 2 → 信封 `status` = `EINVAL` |

- 信封 ABI 每改一次已有结构就加 1。版本 4 的请求全部受理，只有 `0xE01` 计数块按旧长度回答；这两个版本之外都拒绝。
- 10 个码的参数结构在 4 与 5 之间没有变化。旧版用户态发这些码得到的结果与发 5 相同。
- `0xC41` 是渲染段里 `0xC40` 之后的码，与 panthor 的编号无关；码表只在 `driver/rk3588gpu_wddm.h` 的 `RKGPU_ESC_TABLE`。
- 报 panthor 1.6 的含义是 `GLB_COUNTER_EN` 已开；Mesa 不会用 1.7 的 `WB_MMAP`、`BO_SYNC`、`BO_QUERY_INFO`。
- 输出结构允许调用方给短：驱动写两者中较短的长度，多出的部分清 0；小于该类最小尺寸回 `EINVAL`。
- 输入结构允许给短：驱动拷贝两者中较短的长度，其余补 0；多出的字节非 0 回 `E2BIG`（`driver/ureq.c`）。
- mesa 的 kmod 后端不读 `0xC40`：它把驱动版本写成本地的 1.0，因为 panthor 后端的版本门槛不消费这个值。

## 码表

| 码 | 名称 | 属性 | 入参字节 | 最小出参 |
|---|---|---|---|---|
| `0xC00` | `PANTHOR_DEV_QUERY` | 渲染级 + 入出同块 | 16 | 16 |
| `0xC04` | `VM_GET_STATE` | 渲染级 + 入出同块 | 8 | 8 |
| `0xC0A` | `GROUP_GET_STATE` | 渲染级 + 入出同块 | 16 | 16 |
| `0xC0B` | `PANTHOR_TILER_HEAP_CREATE` | 渲染级 + 入出同块 | 40 | 40 |
| `0xC0C` | `PANTHOR_TILER_HEAP_DESTROY` | 渲染级 + 入出同块 | 8 | 8 |
| `0xC40` | `VERSION` | 渲染级 + 入出同块 | 152 | 152 |
| `0xC41` | `PRESENT_BLT_REG` | 渲染级 + 入出同块 | 48 | 48 |
| `0xC42` | `PRESENT_DURATION_QUERY` | 渲染级 + 入出同块 | 24 | 24 |
| `0xC80` | `DEVICE_INFO` | 渲染级 + 入出同块 | 176 | 176 |
| `0xCC0` | `ENGINE_CTL` | 管理级 + Level 2 + 入出同块 | 32 | 32 |

- 码表定义在 `driver/rk3588gpu_wddm.h` 的 `RKGPU_ESC_TABLE`；入出参大小与结构大小的对应由 `driver/escape.c` 的编译期断言核对。
- 渲染级指任何打开了设备的进程；管理级指创建设备的进程是提升的管理员。四个级别与不满足时的返回码见[诊断类 Escape 的设计 › 权限](../../diagnostics/diag-escapes/design.md#权限)。
- 虚拟机进程只能发码表里带来宾属性 `RKGPU_ESCF_GUEST` 的码，本段是 `0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`、`0xC41` 六个；其余四个码回访问拒绝，见 [reference.md](reference.md#结果码) 的 `RKGPU_ST_EACCES`。
- 调用方按码：`0xC00` 由 mesa 的 kmod Windows 后端、D3D 用户态驱动、`kmtprobe`（`escmatrix`）与 `kmtsmoke` 发；`0xC04` 由 mesa 的 kmod Windows 后端、D3D 用户态驱动与 `kmtprobe`（`state`、`escmatrix`）发；`0xC0A` 由 mesa 的 kmod Windows 后端、D3D 用户态驱动、`kmtprobe`（`state`）与 `kmtsmoke`（`-GroupState`）发；`0xC0B` 与 `0xC0C` 由 mesa 的 kmod Windows 后端、D3D 用户态驱动与 `kmtprobe`（`heap`、`escmatrix`）发；`0xC41` 由 D3D 用户态驱动发；`0xC42` 由 D3D11、D3D12 与 D3D9 三个用户态驱动的 `pfnCheckPresentDurationSupport` 发；`0xC40` 没有用户态驱动读它，只有 `kmtprobe` 的 `escmatrix` 发一次记录结果；`0xC80` 由 `gpudiag`（`engine info`）与 `kmtprobe`（`heap`、`escmatrix`）发；`0xCC0` 由 `gpudiag`（`engine start`、`engine stop`、`engine reset`、`engine fault`）与 `kmtsmoke` 发。

## 0xC00 PANTHOR_DEV_QUERY

参数结构 `struct rkgpu_panthor_dev_query`：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `type` | 4 | 用户态 | 驱动 | 只认 0～3，其余（含 panthor 主线的 `MMU_INFO`）回 `EINVAL` |
| `size` | 4 | 用户态填输出区字节数；`pointer` = 0 时由驱动回写所需大小 | 双方 | 小于该类最小尺寸回 `EINVAL` |
| `pointer` | 8 | 用户态填输出区在请求内的偏移；0 = 只查询大小 | 驱动 | 越界或未 8 对齐回 `EFAULT` |

四类查询与最小尺寸：

| `type` | 输出结构 | 大小 | 最小尺寸 | 内容 |
|---|---|---|---|---|
| 0 | `rkgpu_panthor_gpu_info` | 112 | 96 | GPU_ID、特性寄存器、present 位图、`selected_coherency` |
| 1 | `rkgpu_panthor_csif_info` | 24 | 24 | CSG 槽数、CS 槽数、CS 寄存器数与其中未保留的数量、scoreboard 数 |
| 2 | `rkgpu_panthor_timestamp_info` | 24 | 16 | 时间戳频率、当前计数、偏移 |
| 3 | `rkgpu_panthor_group_priorities_info` | 4 | 4 | 允许的组优先级掩码 |

- 要引擎 `READY`，否则回 `ENODEV`，日志写引擎状态或 rundown 的状态。
- `GPU_INFO`、`CSIF_INFO` 取引擎启动时读好的副本，不访问寄存器（`RkgEngineQueryInfo`；`RkgIo_PANTHOR_DEV_QUERY` 只做请求内的拷入拷出）。
- 时间戳频率取 `CNTFRQ`，当前计数按高、低、高读 `GPU_TIMESTAMP`，偏移读 `TIMESTAMP_OFFSET`；引擎不在 `READY` 或没上电回 `ENODEV`（`RkgQueryTimestamp`）。
- `allowed_mask` 只报 `LOW` 与 `MEDIUM`（0x3），不报 `HIGH`：mesa 用它决定向应用开放哪些优先级，报 `HIGH` 会让没过特权门的进程也去请求 `HIGH`。
- mesa 在创建设备时一次查四类，任一失败就放弃这个适配器（`pan_wddm_kmod.c`）。

## 0xC04 VM_GET_STATE

参数结构 `struct rkgpu_panthor_vm_get_state`：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `vm_id` | 4 | 用户态填 0 | 驱动 | 非 0 回 `EINVAL` |
| `state` | 4 | 驱动 | 用户态 | 恒写 `USABLE`（0） |

- VM 由 `hDevice` → `RKG_DEVICE.hKmdProcess` → `RKG_PROCESS.Vm` 取；取不到回 `EINVAL`。
- VM 不会变成不可用：页表归 VidMm，用户地址空间的页错误只杀该 VM 的组（`RkgSchedHandleMmuFaults`）。
- mesa 只用它区分 `USABLE` 与 `FAULTY`；结构要从偏移 32 读（`pan_wddm_kmod.c`）。用户态从偏移 0 读会把信封当成结构，判成设备丢失。

## 0xC0A GROUP_GET_STATE

参数结构 `struct rkgpu_panthor_group_get_state`：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `group_handle` | 4 | 用户态填 0 | 驱动 | 非 0 回 `EINVAL` |
| `state` | 4 | 驱动 | 用户态 | 三个状态位的或 |
| `fatal_queues` | 4 | 驱动 | 用户态 | 出错队列的位图 |
| `pad` | 4 | 用户态填 0 | 驱动 | 非 0 回 `EINVAL` |

- 组由 `hContext` → `RKG_CONTEXT` 的 `Group` 字段取，核魔数与所属设备。没带 `hContext`、句柄对不上、或系统上下文（没有组）都回 `EINVAL`（`RkgEscRender`）。
- `state` 的位：`TIMEDOUT`（bit0）、`FATAL_FAULT`（bit1）、`INNOCENT`（bit2）。`INNOCENT` 表示这一组按连带处理，不是主因。`fatal_queues` 只在有 `FATAL_FAULT` 时非 0（`RkgGroupEscGetState`）。
- 三个位在 `SchedLock` 下读，读出前整个结构清零；`group_handle` 的回读值恒为 0。
- mesa 把上下文句柄填进 `D3DKMT_ESCAPE.hContext`，驱动收到的就是这个句柄（`pan_wddm_kmod_submit.c`）。

## 0xC0B / 0xC0C TILER_HEAP

`struct rkgpu_panthor_tiler_heap_create`：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `vm_id` | 4 | 用户态填 0 | 驱动 | 非 0 回 `EINVAL` |
| `initial_chunk_count` | 4 | 用户态 | 驱动 | 0、或大于 `max_chunks` 回 `EINVAL` |
| `chunk_size` | 4 | 用户态 | 驱动 | 不是 4 KiB 对齐、或不在 128 KiB～8 MiB 之间回 `EINVAL` |
| `max_chunks` | 4 | 用户态 | 驱动 | 同上 |
| `target_in_flight` | 4 | 用户态 | 驱动 | 不校验；存进堆簿记，申请新 chunk 时判是否继续增长 |
| `handle` | 4 | 驱动 | 用户态 | 进程内的 heap id |
| `tiler_heap_ctx_gpu_va` | 8 | 驱动 | 用户态 | 堆上下文的 GPU 地址 |
| `first_heap_chunk_gpu_va` | 8 | 驱动 | 用户态 | 首个 chunk 的 GPU 地址 |

- `handle` 是进程内 heap id（0～每个池的槽数 − 1），不是 `vm_id` 与 heap id 的组合（`RkgHeapEscCreate`）。
- 池满回 `EBUSY`，内存不够回 `ENOMEM`，池在分 chunk 期间被销毁回 `EINVAL`（`RkgHeapCreate`）。
- `struct rkgpu_panthor_tiler_heap_destroy`：`handle` 传 `CREATE` 得到的 id，`pad` 必须 0；id 超出槽数或该槽是空的回 `EINVAL`（`RkgHeapDestroyLocked`）。
- 两个码都要引擎 `READY`，由 `hDevice` → 进程 → VM 定位；VM 取不到回 `EINVAL`。
- 增长条件：正在执行的 render pass 数不超过 `target_in_flight`，且 chunk 数没到上限（`JsHeapGrowAllowed`）。
- mesa 侧 `TILER_HEAP_CREATE` 只填四个尺寸参数，`vm_id` 留 0（`pan_wddm_kmod_submit.c`）。

## 0xC40 VERSION

出参 `struct rkgpu_version`，152 字节，字段全由驱动填（`RkgIo_VERSION`）：

| 字段 | 值 |
|---|---|
| `version_major`、`version_minor`、`version_patchlevel` | 1、6、0 |
| `uapi_abi` | 1 |
| `caps` | 恒置 `RKGPU_CAP_HISTORY_BUFFER`（bit 5）；3.0 档起 `StartDevice` 查询系统之后，系统允许打开 `KMD_SIGNAL_CPU_EVENT` 时置 `RKGPU_CAP_KMD_CPU_EVENT`（bit 6），允许打开 `SHARE_BACKING_STORE_WITH_KMD` 时置 `RKGPU_CAP_SHARE_BACKING_STORE`（bit 7）；`StartDevice` 之前与 2.7 档这两位为 0。驱动没有 syncobj，`SYNCOBJ` 与 `SYNCOBJ_TIMELINE` 不置；`VM_BIND_ASYNC`、`FLUSH_ID_PAGE`、`BO_WB_MMAP` 也不置 |
| `name` | `"panthor"` |
| `date` | `"20261008"` |
| `desc` | `"RK3588 GPU, rk3588gpu.sys (WDDM 3.0)"`：WDDM 名按编译的 DDI 级别取 `ddilevel.h` 的表，缺省 30 报 `3.0`；只计算变体多 `MCDM` |
| `driver_version` | 与设备驱动版本同一字符串 |

- 入参被忽略：驱动先整个清零再重填。
- `desc` 是固定字符串，不随接口级别变化；驱动实际上报给系统的 WDDM 版本按接口级别取（`RkgDdiLevelWddmVersion`），两者不看齐。
- 任何引擎状态都能回答，启动设备之前也能回答。
- 本树内没有调用方：mesa 不查，`gpudiag` 的码表里有这一行但没有命令发它。
- 同一结构经适配器私有信息通道报出同一组值（panthor 1.6.0、`uapi_abi` 1、`caps` 同上、date 20261008）。见[适配器私有信息](../adapter-private-info/README.md)。

## 0xC41 PRESENT_BLT_REG

用户态驱动把预先编好的 GPU 拷贝模板流登记给交帧用的那个上下文。每帧交帧时，内核按这份登记与分配记录，往这次 Present 的 DMA 缓冲里写参数块与 `MOV48`、`MOV32`、`CALL` 三条指令，像素由模板流在应用自己的队列上拷贝（`driver/dispout_pblt.c`）。

参数结构 `RKG_PRESENT_BLT_REG`，48 字节，入出同一块：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `Magic` | 4 | 用户态填 `RKG_PRESENT_BLT_REG_MAGIC`（`'PBRG'`） | 驱动 | 不等回 `EINVAL`，原因 `fields: magic` |
| `Version` | 2 | 用户态填 1 或 2 | 驱动 | 不是 1 或 2 回 `EINVAL`，原因 `fields: version` |
| `SrcFormat` | 2 | 用户态填源后备缓冲的 `D3DDDIFMT_*` | 驱动 | 第 1 版只认 21、22、87、88（32 位 RGB 的四个值）；第 2 版另收 31（`A2B10G10R10`）。其余回 `EINVAL`，原因 `fields: SrcFormat` |
| `Flags` | 4 | 用户态填 0 | 驱动 | 非 0 回 `EINVAL`：模板的选择只由格式定 |
| `GroupSize` | 4 | 用户态填一个工作组的调用数 | 驱动 | 4～1024、且是 4 的倍数，否则回 `EINVAL`，原因 `fields: GroupSize` |
| `QueueIndex` | 4 | 用户态填模板流所在的队列号 | 驱动 | 必须小于该上下文的队列条数，否则回 `EINVAL`，原因 `fields: QueueIndex` |
| `TemplateSize` | 4 | 用户态填普通模板流的字节数 | 驱动 | 1～4096；两段都是 0 时按清除处理 |
| `SwapSize` | 4 | 用户态填红蓝交换模板流的字节数 | 驱动 | 同上 |
| `Reserved` | 4 | 第 1 版填 0；第 2 版填第三段“10 位转换”模板流的字节数 | 驱动 | 第 1 版不核；第 2 版要求 1～4096，原因 `fields`，字段 `TemplateVa/TemplateSize/SwapVa/SwapSize/Reserved (version 2 conversion template size)` |
| `TemplateVa` | 8 | 用户态填普通模板流的 GPU 地址 | 驱动 | 非 0，否则回 `EINVAL`；内核不核它在进程里的映射 |
| `SwapVa` | 8 | 用户态填红蓝交换模板流的 GPU 地址 | 驱动 | 同上 |

- 第 2 版的第三段地址不占字段：按 `SwapVa` 加 `SwapSize` 向上对齐 64 字节派生（`RkgDispCalcPBltConvVa`）。三段模板流由用户态排在同一页分配里，逐项 64 字节对齐。
- 只有普通上下文能登记。没带 `hContext`、句柄不属于这个设备回 `EINVAL`（原因 `context`）；系统上下文回 `EINVAL`（原因 `system-context`）；空上下文回 `EINVAL`（原因 `null-context`）；所属设备的引擎对象已收起回 `ENODEV`（`RkgEscPresentBltReg`）。
- 两段长度都为 0 时按清除处理，仍核魔数与版本；清除只认版本 1。一块没填的缓冲不该清掉别的上下文的登记。
- 队列号按交帧上下文的队列条数核，取自 `RKG_CONTEXT` 的 `Group` 的 `QueueCount`。
- 同一个上下文再登记一次就换掉旧副本，旧的 GPU 地址不再被使用，内核计一次覆盖。
- 副本是 48 字节的整块拷贝，存在 `RKG_CONTEXT` 的 `PBltReg` 字段里，由 `PBltLock` 护。
- `RkgContextDestroy` 清掉副本并写一行 `released its present blt registration`；副本在 `RKG_CONTEXT` 里，随上下文还池，没有单独的分配。
- 登记只记录模板流的地址与长度，内核不读模板流的内容、不核着色器与描述符。
- 源格式配 10 位目的时用第三段转换模板；第 1 版登记遇到 10 位源时该帧被拒，原因串是 `no 10-bit conversion template in the version-1 registration`（`RkgDispCalcPBltConvReady`、`RkgDispCalcPBltSwap`）。
- 读这份副本的是 `DxgkDdiPresent` 的 GPU 拷贝路线，见 [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)。

## 0xC42 PRESENT_DURATION_QUERY

用户态驱动查询内核：本显示源在请求的一帧时长附近有哪些可达时长。载荷 `RKG_PRESENT_DURATION_QUERY`，24 字节，入出同一块；定义在 `driver/rk3588gpu_uapi.h` 的第 7.1 节。

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `Version` | 4 | 用户态填 1 | 驱动 | 不是 1 回 `STATUS_INVALID_PARAMETER`，原因 `version` |
| `VidPnSourceId` | 4 | 用户态 | 驱动 | 0～2，越界回 `STATUS_INVALID_PARAMETER`，原因 `source` |
| `DesiredPresentDuration` | 4 | 用户态，100 ns | 驱动 | 0 = 缺省刷新率；`0xFFFFFFFF` 按 0 处理 |
| `ClosestSmallerDuration` | 4 | 驱动 | 用户态 | 不大于请求值的最大可达时长，没有为 0 |
| `ClosestLargerDuration` | 4 | 驱动 | 用户态 | 不小于请求值的最小可达时长，没有为 0 |
| `Reason` | 4 | 驱动 | 用户态 | 0 = 支持，其余是原因码 |

- 码表的入参与最小出参都是 24 字节，`args_size` 不是 24 时在信封一层回 `STATUS_INVALID_PARAMETER`。
- 没有显示上下文时回 `STATUS_INVALID_DEVICE_STATE`，原因写一次。
- 其余情形一律返回成功：不支持时两个回答为 0、`Reason` 写原因码（0 也是"支持、按名义帧长"）。
- 回答的计算与三个用户态驱动的处置见[呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/README.md)；原因码表见它的 [reference.md](../../../display/scanout/present-duration/reference.md#原因码)。
- 这个码需要 `hDevice`、不需要 `hContext`：属性是渲染级，带 `DEVICE`，任何打开了设备的进程都可以发；没带合法 `hDevice` 时回 `RKGPU_ST_EACCES`。

## 0xC80 DEVICE_INFO

出参 `struct rkgpu_device_info`，176 字节。全部字段由驱动填，用户态只读（`RkgIo_DEVICE_INFO`）。

| 字段 | 来源 | 备注 |
|---|---|---|
| `hw_state` | 设备的上电与固件状态 | 渲染引擎可用时是 `FW_RUNNING` |
| `engine_state` | 引擎状态 | `OFF`、`READY`、`RESETTING`、`LOST`、`SUSPENDED` |
| `gpu_id` | 引擎缓存的 `GPU_ID`；引擎没启动时取设备的 `GPU_ID` | |
| `csg_slots_total`、`csg_slots_used` | CSG 槽数与占用 | 本板 8 |
| `user_as_total`、`user_as_used` | `AS_PRESENT` 去掉 AS0 后的位数、已占用数 | 本板 7 |
| `render_files` | 保留字段 | 恒 0：驱动没有渲染文件对象 |
| `groups`、`vms` | 全设备计数 | |
| `syncobjs` | 恒 0：驱动没有 syncobj | |
| `user_mappings`、`orphan_mappings` | 用户映射与孤儿映射数 | 恒 0：驱动没有用户映射 |
| `bo_count`、`bo_bytes`、`kernel_bo_bytes` | BO 数量与字节数 | `kernel_bo_bytes` 只算内核 BO |
| `jobs_submitted`、`jobs_completed` | 作业计数 | |
| `reset_count` | 整卡复位次数 | |
| `engine_reset_count` | 单引擎复位成功次数 | 整卡计数不动，单引擎另计 |
| `last_reset_reason` | 最近一次复位原因 | 8 = TDR，驱动内部码 |
| `watchdog_ms` | 看门狗周期 | 固定 12000，没有注册表读取路径 |
| `job_timeout_ms` | 作业超时 | 缺省 5000，注册表可调 |
| `reserved[7]` | 保留 | 恒 0 |

- 引擎对象不存在（`Req->Eng` 为空）回 `ENODEV`。
- 开发者工具拿它判计数与占用：`gpudiag` 输出 `engine info` 与 bringup 自检，`kmtprobe` 用 `kernel_bo_bytes` 判建堆前后的增量（每次建堆至少加 2 个 chunk 的字节，销毁后只剩池上下文的 8 KiB）。
- 本板的 CSG 槽数与 `AS_PRESENT` 见 [Mali-G610 的板上实测值](../../../external/mali-g610/board.md)。

## 0xCC0 ENGINE_CTL

参数结构 `struct rkgpu_engine_ctl`：

| 字段 | 宽度 | 谁填 | 谁读 | 驱动校验 |
|---|---|---|---|---|
| `op` | 4 | 用户态 | 驱动 | 1 启动、2 停止、3 复位、4 故障注入、5 推迟致命错误 |
| `flags` | 4 | 用户态 | 驱动 | 只认 `FORCE`（0x1），且只有停止能带；故障注入与推迟要求 0 |
| `timeout_ms` | 4 | 用户态 | 驱动 | 启动、停止、复位被夹到 4000（0 或超上限都按 4000）；推迟要求 1～500，超范围拒绝而不夹取 |
| `reason` | 4 | 驱动 | 用户态 | 复位后回 `MANUAL`（7）；故障注入回显入参 |
| `engine_state` | 4 | 驱动 | 用户态 | 操作结束时的引擎状态 |
| `hw_state` | 4 | 驱动 | 用户态 | 第 0 段的上电状态 |
| `elapsed_us` | 8 | 驱动 | 用户态 | 耗时 |

- 启动要求引擎 `OFF`，已不在 `OFF`（`READY`，或 `LOST`、`RESETTING` 要先停止）回 `EBUSY`；引擎在 `OFF` 而硬件状态不是 `FW_RUNNING`、没上电、或固件接口没就绪时回 `ENODEV`（`RkgEngineStartLocked`）。
- 停止不论是否带 `FORCE` 都先让所有组失效再停（`FORCE` 只写进日志）；复位要求 `READY`，成功后 `reason` = `MANUAL`（`RkgIo_ENGINE_CTL`）。
- 等 `CtlLock` 超时回 `EBUSY`，日志写 `engine_ctl op %u: CtlLock busy for %u ms (another operation or a reset holds it)`。
- 五个子操作的参数校验、引擎状态判定与出参回写只在 `RkgIo_ENGINE_CTL`（`driver/engine.c`）一处；Escape 层只转交。启动、停止、复位的 `timeout_ms` 也只在那里夹到 4000 一次。
- 参数被拒时写一行 `W engine_ctl op <n> refused -> 0x<状态>: <字段> = <取值>`，每个原因只写第一次，之后只计数：`op` 不在 1～5、`flags` 不合规、故障注入的 `reason` 不在 1～6、推迟的 `timeout_ms` 不在 1～500、复位与故障注入与推迟时引擎不是 `READY`。
- `op` = 4 是故障注入：`reason` 取 1～6、`flags` 为 0、引擎 `READY`，只置引擎故障并等系统 TDR，不自己复位。
- `op` = 5 是测试钩子：`timeout_ms` 取 1～500、`flags` 为 0、引擎 `READY`，推迟调度线程读到的下一个 CS 致命错误，一次性（`RkgSchedDeferFatalArm`）。
- 管理级 + Level 2：要提升的管理员，且 `Flags.HardwareAccess` 置 1。
- `gpudiag` 的 `engine start`、`engine stop`、`engine reset` 用它，`engine fault <1..6>` 用它发 `op` = 4；`engine info` 不发它，发 `0xC80`。

## 结果码

渲染段会回的信封 `status`（`driver/rk3588gpu_uapi.h` 的 `RKGPU_ST_*`）：

| 名字 | NTSTATUS | 本段的情形 |
|---|---|---|
| `RKGPU_ST_OK` | 0 | 成功（`0xC41` 的登记、覆盖、清除都算） |
| `RKGPU_ST_EACCES` | `STATUS_ACCESS_DENIED` | 没带 `hDevice`；管理级码的调用进程不是提升的管理员；虚拟机进程发了不带来宾属性 `RKGPU_ESCF_GUEST` 的码 |
| `RKGPU_ST_EINVAL` | `STATUS_INVALID_PARAMETER` | 参数不合法：保留字段非 0、查询类型不认识、尺寸不符、Level 2 没置 `HardwareAccess`、`0xC41` 的任何拒绝、`0xC42` 的版本与源号 |
| `RKGPU_ST_EFAULT` | `STATUS_ACCESS_VIOLATION` | 请求内偏移越界或未对齐 |
| `RKGPU_ST_E2BIG` | `STATUS_INVALID_BUFFER_SIZE` | 用户结构比内核结构长，且多出的字节非 0 |
| `RKGPU_ST_ENODEV` | `STATUS_INVALID_DEVICE_STATE` | 引擎不在 `READY`、引擎的 rundown 已收掉、设备已丢失、`0xC41` 时引擎对象已收起、`0xC42` 时没有显示上下文 |
| `RKGPU_ST_EBUSY` | `STATUS_DEVICE_BUSY` | 堆槽位已满、`CtlLock` 获取超时 |
| `RKGPU_ST_ENOMEM` | `STATUS_INSUFFICIENT_RESOURCES` | 内核 BO 或堆内存不够 |

- 信封本身不合法时 DDI 直接以失败完成，结果不在 `status` 里：参数无效、版本不符、码不认识三种，见“调用方式”一节。
- 安全虚拟机带 `DriverKnownEscape` 的 Escape 回 `STATUS_NOT_SUPPORTED`，也不写信封。
- `0xC41` 的拒绝原因不靠返回码区分，全回 `EINVAL`，原因写在日志行里：`context`、`system-context`、`null-context`、`fields`。

## 日志行

日志用 `GpuLog` 写，级别字母为 `'D'`（调试）、`'I'`（信息）、`'W'`（警告）、`'E'`（错误）。日志环与落盘见 [内核日志](../../diagnostics/kernel-log/README.md)。

| 级别 | 格式 | 含义 |
|---|---|---|
| `'D'` | `escape: unknown code 0x%x` | 码表里没有这个码 |
| `'W'` | `escape %s refused: device %p not created by an elevated administrator` | 管理级码的调用进程没有提升权限 |
| `'W'` | `escape: render engine entry refused: engine is SUSPENDED, not Ready; ...` | 引擎已挂起，要引擎的码进不来；每种原因只写第一次 |
| `'W'` | `escape %s (0x%x) refused at VM guest: VM process may only send codes marked for guests (...); device %p, pid %p; later refusals of this code at this step are only counted` | 虚拟机进程发了不带来宾属性的码；每个码只写第一次，之后只计数。括号里的字段见[Escape 与诊断接口的限制 › reference.md](../../../virtualization/kmd-pv/escape-policy/reference.md) |
| `'W'` | `escape %s (0x%x) refused: secure VM may only send DriverKnownEscape escapes (...)` | 安全虚拟机发了不带 `DriverKnownEscape` 的码 |
| `'W'` | `escape: DriverKnownEscape type %lu size %lu refused: secure VM may only send known escapes and this driver implements none (...)` | 安全虚拟机带 `DriverKnownEscape` 的 Escape；类型越界或不足 4 字节时点明 |
| `'W'` | `engine: escape entry refused: state is %s but the rundown is completed; ...` | 引擎状态是 `READY` 但 rundown 已收掉；三个入口共用一行，只写第一次 |
| `'D'` | `escape %s -> 0x%08x` | 该码失败，带码名与 `status` |
| `'I'` | `engine_ctl op %u flags %x begin (engine %s, HwState %s)` | 引擎操作开始 |
| `'W'` | `engine_ctl op %u: CtlLock busy (another operation or a reset holds it)` | 没取得 `CtlLock` |
| `'I'`/`'W'` | `engine_ctl op %u -> 0x%08x, engine %s, HwState %s (%llu us)` | 引擎操作结果 |
| `'W'` | `engine_ctl: FAULT_INJECT reason %u ...` | 注入了一次引擎故障 |
| `'I'` | `engine_ctl: DEFER_FATAL armed %u ms: ...` | 设置了一次致命错误推迟 |
| `'W'` | `engine: start refused, HwState %s (run gpudiag bringup first)` | 启动时硬件状态不到固件运行 |
| `'D'` | `heap: vm %u heap %u created: %u x %u KiB (max %u, target %u), ctx %llx first chunk %llx` | 建了一个 tiler 堆 |
| `'D'` | `heap: vm %u heap %u destroyed` | 销毁了一个 tiler 堆 |
| `'I'` | `escape PRESENT_BLT_REG: context %p registered: magic 0x%08x version %u flags 0x%x src fmt %u group %u queue %u template %llx/%u swap %llx/%u reserved %u (device %p)` | 登记成功 |
| `'I'` | `escape PRESENT_BLT_REG: context %p overwrote the previous registration: ...` | 覆盖了已有副本 |
| `'I'` | `escape PRESENT_BLT_REG: context %p cleared (...), device %p` | 清除了已有副本；本来没有副本时括号里是 `nothing was registered` |
| `'W'` | `escape PRESENT_BLT_REG refused: reason %s: %s, field %s; ...` | 载荷不合格；原因只有 `fields` 时带字段级原因 |
| `'W'` | `escape PRESENT_BLT_REG refused: reason %s; ...` | 调用对象不对（`context`、`system-context`、`null-context`）；每种原因只写第一次 |
| `'I'` | `ddi: context %p released its present blt registration (template %llx/%u swap %llx/%u, queue %u) %s` | 上下文销毁时释放副本 |
| `'I'` | `esc: present duration query source %lu desired %lu -> smaller %lu larger %lu (%s)` | 呈现时长查询的回答；每源前 3 次逐条写，之后每 256 次一行 |
| `'W'` | `escape PRESENT_DURATION_QUERY refused: version %lu (only %u), source %lu desired %lu, device %p` | 版本不是 1；只写第一次 |
| `'W'` | `escape PRESENT_DURATION_QUERY refused: source %lu (0..%u), desired %lu, version %lu, device %p` | 源号越界；只写第一次 |
| `'W'` | `escape PRESENT_DURATION_QUERY refused: no display context (Dev->Disp is NULL), source %lu desired %lu` | 没有显示上下文；只写第一次 |

## 计数器

- 每次渲染类 Escape 记一格 `Diag.EscapeBySeg[1]`；0x800 段记 `[0]`，其它码记 `[2]`（`RkgEscSegIndex`）。
- 这一格经 `0xE01` 诊断计数块读出，见 [计数器与故障注入](../../diagnostics/counters-fault-injection/README.md)。
- `0xC41` 另有四组计数，记在 `RKG_WSTAT` 的 `PBlt*` 字段，不进 `0xE01`：

| 计数 | 含义 |
|---|---|
| `PBltRegs` | 成功的登记次数（含覆盖已有副本的） |
| `PBltOverwrites` | 其中覆盖了已有副本的次数 |
| `PBltClears` | 清除次数（含本来就没有副本的） |
| `PBltRejects` | 拒绝总数；按原因分在 `PBltReasons[]`，下标 0 = `context`、1 = `system-context`、2 = `null-context`、3 = `fields` |

- `0xC42` 的调用次数与三种拒绝只用于日志限频，不进 `0xE01`，也不导出。

- 停设备时这一组随已有的计数行输出。停止设备传的原因串是 `stop device`；从开始到停设备共登记一次、拒绝两次（一次系统上下文、一次字段）时，行原文为：

  ```text
  diag: stop device: present blt reg counts: regs=1 overwrite=0 clear=0 reject=2 ctx(0)=0 system(1)=1 null(2)=0 fields(3)=1
  ```

  后四格按原因分，括号里是 `PBltReasons[]` 的下标。四个计数全为 0 时不输出这一行；一行放不下时按 `(cont.)` 续行（`RkgDiagLineAdd`、`RkgDiagLineFlush`）。
