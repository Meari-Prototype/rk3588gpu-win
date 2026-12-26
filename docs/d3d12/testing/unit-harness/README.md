---
id: D12-TEST-UNIT
title: 单测框架
paths:
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_cmd.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_image.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_video.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_sparse.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_raytrace.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_priv.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_cmd.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_image.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_queue.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_raytrace.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_shader.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_sparse.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_video.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod_queue.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod_queue.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_compiler_rt.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_compiler_rt.h
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c
  - mesa:src/panfrost/d3d12/tests/d3d12_present_panvk_cases.c
  - mesa:src/panfrost/d3d12/tests/d3d12_walk_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_adapter_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_versions_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_log_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_policy_test.c
  - mesa:src/panfrost/d3d12/tests/meson.build
---
# 单测框架

本模块在电脑上模拟 D3D12 运行时：提供假的适配器回调与设备回调表并记录每次调用，按 DDI 的次序调用 D3D12 前端，供各模块的单测使用。

## 职责

- 负责：模拟的适配器回调与设备回调、调用记录、预设的应答、meson 测试的登记规则。
- 不负责：各模块自己的用例，归各模块；开发板上的测试，归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）。

## 组成

| 部分 | 做什么 |
|---|---|
| 模拟的适配器回调 | 一张 `D3DDDI_ADAPTERCALLBACKS`。`pfnQueryAdapterInfoCb` 按用例预设的应答填写输出缓冲并返回预设的值，每次调用记一条。预设应答缺省是现行内核对 188 字节缓冲的应答（应答头 `magic=0x514B4752 version=1 type=1 payload=168`，载荷按共享契约头与内核 `RkgIo_VERSION` 的取值构造，末尾的硬件事实是开发板实测的 GPU 号 `0xa8670005` 与核掩码 `0x50005`、`flags` 0x3）；开发板实测的旧内核应答（`payload=152`，没有硬件事实）由 `d3d12_fake_rt_build_qai_v1` 构造；用例可用 `d3d12_fake_rt_set_qai` 改返回值与内容 |
| 模拟的设备回调 | 两张表：`D3DDDI_DEVICECALLBACKS` 的 `pfnAllocateCb`、`pfnDeallocateCb`，与 0062 版核心层回调的 `pfnSetErrorCb`、`pfnSetCommandListDDITableCb`、`pfnSetCommandListErrorCb`、`pfnAllocateCb`、`pfnDeallocateCb`。每次调用记一条；有返回值的返回预设值（设备回调由 `d3d12_fake_rt_set_device_hr` 设定，核心层两个分配回调各由 `d3d12_fake_rt_set_core_alloc_hr` 与 `d3d12_fake_rt_set_core_deallocate_hr` 设定），无返回值的记下收到的 `HRESULT`。核心层两个分配回调另按运行时结构记录 `hResource`、`NumAllocations`、资源一级与第 0 条分配两级的私有数据大小、第 0 条分配私有数据里的 `Size`，以及交回、释放的分配句柄；成功时回填 `hKMResource` 与 `hAllocation`（分配句柄取开发板实测的 `0x40000740`），失败时不写输出。核心层 `pfnAllocateCb` 的预设值为成功时，还照内核驱动建分配的规则核对参数（见下面的"核心层建分配的核对"）。命令列表的两个回调另按结构把运行时命令列表句柄、表句柄与错误码记进 `d3d12_fake_rt_cmdlist`。`d3d12_fake_rt_device_calls` 数设备回调的调用次数，用于断言建设备期间没有回调 |
| 调用记录 | 按调用次序记下回调名与关键参数（返回值、请求的 `PrivateDriverDataSize`），用例结束时比对。适配器回调与设备回调共用一张记录表，`d3d12_fake_rt_reset_records` 清空 |
| 驱动入口的调用顺序 | 辅助函数 `d3d12_fake_rt_walk` 从 `OpenAdapter12` 走到 `CloseAdapter`：`pfnGetCaps`（先 1074、再 1007，与开发板实测一致）→`pfnGetSupportedVersions`（先查个数再取数组）→`pfnGetOptionalDDITables`→`pfnFillDDITable` 填四张表→`pfnCalcPrivateDeviceSize`→`pfnCreateDevice` 与 `pfnDestroyDevice` 循环→`pfnCloseAdapter`。能力查询与建设备的入参取开发板实测值；建拆次数由参数给出，另一个参数使 `CloseAdapter` 先于 `DestroyDevice` |

