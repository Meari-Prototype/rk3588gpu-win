# 设计

锁的范围、延迟上下文的表怎么填、录制流的格式、延迟上下文上 `Map` 的做法、命令列表的执行与回收，以及成员表的生成方式。

## 锁

### 一把锁的范围

- 每个立即上下文设备一把 `CRITICAL_SECTION`，放在 `Device` 结构里，建设备时初始化，`DestroyDevice` 的最后删除。`CreateDevice` 在初始化锁之后失败返回时（无法创建屏、整套功能等级核对不过、无法创建 `pipe_context`），设备没有建成，运行时不调 `DestroyDevice`，随后释放或复用设备私有区；因此每个失败出口在返回前自己删除这把锁。
- 加锁的表：立即上下文的 10.0、10.1、11.1、1.3、2.0、2.1、2.2、2.6 设备函数表，DXGI 基础函数表，以及 `VideoRetrieveSubObject` 返回的视频函数表。
- 不加锁的入口：`pfnCalcPrivate*`（按成员名的前缀判）、`pfnCalcDeferredContextHandleSize`、`pfnCheckDeferredContextHandleSizes`、`pfnDestroyDevice`。前两类只读建设备时定下的不变数据，且 WDK 规定为自由线程；`DestroyDevice` 由运行时保证此时没有别的调用。
- 延迟上下文的入口不取这把锁：同一个延迟上下文一次只有一个线程进来，录制不访问立即上下文的 `pipe_context`。

### 为什么只用一把锁

- 当适配器上报自由线程与命令列表能力时，运行时会同时在多个线程上调用创建、打开与销毁入口，另一个线程仍在立即上下文上绘制。本前端的创建（着色器、状态对象、带初值的资源）都走同一个 `pipe_context`，而 `pipe_context` 不是线程安全的。
- 只给创建入口加锁仍会与绘制竞争：创建与绘制共用同一个 `pipe_context`。因此整个立即上下文共用一把锁，创建、绑定、绘制与销毁在同一时刻只允许一个线程。
- 代价：应用线程的并发创建与立即上下文的绘制仍然串行，只是不再经过运行时的一把全局锁。功能规格 6.2 节要求创建与绘制不靠粗粒度锁串行；按对象细分的做法见"后续阶段" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 6.2 节]。

### 可重入与回调

- 锁可重入。入口内可以调运行时回调（`pfnAllocateCb`、`pfnRenderCb`、`pfnSetErrorCb` 等），回调可能再进入驱动，同一线程重入不死锁。
- 持锁期间可以调上述回调，但不调 `pfnPerformAmortizedProcessingCb`。该回调会处理到期的资源与延迟销毁，并可能回调进驱动的销毁入口；在锁内调会形成跨线程的等待。因此提交类入口的转发在放锁之后调一次。
- 提交类入口：设备表的 `pfnFlush`，DXGI 表的 `pfnPresent`、`pfnPresent1`、`pfnPresentMultiplaneOverlay`、`pfnPresentMultiplaneOverlay1`。每次提交至多一次回调；回调指针为空（10.x 设备没有这一项）时跳过。

### 装转发与重定位

- 填表函数把实现填进运行时的表之后，整表拷进 `Device::inner_funcs`，再按 `DdiTable26.h` 的成员表逐项换成转发。转发的签名按这张表自己的成员类型推导，因此 2.6 表的成员类型与 11.1 表不同时也各自正确。
- 为空的槽位保持为空；较短的表里没有的成员跳过：各版接口的表都是 2.6 表的前缀，2.6 表尾部的成员不在 1.3、11.1 等表里。
- DXGI 表的每一项的第一个参数是结构指针，设备取自结构首字段 `hDevice`；结构指针为空时按原实现走一遍，让拒绝行为与没有转发时相同。结构里的两个占位槽与 `pfnGetMultiplaneOverlayFilterRange` 收 `void *`，运行时不会调，不装。
- DXGI 表与视频表不在 `Device` 的内嵌副本里：运行时每次建设备或每次取视频子对象都可能给一块新内存，而转发要调的原实现必须稳定。两张表各按版本在进程内留一份只读副本，第一个取表的线程在 `InitLock` 内填副本、拷到运行时的表、装转发。
- 运行时把函数表移到新位置后调 `RelocateDeviceFuncs`。新位置可能有一份含转发的旧表，因此重填时先把原表副本拷进新位置，再逐项装一次转发。没装转发的设备不存表指针，收到通知不做事。
- 安装条件：开关打开，且建设备时 `Flags` 没有 `D3D11DDI_CREATEDEVICE_FLAG_SINGLETHREADED`（`0x10`）。带这一位时运行时不并发调用、也不建延迟上下文，转发只会多一次取放锁。不满足条件时运行时的表直接是原实现。
- 设备锁在原表副本之外还存分摊处理回调与核心层句柄，供提交类入口的转发放锁之后使用。

