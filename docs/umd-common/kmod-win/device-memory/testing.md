# 设备与显存的测试

- 文档号：`UMC-KMOD-DEV`。

上级：[设备与显存](README.md)。命令里的 `<构建目录>` 以 `mesa\build.ps1 -Arch x64 -Test` 生成的目录为例。

本文件的电脑单测都注册在 `src/panfrost/lib/kmod/meson.build`，suite `panfrost`，只在 x64 主机运行；运行时链接真实现（`libpankmod_lib`），传输层换假表。

## 分配句柄导入：pan_wddm_kmod_bo_import

```
meson test -C <构建目录> pan_wddm_kmod_bo_import
```

覆盖，见 `pan_wddm_kmod_bo_import_test.c`：

- 同一句柄导入两次回同一块 BO，引用 2，放两次后才销毁一次。
- 借来导入最后一次放只有 `Unlock2`，没有销毁分配与释放地址。
- 自有导入按资源句柄销毁；没有资源句柄时退回按句柄表。
- 无效句柄与 0 字节导入失败，不留残余表项。
- 导入后整 BO 映射拿 CPU 指针，重复映射回同一指针。
- 同进程导入自建 BO 的句柄命中已有表项，归属保持自建。
- 放弃归属（`pan_kmod_bo_disown_wddm`）：自有导入只有一次引用时改为借来，最后一次放不销毁分配；重复导入命中时不改，最后一次放仍按资源句柄销毁一次；借来导入与自建 BO 不改。

## 导入共享分配的驻留管理：pan_wddm_kmod_resid

```
meson test -C <构建目录> pan_wddm_kmod_resid
```

被测的判定、LRU 与状态机在本可执行文件里直接编 `pan_wddm_kmod_resid.c`，不链 `libpankmod_lib`（那里带 WDK 类型与设备层）。测试文件把逐出、重新驻留、对象引用与"VM 时间线已完成值"都换成假回调。覆盖项见 `pan_wddm_kmod_resid_test.c`：

- 宽限期：预算 256 MiB 时用量 256、240、192、179、128、300 MiB 与预算 0 的七组取值（1 s 到 60 s 的线性取值、压力不超过 0.7 与预算未知回无限）；只能放在光圈段的对象在预算未知与压力 0.5 时都固定取 1 s，普通对象在压力 0.5 时仍是无限。
- 本地预算的 64 位保存与压力计算：开发板实测的 `Budget = 5565833319`、`CurrentUsage = 0` 原值进入缓存，压力为 0；另以 `CurrentUsage = 4452666655` 构造约 0.8 的压力，六位小数输出为 0.800000，现有压力表给出 40333 ms。
- 老化逐出的各个判定：刚在宽限期内、GPU 未完成、被钉住、不在驻留名单上、超过宽限期。
- 周期修剪：上一个周期引用过（序号不小于当前序号减一）的不逐出，更早的逐出；未完成与被钉住的不逐出；`RestartPeriodicTrim` 只加序号，不逐出。
- 按预算修剪：A 8 MiB 已完成、B 4 MiB 钉住、C 16 MiB 未完成、D 4 MiB 已完成的 LRU，`NumBytesToTrim` 为 10 MiB 时逐出 A 与 D 共 12 MiB，为 4 MiB 时只逐出 A；逐出失败只计数，字节数只算成功的。
- 场景：导入 X → 提交引用（点 1）→ GPU 完成到 1 → 超过宽限期后的提交只引用 Y → X 被逐出（假 `Evict` 收到 X）→ 下一次提交引用 X 时标 `resident_pending`，`resolve` 做重新驻留（假 `MakeResident` 收到 X，分页栅栏值 7 记进分页点）；重新驻留失败时记录引用照旧成功、`resolve` 返回假，X 不在驻留名单上。
- 视频钉住：钉住后老化、周期、按预算三种修剪都不逐出 X；解映射（解除钉住）后可逐出；钉住不在驻留名单上的 X 时经假 `MakeResident` 重新驻留，并把分页栅栏值交给调用方（分页点与分页栅栏的交接由 kmod 侧代码审读与开发板判据覆盖）。
- 钉住与重新驻留的临界区：钉住一个已逐出的 X 时，假 `MakeResident` 回调里 `resident` 仍为假、`pins` 仍为 0，返回后两者同时到位；钉住一个正在逐出的对象时置 `pin_pending`，落实后 `pins` 计数到位，对象不再可被选中逐出。
- 逐出循环的退出条件：17 个候选全部逐出失败时只走一轮（假 `Evict` 恰被调用 16 次，失败 16 个、成功 0 个），没有成功逐出就停，不重复选同一批对象。
- 状态迁移与锁的边界：逐出回调执行时对象已标 `evicting`、`resident` 尚未落实；逐出与重新驻留回调里都调用一次读统计的入口（它要拿状态锁），以此证明内核回调不在状态锁内；对象引用在回调前加、回调后放，`retain` 失败（对象正在销毁）时不选中它。
- 记录点是本批的实际信号点：完成值 6、信号点 7 时不准逐出，完成值到 7 时逐出。
- 只能放在光圈段的对象的老化逐出：预算未知（预算 0）也按固定宽限期老化；恰在宽限期（距最近引用 1000 ms）不逐出，超过 1 ms 逐出，并计入"按固定宽限期老化逐出"的计数与字节数（老化总数也计数）；GPU 未完成与被钉住的不逐出。
- 混合名单：最旧一端是宽限期无限的普通对象时，它不让扫描停，排在它后面的光圈段对象照样按固定宽限期逐出，普通对象留在名单上。
- 周期修剪逐出数的汇总：两次周期修剪各逐出 3 个与 2 个，统计里的周期修剪逐出数累加为 5。
- 汇总行的写条件：受管对象数峰值大于 0 一律写（峰值 0 的设备不写）。
- 最近引用的时刻晚于扫描时刻：只能放在光圈段的对象最近引用记在 5003 ms，扫描取的当前时刻是 5000 ms，距最近引用按 0 计，不逐出（无符号相减时会得到接近 2^64 的时长而被逐出）。

## 本地显存预算采样：pan_wddm_kmod_adapter

```
meson test -C <构建目录> pan_wddm_kmod_adapter
```

预算用例经 `pan_wddm_kmod_resid_budget_sample_with_xport` 进入与生产采样相同的实现，再调用 KMT 传输实际使用的组包函数，把最后的 `D3DKMT_QUERYVIDEOMEMORYINFO` 交给假 KMT 入口。这样核对的不只是中立参数，而是最终交给 KMT 的完整结构。开发板实测输入为适配器 LUID `0x7892C6`、本地预算 5565833319 字节与零用量；非零用量 4452666655 字节用于构造约 0.8 的压力。

覆盖项见 `pan_wddm_kmod_adapter_test.c` 的 `check_budget_samples`：

