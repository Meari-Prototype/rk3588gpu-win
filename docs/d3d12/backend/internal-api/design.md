# 内部接口的设计

本文件写 D3D12 前端调用 PanVK 的约定：为什么收在一个头文件里、分节怎么划、哪些对象只读、返回码与日志怎样分工、声明与实现怎样保持一致。接口逐项列表见 [reference.md](reference.md)，术语见 [README.md](README.md) 的术语表。

## 概述

D3D12 前端与 PanVK 编在同一份 DLL 里（`src/panfrost/d3d12/meson.build` 的链接行），两侧之间没有导出表可用，也没有加载器作为中间层。因此两侧的约定写在 `src/panfrost/vulkan/panvk_d3d12.h` 一份头文件里，PanVK 一侧的实现文件与 D3D12 前端的调用文件都包含它。它是伞头，各节的声明在它按次序包含的子头 `panvk_d3d12_api_<x>.h` 里，两侧都只包含伞头（见下面的"分节"）。

- 前端不引用 PanVK 的内部头：`panvk_device.h`、`panvk_physical_device.h` 这些头带整条 `nir` 与打包器的依赖，前端引入它们就把 PanVK 的内部结构当成了自己的接口。
- 头文件把 PanVK 的对象按标记前置声明（`struct panvk_device`、`struct panvk_physical_device`、`struct panvk_instance`、`struct pan_kmod_dev`），函数只接这些指针，因此前端不需要这些类型的定义。
- 头文件取 `VkResult` 用 `vulkan/vulkan_core.h`，不引 PanVK 的头。`vulkan_core.h` 是项目的公共头，C 与 C++ 都能包含。

## 分节

一节对应一个模块文档，节内先写这一节的调用规则，再写这一节声明的函数。这样做是因为各模块各自推进：内存与缓冲资源加内存一节，描述符与根签名加描述符一节，各写各的，读的人也按模块找。各节与对应的模块文档见 [reference.md](reference.md) 的"节的划分"。

每节或相邻几节一个子头 `src/panfrost/vulkan/panvk_d3d12_api_<x>.h`，共 12 个（对照同见"节的划分"）。`panvk_d3d12.h` 是伞头：留文件说明、分节总表、全局规则、包含保护、`panvk_d3d12_core.h` 与标准头、`extern "C"` 与前置声明，再按各节原来的先后包含 12 个子头。子头不含任何头，不经伞头单独包含时报 `#error`；调用方只包含伞头，没有文件直接包含子头。

- 各模块改自己那一节的子头，少撞同一个文件。这个头的改动分散在各节（拆分方案按近 45 天的提交粗算，设备、绘制、图形着色器、队列、着色器各有 10～21 次），整份 5,000 行的头会让并行的模块总排在同一个文件上。
- 按原次序切、原次序包含，不重排，也不把不相邻的节并进一个子头：这样任何翻译单元的预处理结果都与拆分前逐字相同，比对一次 `/EP` 输出就能证明，不用逐节核依赖。重排有静默出错的风险：C 里原型参数表里第一次出现的 `struct` 标记只在原型作用域内有效，次序一变，前后两处同名的 `struct` 可能成了互不兼容的类型。
- 新增一节时加一个子头，或并进相邻一节的子头；同时在伞头的分节总表与包含各加一行（总表写节名、文档号、实现文件、子头）。新子头照现有子头的写法：许可、说明、`#error` 段与包含保护，不含任何头；包含的位置排在它用到的前面各节之后。表是读者找函数的入口，缺了它就要逐个翻子头。
- 函数不加到别人的节里。加进去之后，那一节的调用规则与所有权说明会与函数对不上，读者无法判断该按哪一节理解。
- 头文件只声明已经实现的函数。计划中的函数不加进来：声明了却没有实现，错误在链接期才出现，而链接期的报告点离出错的地方很远。

## 句柄与指针宽度

D3D12 前端在后端表里按 `void *` 携带 PanVK 的非分派句柄（`VkDeviceMemory`、`VkBuffer`、`VkImage`、`VkImageView`、`VkDescriptorSet`），PanVK 一侧的入口收的是 Vulkan 的句柄类型。两侧之间的换算只经 `src/panfrost/d3d12/d3d12_panvk_backend.h` 的 `D3D12_PANVK_TO_VK` 与 `D3D12_PANVK_FROM_VK`，不另写宏，也不直接强转。64 位目标上句柄是指针，32 位目标上 `VK_USE_64_BIT_PTR_DEFINES` 为 0、句柄是 `uint64_t`，两个方向因此都经 `uintptr_t` 显式换算。

句柄数组不整块强转：32 位目标上 `void *` 是 4 字节而句柄是 8 字节，数组逐个换算到局部的句柄数组再交出（`d3d12_draw_panvk.c` 的绑顶点缓冲与 `d3d12_bind_panvk.c` 的绑集合）。分派句柄（`VkCommandBuffer`、`VkQueue`）在两种目标上都是指针，按指针传递，不经这两个宏。

## 每一节写什么

节内先写四条规则，缺一条读者就要回查实现：

| 内容 | 写什么 |
|---|---|
| 调用条件 | 建拆次序、前置对象、线程与时机（例如"物理设备已建好"） |
| 只读约定 | 调用方不改什么，需要取值时经哪个入口取 |
| 所有权 | 谁建谁拆，交出之后归谁拆 |
| 返回值 | 每个返回值的含义，返回假或失败之后设备还能不能用 |

- 每个函数上面另有一段注释：一句用途、调用条件、返回值的含义。跨模块的约定只写在文件头与节的说明里，函数注释不重复。

## 队列一节

队列一节收这些入口：建一条 PanVK GPU 队列与它的完成时间线、把一批命令缓冲交给队列、在完成时间线上等一个提交点、读内部设备的时间戳频率与当前计数、拆一条队列、取呈现要的两项句柄、按 `vk_queue` 读队列的内核组号、按队列对象取组号（`panvk_d3d12_internal_queue_group_handle`），以及只供单测的组号读回。前四条把 D3D12 的一条命令队列落到内部逻辑设备上的一条 PanVK GPU 队列（一个固件组、一个内核上下文）上，时间基一项为队列建成行提供频率与计数；取句柄一项见下面的"呈现一节"。只读 kmod 设备移除标志的 `panvk_d3d12_internal_device_lost` 声明在设备一节，供 D3D12 前端在提交与拆队列之前判断。