## 延迟上下文的表

### 分类

`DdiTable26.h` 把 2.6 表的成员分成五类。延迟上下文的表按类填写：

| 分类 | 项数 | 填法 |
|---|---|---|
| `EXCLUDE` | 33 | 空槽。`pfnCalcPrivate*` 与 `pfnCheck*`、`pfnOpenResource`、暂存资源的映射、`QueryGetData`、`Flush`、`ResourceIsStagingBusy`、`SetResourceMinLOD`、`CheckDirectFlipSupport`、五个建毁延迟上下文与命令列表的立即上下文入口、`CalcPrivateDeferredContextSize`、`CalcPrivateCommandListSize` 等只在立即上下文上用 |
| `LOCAL` | 32 | 上下文本地句柄的建立与销毁。建立时写立即上下文对象的指针，销毁不做事 |
| `CMDLIST` | 9 | 命令列表与延迟上下文自身。`pfnDestroyDevice`（放掉录制流后销毁本上下文）与 `pfnRecycleCreateDeferredContext`（清状态、重填整张表后重新录制）由延迟上下文实现；其余七项是命令列表的子列表执行、建立、销毁、回收与放弃 |
| `RECORD` | 92 | 命令的录制，全部接录制入口。本构建编入 90 项：`pfnResetPrimitiveID` 与 `pfnSetVertexPipelineOutput` 在 `#ifdef D3D10PSGP` 里，没有编入 |
| `DEVICE` | 12 | 设备级入口。`pfnRelocateDeviceFuncs` 与 `pfnSetShaderCacheSession` 照收、不报错；其余 10 项填原因桩 |

