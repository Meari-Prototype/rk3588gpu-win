# 转发 DLL 的设计

本文件写这个模块为什么这样分派、导出表与实体怎样对应、失败时返回什么，以及 x86 版走的 mesa 32 位专用代码。用法见 [reference.md](reference.md)，外部规则见 [platform.md](platform.md)。

## 概述

注册名 `rk3588gpu_umd.dll` 是一个 ARM64X 映像，同时带原生 ARM64 与 ARM64EC 两个视图。文件里是带代码的垫片：每个导出都是原型完整的函数，第一次调用时由 `InitOnceExecuteOnce` 装载同目录实体，之后转调。两件事分开：视图决定装哪份实体（编进各视图的 `RK_ENTITY_W`，由 `RK_FWD_SELF`、`RK_FWD_ARM64`、`RK_FWD_X64` 三个基名拼出），装载时机与失败处理在公共头 `shimcore.h`。

## D3D-LOAD-FWD-SHIM 垫片与全路径装载

### 触发条件

当任一导出第一次被调用时，`rk_ensure` 触发一次初始化。垫片没有 `DllMain`（`/NOENTRY`），装载时不做事。

### 流程

1. `GetModuleFileNameW(&__ImageBase)` 取垫片自身全路径。
2. 把文件名部分换成实体名：原生视图用 `rk3588gpu_umd_arm64.dll`，ARM64EC 视图用 `rk3588gpu_umd_x64.dll`。
3. `LoadLibraryExW(全路径, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)` 装载实体。
4. 每个导出用 `rk_proc` 取同名函数指针；缺名时 `rk_report_missing` 写一行诊断，只记第一个名字与总数。
5. 导出转调取到的函数指针。ARM64EC 视图调 x64 实体的出口转换由编译器按原型生成（`__os_arm64x_dispatch_*`），每个导出的原型必须写全。

### 并发与加锁

- IRQL：`PASSIVE_LEVEL`，只在用户态调用路径上运行。
- 持有的锁：无。`InitOnceExecuteOnce` 自带完成屏障，回调写好的导出指针对等待在同一处的线程可见。
- 实体每进程至多装一次；装失败不重试，导出按失败值返回。

## D3D-LOAD-FWD-BUILD 构建、导出表与版本资源

### 流程

1. 读 ARM64 实体的导出名，按原顺序生成两份 .def，只列名字，没有转发串（`Write-Def`）。
2. 同一份源码 `cl /c /Zl /GS-` 编两次（ARM64 与 ARM64EC），传 `RK_FWD_SELF`、`RK_FWD_ARM64`、`RK_FWD_X64` 三个基名（`Invoke-Vc`）。
3. `link /dll /noentry /machine:arm64x /brepro /defArm64Native:shim_arm64.def /def:shim_x64.def`，两个视图各配自己的 `kernel32.lib`。
4. 核产物：`dumpbin /headers` 有 `(ARM64X)`；两个视图的导出名与实体逐个相同、没有转发项、导入只有系统 DLL；版本号相同。

- 链接器按名找符号：实体有而垫片源码没写的导出报 `LNK2001`，垫片源码多写的定义只要 .def 不列就不进导出表。
- 导出名的来源是 mesa 的 `d3d10.def.in`，共 49 个：`OpenAdapter10`、`OpenAdapter10_2` 与 47 个 `D3DKMT*`。
- D3D9 的入口 `OpenAdapter` 只在实体导出它时进导出表（实体由 D3D9 前端一起编出来时是 50 个）。垫片源码里一直有这个定义。

## D3D-LOAD-FWD-CHECK 导出与装载核对

两个工具用两种口径核同一件事。`fwdcheck` 按运行时的标志装载注册名，逐个 `GetProcAddress` 看落进哪个模块，不调用驱动函数；`-shim` 换成垫片口径：导出一个都不许是转发项，每个名字都要解析到本文件里。`shimcheck` 用标志 0 装载并调一个不创建对象的导出（`D3DKMTCloseAdapter`），核对实体已被垫片从同目录装进本进程。

- 通过只说明装载链对，不说明驱动能建设备。
- 电脑上只能演练 x64 一侧：ARM64X 文件在 x64 Windows 上报 193，演练用同一份源码编的纯 x64 垫片。

## D3D-LOAD-FWD-VIEW PE 视图与进程模块

`peview.ps1` 自己按装载配置里的动态重定位把 ARM64X 映像铺成两个视图，输出 `FILE`、`VIEW`、`EXPORT` 三类行。`dumpbin` 只读得到原生视图。`umd-mods.ps1` 列出进程加载的本驱动文件与注册路径，用于判断长寿命进程是否还在用旧目录的实体。

## 为什么从纯转发改成垫片