- 调用条件：逻辑设备已建好；本节入口都在建设备之后、拆逻辑设备之前调用。队列由本节建、由本节拆，逻辑设备的销毁路径看不到它们，因此拆队列必须早于拆逻辑设备。拆队列时按 `skip_wait` 与 kmod 设备的移除标志决定要不要 CPU 等到最后一个提交点，再拆 PanVK 队列与完成时间线；`skip_wait` 为真时不等。
- 只读约定：调用方把队列当不透明指针，不读也不写它的字段。需要等待时用本节的等待入口，不直接读完成时间线的值。设备移除一项只读 kmod 设备上的标志，不进内核、不发 Escape。
- 所有权：建成的队列归调用方，用本节的拆除入口销毁。失败时 PanVK 一侧按相反次序收回已经建好的部分，不留下对象。
- 返回值：`VkResult` 原样返回。建队列失败时返回失败那一步的 `VkResult`；等待超时返回 `VK_TIMEOUT`，设备丢失返回 `VK_ERROR_DEVICE_LOST`；提交失败时返回它的 `VkResult`，提交点不前进；拆队列返回拆除完成时等待那一步的结果（`VK_SUCCESS`、`VK_TIMEOUT` 或 `VK_ERROR_DEVICE_LOST`）；`panvk_d3d12_internal_device_lost` 返回 `bool`。
- 线程：建队列与拆队列经 `panvk_d3d12_queue.c` 的一把静态锁串行：两步经 `vk_queue_init` 与 `vk_queue_finish` 增删内部逻辑设备的队列链表，这张链表不加锁，不同的队列之间因此也不能并行建拆。建队列时调用方先开传输的区段（取区段锁）再取这把锁，拆队列只取这把锁。提交与等待不经这把锁；同一条队列的建、拆、等待与提交由调用方串行化。优先级原样交给 PanVK 的建队列路径，D3D12 的队列类型不参与这里的建法。

## 呈现一节

呈现要的两个句柄由队列一节的第六个入口 `panvk_d3d12_internal_queue_present_handles` 交出。头文件不为它另开一节：它按队列回答，与队列的建拆放在同一节。设备后端表的 present 子表另有"呈现"一节，两项 `queue_present_handles` 与 `cmd_blit_image`（`d3d12_present_backend.h`），表项在 `d3d12_device_panvk.c` 的 `d3d12_device_backend_panvk` 里填写，前一项转给上面这一条入口，后一项见本节末的 blit 入口。

- 调用条件：逻辑设备已建好，队列由队列一节的建入口建出；三个输出非空。只读查询，可在任意时点调用，不加锁：kmod 的组句柄表与硬件队列记录各自带锁，本入口不持别的锁。
- 取值：`out_rt_context` 是队列内核上下文的运行时上下文 `HANDLE`，可以为空——设备不是经 D3D 运行时回调建的时候没有这一层，单测的假 kmod 设备就是这种情形。`out_has_hw_queue` 为假时 `out_hw_queue` 写 0：系统没有打开硬件调度，或组没有硬件队列记录。
- 组号：队列的内核组号是 CSF 的 `struct panvk_gpu_queue`（`csf/panvk_queue.h`）的 `group_handle`，由只读入口 `panvk_d3d12_internal_queue_group` 按 `container_of` 从 `vk` 成员取。这个入口编进带 `-DPAN_ARCH=10` 的那份库（`panvk_d3d12_queue_group.c`，与 `panvk_d3d12_bind.c` 同一做法：v10、v12、v13 共用那一份头），结构的布局变了时随头文件重编，不按旧偏移读。调用前核对队列的架构不小于 10（JM 没有这个成员，在 Windows 档也无法创建 GPU 队列），不满足时写原因并返回假；组号为 0 时按"没有组"处理。组号的范围由 kmod 的两个查询自己核对。
- 返回：查询完成时为真。队列为空、队列不是 CSF 队列、队列没有内核上下文（组号为 0）或三个输出有空时为假，三个输出清零并写一行原因，同类原因仅写第一次、之后仅计数。上下文句柄为空不构成失败。
- 所有权：两个句柄归 kmod 设备，本入口仅交出取值。