- 宏表的 178 项按 WDK 头文本数出。本构建编入的 2.6 表是 176 项：`pfnResetPrimitiveID` 与 `pfnSetVertexPipelineOutput` 在 WDK 头的 `#ifdef D3D10PSGP` 里，本构建没有定义该宏。11.1 表同样按 155 项填。填表靠成员是否存在的类型判定跳过这两项，不写越界。
- 原始分类的 `RECORD` 是 104 项；生成头把其中 12 项设备级入口单列为 `DEVICE`，因此是 92 项。两者的分类规则见"生成的成员表"。
- 设备级 12 项：`pfnRelocateDeviceFuncs`、`pfnAssignDebugBinary`、`pfnGetMipPacking`、`pfnGetResourceLayout`、`pfnRetrieveShaderComment`、`pfnSetHardwareProtection`、`pfnSetHardwareProtectionState`、`pfnAcquireResource`、`pfnReleaseResource`、`pfnSetShaderCacheSession`、`pfnQueryScanoutCaps`、`pfnPrepareScanoutTransformation`。
- 原因桩写一行日志（对象是延迟上下文地址，字段是成员名），经本上下文的 `pfnSetErrorCb` 上报 `E_INVALIDARG`；返回值非 `void` 的返回失败值。
- `pfnRelocateDeviceFuncs` 与 `pfnSetShaderCacheSession` 不走原因桩，只写一行 `accepted on a deferred context; nothing to do`。开发板实测：运行时建好延迟上下文后先调 `pfnSetShaderCacheSession`、再调 `pfnRelocateDeviceFuncs`。延迟上下文只允许上报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`，上报别的码时运行时把这个上下文放弃（"local context removal"），`FinishCommandList` 失败 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-context-local-ddi-handles.md:71]；开发板上表现为 `FinishCommandList` 返回 `0x887A0020`，之后设备移除。两项照收的理由：延迟上下文的表由运行时持有，驱动建表之后不改写、不记地址，搬表无事可做 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d10ddi_relocatedevicefuncs.md]；延迟上下文上的着色器建法只开本地句柄、不编译，用不上缓存会话 [参考: 同目录 nc-d3d10umddi-pfnd3dwddm2_2ddi_set_shadercache_session.md]。
- D3D11 设备只收 11.1 及其后的接口。延迟上下文的表只有 11.1、1.3、2.0、2.1、2.2、2.6 六种。union 成员按接口档选，与立即上下文的选表相同。

### 上下文本地句柄

- 本地句柄的驱动私有区只有 `sizeof(void*)` 字节（ARM64 与 x64 为 8，x86 为 4），里面放立即上下文对象的指针。
- `CheckDeferredContextHandleSizes` 两次轮询：第一次 `pHandleSizes` 为空时只报个数 20，第二次给数组时报 20 项类型与大小。`CalcDeferredContextHandleSize` 逐个回答同一张表。类型 0～19 以外的类型返回 0 并写原因。
- 建本地句柄时取 `hRT*` 句柄的 `.handle`（它就是立即上下文对象私有区的指针），写进本地句柄的 `.pDrvPrivate`。不访问 `pipe`、不加锁、不增引用；对象的生命周期由运行时按 API 的引用规则保证。
- 建立资源句柄时在本上下文登记一项，供视图的依赖核对。视图的建立参数里只有依赖的资源句柄有效，其余成员为 0；核对它指向本上下文建过的本地资源，取不到时只写原因，不拒绝：建立次序由运行时保证。
- 延迟上下文的错误一律经本上下文自己的 `pfnSetErrorCb` 与 `hRTCoreLayer`，不经立即上下文的回调。

## 录制

### 录制流的位置与块

- 每个延迟上下文一份录制流，紧跟在 `DeferredContext` 对象之后，在运行时给同一块私有区里。`CalcPrivateDeferredContextSize` 报对象加流的大小。
- 流按块增长，共用块 64 KiB。一条记录放不下当前块时新开一块，并把当前块视为用完，此时调一次本上下文的分摊处理回调。当前块的已用字节为 0 时不调。
- 单条记录大于共用块时单独开一块，长度为请求大小向上对齐 16；这条记录写完后该块即视为用完，下一条记录另开共用块。块与切片都按 16 字节对齐。

### 记录格式

每条记录以 16 字节对齐开始：

| 部分 | 内容 |
|---|---|
| 记录头 | 8 字节：成员号、整条记录的字节数（含头、参数区与数组） |
| 参数区 | 按入口原型的参数次序逐个存值。句柄参数存换算过的立即上下文句柄；指针参数存 `{个数, 相对记录起点的偏移}` |
| 数组区 | 从参数区末尾向上对齐 8 字节开始，数组元素连续存放 |

- 成员号是 `DdiTable26.h` 成员表的序号。三个内部记录用成员数之后的号：`MAP_SLICE`（切片载体）、`MAP_WRITEBACK`（`Map` 的写回快照）、`EXEC_SUBLIST`（执行子列表）。
- 各入口的参数都按签名分组成记录布局：同一个签名下的多个成员共用一份布局。参数里没有超过 8 字节对齐的类型（句柄、`UINT`、视口、矩形），数组区因此总是对齐的。
- 用户内存参数按原样拷进数组区：系统内存上传的源数据按格式、目的框与行距算跨度；`ClearView` 的矩形、平铺映射的多组数组、绘制参数整体拷入。视频格式的上传按平面排法算跨度，与立即路径的读法相同。
- 上传跨度的行数按块行算：高度除以格式的块高，向上取整。块压缩格式（BC1～BC7）一行是一行 4×4 的块，按像素高算会拷出应有行数的四倍，读出应用缓冲之外。目的框为空或倒置（右不大于左、下不大于上或后不大于前）时不拷源数据，写一行原因。

### 句柄换算

- 延迟上下文收到的句柄是上下文本地的，句柄区里只有立即上下文对象的指针。录制时把这个指针写成句柄，重放时直接交给立即上下文的原实现。
- 因此重放的实参与立即上下文直接调用的实参逐字段相同，录制层不必另写一套各命令的实现。句柄区里没有对象的句柄按空句柄录制，并写一行原因。
- 句柄换算只在录制时做一次。重放按成员号取立即上下文原实现表里同一成员的偏移，直接调用。

### 引用

- 录制到资源与视图时给底下的 `pipe` 对象加一份引用，登记在录制流的引用表里：资源持 `pipe_resource`，着色器资源视图持 `pipe_sampler_view`，渲染目标与深度模板视图持内嵌表面的纹理，可读写视图持图像资源与计数缓冲，三种视频视图持引用的表面资源。
- 引用按对象与释放函数去重：同一条命令列表里重复绑定的对象只加一次。命令列表交出时引用表随块链一起移交，销毁时逐项放掉。
- 不持引用的对象：着色器、输入布局、采样器、状态对象与查询。它们的存活由运行时的 API 引用保证：销毁的句柄不会仍绑在任一上下文上 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 6.4.3 节]。
- `pipe_resource_reference` 与 `pipe_sampler_view_reference` 只改原子计数，录制线程与立即上下文线程同时改同一对象的计数也安全，因此录制不必取设备锁。

### 重放

- 按块链与记录的次序逐条重放。每条按成员号在 2.6 表的结构里找偏移，调 `inner_funcs` 里同一成员；为空的槽位跳过。
- 重放不经加锁的转发：立即上下文的执行入口已经持锁。嵌套重放时递归调用同一个重放器，层数没有上限。
- 切片记录只占内存，重放跳过；写回记录按自己的布局重放；执行子列表的记录调嵌套处理者。

## 延迟上下文上的 `Map`

### 规则

| 映射类型 | 资源 | 上一切片 | 结果 |
|---|---|---|---|
| 4（`WRITE_DISCARD`） | 动态 | 任意 | 在录制流里开一段新切片 |
| 5（`NO_OVERWRITE`） | 动态 | 有 | 复用本命令列表里该子资源最近的一段切片 |
| 5（`NO_OVERWRITE`） | 动态 | 无 | 拒绝，原因 `no-overwrite-before-discard` |
| 1、2、3（`READ`、`WRITE`、`READWRITE`） | 动态 | 任意 | 拒绝，原因 `map-type` |
| 任意 | 非动态 | 任意 | 拒绝，原因 `not-dynamic` |

- 延迟上下文上只支持动态资源的这两种映射。运行时保证每条命令列表里首次 `Map` 是 `WRITE_DISCARD`；`NO_OVERWRITE` 没有上一切片时的拒绝用于挡住违反该约定的调用。
- 拒绝经本上下文的 `pfnSetErrorCb` 上报 `E_INVALIDARG`，日志写资源句柄、子资源号、映射类型、是否动态、是否有上一切片与原因。

### 切片与写回

- 映射的行距与层距必须与立即上下文对该资源 `Map` 时给出的值相同：重放时切片按这两个值逐行逐层拷进映射区，两边不一致会写错行或写出映射区。行距与层距经 `pipe_screen` 的 `resource_get_param` 取 `PIPE_RESOURCE_PARAM_STRIDE` 与 `PIPE_RESOURCE_PARAM_LAYER_STRIDE`，行内字节数按宽与格式的块算，行数按该 mip 的高与格式的块高算（向上取整）。块压缩格式的行距是一行块的字节数，行数若按像素高算（块高为 4 时），切片会是应有长度的四倍，重放时写出映射区。缓冲的行数与层数按 1 算。
- 切片在录制流里分配，长度是子资源区域的跨度：层与层按层距排、行与行按行距排，最后一行只算到行内有效字节数，再向上对齐 16。`Map` 当场把切片地址交给应用。
- `Unmap` 录一条写回记录，载荷是切片在 `Unmap` 这一时刻的整段快照，不是切片的地址。之后同一子资源再映射、再改同一段切片，也不会改动已经录下的内容，重放的次序与录制一致。
- 重放写回记录：在立即上下文上按 `WRITE_DISCARD` 映射，把快照逐行逐层拷进映射区，再解映射。两边的行距或层距不同时只拷两边行内较小的字节数。
- `NO_OVERWRITE` 的重放不做事：数据已经写在同一切片的快照里，上一次的 `Unmap` 会整段写回。
- 切片与写回记录登记的资源都持一份 `pipe` 引用。

### 与 WDK 推荐做法的差别

- WDK 的 `Mapping on Deferred Contexts` 页把"每次丢弃建一个新的动态资源，别名到原资源"称为最好的做法 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mapping-on-deferred-contexts.md]。该做法让延迟上下文时间线里的写不影响立即上下文时间线里的同一资源，并给应用写合并的 GPU 可访问内存。代价是：别名纹理要建新视图；执行命令列表时要把最后一个本地上传资源替换为立即上下文中的"当前"资源；`ResourceCopy` 到动态资源要按写时复制处理。
- 本驱动不建别名资源：写落在命令列表内存的切片里，执行时在立即上下文上 `Map(WRITE_DISCARD)` 后整段拷入。收益是录制线程不建 GPU 资源、不改资源的后备分配与视图，`ResourceCopy` 到动态资源也不必特判。代价：执行时多一次整段 CPU 拷贝。
- 切片与快照的写法与 DXVK 的 D3D11 延迟上下文同一结构：`WRITE_DISCARD` 分配新切片、`NO_OVERWRITE` 复用上一次的切片 [参考: ext-src/dxvk/src/d3d11/d3d11_context_def.cpp:209-260]。

## 命令列表

### 对象与共享体

- 命令列表对象就地建在运行时给的私有区上，大小由 `CalcPrivateCommandListSize` 报。录制流在交出时从这个延迟上下文移进堆上的共享体。
- 共享体带引用计数：命令列表对象自己持一份，嵌套它的每个命令列表在各自的录制流引用表里再持一份。引用归零时放掉块链、切片表与 `pipe` 引用，并释放共享体。
- `DestroyCommandList` 去掉本对象那一份引用。子列表仍被别的命令列表持有时共享体继续存活，父列表的重放仍然读它。
- 引用计数只经 `Interlocked*` 访问，没有普通读写：父列表可能正在另一个线程上放它那一份引用，而本对象这一侧同时在判能否保留块链（`CommandList.h` 的 `BodyAlloc`、`BodyAddRef`、`BodyDropRef`、`FreeKeptBody`、`DropBody`）。
- 轻量销毁的保留判定是一次比较交换：引用为 1 时同时清成 0，本对象即独占共享体，块链留着等回收重建；比较失败说明别人还持着，走减引用的路。判定与清零分成两步时，父列表那一次减引用可以插在中间，两个线程都以为自己该收尾。
- 保留块链的那条路上，引用已由比较交换降到 0，放块链的函数（`ReleaseHoldsKeepBlocks`）不再写引用。

### 句柄形态与登记表

- 本驱动按"命令列表句柄一律是立即上下文的私有区"理解。依据是 WDK 的 `FinishCommandList` 伪代码用立即上下文的表调 `pfnCreateCommandList`、`RecycleCommandList` 页写明参数是立即上下文的句柄，以及 `D3D11DDIARG_CREATECOMMANDLIST` 只有 `hDeferredContext` 一项 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/supporting-command-lists.md]。
- 上下文本地的命令列表句柄类型 `D3D11DDI_HT_COMMANDLIST` 仍按 20 类各报 `sizeof(void*)`，但驱动不使用那块区。
- 进程内一张登记表，`SRWLOCK` 保护，只在查表与增删项时取锁。创建时登记，交出后可执行；轻量销毁与回收把项标成不可执行；销毁时删项。同一进程的多个设备共用这张表，项按句柄区区分。
- 执行入口先用登记表核对。查得到：立即上下文上按录制流重放；延迟上下文上录一条执行子列表记录并持住子列表的共享体，重放时递归。查不到：写一行原因（句柄值、登记条数），按空列表执行，不报错。`CommandListExecute` 只允许上报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`，其它码被运行时当作致命错误；因此运行时若真传上下文本地句柄，也只是嵌套执行无效，不会读野指针。