| 做法 | 目标 DLL 怎样找到 | 原地升级后的结果 |
|---|---|---|
| 纯转发 | 转发串只写"模块.名字"，加载器按模块名找；进程里已有同名模块就复用，不管它在哪个目录 | dwm 里已有的旧目录 `rk3588gpu_umd_arm64.dll` 被复用，新包不生效 |
| 垫片（本模块） | 全路径 `LoadLibraryExW`。全路径与已装载的旧件不同，加载器另装一份 | 设备重建时用上新目录的实体；旧件留在进程里直到进程退出 |

- 同一基名在两个目录先后按全路径装载，得到两个模块句柄、各运行各自代码；`GetModuleHandleW(基名)` 仍返回先装的那份。这是本做法的前提，电脑上核过。
- Vulkan 与 OpenGL 的垫片另有一个原因：系统加载器用标志 0 装载，纯转发的目标按进程缺省搜索路径找不到。D3D 运行时用标志 8，这个原因不适用，D3D 换垫片只为上表的同名复用。
- 导出表不变：名字、顺序、数目都与实体逐条相同，注册名对运行时与 INF 的可见行为不变。

## 失败时返回什么

| 情况 | 导出返回什么 | 诊断 |
|---|---|---|
| 实体装不到（不在同目录、名字不对） | 两个开适配器入口与 `OpenAdapter` 返回 `E_FAIL`（`0x80004005`）；47 个 `D3DKMT*` 返回 `STATUS_UNSUCCESSFUL`（`0xC0000001`） | `RKSHIM rk3588gpu_umd view <视图>: LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH) failed for <实体全路径>, GetLastError <码>` |
| 实体装到了但少某个导出 | 少的那几个返回同上失败值，其余仍然转调 | `RKSHIM … : GetProcAddress(<名字>) first of <N> missing exports`，带 `GetLastError 127` |
| 自身路径取不到，或实体名放不进同目录 | 同第一行 | 操作串写 `GetModuleFileNameW(shim)` 或 `entity name does not fit next to the shim` |

- `E_FAIL` 与 `STATUS_UNSUCCESSFUL` 都是本接口的失败值：运行时据此回落到不支持或 WARP。
- 诊断行只在初始化里写，每进程每原因一行，不刷屏。

## 版本资源

- 版本号由 `umdfwd/build-umdfwd.ps1` 定，经 `rc /d VER_MAJOR=… VER_MINOR=… VER_PATCH=… VER_BUILD=…` 传进版本资源：
  - `tools\build.ps1` 传 `-FileVersion` 时取驱动包版本，即与 INF 的 `DriverVer` 相同的 `a.b.c.d`。生成驱动包时 D3D 与 D3D12 的垫片都采用这一取值。
  - 不传时取 ARM64 实体的 `FileVersion`，例如 `26.0.8.0`。单独运行 `build-umdfwd.ps1` 且不给这个参数时采用这一取值；Vulkan、OpenGL 垫片由 `mesa\package.ps1` 构建，OpenCL 垫片由 `mesa\package-opencl.ps1` 构建，都不传这个参数，同样采用这一取值。
- 生成驱动包时取包版本的原因：HLK 的 "Verify run from driver store support and file versioning" 把 `UserModeDriverName` 注册的每个文件的文件版本与 INF 的 `DriverVer` 比较，实体的版本由 mesa 定，与包版本无关（`umdfwd/rk3588gpu_umd.rc` 文件头）。
- `-FileVersion` 必须是四段、每段不大于 65535 的十进制数，否则构建失败。给了 `-FileVersion` 时日志只记一行两份实体各自的版本，两份不同不警告。
- 不传 `-FileVersion` 时，x64 实体的 `FileVersion` 与 ARM64 实体不同只警告，不失败；ARM64 实体没有版本资源时垫片得到 `0.0.0.0`，同样只警告。
- 产物核对：垫片的 `FileVersion` 必须等于上面定下的版本号，否则构建失败。
- DXGI 的 `IDXGIAdapter::CheckInterfaceSupport` 与适配器缓存里的 `UMDVersion` 读驱动文件的版本。64 位进程里运行时装载的是垫片，读到的版本来自它（`[推断]`：版本取自被装载的模块），驱动包里即包版本；32 位进程读到的是 x86 版驱动的版本。
- 两份真驱动来自不同 mesa 提交时，构建只警告，不失败。

## x86 版走的 32 位专用代码

x86 版驱动与 64 位两份出自同一份 mesa 源码，但 mesa 公共代码里有按 `sizeof(void *)` 分支的写法。x86 走的那一支 64 位构建不编。64 位上运行通过不说明 x86 也对。

`hash_table_u64`（64 位键的散列表）就是这样一处：