- 最终结构的 `hAdapter` 等于当次打开返回的句柄，`hProcess` 为空，`PhysicalAdapterIndex` 为 0，`MemorySegmentGroup` 为 `D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL`。假 KMT 对非本地段组同样返回成功和两个 0，段组传错时结构与预算检查都会失败。
- 两个 64 位输出在设备与驻留管理器中均不截断；零用量样本行为 `pressure=0.000`、`grace_ms=infinite`，约 0.8 压力的样本行为 `pressure=0.800`、`grace_ms=40333`。
- 每条写出的样本行都含当前进程号、适配器 LUID、`segment_group=0`、查询状态、两项字节值、压力与宽限期。
- 限频内的第二次采样不进入 KMT，也不写日志；每次实际采样各打开、查询、关闭一次，查询失败后同样关闭。
- 查询失败时假 KMT 写入无效输出，设备与管理器仍把预算和用量清零，样本行为 `status=query_failed`，不沿用上一轮成功样本。

同一单测的 `check_coherency` 核对设备一致性与 BO 标志的两个纯函数 `pan_wddm_kmod_io_coherent`、`pan_wddm_kmod_supported_bo_flags`：`selected_coherency` 取 NONE（31，开发板实测的 `GPU_COHERENCY_PROTOCOL`，也是 GPU 内核驱动报的值）时不 IO 一致；取 ACE_LITE（0，假内核未填该字段时的取值）、ACE（1）与协议号之外的 2、0xFFFFFFFF 时 IO 一致，与上游只认 NONE 为不一致相同；支持的 BO 标志为 `EXECUTABLE | NO_MMAP | GPU_UNCACHED`，不含 `WB_MMAP` 与 `IO_COHERENT`。

同一单测的 `check_coherency_diag_parse` 与 `check_zeroed_count` 核对一致性诊断开关的两个纯函数：`pan_wddm_coherency_diag_parse` 对 `"desc_uncached,submit_dsb"` 置两位、`"zeroed"` 置一位、空串与未设（NULL）置 0、`"desc_uncached,bogus"` 置一位并报一个未知名 `bogus`、`"all,zero,submit_dsb,"` 只置 `submit_dsb` 并报两个未知名（不认 `all` 与名字的前缀）；`pan_wddm_zeroed_count_add` 依次记三个分配，`D3DKMT_CREATEALLOCATIONFLAGS` 的整值为 `0x4000`（`Zeroed`）、`0x40000`（只有 `AllowNotZeroed`）、`0x4003`，按 SDK 位域读出 `Zeroed` 为 1、0、1，得 `a = 2, b = 1, n = 3`，"未清零"的序号依次为 0、1、0。开发板上还没有这两项的实测输入。

GPU 内核驱动侧光圈段 `LocalBudgetGroup` 标志合成的主机单测见[系统内存段的测试](../../../kmd/memory/system-segment/testing.md)。退役前板上读数（2026-10）：第 1 段 `0x000001C5` 合成为 `0x000801C5`，第 2 段 `0x000005C4` 保持不变；段 2 退役后不再有第二段合成。

## 收回大块 BO 之后设备进入错误态：pan_wddm_kmod_paging 第 18 组

```
meson test -C <构建目录> pan_wddm_kmod_paging
```

传输表在回调传输的基础上换掉建分配、收回、驻留、提交四项，这四项直接返回 `NTSTATUS`：回调传输的 `HRESULT` 折算表里没有 `0xC01E0200`。输入是开发板实测：图像 BO 1073741824 字节，分配句柄 `0x80001dc0`、`0x80001e00`（从 BO 缓存取出并收回的两块）与 `0x40000bc0`（被读回的资源），收回返回 `STATUS_PENDING`、分页栅栏值 `0x1E0F`、结果 `DISCARDED`，上下文等待点 453，另一个上下文的栅栏句柄 `0x40000540`、等待点 1，提交返回 `0xC01E0200`。

覆盖，见 `pan_wddm_kmod_paging_test.c`：

- 三块 BO 建出后用量计数是 3 块、3221225472 字节；全部销毁后归零；空指针取用量得全 0。
- 两块经 BO 缓存的钩子让出再收回：钩子返回 true，丢弃与 `STATUS_PENDING` 两个计数各加 2；VM 的待同步分页点是 `0x1E0F`，提交前的 GPU 等待收到分页栅栏对象与这个值。
- 点 453 的提交成功之后栅栏读到 `UINT64_MAX`：CPU 等待返回 `-ENODEV`，设备还没有被标成丢失。
- 下一次提交返回 `0xC01E0200`：提交返回 `-ENODEV`，`pan_wddm_kmod_dev_is_removed` 为真；移除标志仍是 0，释放类调用失败时的判定不变。
- 此后等另一个上下文的栅栏（当前值 0，等待点 1，无限超时）：不调等待入口、不发 Escape，1 秒内返回 `-ENODEV`；`pan_wddm_kmod_dev_probe_removed` 为真且不发 Escape。
- 驻留返回 `STATUS_NO_MEMORY`（`0xC0000017`）：映射返回 −1，原因行写出大小、`NumBytesToTrim` 与用量。

不带把 `0xC01E0200` 标成设备丢失的代码时，第 4、5 两条的 6 处核对失败。

BO 缓存不收超过上限的块的判定在 gallium 一侧，单测见 [panfrost Windows 后端的测试](../../../d3d-umd/gallium/panfrost-win/testing.md)。

上板看（OpenCL 一致性测试 `basic/test_basic imagedim_pow2 imagedim_non_pow2`，两项在同一个进程里先后运行）：