- 模拟的运行时把自身借放给 `D3D12DDIARG_OPENADAPTER` 的运行时句柄与设备回调的首参，回调经首参取回预设（与真实 UMD 传运行时句柄的写法一致），不依赖全局状态；单线程用，不加锁。
- 设备回调的两张表在 `d3d12_fake_rt` 里各有一份，`d3d12_fake_rt_open` 不装它们；建设备的用例把它们放进 `D3D12DDIARG_CREATEDEVICE_0109` 的 `pKTCallbacks` 与 `p12UMCallbacks_0062`。
- 第二条路径 `d3d12_fake_rt_walk_generic` 按开发板实测的次序走只计算加通用级：建设备之前只查 1074，建设备之后查到 1088 为止，随后取函数表并填设备核心、命令列表、命令队列与扩展特性四张表（含表类型 27）；用例据此断言第 27 号表填成，且日志里没有 `unknown table type`。

## 核心层建分配的核对

真实系统里，运行时把 `pfnAllocateCb` 的参数交给内核驱动，内核驱动拒绝时回调回 `E_INVALIDARG`。假运行时把内核驱动的规则放在回调里（主仓库 `driver/alloc.c` 的 `RkgDxgkCreateAllocation` 与 `RkgAllocParsePriv`），参数放错位置或填错字段的调用因此在电脑上的单测里失败，不必等到上板。

- 预设返回值为失败时不核对，原样返回预设值。
- `NumAllocations` 不为 0 而 `pAllocationInfo` 为空：拒绝。
- 逐条分配核对 `D3D12DDI_ALLOCATION_INFO_0022` 的私有数据，次序与原因短语同内核驱动：指针为空或长度小于 `RKG_ALLOC_PRIV`；`Magic` 不对；`Version` 为 1；`Version` 不是 2 或长度小于 `RKG_ALLOC_PRIV2`；`Size` 为 0 或按 4 KiB 取整会回绕；`Alignment` 不是 0 也不是不小于 4 KiB 的 2 的幂；`Reserved` 不为 0。规则表见[堆的设计](../../memory/heaps/design.md)的"分配私有数据"。
- 资源一级的私有数据（`D3D12DDICB_ALLOCATE_0022.pPrivateDriverData`）不参与核对：内核驱动只在共享表面上读它。
- 不合格时回 `E_INVALIDARG`，不回填 `hKMResource` 与 `hAllocation`；分配记录的 `reject_reason` 是原因短语，`reject_index` 是第几条分配。
- 内核驱动的规则改动时，这里的核对要一起改：两处是各自写的一份，没有共用代码。

## 可写映射与分配句柄

假后端的可写映射缺省关闭。关闭时，导入交回同一个内存对象与地址 `0x102000000`，映射交回一段 1 MiB、页属性为 `PAGE_READONLY` 的全 0 内存（首次映射时 `VirtualAlloc` 保留 256 MiB 的地址，只提交前 1 MiB，其余只保留；此后每次交回同一个地址）：可以读，写入或越过 1 MiB 即访问违例，不会落到相邻的分配，调试器栈顶就是访问点。被测代码会写映射内存的用例（内嵌堆与查询堆建立时驱动整块清零）必须先打开可写映射；`d3d12_fake_backend_reset` 会把它关回，要在 reset 之后打开。哨兵不用静态变量的原因：静态变量之后是测试与 CRT 的静态数据，漏开可写映射时写入不会立刻失败，而是写坏日志收集、计数与 CRT 的退出锁，表现为大量检查失败与退出时崩溃。`d3d12_fake_backend_set_writable_mapping` 打开时，每次导入交回不同的内存对象。地址从 `0x102000000` 起按导入的字节数递增。映射交回一块按导入字节数清零的内存；`d3d12_fake_backend_set_map_fill` 设定先填的字节，缺省 0（与清零相同），遮挡堆的用例先填 `0xCD` 再核对驱动的清零。释放内存对象时一并释放这块内存。

假运行时的分配句柄缺省按调用次序递增。第一次成功的句柄是开发板实测的 `0x40000740`，下一次加 1。`d3d12_fake_rt_set_increment_allocation_handles` 关闭时，每次成功都交回 `0x40000740`。