- 64 位：把键直接当指针存进条目，没有另外分配的东西。
- 32 位：每个键另分配一个 `hash_key_u64`。释放表时由表下一个子 context 的析构回调遍历条目数组，逐个释放这些键。
- ralloc 释放一个块时先按后建先放的次序释放子块，再调本块的析构回调。析构回调要读条目数组，条目数组必须在它之后释放。
- 条目数组缺省内嵌在表里（`_initial_storage`，19 格），条目超过 16 个扩容时才在 `ht->table.mem_ctx` 下另分配。上游 26.0.8 的 `mem_ctx` 是表本身，扩容后的数组比析构回调后建、先被释放。

本项目的写法：

1. 32 位分支先建 `table_ctx`，作为条目数组的 `mem_ctx`。
2. 再建挂析构回调的子 context。
3. 释放表时的次序因此固定为：析构回调释放各键 → `table_ctx` 连同条目数组 → 表本身。

- 64 位分支不变。
- bifrost 每编一个着色器建一张这样的表（`ctx->allocated_vec`），编完 `ralloc_free(ctx)` 时释放。SSA 值多于 16 个的着色器都会扩容。未改时 x86 版几乎每次编着色器都读写已释放的内存，只有堆恰好收回那一页时才崩溃。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 32 位 `hash_table_u64` 的条目数组挂在比析构回调先建的 `table_ctx` 下 | 只改建表的一处，释放次序由 ralloc 的规则保证；64 位代码不变 | 键改用 ralloc 挂在表下、去掉析构回调：每个键多一个 ralloc 头，插入、删除、清空三处都要改。析构回调挂到表本身：ralloc 先放子块再调本块回调，那时条目数组已释放 | `src/util/hash_table.c` 的 `_mesa_hash_table_u64_create`；`src/util/ralloc.c` 的 `ralloc_free` |
| ARM64X 垫片，一个注册名覆盖两种架构 | INF 与旧包写法不变；导出表与实体逐条相同 | 两个软件键分别指向两份驱动 | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` |
| 按自己目录的全路径装实体 | 只有全路径能保证不命中进程里已有的同名旧件 | 保留纯转发（按模块名解析） | `umdfwd/shimcore.h` 的 `rk_load_entity` |
| 每个导出写成原型完整的函数 | ARM64EC 视图的出口转换要靠原型生成，不许无原型跳转 | 运行时按名字查再调一个裸指针 | `umdfwd/shimcore.h` 的 `rk_ensure` |
| ARM64X，而不是只有 ARM64EC 视图 | 原生进程走原生代码，不进仿真 | 只出 ARM64EC 版，原生进程也运行仿真 | `[推断]`：仿真执行的代价 |
| 导出表从实体导出名生成 | 跟着 mesa 的 .def 走，改一处不会漏 | 手写导出列表 | `umdfwd/build-umdfwd.ps1` 的 `Write-Def` |
| 装实体的时机放在第一次调用 | `DllMain` 里持有加载器锁，不能再 `LoadLibrary` | `DllMain` 里装 | `umdfwd/shimcore.h` 的 `rk_ensure` |
| `InitOnceExecuteOnce` 而不是自己加锁 | 回调写完的导出指针对等在同一处的线程可见，实体每进程只装一次 | 手工标志位加锁 | `umdfwd/shimcore.h` 的 `rk_ensure` |
| 垫片只有一份版本资源：生成驱动包时取包版本（`-FileVersion`），单独构建时取 ARM64 实体的版本 | 运行时读到的是垫片的版本；HLK 的文件版本核对要求 `UserModeDriverName` 注册的文件版本等于 INF 的 `DriverVer`，实体的版本由 mesa 定 | 生成驱动包时也取 ARM64 实体的版本（HLK 的文件版本核对不通过）；各视图各写一份版本 | `umdfwd/build-umdfwd.ps1` 的 `-FileVersion`；`umdfwd/rk3588gpu_umd.rc` 文件头 |
| x86 不走垫片 | 32 位进程装不进 ARM64X 映像，只能直接装 x86 驱动 | 把 x86 也放进 ARM64X 文件 | `driver/rk3588gpu.inf` 的 `UserModeDriverNameWow` |

- `UserModeDriverNameX64` 是 ARM64 的 dxgkrnl 支持的另一个值：x64 模拟进程可以直接指向 x64 驱动，不经垫片；该值为空时退回 `UserModeDriverName`。本包没有用它。

## 限制

- 垫片不服务 32 位进程。它们由运行时按 `UserModeDriverNameWow` 直接装载 x86 驱动。
- 旧实体不卸载：装到新目录的实体后，旧目录那份留在进程里直到进程退出。卸载要等没有调用正在执行，垫片没有做这件事。
- 垫片被宿主卸载时实体同样留在进程里：垫片没有入口函数（`/NOENTRY`），不在卸载时 `FreeLibrary` 实体；实体里可能仍有线程或回调在运行，垫片无从判断。之后再装同一个垫片，`LoadLibraryExW` 按同一全路径取到的是已在进程里的那个实体，只把加载器的引用计数加 1，不另装一份 `[推断]`。