1. 两项都 `Pass`。
2. 标准错误有 `BO cache put skipped, size=1073741824 … exceeds PAN_BO_CACHE_MAX_BYTES=268435456` 一行；没有 `size=1073741824` 的 `reclaim returned STATUS_PENDING` 与 `reclaimed with result DISCARDED` 行。
3. 标准错误没有 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`、`context marked failed` 与 `read-back waits refused` 行。
4. 运行前后各读一次内核日志 `sched counts (persist)` 一行，`pagefault`、`tdr_flushed` 两个计数的差值都是 0。
5. 运行前后各数一次内核日志里 `engine-reset` 与 `W tdr: ResetEngine` 的行数，差值都是 0。第 4 条的两个计数在节点复位时可以不变（复位时回收表是空的），不能单独说明没有复位。

对照的结论（开发板实测）：设 `PAN_BO_CACHE_MAX_BYTES=0` 再运行，`imagedim_pow2` 通过、`imagedim_non_pow2` 仍然失败，两块 1073741824 字节的收回行仍然出现；内核日志里这一段的分页操作全部执行完，失败的那次提交在 2.2 s 后被系统的超时检测复位。设备进入错误态的原因不在收回之后的重新驻留。第 1、3、5 条要靠 rusticl 把超大派发切成多个提交才成立，单测与判据见 [panfrost 计算能力的测试](../../../compute/rusticl-win/panfrost-caps/testing.md)。

## 按 NT 句柄打开共享资源：pan_wddm_kmod_share_open

它自己造一张假传输表，因为 KMT 传输的这两步要真句柄，电脑上无法获得。输入取自开发板：dwm 建 1920×1080 主表面与打开 1024×832 纹理时，D3D 用户态驱动填的两级私有数据按原样输入一遍。

```
meson test -C <构建目录> pan_wddm_kmod_share_open
```

覆盖，见 `pan_wddm_kmod_share_open_test.c`：

- 两份开发板原文都能打开并回填表面描述；Open 收到的分配个数与三块缓冲长度等于 Query 报的，`oi` 全 0，键控互斥的初始数据为空。
- 分配级私有数据的三种回法：`oi` 指进总缓冲、`oi` 为空只写总缓冲、`oi` 指到总缓冲以外（不读它）；总缓冲只写了 16 字节时按失败处理并关句柄；内核报的写入长度超过缓冲时按缓冲长度截。
- 开发板原文三：`vkinterop` 用 D3D11 建的 256×256 共享纹理，资源级 56 字节、分配级 48 字节、分配 `0x40000` 字节。D3D 运行时私有数据的长度开发板上没打出来，取 256 作设想值。假 Open 按"三块缓冲都不能比资源存的短"核对，给少了回开发板上的 `0xC000000D`。
- 运行时私有数据为 0（kmtsmoke 经 D3DKMT 直接建的资源）照样能开；正好 65536 字节能开；超过 65536 字节不打开。
- 调用方尺寸与私有数据不符、表面描述超过分配大小、两级版本不符、魔数不符、句柄为空、传输没有打开入口、Query 与 Open 各自的失败返回码（含开发板上的 `0xC000000D`）、分配个数不是 1。
- 同一分配导入两次时第二次的打开被关掉。
- 键控互斥与同步对象：开发板上 `vkinterop` 的两个句柄原值 `0x400014C0`、`0x40001500` 在放 BO 时各关一次，顺序是键控互斥 → 同步对象 → 资源；打开成功后核对失败（尺寸不符）也关这两个；关失败只调一次、不重试，同步对象与资源仍然关；同一纹理开两次时多余那次的三个句柄立即关掉，最后一次放只关第一次的那组，见 `pan_wddm_kmod_share_open_test.c`。
- 打开档导入入口 `pan_kmod_bo_import_wddm_opened`（第 8b 组）：第一次导入 `created` 为真，BO 记下这次打开的三个句柄；同一分配第二次导入 `created` 为假，回同一个 BO，引用 2，导入本身不关句柄；两次放之后只按第一次的三个句柄依次关键控互斥、同步对象与资源。
- 开发板原文四：WSI 建的 1920×1061 交换链纹理，请求 8148480 字节，运行时私有数据 104 字节。导入后 BO 是 0x7C6000 字节，表面描述的 `size` 仍是 8148480；放 BO 只关一次打开句柄，不调映射、释放、预留三个 GPU 地址入口。调用方给的尺寸仍按请求字节数核对。它的 `hKeyedMutex` 与 `hSyncObject` 都是 0，两个销毁入口一次都不调。

## 建分配失败的原因：pan_wddm_kmod_create_fail

```
meson test -C <构建目录> pan_wddm_kmod_create_fail
```

这个单测同样注册在 `src/panfrost/lib/kmod/meson.build`，传输层与设备分配器都是假的。它的第 5 组用例核对 `pan_kmod_bo_alloc_why` 交回的原因，见 `pan_wddm_kmod_create_fail_test.c` 的 `test_bo_alloc_failure_reason`；其余用例见 [设备枚举的测试](../../../vulkan/device-memory/enumeration/testing.md)。调用前把原因填成 `0xa5`，证明结果是这一次调用写的。

- 主机分配失败，取值是开发板实测：BO 是 0xa00000 字节，分配器在 `pan_wddm_kmod_bo` 对象这一次返回空指针。原因是 `HOST_MEMORY`，对象名 `pan_wddm_kmod_bo`，字节数等于分配器收到的请求且等于 248；建分配的入口没有被调用。
- 内核返回 `STATUS_NO_MEMORY`（`0xC0000017`）：原因是 `OS_STATUS`，调用名 `D3DKMTCreateAllocation2`，状态 `0xC0000017`；已分到的对象还给分配器。
- 内核返回成功但没有给句柄：原因是 `OS_STATUS`，状态 0。
- 按缺页分配标志与 0 字节：原因是 `UNSUPPORTED`，不调内核，也不向分配器要对象。
- 成功：原因全 0；`why` 为空指针的调用与旧入口 `pan_kmod_bo_alloc` 的行为不变。
- 每种原因再交给 Vulkan 驱动的纯函数，核对计数种类、错误码与原因行全文，见 [显存与地址映射的测试](../../../vulkan/device-memory/memory/testing.md)。

## BO 的映射锁：pan_wddm_kmod_paging 第 19、19b 组

```
meson test -C <构建目录> pan_wddm_kmod_paging
```

两组都用假 `Lock2` 或假 `Unlock2` 里的停顿造出交错：第一个进入回调的线程停住，等另一个线程报到并调映射入口，再多等 50 ms（最多等 2 s），见 `pan_wddm_kmod_paging_test.c` 的 `race_hold`。映射锁生效时报到的线程在锁上等；没有锁时它在这 50 ms 里越过映射缓存的检查。

第 19 组，两个线程同时首次映射同一块 4096 字节的 BO，先进 `Lock2` 的线程停住：

- 只有一个线程进了 `Lock2`，`Lock2` 共 1 次；两个线程都得到同一个指针。
- 映射返回之后 `Unlock2` 为 0 次；释放 BO 之后 1 次，与 `Lock2` 相等。
- 没有映射锁时两个线程都进 `Lock2`（2 次），后到的一方 `Unlock2` 自己那次，这几项不符。

第 19b 组，同一块 BO 上让出与映射并发。BO 先映射一次，让出线程在锁内丢映射、停在 `Unlock2` 回调里，映射线程这时报到并调映射入口：

- 让出成功一次；让出调进来时 `Lock2` 次数与开始时相同（分配不带映射），`Unlock2` 已多 1 次。
- 映射线程等让出整段做完：看到缓存已空、BO 已让出，先收回（收回 1 次）再 `Lock2`（1 次），得到新做的映射；之后 BO 不是已让出，再收回不调内核。
- 释放 BO 之后 `Unlock2` 共多 2 次。
- 没有映射锁时映射线程在 `Unlock2` 与清空缓存之间取走已解除的旧指针，不收回、不 `Lock2`，BO 停在已让出；收回次数、`Lock2` 次数与最后的 `Unlock2` 次数三项不符。

## 视频 32 位映射的登记表没有项数上限、设备销毁时摘掉本设备的登记：pan_wddm_kmod_video 第 11b 组与 pan_wddm_kmod_paging 第 20s 组

```
meson test -C <构建目录> pan_wddm_kmod_video pan_wddm_kmod_paging
```

输入取开发板实测：每块 589824 字节（640×480 NV12 一份），分配句柄从 0x80002540 起按 0x40 递增，地址从首块 0x10200000 起按 4 KiB 粒度紧排（开发板上的映射起点 0x12887000 只按 4 KiB 对齐）。

`pan_wddm_kmod_video_test.c` 第 11b 组直接调登记表的两个内联函数：

- 登记 70 块全部成功，表里 70 项。
- 按起点逆序摘 70 块，每块带回原分配句柄与原大小，摘完表里 0 项，表的内存已释放。摘不到时带回的句柄为 0。
- 扩容函数换成总是失败的函数：空表的第 1 次登记、满 32 项时的第 33 次登记回 false，条数、容量、内存与已有的 32 条都不变；同一键的覆盖不扩容，仍然成功；恢复扩容之后第 33 次登记成功。
- 设备销毁时摘掉本设备的全部登记（`pan_wddm_kmod_video_va_drop_dev`）：设备 A 三块、B 两块交错登记，摘 A 回 3，表里只剩 B 的两块，句柄与大小不变；同一指针的新设备在 A 的旧起点登记，摘到的是新句柄；再摘 B 与 A 后表摘空、内存释放；对空表与没有登记的设备摘回 0。
- "等不到的在途作业"集合的摘除（`pan_wddm_kmod_video_stranded_drop`）：摘掉的设备不再在集合里，另一个设备仍在；摘不在集合里的设备回 false；集合溢出之后摘设备不清溢出位。

`pan_wddm_kmod_paging_test.c` 第 20s 组经假传输表调 `pan_wddm_kmod_video_map` 与 `_unmap`，分配是受驻留管理的借来分配，每次视频映射钉住一次：

- 70 块全部映射成功，地址紧排，每块的钉住计数为 1。
- 按地址逆序解映射 70 块：每块解完钉住计数回 0，前一块仍为 1；每次释放的是这一块的起点与字节数。同一地址再解映射一次不释放。
- 登记表的扩容函数换成第 2 次调用失败的函数（`pan_wddm_kmod_video_set_va_grow`）：前 32 块映射成功；第 33 块回 -1、地址为 0，释放的是刚映射的地址 0x11400000，钉住计数回 0，原因行带 `allocation=0x80002D40 size=589824 records=32`，行尾 `(1 times)`；这一地址随后解映射不释放（没有登记）；同一原因第 2 次照样回滚（释放地址、钉住计数回 0），原因行按次数限频不写；其余 32 块正常解映射并解除钉住。
- 设备销毁时的摘除（`pan_wddm_kmod_video_dev_destroyed`）：映射两块不解映射，直接调这一入口，回 2，写一行 `device destroyed with 2 live 32-bit video mapping(s) still recorded`；不释放地址，两块的钉住计数仍为 1（钉住随设备的驻留管理一起释放）；此后这两个起点解映射按"没有登记"拒绝，不释放、不解除钉住；再调一次回 0、不写。

## 视频钉住交回未完成的分页点：pan_wddm_kmod_paging 第 22 组

```
meson test -C <构建目录> pan_wddm_kmod_paging
```

受驻留管理的借来分配取开发板实测的句柄 `0x80002540`、589824 字节。第一次映射时假 `MakeResident` 回分页点 `0x30`，分页栅栏的已完成值停在 `0x2f`：

- 视频钉住不再调 `MakeResident`（对象已在驻留名单上），仍交回该 VM 的分页栅栏与点 `0x30`。
- 不受驻留管理的自建 BO 钉住时不交点。
- 已完成值到 `0x30` 之后，钉住交回点 0。

## 页表更新与映射的 BO 内偏移：pan_wddm_kmod_update_va 第 5c、12b 组

```
meson test -C <构建目录> pan_wddm_kmod_update_va
```

- 第 5c 组：从没经 `vm_bind` 映射过的 BO 经页表更新映射时，在排入分块之前驻留一次，分页点 1 记入 VM 的待等点；同一 BO 再更新不再驻留；驻留归运行时的 BO 不驻留；假 `MakeResident` 回 `STATUS_NO_MEMORY` 时一个分块都不排，返回 −1。重复块映射一例的退路段因 BO 已在主路径驻留，退路不再驻留。
- 第 12b 组：3 GiB 的 BO 在偏移 `0x80010000` 处映射 64 KiB，显式地址 `0x40000000`；假 `Map` 收到的偏移仍是 `0x80010000`。偏移字段为 32 位时这个值变成负数。

## 失败日志的原因：pan_wddm_xport_d3dddi 第 5c 组

```
meson test -C <构建目录> pan_wddm_xport_d3dddi
```

回调传输上的假 Escape 按用例返回通道失败或在信封里写失败状态，单测把标准错误换到临时文件，核对日志原文，见 `pan_wddm_xport_d3dddi_test.c`。通道失败用 `E_ACCESSDENIED`（折算为 `0xC0000022`），信封失败用开发板实测的 `0xC000009A`（`STATUS_INSUFFICIENT_RESOURCES`）。

- 建设备时 GPU_INFO 查询的通道失败：设备建不起来；先有一行 `type=0 (GPU_INFO) failed: nt=0xC0000022, envelope status=0x00000000`，再有汇总行 `PANTHOR_DEV_QUERY failed on the WDDM adapter`。
- 时间戳查询的信封失败连续 5 次：每次返回 0，只写一行 `type=2 (TIMESTAMP_INFO) failed: nt=0x00000000, envelope status=0xC000009A`。
- VM 状态查询：通道失败时报故障并写 `Escape(VM_GET_STATE) failed` 与 nt；同一原因第二次不写；GPU 内核驱动回 `state=1` 时报故障并写 `not usable: state=1 (USABLE is 0)`；回可用时不写。
- 释放映射过的 BO 时 `Unlock2` 返回 `E_INVALIDARG`：写一行 `D3DKMTUnlock2 failed on dropping the CPU mapping`，带分配 `0x1234`、大小 4096 与 `nt=0xC000000D`。

## GPU 地址预留：pan_wddm_kmod_va_resv

假传输表演一个进程在一个适配器上的 GPU 地址空间（VidMm 那一侧），区间有"预留"与"映射"两种；两个 kmod 设备共用它：一个是不带 `AUTO_VA` 的 Vulkan 逻辑设备，一个是带 `AUTO_VA` 的 D3D11 设备。假 VidMm 有两个实例（两个适配器各一张地址空间），每个逻辑设备的堆区间用 `pan_wddm_kmod_vm_explicit_va_range` 取回，与 PanVK 建逻辑设备后的取法相同，见 `pan_wddm_kmod_va_resv_test.c`。

```
meson test -C <构建目录> pan_wddm_kmod_va_resv
```

- 假 VidMm 的自动选址规则从开发板上的落点推出 `[推断]`：先在已有映射的 2 MiB 叶表里按地址从低到高找第一个放得下的空洞，找不到再从 0x10000 起找最低的空洞。按这条规则重放开发板上 `vkswap` 的映射序列，D3D11 设备的 11 块小分配与三张纹理的地址与开发板上逐个相同。
- 假 VidMm 的释放与预留按 README"VidMm 怎么释放 GPU 地址"一节的开发板规则判：`Free` 只接受块的起点，整块放掉，不核对 `Size`；预留里的映射不成块；NoAccess 只在预留里接受，这一段仍属预留；预留起点不按 64 KiB 对齐回 `0xC000000D`，区间不空闲回 `0xC0000001`。
- 开发板映射序列的地址按"距堆顶的偏移"折算进本设备的整窗（PanVK 的堆从自己区间顶部往下分配，序列的相对布局不变）；不预留与退路里的折算是恒等，开发板地址按原样输入。

覆盖：

- 假 VidMm 先按原样重放开发板上实验的 sub、headfree、bigfree、partial、plainpart、align 六个场景，每一步的回码与开发板上相同。
- 不预留：Vulkan 映射 0xFFF1C000 失败，那一页归 D3D11 设备，与开发板上相同；UNMAP 按起点 `Free`。
- 整窗预留：第一个逻辑设备的 VM 建立时预留 [0x100000000, 0x200000000)，堆是 [0x102000000, 0x200000000)（4288 MiB）；D3D11 设备的第一块小分配回到 0x10000，没有一块落进这个窗；Vulkan 的每一次映射都成功，两个设备的映射不重叠。
- 整窗里的 UNMAP，地址取开发板上 `vkswap` 释放失败的 0xFFFD0000、16 页：不调 `Free`，调一次 NoAccess；这一段仍是预留，D3D11 设备的自动映射不落进来，Vulkan 再映射照样成功。
- 开发板上 `vkinterop` 的 16 次映射按原样重放，释放开发板上失败的 0xFFF60000 与导入纹理 0xFFFA0000 都成功；其余映射不逐个解除，销毁 VM 时随整窗放掉。
- UNMAP 的地址正好是堆起点（窗起点 + 32 MiB）：预留与别的映射都还在，窗下界的 32 MiB 仍是预留。
- 往整窗里映射一段不被接受时，唯一的 VM 第一次映射放掉整池、重试成功，本进程此后退回退路的 [1 GiB, 4 GiB)；之后 UNMAP 按起点 `Free`，销毁时不再放。
- 同进程第二个逻辑设备（共用一个池）：取下一个整窗 [0x200000000, 0x300000000)，两个设备的堆不重叠；两个设备交错映射与解除，一个设备解除的地址不影响另一个设备的映射，同一个开发板偏移两个设备各映射一次也不重叠；后建的先销毁、先建的先销毁都不放预留（没有 `Free` 调用），最后一个销毁时把两个窗都按起点 `Free`；之后同进程下一个逻辑设备能再取第一窗。
- 销毁后放回的窗被下一个设备复用：不再试 `D3DKMTReserveGpuVirtualAddress`，堆落在同一窗，与仍在用的设备的堆不重叠；复用期间没有 `Free` 调用。
- 窗口分尽：64 个 VM 各占一个整窗，第 65 个建 VM 失败；全部销毁后 64 个窗都放掉，回收后再来一个设备又分到第一窗。
- 开发板上一致性测试的 9 个逻辑设备（用例框架的缺省设备加 8 个线程各一个）：9 个都建出，前 8 窗是开发板日志里的 [0x100000000, 0x200000000) 到 [0x800000000, 0x900000000)，第 9 个取 [0x900000000, 0xA00000000)；各设备在自己的堆顶映射同一个偏移，互不重叠。接着开到 64 个：最高一窗止于 260 GiB，不越过 512 GiB，窗里能映射也能解除；第 65、66 个建 VM 失败，不调用 `D3DKMTReserveGpuVirtualAddress`，原因行只写一次；销毁中间一个设备后，新设备复用同一窗且不再预留。
- 开发板上 llama.cpp 的用量：`llama-completion`（上下文 1024）已用 0x9AD570C0 后要 0x980000 的线程栈池（2 MiB 对齐，2.5 GiB 的堆里最大空洞只剩 0x400000）；`llama-bench` 已用 0x579F1AC0 加 0x9800000、Ollama 已用 0x5B378EC0 加 0x4C0000。三组用量按原值映射进一个整窗都不失败。
- 两个适配器（两个 LUID）：各自的假 VidMm 各预留各放，适配器 0 全销毁不影响适配器 1 的预留。
- 最后一个逻辑设备销毁的同时另一个线程建逻辑设备：销毁的线程在放整窗的 `Free` 里停 300 ms（这时它拿着池的锁），另一个线程在这段时间里建设备。销毁做完后新设备得到的是第一窗 [0x100000000, 0x200000000)，它的池在链表里（再建一个设备取第二窗），全部销毁后两个窗都放掉。引用归零与摘链之间放开过锁时，新设备得到的是第二窗（它加入的池随即被释放），用例报 `it joined the VA pool that the destroying thread then freed`。
- 第一次映射失败时还有别的 VM 在用（`map_into_resv` 关着、两个设备）：不放窗、失败仍然上报；后建的销毁后剩一个 VM，再失败才放掉两个窗并重试成功。
- 请求区间不再作池的键：同一适配器上带不同请求区间建的 VM 仍用同一个池的下一窗，不会建出两份互相重叠的地址空间。
- 4 GiB 以上的整窗预留失败（每一窗都回 `0xC0000001`）：127 窗逐个试过之后退回退路（共 128 次预留），整段预留 [0x40000000, 0x100000000)，第一个设备按定值分到 2.5 GiB，第二个设备取余量的一半得 256 MiB；`pan_kmod_dev_query_user_va_range` 也回到这一段。
- 退路的整段分完：4 GiB 以上的整窗预留返回 `0xC0000001`，6 个逻辑设备依次分到 2560、256、128、64、32、32 MiB，子区间从 0x40000000 起首尾相接，铺满到 0x100000000。之后连续 4 次建逻辑设备，每次建 VM 都失败：不再调用 `D3DKMTReserveGpuVirtualAddress`，不写 `explicit-VA maps go on without a reservation` 一行，`has no free range left for another logical device` 一行只写一次。销毁第 3 个设备后，下一个设备复用它放回的 128 MiB 子区间。全部销毁后整段预留放掉。
- VidMm 拒绝预留（`0xC000000D`）：不是"区间不空闲"，不试下一窗，整窗与退路各预留一次；两种预留都失败时照旧不预留，映射仍然，UNMAP 按起点 `Free`。
- 设备移除之后的收尾，假传输表的每个入口都返回 `0xC00002B6`：
  - 开发板实测的次序与地址按原样输入：先放一块带 CPU 映射的 BO（`Unlock2` 返回 `0xC00002B6`，设备由此被标成移除），再解除预留区 [0x102000000, 0x200000000) 里的 [0x1FFF0D000, +0x10000)。UNMAP 返回 0，`device removed, unmap treated as done` 一行只写一次，第二次 UNMAP 返回 0 且不再写。
  - 设备没有移除时 `NoAccess` 重新映射返回 `0xC000000D`：UNMAP 仍返回 −1，不写移除行。设备已标成移除之后同一个返回码按已解除处理，返回 0。
  - 移除后的映射仍返回 −1；销毁 VM 与设备不失败，设备销毁时的总数行写出 `unmap=3`。
  - 不在预留区里的 UNMAP（传输没有预留入口）：设备没有移除时 `Free` 返回 `0xC000000D`，UNMAP 返回 −1；移除后两次 UNMAP 都返回 0，移除行只写一次。
  - 整窗里第一次映射遇到设备移除：只调一次映射，不放窗口；同一个适配器上再建逻辑设备仍取第一窗 [0x100000000, 0x200000000)，没有退回 [1 GiB, 4 GiB)。
- 整窗里第一次映射遇到内存不足（第 6b 组）：唯一的 VM 第一次映射先后返回 `STATUS_NO_MEMORY`（`0xC0000017`）与 `STATUS_GRAPHICS_NO_VIDEO_MEMORY`（`0xC01E0100`），两次都失败上报；不重试、不 `Free` 整窗，窗仍属预留，原因行每个进程只写一次。内存不足消失之后下一次映射落在整窗里，同进程之后的逻辑设备仍取第一窗，没有退回 [1 GiB, 4 GiB)。两个码按 SDK 的定义输入，开发板上还没有观测到这条路径。
  - 建 VM 时预留返回 `0xC00002B6`：建 VM 失败，只调一次预留（不再试 [1 GiB, 4 GiB)）；之后同一个适配器上再建逻辑设备仍取第一窗。
- 通用层的设备移除查询 `pan_kmod_dev_query_removed`（上层在一次失败之后用它分辨设备移除）：
  - 空设备返回假。设备没有移除时返回假；解除映射因 `0xC000000D` 失败之后仍返回假。
  - 设备移除、此前没有任何调用返回过 `0xC00002B6` 时，只读标志的 `pan_wddm_kmod_dev_is_removed` 仍是假，查询返回真，之后只读标志也是真。
  - 返回过真之后，假传输表不再返回 `0xC00002B6`，查询仍返回真。

- 低处的窗已被本池看不见的一方预留（第 20 组）。开发板实测的形状：`vkinterop -ext d3d12` 里 D3D12 用户态驱动先为第一个 D3D12 设备的内部逻辑设备预留了 [0x100000000, 0x200000000)；同一驱动的第二个 D3D12 设备（另一个运行时适配器句柄，另一份池）与 Vulkan 驱动（另一个 DLL）再从 0x100000000 预留，回 `0xC0000001`（回调传输上是 `E_FAIL`），整进程退回 [1 GiB, 4 GiB)。
  - 另一方占了第一窗：第一窗回 `0xC0000001`，第二窗成功；堆是 [0x202000000, 0x300000000)，用户 VA 区间仍是整窗，没有退回；`is not free in this process` 一行只写一次，写出两段区间与状态码。同一池的第二个设备再试一次第一窗、跳过本池已持有的第二窗，取第三窗。最后一个设备销毁时按窗口表的实际起点放掉第二、三窗，另一方的第一窗原样保留。之后同一适配器再建设备仍取 4 GiB 以上的窗。
  - 同一驱动里两份池（LUID 0，两个运行时适配器句柄），同一张地址空间：第二份池第一窗被占，改取第二窗；两个设备在各自堆的同一偏移映射，互不重叠；各自销毁时只放自己的窗。
  - 4 GiB 以上全被占：127 窗逐个回 `0xC0000001` 后退回 [0x40000000, 0x100000000)，与改前的退路相同；原因行写一次，写出 `127 of 127` 与第一窗的状态码。
  - 第一窗被占、试第二窗时设备已移除：建 VM 失败，共两次预留，不再试第三窗，也不退回；设备恢复后同一适配器仍取 4 GiB 以上的窗。
- 回调传输上预留入口的返回码（`pan_wddm_xport_d3dddi_test` 的 `test_reserve_codes`，经真实的建 VM 路径，回调为假表）：
  - 第一窗回 `DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）：折成 `0xC00002B6`，建 VM 失败，只调一次预留，不试下一窗、不退回，本设备记成已移除，原因行写 `failed on a removed device (nt=0xC00002B6)`，没有 `not mapped` 一行；用户 VA 区间仍是 4 GiB 以上的整窗。
  - 第一窗回折算表外的 `E_NOTIMPL`（`0x80004001`）：按原值交回，不当成区间不空闲，不试下一窗，直接退回 [0x40000000, 0x100000000)（共两次预留）；原因行写 `[0x100000000, 0x200000000) above 4 GiB failed (nt=0x80004001`，`HRESULT 0x80004001 not mapped` 一行写一次。另一份池再遇到同一个码，同样只试一窗就退回，`not mapped` 不再写。
  - 其余入口：表外的码折成 `0xC0000001`，同一个码连续两次只写一行，换一个码再写一行。
  - 折算表另核对 `DXGI_ERROR_DEVICE_REMOVED` → `0xC00002B6`（第 1 组）。