`d3d12_fake_backend_fail_memory_map` 让映射返回预设的失败码。`d3d12_fake_backend_set_import_owned` 设定导入交回的分配管理权，缺省为真（kmod 持有）。

## 纹理、视图与格式能力七项

假后端的纹理一节七项（`image_query`、`image_create`、`image_destroy`、`image_subresource`、`format_features`、`image_view_create` 与 `image_view_destroy`）记调用次序与参数。四项图像调用记建图像参数（类型、pipe 格式、宽高、深或层、mip、采样数、用途位、建立标志位、布局类别掩码、显式修饰符路线的修饰符与可转换格式表）、内存对象、偏移，以及子资源的平面、mip 与层号；格式能力一项记查询的 pipe 格式与交回的四组量；视图两项记视图参数（图像句柄、pipe 格式、视图维度、aspect 位、mip 与层的范围、分量映射）。

- 查询交回 `d3d12_fake_backend_set_image_query_result` 设的大小、对齐、布局类别与平面数；缺省是 65536 字节、4096 对齐、线性与一个平面。
- 查询另交回修饰符与"布局与两个前端共用的布局函数逐项相同"两项，用 `d3d12_fake_backend_set_image_query_layout` 设；缺省修饰符是 `0x0800000000000092`、逐项相同为真。
- 建立交回哨兵图像与「地址堆起点加偏移」，`d3d12_fake_backend_fail_image_create` 可注入失败；失败时两个输出都不写。
- 销毁只记传进来的句柄；子资源的回答用固定值（偏移 256、大小 8192、行距 256、片距与层距 8192，AFBC 头部区间为 0）。
- 格式能力缺省交回最优 tiling 0x0000000000000007、线性 tiling 0x0000000000000005、缓冲 0x0000000000000040 与采样数掩码 0x00000005；`d3d12_fake_backend_set_format_features` 换掉这四组值。调用条数由 `d3d12_fake_backend_format_call_count` 回答，记录条数上限 32。
- 建视图交回哨兵视图与两份 32 字节描述：纹理描述的第 i 字节是 0x10 加 i，存储描述的第 i 字节是 0x40 加 i，用例据此核交回的字节原样到达前端。`d3d12_fake_backend_fail_image_view_create` 可注入失败；失败时视图与两份描述都不写，记录里句柄为空。拆视图只记句柄。调用条数由 `d3d12_fake_backend_view_call_count` 回答，记录条数上限 32。
- 图像与视图句柄是哨兵指针，前端不读它们。`d3d12_fake_backend_table` 交出假表的地址，用例不经建设备也能调这七项。

## 绘制十三项

假后端的绘制一节十三项（`cmd_begin_rendering`、`cmd_end_rendering`、`cmd_clear_attachments`、`cmd_bind_vertex_buffers`、`cmd_bind_index_buffer`、`cmd_set_topology`、`cmd_set_viewports`、`cmd_set_scissors`、`cmd_set_blend_constants`、`cmd_set_stencil_reference`、`cmd_set_depth_stencil_write`、`cmd_draw` 与 `cmd_draw_indexed`，模块文档 [渲染通道推断](../../render-targets/pass-inference/README.md) 与 [绘制与输入装配](../../draw/draws/README.md)）记调用次序与全部入参。

- 开通道记渲染参数逐字段：颜色附件按槽位的前 4 个（视图、加载方式与清除值）、深度模板视图与两面各自的挂载、只读标志、加载方式与清除值、渲染区域与层数。
- 清附件记附件的 aspect 位与颜色附件下标、矩形的前 4 项（坐标、宽高、起始层与层数）；绑顶点缓冲记起点、个数与前 4 槽的四个数组；绑索引缓冲记缓冲、偏移、大小与索引大小；设拓扑记拓扑与图元重启；视口与裁剪框记个数与前 4 项；混合系数、模板参考值与深度模板写入、两类绘制的个数与偏移照记。
- 命令缓冲与视图、缓冲句柄按不透明指针存，不解引用。`d3d12_fake_backend_fail_cmd_begin_rendering` 可注入一次开通道失败（后端开失败时列表进出错态的用例用）；失败的那一次也记入记录。调用条数由 `d3d12_fake_backend_draw_call_count` 回答，记录条数上限 32，调用名按 `draw:begin_rendering` 等逐项记进步骤表。
- `d3d12_fake_backend_table` 交出假表的地址，用例不经建设备也能调这十三项。