D3D12 前端一侧有两处转交：后端表的 `d3d12_panvk_queue_present_handles` 先清三个输出、再判设备与队列非空，然后转给上面这一条入口；前端的只读查询 `d3d12_queue_present_handles` 见[呈现句柄](../../queues/command-queues/design.md#呈现句柄)。

呈现一节另收一个入口 `panvk_d3d12_internal_cmd_blit_image`：D3D12 的 Blt 里尺寸或格式不同的那一路把一张图像的矩形画进另一张图像的矩形，交下来的 `VkBlitImageInfo2` 经分发表录 `CmdBlitImage2`。区域由前端换算好：两端的子资源层、源与目的矩形的两个角点，加一个过滤方式。实现在 `panvk_d3d12_present.c`；后端表"呈现"一节的 `cmd_blit_image` 在 `d3d12_present_panvk.c` 里把前端结构换成 `VkImageBlit2` 再转给它。

- 调用条件：逻辑设备已建好；命令缓冲来自命令一节且正在录制；`srcImage` 与 `dstImage` 非空；两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`；`regionCount` 非 0 且 `pRegions` 非空；每个区域两端的子资源 `aspectMask` 只有一位、`layerCount` 非 0；两端的矩形终点的 x 与 y 大于起点、z 取 0 与 1；`filter` 是 `VK_FILTER_NEAREST` 或 `VK_FILTER_LINEAR`。
- 布局：两端一律 `VK_IMAGE_LAYOUT_GENERAL`，与纹理拷贝三项同一约定（[纹理拷贝的设计](../../draw/texture-copy/design.md)）。D3D12 的 Blt 不带布局，资源状态由屏障表达，PanVK 不按布局做转换；入口本身不插屏障。
- 换算：后端表把前端结构 `struct d3d12_present_image_blit` 的字段逐个换成 `VkImageBlit2`（两端的子资源层与矩形角点），过滤方式按 `VkFilter` 的原值交。区域个数与次序原样到达，不合并、不拆分；区域数组放堆上，分配失败回 `E_OUTOFMEMORY`。`VkResult` 按"返回码"一节的规则折算成 `HRESULT`。
- 拒绝：上面列出的取值不合约束时回 `VK_ERROR_INITIALIZATION_FAILED`，日志写出对象、区域下标与取值，同类原因仅写第一次、之后仅计数。作为交给 `CmdBlitImage2` 之前的最后一道防线，本侧按 `vk_image` 核子资源的 mip 级与数组层落在图像之内、两个矩形的角点落在该 mip 级的尺寸之内（`VUID-VkBlitImageInfo2-srcOffset-00243`～`00248` 与 `dstOffset` 的同组）；子资源的 aspect 一位与层数非 0 与纹理拷贝共用 `panvk_d3d12.h` 的子头 `panvk_d3d12_api_draw.h` 里的 `panvk_d3d12_subresource_layers_ok`。同一图像时区域不重叠、整数与深度格式只用点采样、两端格式的 BLIT 特性与旋转由前端核对。两侧 aspect 取值的相等由 `d3d12_present_panvk.c` 的编译期断言核对。
- 日志：七类原因的行文见 [reference.md](reference.md) 的"日志行"。
- 所有权与线程：不改所有权，区域数组只在调用期间读取；入口不加锁，同一命令缓冲的录制由调用方串行化，与绘制一节同一条。

## 绑定一节

绑定一节收这些入口：建立外部描述符集、销毁、读回字段、把四套集合绑进命令缓冲、写入推常量、读回计算阶段的绑定、读回图形阶段的绑定。建立、销毁、绑定与推常量给描述符堆和根参数使用。读回字段和读回命令缓冲只给单测用。

- 调用条件：逻辑设备已建好。建、拆、绑定与推常量都在拆逻辑设备之前。GPU 地址与 CPU 映射非 0 且按 32 字节对齐，个数从 1 到布局上限，布局不含动态缓冲。阶段只收计算与全部图形。
- 只读约定：调用方不读集合的字段，也不读命令缓冲的字段。单测经查询入口和读回入口取值。
- 所有权：建成的集合归调用方。销毁不释放 GPU 地址与映射。拆集合早于拆布局、早于解除映射。
- 返回值：参数不合法返回 `VK_ERROR_INITIALIZATION_FAILED`。集合对象分配失败返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。读回入口在架构不是 v10 时返回假。
- 字段、命令缓冲读哪些成员、以及集合为什么可以放在描述符池之外，见[硬件资源表接入](../../binding/heap-tables/design.md)。

## 命令一节

命令一节收这些入口：命令池的建立、复位与销毁，命令缓冲的取用与结束，录进命令缓冲的全局屏障、缓冲拷贝、缓冲更新与缓冲填充，查询池的建立与销毁、在主机上复位查询池的一段，录进命令缓冲的查询池初始化（只由队列一节的提交入口调用）、时间戳（先复位这一个查询再写）、一次查询的开始与结束、查询结果复制、计算着色器绑定、直接派发与间接派发、改列表状态的计算签名与光线追踪派发签名的间接执行，一次设或清谓词，一次记下图形管线状态的强制采样数，以及只供单测的谓词状态读回。它们把 D3D12 命令分配器的分配与录制落到内部逻辑设备上的一个 PanVK 命令池与它的命令缓冲（做法与归属模型见[命令缓冲接入的设计](../../commands/cmdbuf-hook/design.md)）。查询池的三种类型（时间戳、遮挡、管线统计）与结果复制的步长见[查询解析的设计](../../queries-indirect/query-resolve/design.md)；设谓词一项的规则见[预测的设计](../../queries-indirect/predication/design.md)；改列表状态的两种签名（计算与光线追踪派发）一项的规则与补丁表见"间接执行的三项"；强制采样数一项的规则见[功能等级 11_1 的设计](../../loading/feature-level-11-1/design.md)的"强制采样数"。

- 调用条件：逻辑设备已建好；本节入口都在建设备之后、拆逻辑设备之前调用。命令缓冲属于池，池的复位与销毁是命令缓冲仅有的两个回收点；复用句柄须是本池交出的、已经结束录制或已随池复位的句柄。
- 只读约定：池与命令缓冲的句柄按不透明指针传，调用方不读也不写它们的字段。
- 所有权：池由本节建、由本节拆；命令缓冲归池，由调用方经取用与结束使用，拆池连带收回全部命令缓冲。
- 返回值：`VkResult` 原样返回。参数不合法返回 `VK_ERROR_INITIALIZATION_FAILED`；复位、分配与录制失败返回 PanVK 的 `VkResult`，失败时 PanVK 一侧写一行原因（对象、字段与取值）。
- 线程：本节入口不加锁。同一个池的取用、结束与复位由调用方串行化（D3D12 的分配器与录制中的列表由应用外部同步）；不同的池之间没有共享状态。
- 掩码传递：屏障入口的阶段与访问掩码是 64 位值，取值等于 `VkPipelineStageFlagBits2` 与 `VkAccessFlagBits2` 的对应位，按原样交给 Vulkan；D3D12 一侧常量与本节位的相等由编译期断言核对。
- 强制采样数：入口把取值记进命令缓冲的状态，绘制时由 PanVK 写帧缓冲描述符、采样位置表与绘制描述符。一个渲染通道只有一个取值：通道开成之后收到不同的值，入口写一行原因并保留通道里的取值，改取值要由前端结束通道并以新的取值重开。入口只在 v10 上工作，其它架构写一行原因并拒绝。

## 绘制一节

绘制一节收这些入口：开一次动态渲染的通道、结束通道、通道内按矩形清附件、把图像的区域拷进缓冲、把缓冲的区域拷进图像、把一张图像的区域拷进另一张图像、把一张多采样图像的区域解析进一张单采样图像、绑定图形各段着色器（顶点、外壳、域、几何与片元五段，外壳与域成对）、设图形状态、读回图形状态（只供单测）、绑定顶点缓冲、改写动态顶点输入里若干属性的格式与字节偏移、绑定索引缓冲、设拓扑与图元重启、设补丁控制点数、设视口、设裁剪框、设混合系数、设模板参考值、设深度写入与模板写掩码、录一次非索引绘制、录一次带索引绘制、录一次间接绘制、改列表状态的图形签名的间接执行、整张清一张颜色图像、绑四个变换反馈缓冲、开始一次变换反馈、结束一次变换反馈，以及取变换反馈的空缓冲。变换反馈的三项把 D3D12 的 `SOSetTargets` 与绘制准备的开始和结束落到 `CmdBindTransformFeedbackBuffersEXT`、`CmdBeginTransformFeedbackEXT` 与 `CmdEndTransformFeedbackEXT`，空槽换成内部设备的 16 字节空缓冲、按大小 0 绑（[流输出的设计](../../gs-tess-so/stream-output/design.md)）；取空缓冲一项不是命令，只回设备级缓冲的句柄。前三个把 D3D12 前端推断出的渲染通道（[渲染通道推断的设计](../../render-targets/pass-inference/design.md)）落到 PanVK 命令缓冲上的 `CmdBeginRendering`、`CmdEndRendering` 与 `CmdClearAttachments`；拷贝三项把 D3D12 的纹理拷贝落到 `CmdCopyImageToBuffer2`、`CmdCopyBufferToImage2` 与 `CmdCopyImage2`（[纹理拷贝的设计](../../draw/texture-copy/design.md)），区域由前端按 D3D12 的足迹换算好、图像布局一律 `VK_IMAGE_LAYOUT_GENERAL`；解析一项把 D3D12 的多重采样解析落到 `CmdResolveImage2`（见下面的"解析一项"）；图形状态的三项把图形管线状态交给命令缓冲（[绘制与输入装配的设计](../../draw/draws/design.md)）：各段着色器经设备的 `shader_ops` 绑进命令缓冲，翻译成 Vulkan 之后的状态折成动态状态交给命令缓冲，都不建 `VkPipeline`，读回一项只给单测；输入装配、动态状态与绘制的各项把 D3D12 的 `IASetVertexBuffers`、`IASetIndexBuffer`、`IASetPrimitiveTopology` 与 `IASetPrimitiveRestartEnable`、补丁拓扑的控制点数（`IASetPrimitiveTopology` 的补丁原值减 32，细分管线的绘制另设）、`RSSetViewports`、`RSSetScissorRects`、`OMSetBlendFactor`、`OMSetStencilRef` 与绘制路径按管线状态和只读 DSV 计算的写入落到命令缓冲的动态状态上，两类绘制落到 `CmdDraw` 与 `CmdDrawIndexed`；改写属性格式与偏移的一项把未绑定槽的属性格式换成取零格式、属性偏移置 0（D3D12 的未绑定槽读出全 0、缺失的分量不按属性格式补缺省值，[顶点输入](../../gfx-shaders/input-layout/design.md)与[绘制与输入装配的设计](../../draw/draws/design.md)），逐个改写命令缓冲动态顶点输入里属性的格式与字节偏移并置顶点输入的脏位，绑定号与绑定步长不动。D3D12 没有渲染通道，通道的起止与加载存储由前端推断。

- 调用条件：逻辑设备已建好；命令缓冲来自命令一节且正在录制。开通道的核对：颜色附件不超过 8 个（D3D12 的渲染目标槽位上限），个数非 0 时颜色附件数组非空（个数非 0 配空数组 Vulkan 判无效；个数 0 配空数组与深度、模板的 NULL 是合法的无附件）、渲染区域宽与高非 0、层数不小于 1，contents 一类 renderPass 语义的字段为 0；`viewMask` 可以为非 0（视图实例化的多视图通道），非 0 时要启用 `multiview`、最高位小于 `maxMultiviewViewCount`。拷贝的核对：信息结构非空、图像与缓冲句柄非空、区域个数非 0 且区域数组非空、图像布局是 `VK_IMAGE_LAYOUT_GENERAL`、每个子资源的 aspect 只有一位且层数非 0。设状态的核对：`renderPass` 为空、`pNext` 带 `VkPipelineRenderingCreateInfo`、动态状态表恰好列出十二项且数组非空（个数非 0 配空数组列不出这十二项；视口与裁剪框按个数、混合系数、模板参考值、拓扑、图元重启、顶点步长、深度写入、模板写掩码、补丁控制点数、深度偏移与深度偏移开关）、`pStages` 至少一项顶点段、`pRasterizationState` 非空；各段着色器是图形着色器一节的编译入口编出的，外壳与域两段成对，几何段与片元段可以为空。
设补丁控制点数的核对：count 在 1 到物理设备报告的 `maxTessellationPatchSize`（PanVK 报 32）之间，之外写原因拒绝。
- 只读约定：附件图像与视图是纹理一节建出的对象，两段着色器是图形着色器一节建出的对象，拷贝的图像与缓冲是纹理一节与内存一节建出的对象，都按只读句柄传；`VkRenderingInfo` 与它指到的附件结构、`VkGraphicsPipelineCreateInfo` 与它指到的状态结构、`VkCopyImageToBufferInfo2`、`VkCopyBufferToImageInfo2` 与 `VkCopyImageInfo2` 与它们指到的区域数组只在调用期间读取。
- 所有权：不改所有权，不建 Vulkan 对象，不建 `VkRenderPass` 与 `VkFramebuffer`。
- 返回值：参数不合法返回 `VK_ERROR_INITIALIZATION_FAILED`；读回入口读到为真、参数为空为假。改写属性格式的一项在位置号不在当前顶点输入的属性有效掩码里或格式是 `VK_FORMAT_UNDEFINED` 时写一行原因（位置号、格式与有效掩码）、不改任何字段。
- 线程：本节入口不加锁，同一命令缓冲的调用由调用方串行化（D3D12 录制中的列表由应用外部同步）。
- 对应：头文件"绘制"一节的入口与设备后端表 cmd 子表（`d3d12_cmd_backend.h` 的 `struct d3d12_cmd_backend`）"绘制"一节的 `cmd_` 成员一一对应；读回图形状态一项只供单测、取变换反馈空缓冲一项不是命令，都不在后端表里。

### 间接执行的三项

`panvk_d3d12_internal_cmd_draw_indirect_state`（绘制一节）、`panvk_d3d12_internal_cmd_dispatch_indirect_state`（命令一节）与 `panvk_d3d12_internal_cmd_trace_rays_indirect_state`（光追管线一节）把一次改列表状态的间接执行在 CPU 上逐条展开：每条命令录一次只含一条命令的间接绘制、间接派发或间接光追派发，PanVK 的推常量、驱动集与索引缓冲打包处按补丁表把本条命令的取值写进刚打包的那一块。三个入口读命令缓冲的间接执行状态，因此按 v10 编译、编进 D3D12 那一份静态库，运行中的架构不是 v10 时写一行原因并拒绝。

光追派发一项的动作参数是每条命令的整份 `D3D12DDIARG_DISPATCH_RAYS_0054`（104 字节），状态值按签名步长从参数缓冲读；补丁只落在光追管线自己的着色器上，`vkCmdTraceRaysIndirect2KHR` 内部换算组数的着色器那几块不补（理由见[间接执行的状态参数的设计](../../cmd-12x/indirect-state/design.md)）。

三个入口共用两份结构：补丁表的一项（种类、源偏移、目的、保留字段）与描述（项数与项数组、两遍的图元重启开关、设备级全零顶点缓冲与字节数、按属性位置号的取零格式）。D3D12 前端为准的一份在 `d3d12_device.h`，PanVK 的一份在 `panvk_d3d12_core.h`（由 `panvk_d3d12.h` 包含）。前端不引 Vulkan 头，缓冲按不透明指针传。

两个结构交给 PanVK 的方式不同。补丁表的一项按指针整体交给 PanVK，两份逐字节相同。描述在转接处经 `d3d12_panvk_istat_desc`（`src/panfrost/d3d12/d3d12_panvk_backend.h`）逐字段换算，两份不要求布局相同。编译期断言的清单见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md#补丁表的四种项)。

- 调用条件：设备、命令缓冲与触发的缓冲非空；命令缓冲正在录制；偏移与步长按 4 字节对齐；项数不超过 128；每项的源偏移对齐、加该项的字节数不超过步长；推常量与递增常量的目的双字号小于 64；顶点槽小于 `MAX_VBS`；最多一个索引缓冲项，且只在带索引绘制里。
- 返回值：成功 `VK_SUCCESS`；参数不合上面条件时写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`；条数为 0 时返回 `VK_SUCCESS` 且不录。
- 所有权：不改所有权；描述与它指向的补丁表只在调用期间读取。
- 判定与理由见[间接执行的状态参数的设计](../../cmd-12x/indirect-state/design.md)，原型、原因与日志见它的参考。

### 解析一项

`panvk_d3d12_internal_cmd_resolve_image` 把一张多采样图像的区域解析进一张单采样图像。多重采样的渲染目标每个像素存几个样本（本驱动最多 4 个），显示或后续采样之前要把每个像素的样本合成一个值、写进单采样图像，这一步叫解析。合成的方式有取平均（`AVERAGE`）、取最小（`MIN`）、取最大（`MAX`）与只取第 0 个样本（`SAMPLE_ZERO`）。

- 用途：D3D12 的 `ResolveSubresource`、`ResolveSubresourceRegion` 与命令列表 Blt 的解析一路落到这里（[多重采样解析](../../render-targets/resolve/README.md)，Blt 见[呈现与 DXGI 的设计](../../present/dxgi-ddi/design.md)的"命令列表的 Blt"）。区域、方式与转换位由前端换算好，本入口核对后经设备分发表录 `CmdResolveImage2`。后端表"绘制"一节的 `cmd_resolve_image`（`d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_resolve_image`）把前端结构 `struct d3d12_draw_image_resolve` 换成一个 `VkImageResolve2` 区域，两端布局写 `VK_IMAGE_LAYOUT_GENERAL`，`pNext` 上挂 `VkResolveImageModeInfoKHR`（`mode`、`stencil_mode`、`flags` 三个字段原样交）。
- 调用条件：`device`、`cmdbuf` 与 `info` 非空；命令缓冲正在录制且不在渲染通道里；`srcImage` 与 `dstImage` 非空，两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`；`regionCount` 非 0 且 `pRegions` 非空；每个区域两端的 `aspectMask` 相同、只有一位，`layerCount` 非 0；源图像采样数大于 1，目的图像采样数为 1；方式结构可以缺省，带上时 `resolveMode` 取 `SAMPLE_ZERO`、`AVERAGE`、`MIN`、`MAX` 之一，`stencilResolveMode` 取 `NONE`、`SAMPLE_ZERO`、`MIN`、`MAX` 之一，`flags` 只可带 `SKIP_TRANSFER_FUNCTION`；源是整数格式时 `resolveMode` 不得是 `AVERAGE`。
- 只读约定的例外：本入口读源图像与目的图像的 `samples`、源图像的 `format`（`struct vk_image` 的字段），只用于核对，不改字段。头文件"绘制"一节开头的调用规则写有这一条。
- `vk_meta` 的三条事实（PanVK 的 `CmdResolveImage2` 保存图形状态后调运行时的 `vk_meta_resolve_image2`，用一个片元着色器逐像素读样本合成，再恢复图形状态）`[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_cmd_meta.c:214-224]`、`[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_meta_blit_resolve.c:880-916]`：
  1. `vk_meta_resolve_image2` 无条件按 `pNext` 找 `VkResolveImageModeInfoKHR`，不看设备是否报 `VK_KHR_maintenance10`；没有这个结构时颜色的非整数格式取平均，其余取样本 0。
  2. 转换位只处理 `SKIP_TRANSFER_FUNCTION` 一位（把两端格式换成线性格式再解析），`ENABLE_TRANSFER_FUNCTION` 一位被忽略。本入口因此拒绝带 `ENABLE_TRANSFER_FUNCTION` 的调用。
  3. 着色器生成函数 `build_tex_resolve` 对 `AVERAGE` 只有 `assert(base_type == GLSL_TYPE_FLOAT)`：发布构建里断言不生效，整数格式取平均会得到错的值 `[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_meta_blit_resolve.c:143-144]`。本入口因此拒绝"整数格式加 `AVERAGE`"。
- 返回：成功 `VK_SUCCESS`；参数为空或取值不合上面的条件时 `VK_ERROR_INITIALIZATION_FAILED`，写一行原因（对象、字段与取值），同类原因仅写第一次。五类原因的行文见 [reference.md](reference.md) 的"日志行"。
- 所有权：不改所有权；`info` 与它指到的区域数组只在调用期间读取。

## 纹理一节

纹理一节收这些入口：不建图像回答大小、对齐、布局类别与平面数的查询，在内存对象的偏移上建图像并绑定、销毁图像，读一个子资源的布局，回答一个格式的三组特性位与二维最优图像的采样数掩码，以及建与拆纹理视图。前四个把 D3D12 的纹理落到 PanVK 的图像上，布局、修饰符与大小由 PanVK 的 `panvk_image_init` 决定（[图像互通](../../textures/image-interop/design.md)）；可显示资源的两条路线与跨 API 共享的显式修饰符路线例外，修饰符由调用方按计划指定，PanVK 按掩码选择路线（[布局规则](../../textures/layouts/design.md) 的"可显示路线"与"显式修饰符路线"）。查询交回图像的修饰符原值与"布局与两个前端共用的布局函数逐项相同"两项，供共享资源的创建方与打开方核对。格式能力的一项把 PanVK 的两个物理设备查询交给前端（[格式表](../../textures/formats/design.md)）；视图两项经设备分发表建拆 `VkImageView`，交出 SRV 与 UAV 用的两份 32 字节硬件描述（[纹理视图](../../textures/texture-views/design.md)的"编码"）。

- 调用条件：逻辑设备已建好，图像绑在内存一节导入的内存对象上。本节入口都在建设备之后、拆逻辑设备之前调用；图像在内存对象之前拆，视图在图像之前拆。格式能力的一项不建对象，可在任意时点调用。
- 只读约定：调用方把 `VkImage` 与 `VkImageView` 当不透明句柄，子资源的偏移、大小、行距、片距、层距与 AFBC 头部区间经子资源入口取，GPU 地址取建立入口回的 `out_address`，描述取视图建立入口交出的两份 32 字节。布局类别掩码只收七个标准取值（三个类别集合、两个可显示路线、视频线性与显式修饰符），`VkImageCreateInfo` 与视图参数只在调用期间读取。可显示 AFBC 路线的修饰符列表由本侧挂进建立的副本；可显示线性路线、视频线性路线与显式修饰符路线的修饰符与行距由调用方挂在 `VkImageCreateInfo` 的 `pNext` 链上（前端适配文件把建图像参数的 `row_pitch` 与 `modifier` 转交成 `VkImageDrmFormatModifierExplicitCreateInfoEXT` 或只含一个修饰符的列表），本侧只读这些结构。
- 所有权：建成的图像与视图归调用方，各用本节的销毁入口拆。建立失败不留对象：核对大小或绑定失败先销毁图像。
- 返回值：参数不合法或偏移加大小超过内存对象返回 `VK_ERROR_INITIALIZATION_FAILED`；PanVK 判不可建返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`；其余原样返回 PanVK 的 `VkResult`。可显示路线另有两类拒绝：显式修饰符缺失、修饰符不是线性、平面数不是 1、平面数组为空或行距为 0 时返回 `VK_ERROR_INITIALIZATION_FAILED`；形状（二维、单 mip、单层、单采样、颜色格式）、AFBC 的扫描格式或 PanVK 的 AFBC 资格不合要求时返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`。显式修饰符路线只收线性、AFBC 0x51 与 16x16 交错，修饰符与格式不配时返回 `VK_ERROR_FORMAT_NOT_SUPPORTED` 或 `VK_ERROR_INITIALIZATION_FAILED`。各类合用一个计数，原因只写第一次，PanVK 那两条仅含 assert 的修饰符选择路因此不被调用。
- 线程：本节入口不加锁，同一图像的建、查、拆与它的视图建、拆由调用方串行化。

## 光线追踪一节

光线追踪一节收八个入口：取一次构建的三项大小、录构建（含内联构建后信息）、录拷贝、录构建后信息、取 32 字节的驱动匹配标识，另加不透明度微图的三项（按直方图取预建大小、录一次微贴图构建、取微贴图格式的驱动匹配标识）。前四个把 D3D12 的加速结构落到 PanVK 的加速结构上，后三个把 D3D12 的 OMM 数组按地址落到 PanVK 的微贴图构建上（[光线追踪的设计](../../advanced/raytracing/design.md)的"不透明度微图"）。光追管线一节另收九项，见下一节。

录构建的入口一次收多份构建（`info_count` 份）：PanVK 一侧对整组只调一次 `vkCmdBuildAccelerationStructuresKHR`，公共运行时的各遍在整组之后共用屏障，内联构建后信息在全部构建之后写。前端在批量合并打开时把连续的构建攒成一组交来，关闭时每次交一份（[光线追踪的设计](../../advanced/raytracing/design.md)的"批量合并"）。

拷贝一项带五种模式，其中工具可视化（中立编号 4）的拷贝仍是同一个入口：源是加速结构，目的是应用缓冲里的一段，解码由 PanVK 一侧的 `src/panfrost/vulkan/bvh/decode.comp` 按架构编译、分两遍计算派发完成，前端与 PanVK 之间不另加表入口。这个模式不在公开的 Vulkan API 里（Vulkan 只有克隆、压缩、序列化与反序列化四个拷贝模式），因此由本驱动的编号 4 表达。

- 调用条件：逻辑设备已建好，内部逻辑设备启用了 `VK_KHR_acceleration_structure`。构建与两组后信息在录制中的命令缓冲上调用；大小查询与标识可在任意时点调用。命令缓冲来自命令一节且正在录制。
- 只读约定：目标、源、草稿与构建后信息的目的地按不透明指针交 `VkBuffer`，随调用交缓冲总大小与缓冲内偏移；调用方不改本节的描述与几何数组，结构与几何数组只在调用期间读取。顶点、索引、AABB、实例与变换数组的地址是 GPU 地址原值。
- 所有权：本节不建对象。加速结构对象按地址在栈上临时搭出（`buffer`、`offset`、`size` 取缓冲余下的字节），返回前拆除；前提是公共构建代码与 PanVK 在录制期间只读对象的 `buffer` 与 `offset`、不保存对象指针。vkd3d-proton 只有公开 API，必须建真的 `VkAccelerationStructureKHR` 并按地址缓存视图；本驱动静态链接 PanVK，没有视图的寿命问题。
- 返回值：参数不合法返回 `E_FAIL`，公共构建与拷贝的录制失败返回它的失败码；两者都写原因、不录该次调用。内部逻辑设备没有启用加速结构时五个入口都写原因并失败。设备照旧可用。
- 线程：本节入口不加锁，同一命令缓冲的调用由调用方串行化（与命令一节同一条）。驱动匹配标识只读设备的 UUID，可在任意时点调用。
- 不透明度微图的三项与加速结构的五项同一条规则：加速结构对象按地址在栈上临时搭出，OMM 数组同样不建 `VkMicromapEXT` 对象，构建一遍按地址读写。三角形几何的 OMM 链接随构建的中立描述一起交（OMM 数组地址、下标缓冲地址与步长、下标格式、`BaseLocation`），前端不另加表入口，两端的链接描述由后端的编译期断言核对同值。

## 光追管线一节

光追管线一节收两组共九项：建管线或管线库、取组句柄、取组栈大小、销毁，以及绑光追管线、设栈大小、录一次 `TraceRays`、录一次间接光追派发（`vkCmdTraceRaysIndirect2KHR`）、改列表状态的光追派发签名（逐条展开，见"间接执行的三项"）。前四项把 D3D12 状态对象的一条光追管线或一条管线库落到 PanVK 的光追管线上，中间三项走 Vulkan 的光追绑定点（[光线追踪的设计](../../advanced/raytracing/design.md)的"建管线与集合"）。

- 调用条件：内部逻辑设备启用了 `VK_KHR_ray_tracing_pipeline` 与 `VK_KHR_pipeline_library`。建与取两项在建设备之后、拆逻辑设备之前调用；销毁一项在引用这条管线的最终管线之后。命令的几项只在已开始记录的命令缓冲上调用，且在不早于绑管线与设栈大小的位置；间接光追派发两项另要 `VK_KHR_ray_tracing_maintenance1` 与它的 `rayTracingPipelineTraceRaysIndirect2` 特性。
- 阶段按 SPIR-V 交：每段先经着色器一节的 `panvk_d3d12_shader_spirv_to_nir_raw` 转成 NIR，再经 `VkPipelineShaderStageNirCreateInfoMESA` 交给 PanVK；预处理由 PanVK 的光追管线在取到 NIR 之后自己完成，这一节不重复。
- 只读约定：阶段与组的数组、库句柄数组与四套描述符集布局只在调用期间读取；组句柄查询的输出缓冲由调用方提供。四套布局的次序是第 0～2 套的三套堆与第 3 套状态对象自己的静态采样器集合。
- 所有权：建成的管线与管线库归调用方，用本节的销毁入口拆；库管线与引用它的最终管线是两个对象，先拆最终管线再拆库。管线布局由这一节在建立时创建、建完即收回，PanVK 的管线对象自己持一份引用。
- 返回值：参数不合法、扩展没有启用或取值不合返回 `E_FAIL`，原因由 PanVK 一侧写出；建与取两项的分配失败返回 `E_OUTOFMEMORY`；组栈大小一项没有返回码，回答字节数（取不到时为 0）；销毁一项没有返回值。
- 命令的几项都不做 D3D12 的规范核对：表起点的对齐、步长是 32 的倍数且不超过 4096、三维之积的上限、没有设光追管线时不录，这四项由前端在调后端表之前判断。
- 间接光追派发一项：`buffer` 与 `offset` 指出一份 `VkTraceRaysIndirectCommand2KHR`（四块着色器表的地址、大小、步长与三个维度，与 D3D12 的 `D3D12_DISPATCH_RAYS_DESC` 逐字段同位，104 字节），本节取缓冲的设备地址加偏移交给 `vkCmdTraceRaysIndirect2KHR`；地址只要求 4 字节对齐（Vulkan 的 `indirectDeviceAddress` 约束），驱动既不另写一份也不回写。它要 `VK_KHR_ray_tracing_maintenance1` 与 `rayTracingPipelineTraceRaysIndirect2` 特性，缺一项写一行原因并返回失败；三个维度为 0 时不派发由 PanVK 的换算着色器按"组数为 0"处理。
- 带计数缓冲的光追派发另走前端的一步：`pfnExecuteIndirect` 先经内部计算着色器 `indirect_rays_count`（`src/panfrost/d3d12/internal_shaders/indirect_rays_count.comp`，编成 `d3d12_internal_spirv.h` 的一份码流）把前 min(计数, 条数) 条命令整份 104 字节改写进命令池的临时缓冲，再由本节逐条派发。这只内部着色器不属于本接口：它由 D3D12 前端自己的派发助手经"命令"一节的绑定、推常量与派发三项送进命令缓冲。
- 线程：这一节的入口不加锁。同一状态对象的建拆由调用方串行化；同一命令缓冲的录制同样由调用方串行化。

## 只读约定

调用方不改 PanVK 对象的字段，也不改 PanVK 函数的回答。原因是同一个对象在 Vulkan 驱动那一档同样存在：D3D12 前端写 `panvk_physical_device` 的字段，或改 PanVK 现有函数的行为，Vulkan 驱动的行为随之改变，而 Vulkan 驱动的行为不变是这条链路的验收要求（见 [静态链接](../static-link/README.md)）。

- 需要取值时经这一节的入口取，例如设备的 GPU 参数由 `panvk_d3d12_internal_gpu_info` 提供。前端读不到对象的字段：头文件仅把这些对象按标记前置声明，前端也不引 PanVK 的内部头。
- 需要改对象时，由 PanVK 一侧在这一节里加一个函数完成改动，前端不直接写字段。这样改动点集中在一处，Vulkan 驱动那一档的回归能看出它。
- 现有 PanVK 文件只加调用点或把内部函数开放给 D3D12，不改算法与回答。设备一节因此只新增 `panvk_d3d12_device.c` 与这个头文件。

## 返回码

`VkResult` 原样返回，头文件里不做折算。折算成 `HRESULT` 是 D3D12 前端的事：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余折算成 `E_FAIL`（`src/panfrost/d3d12/d3d12_panvk_backend.h` 的 `d3d12_panvk_hr`，后端各项共用这一份）。队列一节的 `queue_submit` 与 `queue_destroy` 两项例外：它们的 `VK_ERROR_DEVICE_LOST` 折算成 `DXGI_ERROR_DEVICE_REMOVED`、`VK_TIMEOUT` 折算成 `DXGI_ERROR_WAIT_TIMEOUT`（`d3d12_queue_panvk.c` 的 `d3d12_panvk_queue_hr`）。理由有两条：

- 折算规则属于 D3D12 一侧：同一个 `VkResult` 在不同调用点未必折算成同一个 `HRESULT`，而 PanVK 一侧不该知道 `HRESULT`。
- `bool` 返回的入口（例如地址预留、GPU 参数）回答"这件事成了没有"，调用方按自己的判断处理，不构成失败。

## 日志的分工

失败时 PanVK 一侧写出原因：对象、字段与取值。调用方不重复写原因，只写步名与返回码。原因是日志按"调用点 + 原因"去重：两侧都写原因时，同一条原因会出现两行，去重计数分散在两处，上板时无法判断实际发生了几次。

- PanVK 一侧写不出的是只有调用方知道的东西：运行时句柄、步号、已建成的步名。这些由调用方写。

## 一处定义与签名核对

`struct panvk_d3d12_gpu_info` 与内部入口原先在 PanVK 一侧的实现文件和 D3D12 一侧的调用文件里各写一份，两份靠人工对齐。现在只写在头文件里，两侧都包含它：

- 签名不一致时编译期报错。两侧的原型来自同一份声明，改了头文件而实现没跟上，PanVK 一侧的文件立刻编译失败；调用方漏改，调用方失败。
- 结构只有一份定义，字段的顺序与大小不会在两侧分叉。D3D12 前端按字段名取用，不用 `memcpy` 或偏移。
- 单测另按自己的写法再写一遍函数指针的类型（`d3d12_panvk_api_test.c` 与 `d3d12_panvk_api_test.cpp` 里的 `api` 结构）。头文件改了签名而调用方没跟上时，这个初始化报错。取地址同时使链接期必须解析结构里的每个符号，声明了却没有实现的函数在那里失败。

## 头文件自成一体

伞头依次包含 `panvk_d3d12_core.h`（PanVK 核心也要用的间接执行补丁表与强制采样数的纯函数，它自己只含标准头与 `vulkan/vulkan_core.h`）、`stdbool.h`、`stddef.h`、`stdint.h`、`vulkan/vulkan_core.h`（取 `VkResult`、`VkDescriptorSetLayout`、`VkShaderStageFlagBits` 等类型），再包含 12 个子头。子头不含任何头，用到的类型、宏与前面各节的声明都由伞头在包含它之前给出。因此单独包含伞头就能编过。`stddef.h` 取 `size_t`：编译入口的码流长度用它。两个用例的源文件除标准头之外仅包含伞头，C 版另有 `stddef.h`、`stdio.h`，C++ 版另有 `cstddef`、`cstdio`：伞头连同子头缺了自己要用的头，这两个用例就编不过，伞头与 12 个子头因此一起由它们核对。编译命令里的包含路径还带进 `src/`、`src/panfrost/genxml/` 等目录，因此这一条按源文件不包含别的头核对，不按包含路径。

- C 与 C++ 各编一次。D3D12 前端里包含它的文件用 C++ 写（放行判定的外壳与函数表的桩），C++ 下编不过等于那两个文件不能用它。
- 声明放在伞头打开的 `extern "C"` 里，子头落在这一段之内、不另写。C++ 调用时链接名不被改坏，改坏了链接期失败。

## 限制

- 实现在 Windows 档（`PAN_WDDM`）编出。头文件不为此加条件编译：其它平台没有调用方，加了条件反而使读者要判断哪一段有效。
- 头文件不提供 C++ 的包装类与 RAII。前端的 C 文件与 C++ 文件都按 C 接口调用，包装类要维护两套语义。
- 头文件不规定加锁。需要加锁的入口在自己的注释里写调用条件，目前各节的入口都不要求调用方持锁。着色器一节的入口按调用方线程调用：PanVK 的编译自带编译锁，同一个设备上两个线程同时编译是允许的。绑定一节的入口同样不加锁，同一个集合的建、用、拆由调用方串行化。绘制一节的入口同样不加锁，同一命令缓冲的录制由调用方串行化，呈现一节的 blit 一项同在这一条上。
- 内存与缓冲资源已有内存一节（`D12-MEM-INTOP` 与 `D12-MEM-OFFER`）：内存对象的导入、借来的分配的打开、释放、映射、解除映射、让出、收回，以及在内存对象偏移上建缓冲与拆缓冲。队列、绑定、命令与纹理的入口由各模块加；队列一节、绑定一节、命令一节与纹理一节都已加入，栅栏的入口不在本头。
- 内部入口原则上都装进 `d3d12_panvk_api_test.c` 与 `.cpp` 的 `api` 结构。不能装的（例如头文件里的 `static inline`：取地址得到的是用例自己的一份副本，没有外部符号可供链接核对）与原因只在 `src/panfrost/d3d12/tests/d3d12_panvk_api_coverage.py` 的 `NOT_IN_API` 里维护，文档不另抄；meson 测试 `D12-PVK-API (coverage)` 核对头文件的每个内部入口要么在两份 `api` 结构里，要么在这份名单里（[testing.md](testing.md)）。
- GPU 参数结构里的 `gpu_id` 是内核报告的 32 位原值，含 rev 位；型号表用的是掩掉 rev 之后的 16 位产品号。两者不是同一个量，取法见 [内部设备的设计](../device-mode/design.md)的"建成之后的一行 GPU 参数"。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两侧的约定收在一个头文件里 | 前端不用引 PanVK 的内部头；签名与结构只有一份，不一致在编译期暴露 | 前端直接引用 `panvk_device.h` 等内部头 | `[推断]` |
| 按模块文档分节，各模块加自己的节 | 每个模块只改自己那一段，评审时按节读 | 按对象类型分节（实例、设备、内存） | `[推断]` |
| 只声明已经实现的函数 | 没有实现的声明要到链接期才报错，报告点离出错处很远 | 先把计划中的函数全部声明出来 | `[推断]` |
| 头文件只包含 `vulkan_core.h` 取 `VkResult` 与 Vulkan 类型 | 缺了自带的头，包含它的文件就编不过；两个用例按这条核对 | 在头文件里包含 `vk_device.h` 或 PanVK 的内部头 | `[推断]` |
| PanVK 对象按标记前置声明 | 前端不需要这些类型的定义，头文件因此不牵入 `nir` 与打包器的依赖 | 在头文件里包含 PanVK 的对象头 | `[推断]` |
| `VkResult` 原样返回，不折算 | 折算规则属于 D3D12 一侧，PanVK 一侧不该知道 `HRESULT` | 内部入口直接返回 `HRESULT` | `[推断]` |
| 失败原因由 PanVK 一侧写，调用方只写步名 | 日志按"调用点 + 原因"去重，两侧都写会使同一条原因出现两行 | 两侧各写一行完整的失败说明 | `[推断]` |
| GPU 参数结构与原型只定义一次 | 两份靠人工对齐，改一处而遗漏另一处时两侧的字段顺序或签名分叉 | 两侧各写一份，靠注释提示同步 | `[推断]` |
| 单测按自己的写法重写一遍函数指针类型 | 头文件改了签名而调用方没跟上时，这个初始化报错 | 只包含头文件，不写类型 | `[推断]` |
| 头文件不加 `PAN_WDDM` 条件编译 | 其它平台没有调用方；加了条件读者要判断哪一段有效 | 按平台声明同一函数的两个原型 | `[推断]` |

## 术语

术语见 [README.md](README.md) 的术语表：内部接口、节、只读使用、内部入口、GPU 参数结构。