上层的两个用法没有电脑单测：Vulkan 驱动的 `panvk_kmod_error` 要一个建好的逻辑设备，gallium 的 `panfrost_bo_attach_imported` 要一个建好的屏幕对象，电脑上都没有对应的桩。它们的判据在开发板上，见下文"开发板判据"。

## 开发板判据

本模块没有单独的开发板测试程序；预留的判据随 Vulkan 一致性测试与回归脚本进行。多逻辑设备的修复上板看：

1. 一致性测试冒烟用例不设 `GALLIUM_DRIVER`，6 条全部 `Pass`；标准错误里第二个设备有 `reuses the GPU VA reservation` 一行，没有 `D3DKMTReserveGpuVirtualAddress ... failed`。
2. 回归 `-Session1 -GlExpect pass` 0 失败（含 V9、V10 的 OpenGL 与 V11 的 Vulkan 呈现）。
3. 一致性测试三分之一抽样里，因为另建设备而崩溃的用例消失。

设备移除之后的行为没有确定的短复现，在一致性测试并行运行中出现整卡复位的那一遍上看：

1. 受影响的用例记 `DeviceLost`，不记 `Crash`；标准错误里没有 `Assertion failed`。
2. 标准错误里 `device marked removed` 之后有 `device removed, unmap treated as done`，进程退出前有 `removed device destroyed`。
3. 移除之后还建资源的进程，标准错误里有 Vulkan 运行时的设备丢失行，消息是 `kernel device removed` 或调用点的原因（例如 `Memory object couldn't be mapped.`），所在文件是失败的那个调用点。
4. D3D 进程在移除之后导入资源时，标准错误里有 `panfrost: BO import failed ... device_removed=1`，进程不断言退出。