## 呈现一项

假后端的呈现一节一项（`queue_present_handles`，模块文档 [flip 呈现](../../present/flip-present/README.md)），按调用次序记下交下来的队列与交回的三项。

- 缺省交回一个 64 位哨兵运行时上下文 `0x1a2b3c4d5e6f7788` 与硬件队列 `0xbadc0ffee`，`has_hw_queue` 为真。两个值都不是调用方交下的队列指针，用例据此判前端把后端交回的值原样转交。
- `d3d12_fake_backend_set_present_handles` 换掉这两项句柄与 `has_hw_queue`；`d3d12_fake_backend_reset` 恢复缺省值。
- `d3d12_fake_backend_fail_present_handles` 让这一项返回给定的 `HRESULT` 并把三项清零，模拟 PanVK 一侧判参数不合法；传 `S_OK` 恢复成功路径。失败的那一次也记入记录，`returned` 为假。
- 一次记录记交下来的队列（不透明指针，不解引用）、交回的运行时上下文与硬件队列、`has_hw_queue`，以及 `returned`（这一次查询完成了没有）。调用条数由 `d3d12_fake_backend_present_call_count` 回答，记录上限 8 条；第 i 条由 `d3d12_fake_backend_present_call` 取，越界返回 NULL。
- `d3d12_fake_backend_table` 交出假表的地址，用例不经建设备也能调这一项。

## 假编译运行时

编译器插件的单测需要扮演微软的编译运行时。`tests/d3d12_fake_compiler_rt.c`、`.h` 就是这一侧，只给 meson 单测用，不进产品库。

- 打开插件：用交来的入口指针调 `D3D12OpenCompilerDDI`，拿回五项函数表；两步取版本（先个数、再数组），选定返回的第一个版本（当前为 `0002`），同时把一个用户态 DDI 版本原样交给插件；再取能力表与编译表、设缓存回调表。
- 缓存会话是一张内存里的键值表：键与值各按字节复制，查值按"键 + 值类型"找，存值覆盖同键同类型的旧值，设对象键记下最近一次交来的全部键与次序。
- 记账：三个回调各被调几次、查到几次、存了几个值、设键几次与总键数，用例据此核对插件"已有值不再存""一次编译只交一次键"。
- 接口：`d3d12_fake_compiler_rt_open` 打开并协商；`d3d12_fake_compiler_rt_close` 拆插件并清空；`d3d12_fake_compiler_rt_reset_cache` 只清缓存与记账，保留插件对象与三张表。
- 同一模块的端到端单测另用假 kmod 设备（`tests/d3d12_fake_kmod.c`）与假运行时（`tests/d3d12_fake_rt.c`）在一侧建用户态驱动，与插件背后的编译设备逐字节对照。

## 用例的写法