### 状态清空

- D3D11 的 `ClearState` 在驱动接口上没有单独入口，驱动自己把各槽位设回缺省。逐项设空的对象与槽位上限：

| 对象 | 槽位上限 |
|---|---|
| 各阶段的着色器 | 空句柄 |
| 着色器资源（六个阶段） | 128 |
| 采样器（六个阶段） | 16 |
| 常量缓冲（六个阶段） | 14 |
| 输入布局 | 空句柄 |
| 顶点缓冲 | 32 |
| 索引缓冲与拓扑 | 空句柄、`UNDEFINED` |
| 流输出目标 | 4 |
| 渲染目标 | 全部颜色槽清空（个数 0） |
| 深度模板视图 | 空句柄 |
| 可读写资源视图（输出合并与计算两侧） | 按设备的功能等级：11_0 及以下 8，11_1 为 64 |
| 混合、深度模板、光栅状态 | 空句柄；混合因子 `1,1,1,1`、掩码全 1 |
| 视口与裁剪矩形 | 16 |
| 谓词 | 空句柄、`FALSE` |
| 文本过滤尺寸 | `1×1` |

- 立即上下文上执行命令列表时，执行入口在重放前后各做一次清空。开发板实测（驱动返回 0 的包）：运行时自己在执行前设空，执行后 `RestoreContextState` 为 `FALSE` 时停空、为 `TRUE` 时把原渲染目标与视口设回。驱动自己再做一遍，与运行时的清空重复，但不改变结果。
- 延迟上下文上执行子列表时，在子列表的记录前后各做一次清空。功能规格 6.3.7 节规定这一步与立即上下文上执行一样有隐式清状态 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 6.3.7 节]。