第一个设备按定值 2.5 GiB 分的做法上板另看：

1. 预留行写出 `logical device 1 gets [0x40000000, 0xE0000000)`；AI 推理框架的 `llama-bench` 与 Ollama（qwen2.5 1.5B Q4_0）没有 `out of device memory` 行。
2. 冒烟 6 条仍全 `Pass`：测试设备从 768 MiB 变 256 MiB 后仍够用。

每个逻辑设备一个 4 GiB 以上的整窗的做法上板看：

1. 标准错误写出 `reserved GPU VA window [0x100000000, 0x200000000) for logical device 1; its VA heap is [0x102000000, 0x200000000)`，第一个设备的堆不小于 3.9 GiB，且落在一个 4 GiB 对齐窗口里；没有 `falls back to the [0x40000000, 0x100000000)` 行。
2. 用 llama.cpp 的 `llama-completion`（上下文 1024）与 Ollama（qwen2.5 1.5B Q4_0）各运行一次：`llama-completion` 的 GPU 档与 CPU 档都正常结束、生成的文本相同；Ollama 正常出结果；没有 `out of device memory` 行。
3. `llama-bench -ngl 99 -p 64 -n 32` 退出码 0，读提示词与生成速度与 20.60、3.45 t/s 相差不到 3%。
4. 一致性冒烟 6 条不设 `GALLIUM_DRIVER` 全 `Pass`；第二个设备有 `reserved GPU VA window [0x200000000, 0x300000000)` 一行，与第一个设备的窗不重叠。

