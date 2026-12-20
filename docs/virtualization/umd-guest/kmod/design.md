# kmod Windows 后端的设计

本文写 mesa `pan_kmod` 的 Windows 后端在来宾里的设计：适配器枚举与识别，以及私有数据要满足的两条半虚拟化要求。来宾把一块 GPU 报成两条本驱动适配器时只交一条给 Vulkan、OpenGL 与 OpenCL；枚举个数按第二次调用填入的个数取；私有数据不含进程相关的值，一条消息最多 128 KB。要求与结论见 [README.md](README.md)。

## 适配器枚举与识别

Vulkan 的 PanVK、OpenGL 的 zink 与 OpenCL 的 rusticl 都经 `pan_wddm_kmod_enumerate_adapters` 找本驱动的适配器，OpenCL 经 pipe-loader 采用同一条枚举。每个交给它们的 LUID 变成一个物理设备。宿主上这条路径给一个设备；来宾里同一块 GPU 会被系统报成两条本驱动适配器；只按应答 magic 判定时，两条都会交出去。

### 来宾把一块 GPU 报成两条适配器

来宾的 `EnumAdapters3(computeonly + displayonly)` 列出 3 个适配器，其中两条是本驱动（开发板实测）：

```
SMOKE-00 INFO step=adapter index=0 luid=0x00000000:0x0001E677 ... render=0 display=1 ... priv_nt=0x00000000(SUCCESS) ours=1 ours_display=0 how=qai-magic
SMOKE-00 INFO step=adapter index=1 luid=0x00000000:0x0001E81E ... render=1 display=0 ... priv_nt=0x00000000(SUCCESS) ours=1 ours_display=0 how=qai-magic
```

两条的私有查询都返回 `'QKGR'`。当判定只认 magic 时，display=1 render=0 与 render=1 display=0 两条都交给 PanVK，来宾的 `vkmini` 报 2 个设备（开发板实测）：

```
physical devices: 2 (15.518 ms)
device[0] Mali-G610 MC4 ...
device[1] Mali-G610 MC4 ...
RESULT devices=2 mali=2 exit=0
```

宿主上只有 Mali 与 Microsoft Basic Render 两条，Mali 是 `type=0x10B render=1 display=1`，Basic Render 是 `type=0x105 render=1 display=0 soft=1`；宿主只报一个设备（开发板实测）。

### 判定规则

判定函数 `pan_wddm_kmod_adapter_verdict` 只接收输入、不发 D3DKMT 调用、不写日志，单测直接输入开发板上的原值（`pan_wddm_kmod_priv.h`）。顺序如下：

1. 按 LUID 打开失败：不是本驱动，不查询。没有句柄时查询只会得到误导的返回码。
2. 类型查询成功且 `IndirectDisplayDevice` 置位：间接显示设备，排除。这一步在 magic 之前，即使它回 `'QKGR'` 也不认。
3. 私有查询成功且应答 magic 是 `'QKGR'`：
   - 类型查询成功、类型值非 0 且 `RenderSupported=0`：归显示适配器一侧，返回 `PAN_WDDM_ADAPTER_OURS_DISPLAY`，不交给 Vulkan、OpenGL 与 OpenCL。
   - 其余：本驱动的渲染侧，返回 `PAN_WDDM_ADAPTER_OURS`。
4. 其它：不是本驱动。

类型值清零或类型查询失败时位域不可读，按 magic 规则认：magic 对就交给 PanVK。单测 `pan_wddm_kmod_adapter_test.c` 的用例 `zero type value, magic ok` 核对这一条。

| 结论 | 条件 | 交给 Vulkan、OpenGL 与 OpenCL | 板上例子 |
|---|---|---|---|
| `ours` | 打开成功，私有查询回 `'QKGR'`，类型值 0 或 `RenderSupported=1` | 是 | 宿主 Mali `type=0x10B`；来宾渲染侧 `render=1 display=0` |
| `display-only` | 打开成功，私有查询回 `'QKGR'`，类型值非 0 且 `RenderSupported=0` | 否 | 来宾显示侧 `render=0 display=1` |
| `indirect` | 类型查询成功且 `IndirectDisplayDevice=1` | 否 | 宿主内置虚拟显示器 `type=0x342` |
| `not ours` | 打开失败、私有查询失败或应答 magic 不对 | 否 | 宿主 Basic Render `type=0x105 soft=1` |