### 执行与嵌套

- 立即上下文执行：清空、按序重放、清空。重放调 `inner_funcs`；没有原实现副本的设备（开关关或带单线程标志）写一行原因并整条跳过。
- 延迟上下文执行子列表：录一条执行子列表记录，记录里放子列表共享体的指针，并在引用表里持住共享体。重放这条记录时前后清空、递归重放子列表。子列表的记录里还有嵌套时递归用同一个处理者。
- 运行时在 `FinishCommandList` 之前对未结束的查询与未解映射的资源补调 `QueryEnd` 与 `ResourceUnmap`，驱动不另处理。

### 回收与放弃

- `RecycleDestroyCommandList`：把登记项标成不可执行，去掉本对象那一份 `pipe` 引用，保留块链。共享体的引用归零但共享体与块链留给本对象。
- `RecycleCreateCommandList`：新录制的流在延迟上下文的私有区里，移不进旧块链。这一步只复用运行时给的句柄区本身：放掉轻量销毁留下的块链，把新流移进一个新共享体。失败时以返回值报 `E_OUTOFMEMORY`。
- `RecycleCommandList`：标成不可执行，放掉录制流与引用。运行时把句柄区收进自己的缓存。
- `AbandonCommandList`：清空录制流（连同它持有的 `pipe` 引用与 `Map` 切片），上下文回到录制中，不改表、不报错。本地资源登记保留：放弃之前打开的本地句柄要等运行时关闭，之后建的视图还会拿它们作依赖。
- `RecycleCreateDeferredContext`：任何状态下都合法。清空录制流与本地资源登记，回到录制中，按接口档重填整张表。立即上下文的表与延迟上下文的表各有一个入口，共用同一段实现；延迟上下文的表里的入口从 `pArgs->hDrvContext` 取上下文，设备取上下文里记着的立即上下文。
- 延迟上下文的 `DestroyDevice`：先放掉录制流，再清空上下文对象。上下文可能在录制到一半时销毁（应用直接释放延迟上下文，或放弃之后运行时解绑录下了几条），不放掉会漏内存与 `pipe` 引用。