同一进程两个用户态驱动（或同一驱动两份池）各自开窗的做法上板看（`vkinterop -ext d3d12`，ARM64 与 x64 各一次）：

1. 没有 `above 4 GiB failed` 与 `HRESULT 0x80004005 not mapped` 两行。
2. 第二个 D3D12 设备与 Vulkan 驱动的逻辑设备各有一行 `reserved GPU VA window [<起点>, <终点>)`，起点是它实际得到的窗（不是 0x100000000）；第一次跳窗时有一行 `is not free in this process`。
3. 或者日志写明拒绝的对象与原因（`failed on a removed device`、两种退回行之一）。

设备移除之后的收尾上板看（开发板上没有确定的短复现，在出现整卡复位的那一遍一致性测试里看）：

1. 受影响的用例记 `DeviceLost`，不记 `Crash`。
2. 标准错误里没有 `Assertion failed: !ret`（文件 `panvk_priv_bo.c` 等解除映射的调用点）。
3. 标准错误里有 `device marked removed` 一行，其后有 `device removed, unmap treated as done` 一行，进程退出前有 `removed device destroyed: … releases treated as done: unmap=<次数> …` 一行。
4. 记下 `releasing the GPU VA window … failed (nt=…)` 一行是否出现及其返回码：设备移除后放掉整窗返回什么，开发板上还没有测过。