来宾两条本驱动适配器的类型值板上只给出了 render 与 display 位；其余位按宿主同款驱动的 acg 位推 `[推断]`。判定只用 render 位与类型值是否为 0，不依赖其它位。

### 枚举个数与空句柄

`D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 都是两段式调用：第一次只查询个数，第二次填表。开发板实测第二次调用后的条数：宿主 2 条、来宾 3 条。按第一次的个数循环时，查询中多出一项 `hAdapter=0`、LUID 全 0 的项（开发板实测）。开发板上没有记录第一次的返回值；按多出的这一项，第一次的个数比第二次填入的多一个：宿主 3 与 2，来宾 4 与 3 [推断]。第二次调用后，`NumAdapters` 才是实际填入的个数。

当按第一次的个数循环时，多出的清零项也会被查询；dxgkrnl 对 0 句柄返回 `STATUS_INVALID_PARAMETER`（`0xC000000D`），宿主与来宾的日志都出现下面一行（开发板实测）：

```
MESA: error: pan_wddm_kmod: KMTQAITYPE_ADAPTERTYPE failed (nt=0xC000000D, hAdapter=0x0, luid=00000000:00000000); identifying this adapter by the 'QKGR' reply magic only
```

本后端的做法：

1. 第二次调用后用 `pan_wddm_kmod_enum_size(sizing, filled)` 取个数，取较小值。成功路径上 `filled` 不会大于 `sizing`；大于时第二次调用回了 `STATUS_BUFFER_TOO_SMALL`，枚举按失败返回（`pan_wddm_kmod_enum_size`，`pan_wddm_xport.h`；`kmt_enum_adapters`，`pan_wddm_xport_kmt.c`）。
2. 清零项（`hAdapter=0` 且 LUID 为 0）不打开、不查询。它只写第一次日志，之后只计数（`pan_wddm_kmod.c` 的 `pan_wddm_kmod_enumerate_adapters`；`pan_wddm_kmod_priv.h` 的 `pan_wddm_kmod_adapter_slot_usable`）。
3. 每个适配器按 LUID 用 `D3DKMTOpenAdapterFromLuid` 自己打开一个句柄，用它查类型与私有数据，查完关闭。枚举给出的句柄仍是打开状态，识别后关闭（`pan_wddm_kmod_enumerate_adapters`、`wddm_adapter_probe`，`pan_wddm_kmod.c`）。
4. 按 LUID 打不开时，日志写适配器序号、LUID 与返回码，按不是本驱动跳过，不再发查询（`pan_wddm_kmod_enumerate_adapters`）。

`pan_wddm_kmod_dev_create` 在指定了 LUID 时也按 LUID 打开；没指定 LUID 时枚举找第一个渲染侧适配器，同样跳过清零项（`pan_wddm_kmod_dev_create`，`pan_wddm_kmod.c`）。指定 LUID 时直接按 LUID 打开后建设备，不再判定渲染侧；调用方传入的 LUID 都来自已经过滤的枚举，渲染侧只在枚举一侧判定，这里不重复判定。

### 日志行

信息级的行在开发板上带 `MESA: info: ` 前缀，错误级的行带 `MESA: error: ` 前缀；下面是消息本身的原文。逐适配器一行，前缀之后是 `pan_wddm_kmod: `。枚举开始、每个适配器的结论、显示侧拒绝与间接显示拒绝是信息级；汇总在至少一个适配器交出时是信息级，一个也没有时是错误级；其余各行是错误级。

| 什么时候 | 原文 |
|---|---|
| 枚举开始（信息级） | `adapter enumeration: <N> adapter(s)` |
| 每个适配器（信息级） | `adapter[<i>] luid=<高>:<低> open_nt=0x<..> type_nt=0x<..> type=0x<..> render=<0\|1> display=<0\|1> soft=<0\|1> indirect=<0\|1> -> <结论>, <given to Vulkan\|not given to Vulkan>` |
| 汇总（交出个数为 0 时错误级，否则信息级） | `<给出去的个数> of <枚举个数> adapter(s) given to Vulkan/OpenGL/OpenCL: <LUID 列表\|none>` |
| 显示侧拒绝（信息级） | `adapter not given to Vulkan, it is the display side of our driver (luid=<高>:<低>, KMTQAITYPE_ADAPTERTYPE type=0x<..> RenderSupported=0 DisplaySupported=<0\|1>); only render-capable adapters are used` |
| 按 LUID 打开失败 | `D3DKMTOpenAdapterFromLuid failed for adapter[<i>] (luid=<高>:<低>, nt=0x<..>); not ours, not queried` |
| 清零项 | `adapter[<i>] is a zeroed entry (hAdapter=0, luid=00000000:00000000), skipped without a query` |
| 间接显示拒绝（信息级） | `adapter rejected, it is an indirect display device (hAdapter=0x<..>, luid=<高>:<低>, KMTQAITYPE_ADAPTERTYPE type=0x<..> IndirectDisplayDevice=<0\|1>); its private reply is not trusted` |

`<结论>` 取 `ours`、`display-only`、`indirect`、`not ours` 四个词之一（`wddm_adapter_kind_name` 与 `pan_wddm_kmod_enumerate_adapters`，`pan_wddm_kmod.c`）。

来宾上的结果（开发板实测）：枚举 3 条，`adapter[0] type=0x10A render=0 display=1` 是 `display-only, not given to Vulkan`，`adapter[1] type=0x181 render=1 display=0` 是 `ours, given to Vulkan`，`adapter[2] type=0x105 render=1 display=0 soft=1` 是 `not ours`。来宾的汇总行预期为 `1 of 3 adapter(s) given to Vulkan/OpenGL/OpenCL: 00000000:0001E81E`。宿主上的预期：枚举 2 条，Mali 是 `ours, given to Vulkan`，Basic Render 是 `not ours, not given to Vulkan`，汇总 `1 of 2 adapter(s) ...: 00000000:0000B214`。

## 两条要求

微软对半虚拟化驱动的要求原文与出处见[提交与私有数据](../../kmd-pv/submit-private/README.md)的"核对的原则"：

1. 私有数据不得含进程相关的值：CPU 指针、内核或用户句柄、进程号。GPU 地址不算，它在调用进程自己的 GPU 地址空间里有效。
2. 一条 VMBus 消息的私有数据最多 128 KB = 131072 B。

第 2 条由系统在来宾一侧强制，宿主收不到超限的消息 `[推断]`。用户态这一侧能做的只有两件事：不要造出超限的消息；需要造出超限的消息时留一行日志，便于在开发板上查。

## 逐结构核对

本后端送出的私有数据只有下面几条。字段布局都在共享头 `driver/rk3588gpu_wddm.h`，本节只写与本要求有关的字段。

### `RKG_ALLOC_PRIV2`（48 B，建分配，每个分配一份）

| 字段 | 本后端填的 | 进程相关 |
|---|---|---|
| `Base.Magic`、`Base.Version` | 魔数与版本 2 | 否 |
| `Base.Flags` | 行为位（不可锁、无缓存） | 否 |
| `Base.BoFlags` | 0 | 否 |
| `Base.ExclusiveVmSeq` | 0（WDDM 没有 VM 代号） | 否（填 0，`wddm_bo_alloc`） |
| `Base.Label` | 0 | 否（填 0） |
| `Size`、`Alignment` | 请求大小、0 | 否 |

结论：两个进程相关的字段都是 0。单测 `pan_wddm_priv_msg` 用假回调表建一次分配，逐字段核对这一点。

### `RKG_CTX_PRIV`（104 B，建组一份）

组优先级、三类核的最大核数、核掩码、队列数与每个队列的优先级与环大小（`pan_wddm_kmod_group_create`，`pan_wddm_kmod_submit.c`）。没有指针、句柄或进程号。

### `RKG_SUB_PRIV`（336 B，提交一份）

`QueueCount`、每个队列的 `QueueIndex`、`StreamAddr`、`StreamSize`、`LatestFlush`（恒 0）、`FenceGpuVa` 与 `FenceValue`（恒 0）（`pan_wddm_kmod_group_submit`，`pan_wddm_kmod_submit.c`）。`StreamAddr` 是命令流的 GPU 地址，在调用进程自己的 GPU 地址空间里有效，换进程不会失效，不属于进程相关的值。

### `RKG_QAI_PRIV_HDR`（20 B，认适配器）

魔数、版本、类型与长度（`wddm_adapter_probe`，`pan_wddm_kmod.c`；结构 `RKG_QAI_PRIV_HDR`，`driver/rk3588gpu_wddm.h`）。没有进程相关的值。`0xC00` 不用这个头，它另用 32 B 信封头加 16 B 参数结构；参数结构里的 `pointer` 是**请求内的偏移**，不是指针（信封头 `rkgpu_esc_hdr`，`driver/rk3588gpu_wddm.h`；`wddm_dev_query`，`pan_wddm_kmod.c`；`struct rkgpu_panthor_dev_query`，`driver/rk3588gpu_uapi.h`）。

### 五个 Escape 的参数

| 码 | 大小 | 内容 | 进程相关 |
|---|---|---|---|
| `0xC00` | 16 B | 查询类型、长度、请求内偏移 | 否 |
| `0xC04` | 8 B | `vm_id` 恒 0、状态出参 | 否 |
| `0xC0A` | 16 B | 组句柄、状态与致命队列出参 | 否 |
| `0xC0B` | 40 B | VM 号、块数、块大小、堆句柄与两个 GPU 地址出参 | 否 |
| `0xC0C` | 8 B | 堆句柄 | 否 |

后四条的布局见 `driver/rk3588gpu_uapi.h` 的 `struct rkgpu_panthor_vm_get_state`、`rkgpu_panthor_group_get_state`、`rkgpu_panthor_tiler_heap_create` 与 `rkgpu_panthor_tiler_heap_destroy`。`0xC0B` 是 40 B：6 个 4 B 字段加 2 个 8 B 地址，本后端按 40 B 填（`pan_wddm_kmod_tiler_heap_create`，`pan_wddm_kmod_submit.c`）。`0xC04` 与 `0xC0A` 的入参字段全 0：前者 `vm_id` 是保留字段，后者 `group_handle` 由 `memset` 清零（`wddm_vm_query_state`，`pan_wddm_kmod.c`；`pan_wddm_kmod_group_get_state`，`pan_wddm_kmod_submit.c`）。组按 `D3DKMT_ESCAPE.hContext` 定位，它是标准字段，不在私有数据里（`pan_wddm_kmod_group_get_state`）。只有 `0xC0C` 的堆句柄是 KMD 发的编号。

### D3D 用户态驱动的私有数据

同一份后端结构也用在 D3D 用户态驱动这条路，私有数据共两处。建共享资源时资源级 56 B 加分配级 48 B（`CreateSharedResource`，`Resource.cpp`），交帧拷贝的上传分配 48 B（`pk_upload_open`，`PresentKit.cpp`）。共享资源这一路的 `Label` 字段由 `memset` 清零后不填；交帧拷贝这一路把进程号放进 `Label`：

```
priv.Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | 0x424C5400ull; /* 'BLT' */
```

这一行在 `PresentKit.cpp` 的 `pk_upload_open`。这是一个进程相关的值。内核只把它写进日志、一律不解引用（`driver/alloc.c` 中 `RKG_ALLOC` 的 `Label` 字段注释）。这个字段不会出错；按字段表的口径属于"记观测、不拒绝"。改它属于 D3D 小模块的范围，本模块不动；来宾里这个值与宿主上的值同样处理。

## 一条消息能带多少（128 KB 换算）

换算是纯函数 `pan_wddm_priv_msg_max_allocs`（`pan_wddm_kmod_priv.h`），向下取整：

| 用途 | 结构 | 大小 | 一条消息最多 |
|---|---|---|---|
| 一次建分配带几个 | `RKG_ALLOC_PRIV2` | 48 B | 2730 |
| 同上，标准分配（系统建） | `RKG_STD_ALLOC_PRIV` | 88 B | 1489 |
| 一次提交 | `RKG_SUB_PRIV` | 336 B | 390 |
| 建组 | `RKG_CTX_PRIV` | 104 B | 1260 |
| 共享表面的资源级私有数据 | `RKG_SURF_PRIV` | 56 B | 2340 |
| 其余两条 | `RKG_ALLOC_PRIV`、`RKG_QAI_PRIV_HDR` | 32 B、20 B | 4096、6553 |

字节数用 `pan_wddm_priv_msg_bytes(num_allocs, alloc_priv_bytes, resource_priv_bytes)` 算，超过 131072 用 `pan_wddm_priv_msg_over` 判。上表的数与内核侧的换算表一致，见[提交与私有数据的设计](../../kmd-pv/submit-private/design.md)的"128 KB 上限的换算"。

### 本后端的最坏情况

| 调用 | 分配数 | 每份私有数据 | 一条消息的私有数据 |
|---|---|---|---|
| 建分配 | 1 | 48 B | 48 B |
| 建组 | — | 104 B | 104 B |
| 提交 | — | 336 B | 336 B |
| 认适配器 | — | 20 B | 20 B |
| D3D 建共享资源 | 1 | 48 B + 资源级 56 B | 104 B |

最坏 336 B，是上限的 0.26%。本后端不拆分：没有一条消息能接近 128 KB。

### 一次建多个分配的路

本后端没有这样的调用：

- kmod 的建分配恒 `NumAllocations = 1`（`wddm_bo_alloc`，`pan_wddm_kmod.c`）。
- D3D 用户态驱动的两个 `pfnAllocateCb` 调用也是 1：建共享资源一资源一分配（`CreateSharedResource`，`Resource.cpp`），交帧拷贝上传一分配（`pk_upload_open`，`PresentKit.cpp`）。
- 另有按 NT 句柄打开的路径，它对分配个数大于 1 的资源直接拒绝，不建分配（`pan_wddm_kmod_bo_import_shared_nt_handle`，`pan_wddm_kmod.c`）。

系统自己会给非共享资源按子资源数建分配（一次 `CreateAllocation` 带多个分配）。那条消息的私有数据是系统的标准分配描述，一份 88 B，到上限要 1489 个。这条路由运行时与内核驱动生成，本后端不参与，也改不了 `[推断]`。

如果以后有人给本后端加批量建分配：2730 个 48 B 是 131040 B，不到上限；2731 个是 131088 B，超了。到那时才按上限拆成几次调用，并在拆分处计数。

## 超过上限时

建分配之前算一次字节数。超过时写一行原因，然后照原样调用：拒绝会让来宾无法创建分配，比一条超限的消息更难查。

```
pan_wddm_kmod: CreateAllocation private data is 131088 bytes, over the 128 KB message limit (NumAllocations=2731, per-allocation 48 B, resource 0 B); sending it as-is
```

- 只写第一次，之后只计数，与其它拒绝日志同一口径。
- 现在到不了这一行：本后端的分配数恒 1。这一行是给以后加批量建分配的人留的。
- 本后端没有拆分代码。理由：所有调用都只带一份结构，拆分循环用不到。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 本驱动适配器按 render 位分渲染侧与显示侧 | 来宾把一块 GPU 报成两条，两条都回 `'QKGR'`；只看 magic 会让 PanVK 建两个设备 | 按 LUID 或适配器名去重；按枚举顺序取第一条 | 本文"来宾把一块 GPU 报成两条适配器"；开发板实测 |
| 类型值清零或查询失败时仍按 magic 认 | 位域不可读时按 magic 规则处理 | 类型值不是已知位就拒绝 | 本文"判定规则"；单测用例 `zero type value, magic ok` |
| 枚举个数取第二次调用后的 `NumAdapters` | 第一次的个数多一个，多出的一项是清零项 [推断] | 继续按第一次的个数循环；只跳过 `hAdapter=0` 的项 | 本文"枚举个数与空句柄"；开发板实测 |
| 每个适配器按 LUID 重新打开后查询，查完关闭 | 0 句柄查询没有意义，还会写出误导的返回码 | 直接拿枚举给的句柄查询 | 本文"枚举个数与空句柄"；`0xC000000D` 那一行 |
| 清零项不打开、不查询 | 它不是适配器，打开只会失败 | 打开后再按失败处理 | 本文"枚举个数与空句柄" |
| 不拆分，只在建分配前算一次字节数 | 最坏 336 B，是上限的 0.26%，拆分代码用不到 | 预先写按 2730 个分配切割的循环 | 本文"本后端的最坏情况" |
| 换算与判定写成纯函数，放 `pan_wddm_kmod_priv.h` | 不调 `D3DKMT*`，主机单测直接输入字段表里的长度与开发板上的原值 | 判定写在 `wddm_bo_alloc` 里 | 本文"单测"；[提交与私有数据](../../kmd-pv/submit-private/README.md) 的换算表 |
| 上限常量在用户态再写一份 `PAN_WDDM_PRIV_MSG_MAX_BYTES` | 内核侧的 `RkgPvPrivMsgMaxCount` 在 `driver/vmpolicy.h`，用户态不引内核头 | 让用户态包含内核的 `vmpolicy.h` | 本文"一条消息能带多少" |
| 换算按 64 位算字节数 | 分配数与结构长度都是 32 位，相乘会溢出 32 位 | 用 32 位累加 | 单测的 `UINT32_MAX` 用例 |

## 单测

两个组，都只在 x64 主机上运行：

### `pan_wddm_priv_msg`

源 `pan_wddm_priv_msg_test.c`（`src/panfrost/lib/kmod/`）：

1. 一条消息最多装几个：字段表里七个结构的长度各一行，加上长度为 0 的一行（回 0，不做除零）。其中六个长度各有一条 `RKGPU_W_STATIC_ASSERT` 对着实际结构（文件头部）。48 B 的 `RKG_ALLOC_PRIV2` 没有断言，由 `main` 中 `check_max("RKG_ALLOC_PRIV2", …)` 的用例核对。
2. 字节数与上限：1 个分配、1 个分配带资源级 56 B、2730 个（131040 B，不超）、2730 个再加 32 B（正好 131072 B，不超）、再加 33 B（131073 B，超）、2731 个（131088 B，超）、65535 个、`UINT32_MAX` 个（按 64 位算，不溢出）。
3. 假回调表建一次真的分配：`NumAllocations` 为 1、每分配私有数据 48 B、资源级 0 B，`Label` 与 `ExclusiveVmSeq` 为 0。

用例的输入取自字段表（结构长度）与代码里的实际调用（分配数 1），不是设想的值。

### `pan_wddm_kmod_adapter`

源 `pan_wddm_kmod_adapter_test.c`（`src/panfrost/lib/kmod/`），59 条检查。前 10 条覆盖判定的基本规则：

1. 内置虚拟显示器：`type=0x342`、`IndirectDisplayDevice=1`，私有查询回 `'QKGR'` 也排除；私有查询失败也排除；只置间接显示一位（`0x40`）也排除。
2. 开发板上那块 GPU：`type=0x10B`、indirect=0、回 `'QKGR'`，认。
3. 类型查询失败：按 magic 判；magic 对就认，不对就不认。
4. 私有查询失败或应答 magic 清零：不认。
5. 类型查询成功但值清零：不排除，按 magic 判。

其余 49 条覆盖来宾、宿主、枚举与找显示适配器：

6. 类型查询失败且类型看着像显示侧：仍按 magic 认（显示侧过滤不生效）。
7. 来宾两条本驱动适配器：`render=0 display=1` 的归 `display-only`，`render=1 display=0` 的归 `ours`；显示位但 magic 不对时不是本驱动。
8. 交给 Vulkan 的条件：`ours` 交，`display-only`、`indirect`、`not ours` 都不交。
9. 宿主：Mali 认，Basic Render（`type=0x105 soft=1`，应答 magic 清零）不认。
10. 枚举个数：来宾 4→3、宿主 3→2、两次相等、第二次填 0、第二次比第一次多（按第一次截断）。其中第一次的 4 与 3 是推断值 `[推断]`。
11. 清零项：`hAdapter=0` 且 LUID 为 0 时不可用，打开过的句柄可用。
12. 按 LUID 打不开：不是本驱动，不查询；类型看着像间接显示也一样。
13. 找显示适配器的条件（`pan_wddm_kmod_adapter_for_display`）：本驱动的渲染侧或显示侧且 `NumOfSources` 不为 0 才取；间接显示设备与别家适配器带源也不取。
14. 枚举与识别的整段（`wddm_adapter_scan`）：用假传输调 `pan_wddm_xport.h` 的 `pan_wddm_kmod_find_display_adapter_with_xport` 与 `pan_wddm_kmod_enumerate_adapters_with_xport`。找显示适配器：宿主 GPU 在前时取它、不打开后面一台；虚拟显示器在前时跳过它；两台本驱动都带源时取第一台；间接显示、别家、本驱动 0 个源三台都不合格时回 `-ENOENT`；来宾三台都是 0 个源时回 `-ENOENT`；枚举失败回 -1 且不打开、不关闭；清零项不打开也不关闭；按 LUID 打不开的跳过；0 台回 `-ENOENT`。枚举交给 Vulkan：宿主交 GPU 一台，来宾交渲染侧一台；回调要求停下时后面没有访问的项不打开。每种情形都核对每个枚举句柄与每个打开的句柄恰好关闭一次。

输入取自开发板实测的原值：`type=0x342`、`0x10B`、`0x105`、来宾的 LUID 与 render/display 位、`hAdapter=0` 的 LUID `00000000:00000000`；第 14 条另用宿主 GPU 的 LUID `0x42A1F1` 与两个显示源、来宾三台的 LUID、类型值（`0x10A`、`0x181`、`0x105`）与 0 个显示源、别家适配器的应答 magic `0x2`。虚拟显示器适配器的 LUID 与显示源个数、各句柄的数值是设想值。来宾两条适配器的完整类型值开发板上没有给出，按宿主同款驱动的 acg 位推 [推断]；判定只用 render 位与类型值是否为 0。