### 状态机

`ThreadPolicy.h` 的状态只有录制中与已结束两种：

| 事件 | 录制中 | 已结束 |
|---|---|---|
| 建命令列表（`CreateCommandList`、`RecycleCreateCommandList`） | → 已结束 | 非法，状态不变，写原因 `create-command-list-needs-recording` |
| 放弃（`AbandonCommandList`） | → 录制中 | → 录制中 |
| 回收重建（`RecycleCreateDeferredContext`） | → 录制中 | → 录制中 |

- 放弃后回到录制中的依据：放弃之后运行时还要"unbinds handles from the deferred context one by one"，再关闭本地句柄、回收或销毁上下文 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/supporting-command-lists.md:45-55]，解绑经的是各个状态设置入口，必须正常收下；放弃"can apply state into whatever the driver prefers" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11ddi_abandoncommandlist.md:68]；驱动报错引起的放弃之后"The application continues to determine that it is recording a command list" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-context-local-ddi-handles.md:71]。
- 开发板实测：运行时建好延迟上下文后调一次 `AbandonCommandList`，随后发 `SetBlendState`、`SetDepthStencilState`、`SetRasterizerState`、六个阶段的 `SetSamplers` 与 `SetRenderTargets`。把放弃当作终止态时这些调用全被拒收。
- 回收重建在录制中也合法：WDK 页只要求它"must clear out the pipeline state for the deferred context" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/introduction-to-deferred-contexts.md:38]，没有限定之前的状态；放弃之后上下文已回到录制中，运行时接着回收。
- 已结束时录制、`Map` 与 `Unmap` 入口只写一行原因、不录制、不报错。