单设备路径的既有判据见 README"下一次上板看什么"。

本地显存预算采样的开发板判据：

1. 内核启动日志包含 `qai: segment 0 (aperture) flags 0x00080185`，可扫描内存段开启时 `qai: segment 1 (scanout) flags 0x000005C4` 保持不变。
2. `dwm` 与视频播放等活跃进程的采样行 `status=ok`、`segment_group=0`，`current_usage` 非 0，与相邻时刻性能计数器 `\GPU Process Memory(*)\Shared Usage` 及稳态下的 `\GPU Process Memory(*)\Local Usage` 中同一进程、同一 LUID 的用量处于同一量级；窗口拖动等负载变化期间压力值不恒为 `0.000`。
3. 采样行的 `budget` 与相邻时刻 ETW `VidMmProcessBudgetChange`（`MemorySegmentGroup=0`）的 `NewBudget` 相等。

### 老化逐出的核对

使用含 `d3d11probe -agedevict` 的包，ARM64 运行一次，通常约 1 分半钟，不超过 5 分钟。探针全部离屏，不建窗口；模式与输出说明见[图形探针](../../../testing/board/graphics-probes/README.md#-agedevict)。

本项核对的是：导入的共享分配 X 被驱动逐出，再次引用前重新驻留，读回内容不变。逐出来自哪一条路径（老化、周期修剪、按预算修剪）只记录，不作判据，原因见下文"限制"。

1. 在开发板运行 `wpr -start GPU -filemode`，再运行 `d3d11probe-arm64.exe -agedevict`，探针输出存为 `aged.txt`，结束后 `wpr -stop <目录>\aged.etl`。取回 `aged.txt`、`aged child` 所写 PID 的用户态驱动日志 `d3d10umd-<pid>.log` 与 `aged.etl`。电脑上用 `tracerpt aged.etl -o aged.xml -of XML -y` 转出事件。
2. 采样行与汇总行从探针输出 `aged.txt` 读取，前缀为 `    child: MESA: info: pan_wddm_kmod:`。这两种行由用户态驱动以 `mesa_logi` 写到子进程的标准错误，父进程逐行转出；`d3d10umd-<pid>.log` 是 D3D10/11 前端自己的日志，不收这些行。`aged.txt` 里不带 `child:` 前缀的同类行（例如 `TrimResidencySet` 行）是父进程自己的用户态驱动写出的，不属于子进程，不计入本项。
3. 探针：`aged fill` 压力不小于 0.750；`TEST aged_pressure PASS`、`TEST aged_import PASS`、`aged reread … match=1`，`RESULT … fail=0`。压力不足的 `SKIP` 不能证明本项。
4. 采样行：子进程至少一行 `residency budget sample: … status=ok segment_group=0`、压力大于 0.700；宽限期的期望值按该行的两项字节值 `current_usage`、`budget` 用 `pan_wddm_resid_grace_ms` 同式算，与该行 `grace_ms` 相等。不要用三位小数的 `pressure` 反算。按 X 的打开日志核对私有标志预期为 0，并满足 `(flags & 0x21) != 0x21`、`(flags & 0x8) == 0`，确认没有同时带可显示与不可 CPU 访问两位、没有主扫描位，按压力取宽限期，认法见[设计](design.md#umc-kmod-dev-resid-导入共享分配的驻留管理)。
5. 汇总行：设备 A 是子进程中唯一导入 X 的设备，销毁时的 `residency of imported shared allocations on this device:` 一行满足以下全部条件：
   - `evicted=` 不小于 1，对应字节数不小于 9437184；
   - `re-resident=` 不小于 1；
   - `evict_failed=0`；
   - `evicted=` 等于 `aged_evicted=`、`periodic_trims=… (evicted <n>)` 的 `<n>` 与 `budget_trims=… (evicted <n>)` 的 `<n>` 三者之和。驱动每次成功逐出只计入一个来源；`aged_fixed_evicted=` 是 `aged_evicted=` 的一部分，不加入求和。
6. ETW：从 `d3d10umd-<pid>.log` 的 `OpenResource #1: opened <宽>x<高> … hAllocation=0x<值>` 一行取 X 的分配句柄，在电脑上运行：

   ```
   python -I tools\board\aged-etw.py <aged.xml> <子进程 PID> <hAllocation 值> <aged ref 的 UTC> <aged reread 的 UTC>
   ```

   脚本在子进程的 `DeviceAllocation` 事件中找 `hThunkAllocation` 等于该句柄且 `hDxgSharedResource` 不为 0 的一条作为 X 的打开事件，再跟踪 `pVidMmAlloc` 等于其 `hVidMmAlloc` 的 `VidMmMakeResident` 与 `VidMmEvict` 事件。子进程自建的同尺寸纹理大小与 X 相同，不能按大小认。tracerpt 的 `SystemTime` 是本地时刻，偏移可能写成 `+08:59`，脚本把偏移取整到 15 分钟的整数倍后换算成 UTC，再与探针的 UTC 时刻比较。末行期望 `ETWX verdict found=1 before_ref=0`，`between=` 不小于 1，`resident_after=` 不小于 1。`found=0` 时末行的 `unshared_same_handle=` 给出句柄相同而不是共享资源的事件数：为 0 时先查句柄是否抄错，不为 0 时说明该句柄是子进程自建的分配。
7. 内核日志：E 行、页错误与超时恢复均为 0。
8. 仅记录：`aged_evicted=`；周期修剪与按预算修剪各逐出几次；脚本末行的 `evict_ms_after_ref=`，与同时生效的采样行 `grace_ms` 并列；`aged wait done` 的压力。

`aged-etw.py` 列出的 `VidMmEvict` 是子进程一侧驻留引用归零的事件。父进程仍持有 X，X 不一定因此被调出显存；本项核对的是驱动的驻留管理，不是显存的物理调出。

限制：系统发出周期修剪时，导入分配在最近一次引用之后经过一到两次周期修剪即被逐出（`PeriodicTrim` 的语义见[设计](design.md#umc-kmod-dev-resid-导入共享分配的驻留管理)），早于压力规则给出的宽限期，因此开发板上观察不到老化逐出。板上从会话 0 运行的探针无法使系统停发周期修剪。老化逐出的判定由电脑单测覆盖：mesa 树 `src/panfrost/lib/kmod/pan_wddm_kmod_resid_test.c` 的 `test_grace`（按压力取宽限期的式子）、`test_aged`（单个对象按宽限期、GPU 是否完成、是否钉住的老化判定）与 `test_scanout_age`、`test_scanout_behind_normal`（只能放在光圈段的对象按固定宽限期老化、LRU 走到普通对象之后的光圈段对象）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 / `mesa\out\20261025-154745` | 预留、NoAccess 解除、退出整段放掉在开发板上按预期工作；退出释放被拒（预留里的映射不能 `Free`）暴露并定位 |
| 2026-10-26 | 0.0.1026.2020 / `mesa\out\20261026-012346-gl` | 同进程第二个 Vulkan 逻辑设备（zink 与测试自建）预留失败、地址撞车，CTS 冒烟 4 条 Crash；`GALLIUM_DRIVER=softpipe` 下 6 条全 Pass |
| 2026-10-29 | 0.0.1029.1713 | "取一半"切分给单设备 1.5 GiB，`llama-bench` 与 Ollama（qwen2.5 1.5B Q4_0）先后耗尽，促成第一个设备按定值 2.5 GiB 分 |
| - | 第一个设备按定值 2.5 GiB 分的代码 | 电脑单测全过；未上开发板 |
| 2026-10-30 | 0.0.1030.140（含第一个设备按定值 2.5 GiB 分的代码） | 预留行 `logical device 1 gets [0x40000000, 0xE0000000)`；第二个设备 `reuses the GPU VA reservation …; its VA heap is [0xE0000000, 0xF0000000)`；CTS 冒烟 6 条 Pass；Ollama 与 `llama-bench` 不再显存不足（`llama-bench` 缺省批次 512 仍是 2 秒超时，批次 64 通过） |
| 2026-11-11 | 30.0.1111.1523 | 一致性测试并行一遍里出现整卡复位，仍在运行的两个进程解除映射返回 `0xC00002B6`，在 `panvk_priv_bo.c` 的 `assert(!ret)` 处退出，用例记 `Crash` |
| - | 设备已移除时释放类调用的失败按已完成处理的代码 | 电脑单测全过；未上开发板 |
| 2026-11-12 | 30.0.1112.1216 | OpenCL 一致性测试 `Basic` 组读回 16383×16384 的图像时返回 `CL_OUT_OF_RESOURCES`，同一进程此后 68 个子测试失败：两块 1073741824 字节的 BO 从缓存取出，收回返回 `STATUS_PENDING` 与 `DISCARDED`，随后上下文栅栏读到饱和值、提交返回 `0xC01E0200`。这一段的内核日志没有取回 |
| - | 超过上限的块不进 BO 缓存、提交返回 `0xC01E0200` 时把设备标成丢失、分配失败的日志写大小与用量的代码 | 电脑单测全过；未上开发板 |
| 2026-11-13 | 30.0.1112.2321 | `imagedim_non_pow2` 单独运行仍失败；设 `PAN_BO_CACHE_MAX_BYTES=0` 运行 `imagedim_pow2 imagedim_non_pow2`，前一项通过、后一项失败。三次运行的内核日志里都有一次节点复位：16383×16384、工作组 1×1024 的内核派发提交后 2.2 s 被终止。原因是单个提交超过系统的超时检测，与 BO 缓存、收回无关 |
| 2026-10-31 | 0.0.1031.815（Vulkan 同 0.0.1031.428） | `llama-completion`（上下文 1024，批次缺省 2048）的 GPU 档两次都在生成开始时退出：`TLS pool needs 0x980000 bytes … GPU VA used 0x9ad570c0 of 0xa0000000 [0x40000000, 0xe0000000), largest free block 0x400000`。2.5 GiB 的堆总量与碎片两头都紧；堆是 3 GiB 时同一命令通过，即 2.5 GiB 的堆装不下这条用量 |
| 2026-11-22 | 30.0.1122.433 | 调整 VLC 窗口期间本地预算采样与 VidMm 一致：满足。采样行为 `segment_group=0 status=ok budget=5565833319`，与同一进程相邻时刻 ETW 段组 0 的 `NewBudget` 相同 |
| 2026-11-22 | 30.0.1122.433 | 采样行的当前用量与压力（仅作记录，不作判据）：每条采样都是 `current_usage=0 pressure=0.000 grace_ms=infinite`；同一时刻性能计数器里 dwm 的专用显存为 24.3 MB |
| 2026-11-22 | 30.0.1122.433 | 调整窗口期间用户态日志没有预算查询失败行：满足。explorer 日志的 3 行 `status=open_failed budget=0` 前一行都是 `cannot open the adapter (…, nt=0xC000000D)`，三个 LUID 是本次开机三次重启 GPU 设备之前的适配器 |
| 2026-11-22 | 30.0.1122.433 | 内核日志：满足。E 行 0，页错误与超时行 0 |
| 2026-11-29 | 30.0.1129.255 | `d3d11probe -agedevict`：`aged fill` 压力 0.852，`aged reread … match=1`，`RESULT pass=2 fail=0`。子进程采样行都是 `status=ok`，压力大于 0.700 的三行 `grace_ms` 为 55623、46317、30102，按字节值以同一公式计算的结果相同。X 在 `aged ref` 之后第一个 `PeriodicTrim`（`TrimResidencySet #2 … evicted=1 bytes=9437184 failed=0`）即被逐出；设备 A 汇总行 `evicted=2 (18874368 bytes) re-resident=1 (9437184 bytes) aged_evicted=0 … periodic_trims=2667 (evicted 2) budget_trims=0 (evicted 0) evict_failed=0`。ETW：X 的打开事件 `hThunkAllocation=0x40000900`、`hDxgSharedResource` 不为 0，`VidMmEvict` 在 `aged ref` 之后 2507 ms，再次引用前 `VidMmMakeResident`。结论：驱动按周期修剪逐出并重新驻留，内容一致；老化未发生，原因是周期修剪先到；原判据读错文件（采样行与汇总行在探针输出里，不在 `d3d10umd-<pid>.log` 里），ETW 按大小匹配到了子进程自建的同尺寸纹理，且未把本地时刻换算成 UTC |