- 运行时传入的结构，用例除输入设想的值之外，还按 SDK 头把每个枚举的全部取值（含 0 与头文件中没有的值）各输入一遍。开发板上取得实收值后，按原样补入，并在用例旁写"开发板实测"。
- 测试名用被测模块的文档号，例如 `D12-LOAD-ADPT`、`D12-LOAD-LOG`；一个模块有几组时，在文档号后加组名。
- 套件：每个测试放进 `d3d12` 套件，另加被测模块的套件 `d3d12-<中模块>`（按测试名的文档号取中模块，例如 `D12-CMD-*` 进 `d3d12-cmd`；视频的 `VID-D12V-*` 进 `d3d12-video`）。改了哪些文件运行哪些套件、各测试文件所在的套件，见 [mesa 单测的套件](../../../testing/host/mesa-unit/suites.md)。
- 单测在 x64 与 x86 两个构建目录运行，在仓库根目录执行：`pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <x64 构建目录> -DriverDir <仓库>\driver -Test`，x86 换 `-Arch x86 -BuildDir <x86 构建目录>`；结果在各自构建目录的 `meson-logs\testlog.txt`。只运行改动涉及的套件时加 `-Suites <套件>,<套件>`，脚本只编这些测试依赖的目标，不编整个构建目录，也不更新驱动产物。x86 的交叉配置 `needs_exe_wrapper = false`，32 位程序在 x64 电脑上直接运行，`d3d12` 套件的条数与 x64 档相同；ARM64 交叉档不能运行单测。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_rt.c`、`d3d12_fake_rt.h` | 模拟的回调、调用记录、预设应答与按次序调用的辅助函数 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_backend.c`、`d3d12_fake_backend_cmd.c`、`d3d12_fake_backend_image.c`、`d3d12_fake_backend_queue.c`、`d3d12_fake_backend_raytrace.c`、`d3d12_fake_backend_shader.c`、`d3d12_fake_backend_sparse.c`、`d3d12_fake_backend_video.c`、`d3d12_fake_backend_priv.h`，总头 `d3d12_fake_backend.h` 及子头 `d3d12_fake_backend_cmd.h`、`d3d12_fake_backend_image.h`、`d3d12_fake_backend_video.h`、`d3d12_fake_backend_sparse.h`、`d3d12_fake_backend_raytrace.h` | 假的后端表（按族拆分，`_priv.h` 放跨文件原型与 extern，子头只经总头 `d3d12_fake_backend.h` 包含）：核心留设备五步（第五步是内部绑定布局）、零顶点缓冲与内存九项；`_shader.c` 放着色器与注释；`_queue.c` 放队列五项（锁内记录）、时间戳、设备丢失、提交点完成、跨队列 GPU 等待、呈现与 blit；`_cmd.c` 放绑定四项、命令十九项、绘制十三项及解析、谓词与流输出；`_image.c` 放图像、格式能力、视图、图形/着色器能力与适配器硬件信息；`_video.c`、`_sparse.c`、`_raytrace.c` 分放视频、稀疏、光追三族。另经 `d3d12_fake_backend_table` 交出假表本体供用例直接逐项调用。假表的六个按域子表（`d3d12_fake_cmd_backend`、`d3d12_fake_present_backend`、`d3d12_fake_shader_backend`、`d3d12_fake_video_backend`、`d3d12_fake_sparse_backend`、`d3d12_fake_raytrace_backend`，见[后端表的组织](../../backend/device-mode/design.md#后端表的组织)）在各族文件里导出、仍为 `const`（主表 `fake_backend` 为 `static const`）：用例要改子表里的一项时多拷一层，先拷主表、再拷子表（`fail_cmd = *fail_backend.cmd;`），改子表的拷贝，最后把主表拷贝的子表指针指向它（`fail_backend.cmd = &fail_cmd;`），子表拷贝的生命期不短于主表拷贝；不经拷贝构造的表，子表指针也要指向一份子表（没有本域表项的指向全空的子表） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_kmod_queue.c`、`d3d12_fake_kmod_queue.h` | 假 kmod 设备的队列与同步部分：建拆上下文、提交、监视栅栏、GPU 与 CPU 的信号和等待、tiler heap 与组状态的 Escape、按分配的内存映射；计数、复位与失败注入 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_kmod.c`、`d3d12_fake_kmod.h` | 假的 kmod 设备本体：`DEV_QUERY` 应答按开发板实测值（GPU 号 `0xa8670005`、核掩码 `0x50005` 与其余字段），建拆设备与分配，供需要真 PanVK 设备的用例使用 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_compiler_rt.c`、`d3d12_fake_compiler_rt.h` | 假的编译运行时：打开插件、协商版本、取两张表、设缓存回调表；内存里的缓存会话与回调记账 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` | 在内部逻辑设备上建拆 PanVK 队列、提交与经后端表建拆队列的用例（`D12-QUE`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_present_panvk_cases.c` | 呈现要的两个句柄的用例（`D12-PRES-FLIP`）：假 kmod 设备上建队列后取句柄，三个输出各为空时拒绝，经假后端核对原样转交、没有硬件队列时队列句柄写 0 与失败注入 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_walk_test.c` | 走全程、建拆循环与 `CloseAdapter` 先于 `DestroyDevice` 的用例（`D12-TEST-UNIT`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_adapter_test.c` | 适配器入口的用例（`D12-LOAD-ADPT`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_versions_test.c` | 版本协商的用例（`D12-LOAD-VER`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_log_test.c` | 日志的用例（`D12-LOAD-LOG`，不经本模块的模拟运行时） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_policy_test.c` | 开关与放行的用例（`D12-LOAD-POL`，不经本模块的模拟运行时） |
| mesa 的 `src/panfrost/d3d12/tests/meson.build` | 测试的登记 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