### 错误码

- `CreateCommandList` 只经延迟上下文的 `pfnSetErrorCb` 上报 `E_OUTOFMEMORY`，该入口没有返回值。
- `RecycleCreateCommandList` 与 `RecycleCreateDeferredContext` 以返回值上报 `E_OUTOFMEMORY`。
- `CommandListExecute` 与 `CreateCommandList` 只允许 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`。本驱动没有设备移除的来源，不报后者；句柄查不到、记录长度不认识时只写日志，按空列表继续。

## 生成的成员表

- `gen_ddi_table.py` 的参数是 WDK 的 `d3d10umddi.h` 路径与输出路径。脚本读 `D3DWDDM2_6DDI_DEVICEFUNCS` 的成员名与成员类型，按三类规则分类：排除清单、上下文本地句柄、命令列表，其余为录制；再按 12 项设备级清单把录制分成录制与设备级。脚本用 `python -I` 运行。
- 输出的 `DdiTable26.h` 是 X 宏表：每个成员一行 `X(成员名, PFN 类型, 分类)`，次序与结构体相同；末尾给出成员数 178 与五个分类计数 33 / 32 / 9 / 92 / 12。生成的头提交进构建树，构建不运行 Python；改分类规则或换输入头时重新运行脚本，脚本与头一起提交。
- 展开这份表的地方：`DeviceLock.h` 装转发、`DeferredContext.h` 分类填表、`DcRecord.h` 成员号与重放、`CommandList.h` 的重放与清空。手写逐个成员的转发与录制会漏项；生成表让新增成员时漏项在编译期或单测里暴露。
- 单测核对表里的成员数 178、分类计数 33 / 32 / 9 / 92 / 12，以及本构建编入的 2.6 表 176 项、11.1 表 155 项时被跳过的两项。

## 后续阶段

按对象细分的锁替换每设备一把锁：

- 创建入口不取设备锁。资源走 `pipe_screen` 一级的创建；着色器、状态对象与带初值的上传用一个只用于创建的辅助 `pipe_context`。立即上下文的锁只保护绘制路径。
- 前提：本驱动通过开发板判据；需要核实 panfrost 在同一设备上使用多个 `pipe_context` 的线程规则（`src/gallium/drivers/panfrost/` 只读查证）。
- 理由：功能规格 6.2 节要求创建与绘制不靠粗粒度锁串行 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 6.2 节]。第一阶段先用一把锁保证正确，再按对象拆开。
- 限制：拆锁后资源与视图的创建与销毁要按对象自己的锁与引用规则重排，录制流的引用表不变。
