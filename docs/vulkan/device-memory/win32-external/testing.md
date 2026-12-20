# Win32 外部内存与同步的测试

本文件写本模块的单测归属、探针 `vkinterop` 扩展组的判定与开发板验证记录。做法与次序见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 单测与覆盖

全部单测在电脑上运行，直接调用纯函数或经假传输表与假原语，不建真的适配器与 Vulkan 设备。测试只在 x64 host 上编译与运行。

| meson 测试 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `panvk_ext_mem_win32` | `src/panfrost/vulkan/panvk_ext_mem_win32_test.exe` | 六种句柄的属性表 11 行；格式族（无类型母格式的族、UNORM 与 sRGB 七对、`DXGI_FORMAT_UNKNOWN`）；行距与大小；导入的大小（D3D11 的两种纹理句柄与 `D3D12_RESOURCE` 不看 `allocationSize`：开发板的 360448 对 352256、266240 对 262144 通过且大小取共享分配，其余三种照旧拒绝）；来源判定（D3D11 头部、D3D12 堆与资源、本驱动导出、头部与描述块都无效，描述块的 `CROSS_API` 记进导入描述）；导入参数；图像形状；绑定时按描述重算的前提（来源、显式行距只在单级单层给、偏移只收 0、不带 `CROSS_API` 拒绝）与重算后的核对（开发板 7 级 mip 的 352256 与单级的 262144；描述块来源的总长按 4 KiB 取整后与描述记的相等，头部来源只核不超过共享分配：D3D11 的 BC1 头部判为不记总长、32768 字节的布局通过，AFBC 0x51 行距 5504 的头部按分配核，D3D12 隐式布局记 8151040 而显式重算得 8148480 通过）；绑定时换修饰符的条件（`panvk_image_mod_rules.h`：存储、主机拷贝、`noafbc`、`linear`、`LINEAR` 平铺与一维、v7 的可变格式、多平面、交错深度模板、别名加 disjoint、渲染到单采样、`BLOCK_TEXEL_VIEW_COMPATIBLE` 各一组；按补过存储位的用途重判会挡掉 AFBC，按选修饰符时的用途不挡；换成 AFBC 后不带存储用途、换成线性后带）；每个状态都有原因短语；开发板 `d3d12_tex` 的描述块原样（`desc_flags=0x5`、`heap_flags=0xa6`、256x256 format 28、mips 1、modifier 0、`alloc_size=327680`）判为 `D3D12_RESOURCE` 合格，`0x1a6` 仍在 `heap_flags` 处拒绝；导出打包（非专用分配：堆标志 `0x26`、带覆盖整个堆的缓冲 `Flags 0x90`、`ROW_MAJOR`；CPU 可见 `0x2e`；4 GiB + 64 KiB 的分配同样写覆盖整个堆的缓冲（`buffer_byte_size` 记真实字节数、`width` 截到 4294967295）并通过描述块核对，4 GiB - 1 同样带缓冲；图像的资源标志与头部 `BindFlags` 按用途换算；BC1、BC3、BC7 与两种 sRGB 只带 `TRANSFER_DST | SAMPLED` 时资源标志只有 `SHADER_RESOURCE`，按驱动补过的用途换算会是 `0x91`；描述块偏移 92～95 的填充写 0）与导出类型；开发板实测的九种头部与 7 级 mip；导入内存的内存类型（开发板 D3D12 默认堆只报设备本地；IO 一致的设备上带主机缓存又主机一致的类型 1 不因导入 BO 缺 `WB_MMAP` 剔除，本驱动从类型 1 导出、按类型 1 以不透明句柄导入成功；设备不 IO 一致时按 BO 标志剔除）；判定入口的交叉核对另按一级一层、7 级、6 层、7 级 6 层四种形状核导出打包与纹理句柄的绑定判定；行距不对齐的原因短语写出修饰符实际的对齐（线性 64、交错 4、AFBC 16）；多采样渲染到单采样的子图像绑定时不按导入描述块核，应用图像按来源核；只写堆的导出按 64 KiB 取整（开发板实测被拒的 16384、8192、4096 字节取整为 65536，65537 取整为 131072，带图像资源的 60x40 纹理 12288 字节保持原值，接近 `UINT64_MAX` 时保持原值；非专用 16384 字节导出打包成 65536 字节的堆与覆盖缓冲） |
| `vk_wddm_sync_fence` | `src/panfrost/vulkan/vk_wddm_sync_fence_test.exe` | 奇偶点序列（当前值 0、1、2、7、228；`0xFFFFFFFFFFFFFFFE` 上发信号被拒；信号与等待读到 `UINT64_MAX` 按设备丢失，复位读到它回 `VK_SUCCESS`、不排信号）；已发信号时再发 CPU 信号或 GPU 信号写一行原因、不排信号、回 `VK_SUCCESS`，同一原因第二次不写行；栅栏类型的特征与选类型（类型表取自 `panvk_wddm_sync_glue_create`，核对次序：不带导出与带 `OPAQUE_WIN32` 导出的栅栏都选栅栏类型，二值信号量仍选二值包装、时间线信号量仍选时间线，时间线排第 0 项）；时间线类型与栅栏类型各自的两种建法（带与不带 `VK_SYNC_IS_SHAREABLE`），不共享的栅栏载荷导出被拒；导出只建一次留存、每次交回新副本；导入读到饱和值、打开失败（含打开时设备已移除）、句柄与名字同时给或都不给时以 `VK_ERROR_INVALID_EXTERNAL_HANDLE` 被拒且旧载荷保留可用；开发板 `vkinterop -ext vk` 的 `vk_fence` 一项按原次序模拟（父进程导出并 GPU 信号，子进程不带导出信息建栅栏、以 `handleType=0x2`、`flags=0` 经 `vk_sync_import_win32_handle` 永久导入并核对置上 `VK_SYNC_IS_SHAREABLE`、按缺省参数再导出一次、等待、复位，父进程读到未发信号）；运行时 `vk_fence.c` 的入口：暂时导入进栅栏（永久载荷不动，`vkResetFences` 恢复）、TDR 之后 `vkResetFences` 回 `VK_SUCCESS` 而 `vkGetFenceStatus` 与 `vkWaitForFences` 仍回 `VK_ERROR_DEVICE_LOST`、复位时 CPU 信号回 `-ENODEV` 写一次原因并回 `VK_SUCCESS`、导入的两种设备丢失情形回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`、缺省导出失败回 `VK_ERROR_UNKNOWN`、`vkWaitForFences(waitAll = VK_FALSE)` 一次交给类型的"任一"等待；运行时栅栏与信号量两组 Win32 入口的每个拒绝原因（KMT、非 Win32 类型、选不到类型、二值信号量导入、不可共享载荷导出）；运行时查询 `OPAQUE_WIN32` 可导入可导出、`OPAQUE_WIN32_KMT` 为 0 |
| `panvk_keyed_mutex` | `src/panfrost/vulkan/panvk_keyed_mutex_test.exe` | 一取一放与两取两放的调用次序；一个阶段全成或全不成（第一个阶段任何一把取得失败一项都不提交，取得超时回 `VK_ERROR_UNKNOWN`、不置丢失）；已提交一段之后失败回 `VK_ERROR_DEVICE_LOST`；回 `VK_ERROR_DEVICE_LOST` 的各条路径（最后一段提交失败、GPU 信号失败、未提交时设备移除）都置队列丢失一次；跨队列释放先等取得队列的提交点；同一次调用里按同一键释放再取得合成继续持有；键不同时在后项之前切成新阶段（前一阶段先取得、提交、释放，新阶段再取得，切分行写对象、两个键与阶段号），新阶段取得超时回 `VK_ERROR_DEVICE_LOST` 并置丢失、带 `VkFence` 的段不提交，释放已在更早阶段做完时不再切；释放调内核时持有状态已清、内核释放失败时写回；KMT 导入没有键控互斥句柄时拒绝行的三种原因（资源不带键控互斥、系统运行时版本不在版本表内、运行时私有数据的块不合格）；取得返回状态的归类（遗弃一段 `0x80`～`0xBF` 归为遗弃）；取得遇到遗弃（kmod 回 `-EOWNERDEAD`，开发板实测遗弃前 `FenceValue=3`、遗弃时 `0x80`、交回 0）按取得失败处理：单键在第一个阶段回 `VK_ERROR_UNKNOWN`、不置丢失、不等不发信号不释放不提交、之后不持有；同一阶段两键时第一键按原键与原值 3 释放一次、被遗弃的键不释放；第二个阶段遗弃时回 `VK_ERROR_DEVICE_LOST` 并置丢失一次、被遗弃的键不释放；按开发板次序连续两次提交都遇到遗弃时两次都回 `VK_ERROR_UNKNOWN`、设备不丢失；取得超时与设备移除；跨三次提交的持有与释放；已持有再取得、未持有却释放；各类核对拒绝（不是导入、来源不是 D3D11、KMT、重复、数组为空、不是立即模式、硬件调度）；超时 `UINT32_MAX` 与 0；提交失败与 GPU 信号失败的收尾；不带结构的提交原样交给运行时；三项提交中间一项带结构时的切段；`vkQueueSubmit` 复制 `pNext` 的入口 |
| `pan_wddm_kmod_share_open` | `src/panfrost/lib/kmod/pan_wddm_kmod_share_open_test.exe` | NT 句柄、全局句柄、名字三种来源；全局句柄路径的两级长度与归属；按名字打开失败时关掉临时 NT 句柄；`VK_IMPORT` 档的各分支；头部全 0 与描述块；键控互斥两个句柄的归属与关闭；旧包装的行为不变 |
| `pan_wddm_rt_priv` | `src/panfrost/lib/kmod/pan_wddm_rt_priv_test.exe` | 运行时私有数据：按开发板实测的三种导出（`vk_export_to_d3d12` 的 262144 字节默认堆内存、`vk_export_image_to_d3d12` 的 64x64 BC1 4096 字节、CPU 可见的上传堆内存）打包，三块的长度、类型、堆与资源的 API 取值、两个内部标志逐字段核；按 D3D12 运行时的读法（`QueryAndOpenSharedResource` 的分块拷贝与 `OpenResourceAndHeapImpl` 的判定）读回，非专用内存打开成堆、二维纹理打开成资源、三维纹理与没有资源的描述块打开成堆，没有运行时私有数据时落到"旧式二维纹理"；取键控互斥按开发板实测的四份原文（D3D11 带与不带键控互斥的 KMT 纹理、带键控互斥的 NT 纹理、D3D9Ex 的 88 字节）与本驱动的 280 字节，以及长度为 0、越界、标了键控互斥而句柄为 0、不足 8 字节与空指针；与开发板实测的 D3D12 自建堆、提交缓冲与提交纹理（ARM64 与 x64 进程）原文逐双字比对，不比与有意不同的双字见 [platform.md](platform.md#系统约定证据表)；版本表认 ARM64X 10.0.26100.9457，修订号差 1、开发板 x86 10.0.26100.9278 与 Agility 1.620.2.0 不认；资源块 `Alignment` 的小资源判定：开发板实测 `x_d3d12_mips_layers` 的 256x256 七级 `R8G8B8A8_UNORM`（第 0 级 262144 字节，写 0）与 64x64 四层（16384 字节，写 4096），第 0 级正好 64 KiB 的 128x128（写 4096）与多 1 像素的 129x128（写 0），BC1 256x256 与 BC3 512x512 按块计（32768 写 4096，262144 写 0），`ROW_MAJOR` 布局与块几何"未知"的格式（NV12、表外取值）写 0；块几何函数的代表取值与"未知"的各类（`DXGI_FORMAT_UNKNOWN`、四个深度格式、`R1_UNORM`、两个 2x1 打包格式、`YUY2`、`P8`、表外取值） |
| `pan_wddm_kmod_share_global` | `src/panfrost/lib/kmod/pan_wddm_kmod_share_global_test.exe` | 全局句柄打开；带键控互斥的 KMT 纹理（开发板实测原文）按两个全局句柄依次打开互斥与同步对象、释放时各关一次，任一打开失败或传输缺入口时导入失败并关掉已打开的句柄；系统运行时版本不在版本表内时不按运行时私有数据打开、导入成功且写原因；开发板实测的 64x64 BC1 头部（行距 256、分配 4096）按块行核分配大小收下，同尺寸的 B8G8R8A8 照旧拒绝 |
| `pan_wddm_kmod_share_export` | `src/panfrost/lib/kmod/pan_wddm_kmod_share_export_test.exe` | 建分配的标志 `0x43` 与 `0x3`、资源级私有数据长度与内容、分配级 48 字节逐字节相同、全局共享句柄；资源级私有数据带合格描述块时另交 280 字节运行时私有数据，只带头部、描述块核对不过或系统运行时版本不在版本表内（含读不到版本）时不交，后者写原因；`D3DKMTShareObjects` 的对象数、资源句柄、访问位、名字与安全属性；KMT 建的 BO 导出被拒；键控互斥超时换算与返回码；遗弃（开发板实测：遗弃前回 0、交回 3；遗弃时回 `0x80`、交回 0；另取遗弃一段末端 `0xBF`）时取得返回 `-EOWNERDEAD`、调用方的交回值保持调用前的哨兵值 `0xa5a5a5a5a5a5a5a5`、不调释放 |
| `pan_wddm_fence_share` | `src/panfrost/lib/kmod/pan_wddm_fence_share_test.exe` | 共享栅栏的建、打开（两种 `NoGPUAccess` 的次序与返回码）、导出；按名字打开与带名字导出时收到的是按本会话换成的完整对象路径，打开失败时不调后面的入口；旧式栅栏的等待与信号（union 填标量 `FenceValue`、`Flags` 为 0、值为 0 时不调内核）；硬件调度打开时两个原语都不调内核 |
| `pan_wddm_nt_name` | `src/panfrost/lib/kmod/pan_wddm_nt_name_test.exe` | Win32 名字换成完整对象路径：开发板上按名字导入失败那次的 `Local\vkinterop-9292` 在会话 0 与会话 1 的结果；`Global\` 前缀与不带前缀；会话号 4294967295 加 260 个字符的名字一次装下，261 个字符拒绝；NULL、空名字与缓冲少一个字符时拒绝 |
| `pan_wddm_shared_desc` | `src/panfrost/lib/kmod/pan_wddm_shared_desc_test.exe` | 头部与描述块的打包与逐字段核对；第 2 版的 `VK_EXPORT` 收下、`reserved` 非 0 拒绝，开发板实测的第 1 版描述块按 `version` `is not 2` 拒绝、同一块按第 2 版写则通过，4 GiB + 64 KiB 的缓冲；堆标志收开发板原值 `0xa6`、`0x26`、`0x2e` 与 `0x80`，拒 `0x1`、`0x100`、`0x80000000`；开发板实测的 D3D12 提交纹理（`0xa6`）与默认堆连带缓冲（`0x26`、`0x90`）两份描述块原样通过 |
| `d3d10umd_shared_desc` | `src/panfrost/lib/kmod/d3d10umd_shared_desc_test.exe` | D3D 用户态驱动按描述块打开的换算与核对（`SharedDesc.h`），资源标志的位值取共用头；本驱动导出的堆加覆盖缓冲（`flags 0x1`、缓冲、`0x90`）按"不是二维纹理"拒绝、只有堆（`flags 0`）按"不带资源"拒绝，不写"布局复现不了" |
| `d3d12_shared_rules`、`d3d12_shared` | `src/panfrost/d3d12/d3d12_shared_rules_test.exe`、`d3d12_shared_test.exe`（D3D12 档构建目录） | D3D12 一侧：本驱动导出的堆加覆盖缓冲（`desc_flags=0x1`、`heap_flags=0x26`、`alloc_size=262144`）经打开计划还原，运行时给了资源私有内存时堆与缓冲在偏移 0 上建出；旧写法（`desc_flags=0x0`、`heap_flags=0`）按"描述块不带资源"拒绝、回 `E_OUTOFMEMORY`、原因只写一次；开发板的提交纹理隐含堆 `0xa6` 记进描述块并置 `CROSS_API`；打开 Vulkan 导出的分配时第一次写本进程 `D3D12Core.dll` 的路径与版本（开发板 10.0.26100.9457 在表内、Agility 1.620.2.0 不在、没有装载时写读不到的那一步），运行时没交资源私有内存时写形态不符的原因行；kmod 的 DXGI 块几何（`pan_wddm_shared_dxgi_block_geometry`）与前端的资源代表逐个 DXGI 取值（0～255）比块宽、块高与每块字节，kmod 回答"未知"的跳过并计数（输出 `kmod block geometry: 93 format(s) compared, 163 unknown skipped`；其中前端回答出字节数的只有视频格式 100、101、107、108，逐个写一行） |
| `pan_wddm_shared_layout` | `src/panfrost/lib/pan_wddm_shared_layout_test.exe` | 两个前端共用的布局函数与 gallium 建共享纹理的布局逐字段相同；本模块相关的一组：开发板 D3D11 头部（R8G8B8A8 256x256、7 级、线性）按隐式布局总长 352256、mip 0 行距 1024，单级按显式行距 1024 总长 262144，多层与建侧逐字段相同；BC1 256x256 行距 512、总长 32768；1920x1061 线性的隐式与显式布局行距、偏移相同，总长 8151040 对 8148480；AFBC 0x51 按 WSI 行距显式重算与隐式布局逐项相同、总长不大于隐式；另打出 PanVK 候选 AFBC 修饰符的总长（`INFO` 行，只记录）。三个打开方共用的核对：开发板实测的两个导出描述块（BC1 64x64 线性行距 128、总长 4096；RGBA8 sRGB 64x64 AFBC 0x51 行距 256、总长 20480）对重算的布局接受，本进程选线性时按修饰符拒绝；7 级 mip（单层与 4 层）改层距 64 字节、改总长一页各按对应字段拒绝，少 64 字节按 4 KiB 取整后接受；1920x1061 的隐式 8151040 对显式 8148480 接受；两平面深度模板的平面 1 起点与平面数各改一处拒绝；视频线性与表外修饰符拒绝；头部来源核修饰符、行距与不超过分配；布局逐项比较按级号报第一处差异 |

- 运行方式：`meson test -C <构建目录> --suite panfrost`，或直接运行上表的可执行文件。末行是各程序的 `<名称>: all checks passed` 或 `PASS (0 checks failed)`。
- 输入取开发板实测值：D3D11 建纹理的头部（`format=87 pitch=1024 mip=1 array=1`）、7 级 mip 的头部（`pitch=1024 alloc_size=352256`）、D3D12 堆与纹理的描述块（开发板读数是第 1 版，单测按原字段值写成第 2 版：堆 `desc_flags=0x1`、纹理 `desc_flags=0x5` 与 `heap_flags=0xa6`）、D3D12 运行时建堆与提交资源时的参数行（默认堆 `Flags=0x26`、连带缓冲 `Flags=0x90 Layout=1`、提交纹理隐含堆 `Flags=0xa6`）、全局句柄的 `NumAllocations=1` 与三级长度 56／48／104、栅栏的两种打开返回码、键控互斥的两个句柄值与 `wait_cpu_nt`。取值见 [platform.md](platform.md#开发板实测值)。
- 尚未在开发板上出现的枚举按头文件输入"未定""未指定"取值：`DXGI_FORMAT_UNKNOWN`、`D3D12DDI_TEXTURE_LAYOUT_UNDEFINED`、`D3D12DDI_MEMORY_POOL_UNKNOWN`。

## 探针 `vkinterop` 的扩展组

`vkinterop -ext d3d11`、`-ext d3d12`、`-ext vk`、`-ext all` 全部在离屏缓冲与共享资源上执行，不创建窗口，不在屏幕上绘制任何内容。明细行以 `VKI-EXT <组> test=<名>` 开头，每个子测试一行 `TEST <名> PASS|FAIL|SKIP|PARTIAL`，末行 `RESULT pass=<n> fail=<n> partial=<n> exit=<n> adapter="…" vk="…" vkapi=…`；`fail` 与 `partial` 都为 0 时退出码为 0。子测试的步骤与逐项判定见 [图形测试程序](../../../testing/board/graphics-probes/README.md)的 `vkinterop` 一节与其中的 `-ext d3d11`、`-ext d3d12`、`-ext vk` 三节。

结果行的规则：

- 属于"方向 × 对象或格式 × 句柄 × 同步"矩阵的子测试，在 `TEST` 行之后另写一行 `CELL <方向> <对象> <句柄> <同步> PASS|FAIL|SKIP|PARTIAL reason=<原因>`（原因为空时写 `-`）。方向是 `d3d11_to_vk`、`vk_to_d3d11`、`d3d11_vk`（双向交接）、`d3d12_to_vk`、`vk_to_d3d12`、`d3d12_vk`、`vk_to_vk`、`to_vk`（导入方向的反向用例）、`vk_local`（本进程内的 Vulkan 对象）、`query`（只核查询）；同步是 `none`、`keyed_mutex`、`keyed_mutex_timeout`、`keyed_mutex_two_queues`、`keyed_mutex_all_or_none`、`keyed_mutex_holder_exit`、`timeline`、`fence`、`binary`、`mixed`（信号量、栅栏与内存各一）。只记录的事实项（`km_fact` 一类）不写 `CELL` 行。
- `SKIP` 只用于"按规范条款不报告、且已核过查询确实不报"的格子，行内写 `query=<核过的查询>`：设备扩展表里没有该扩展（`query=device_extension_not_reported`）、Vulkan 的格式与外部内存查询不报（`query=format_query_supported=0`，前一行明细写出 `externalMemoryFeatures`）、深度格式不报 `D3D11_TEXTURE` 导入（`query=vk_d3d11_texture_importable=0`）。
- 其余跳过（D3D11 建不起共享纹理、D3D11 不报 `SHAREABLE`、没有共享设备）记 `PARTIAL reason=<原因>`：一组里有子项这样跳过时整项同样记 `PARTIAL`。`PARTIAL` 单独计数，不计入 `pass`。
- 每个导出用例写入之后、交给对方之前先在 Vulkan 一侧读回：图像以 `GENERAL` 从外部队列族获取、读出比对、再释放回外部队列族，缓冲直接读回。结果行 `vk_self=match`，或 `vk_self=mismatch row=<行> byte=<行内字节> got=0x.. want=0x..`（缓冲按一行计，`byte` 是偏移）。`vk_self` 不一致时这一格记 `FAIL`，原因写 `Vulkan side`，不再交对方。对方读回的结果写 `d3d_readback=match|mismatch …`；Vulkan 之间写 `peer_readback=`（子进程的读回由退出码带回）。
- 探针不替驱动补位：不调 `SetHandleInformation`，子进程继承句柄完全依赖驱动按 `VkExportMemoryWin32HandleInfoKHR`、`VkExportSemaphoreWin32HandleInfoKHR`、`VkExportFenceWin32HandleInfoKHR` 的 `pAttributes->bInheritHandle` 交出的句柄；缓冲导出另写一行 `handle_inherit=<0|1> want_inherit=<0|1>`。不对两种不透明句柄调 `vkGetMemoryWin32HandlePropertiesKHR`（规范不许，VUID-vkGetMemoryWin32HandlePropertiesKHR-handleType-00666），这两种导入只按资源自身的内存类型位选类型。
- 探针自己的行全部写标准输出，每次写完即刷新；驱动的 `MESA:` 行写标准错误。开发板上运行时把标准错误另存一个文件（例如 `vkinterop.exe -ext all 1> probe.txt 2> driver.txt`），探针行不会被驱动行插断。
- 看门狗：不带 `-ext` 时缺省 60000 ms；带 `-ext` 而不给 `-t` 时缺省 300000 ms。两个矩阵共有十几次子进程，每个子进程各自建设备，失败时各等到 15 s，一组的耗时可能超过 60 s。看门狗到时退出码为 5。

本模块的判据取其中这些项：

| 组 | 子测试 | 判据 |
|---|---|---|
| `d3d11` | `kmt_import` | 全局句柄按 `D3D11_TEXTURE_KMT_BIT` 导入成功，两个方向逐字节一致 |
| `d3d11` | `fmt_*` | 各格式按 NT 句柄导入成功并逐字节一致；D3D 用户态驱动无法创建的格式记 `PARTIAL reason=d3d11_create_rejected`（没有判出结果）；`fmt_d16_unorm`、`fmt_d32_float` 缺省不在 D3D11 一侧建（D3D11.1 不许共享深度模板纹理），只核 Vulkan 对该格式不报 `D3D11_TEXTURE` 导入（`vk_d3d11_texture_importable=0`），记 `SKIP reason=d3d11_depth_stencil_not_shareable query=vk_d3d11_texture_importable=0`，报告了导入时记 `FAIL`；带 `-depth-share` 时照旧建（各用独立设备），明细行另写 `isolated_device_removed_reason`，D3D 用户态驱动交 `E_OUTOFMEMORY` 时期望 `create_hr=0x8007000e`、`isolated_device_removed_reason=0x00000000`；`fmt_r8g8b8a8_mips7` 的 `tiling=optimal` 一行 `vkAllocateMemory=VK_SUCCESS` 且 `match=1`（不靠换线性重试） |
| `d3d11` | `optimal_import` | 专用分配按 `OPTIMAL` 导入成功（应用照内存要求填的 `allocationSize` 大于共享分配也不拒），两个方向逐字节一致 |
| `d3d11` | `bc_optimal_import` | D3D11 建 `BC1_UNORM` 与 `BC7_UNORM` 各一张 64x64、单级、带 `SHARED_NTHANDLE` 的纹理，写入由块序号计算的块数据；Vulkan 以 `OPTIMAL` 与 `BC1_RGBA_UNORM_BLOCK`、`BC7_UNORM_BLOCK` 按 `D3D11_TEXTURE_BIT` 导入，拷进缓冲后两种格式都逐字节一致（`item=… result=1`）。Vulkan 的查询对该格式的 `OPTIMAL` 采样、拷贝或导入不报时这一种格式按规范跳过（`result=-1`），明细行写格式特性与外部内存特性的查询结果。D3D 用户态驱动对该格式不报 `D3D11_FORMAT_SUPPORT2_SHAREABLE`（0x400）、运行时因此拒绝建共享纹理时，这一种格式没有判出结果（`result=-2`，`detail=… d3d11_format_not_shareable`；开发板实测 BC7 只报 `TILED` 0x200），整项记 `PARTIAL`。两种都按 Vulkan 的查询跳过记 `SKIP`。报告 `SHAREABLE` 却建不起带共享标志的 BC 纹理时记 `FAIL`，明细行写 `create_hr` 与 `format_support2`（`D3D11_FEATURE_FORMAT_SUPPORT2` 的查询结果，看 `SHAREABLE` 位） |
| `d3d11` | `vk_export_image_to_d3d11` | 本驱动建 `R8G8B8A8_UNORM` 64x64、`OPTIMAL`、用途 `TRANSFER_DST \| SAMPLED` 的可导出图像（专用分配、`OPAQUE_WIN32`），写入已知数据后先在 Vulkan 一侧读回（`vk_self=match`），再导出；D3D11 按 `OpenSharedResource1` 打开，`GetDesc … match=1`（64x64、单级、单层、格式 28、单采样），拷进 staging 逐字节一致（`d3d_readback=match`）。明细行写运行时私有数据的双字原文 `rt_bytes=280 dwords=…` |
| `d3d11` | `keyed_mutex_nt` | Vulkan 以取键 1、超时 5000 ms、释放键 2 的一次提交交接，两个方向逐字节一致 |
| `d3d11` | `keyed_mutex_timeout` | D3D11 持有键 0 时 Vulkan 以 100 ms 超时取得键 0，`vkQueueSubmit` 返回 `VK_ERROR_UNKNOWN`（`vkQueueSubmit` 的成功码只有 `VK_SUCCESS`，取得超时没有专门的返回码，驱动取 `VK_ERROR_UNKNOWN` 并写原因行 [参考: ext-src/vulkan-docs/xml/vk.xml 的 `vkQueueSubmit`]）；之后 D3D11 一侧仍能取得原键（`d3d_reacq=0x00000000`）；Vulkan 再以取得键 0、释放键 0 提交一次成功（`vk_submit_after=VK_SUCCESS vk_wait_after=VK_SUCCESS`），D3D11 随后取得键 0（`d3d_acq_after=0x00000000`），证明超时的那次没有留下持有。开始前 `device_lost_before=0`（见同步矩阵表下的说明） |
| `d3d11` | `keyed_mutex_kmt` | 按全局共享句柄（`D3D11_TEXTURE_KMT_BIT`）导入带键控互斥的纹理，与 `keyed_mutex_nt` 同样交接，两个方向逐字节一致（互斥与同步对象由 kmod 按运行时私有数据里的两个全局句柄打开） |
| `d3d11` | `km_fact`、`km_fact2`、`km_kmt_fact` | 只记录：两级私有数据、两个句柄、CPU 等待与信号、私有数据与差异双字的打开返回码 |
| `d3d11` | `km_abandon_fact` | 只记录，不判定（`INFO` 行，恒记 `PASS`）：持有方遗弃之前同步对象已被推高时，遗弃之后取得交回的 `FenceValue`。D3D11 子进程按键 0 取放 3 轮，父进程经 D3DKMT 按 NT 句柄打开资源，取得一次读出遗弃之前的值（`fence_before`，按原值释放）；子进程取得键 0 后不释放、直接结束进程；父进程按键 0 取得（`abandon_acq_nt`、`abandon_fence`），按与驱动相同的做法把同步对象信号到交回值加一（CPU 信号，`sig_cpu_nt`）、按这个值释放（`abandon_rel_fence`、`abandon_rel_nt`），再取放第二轮（`again_acq_nt`、`again_fence`、`again_rel_nt`）。遗弃之后第一个句柄取得、尚未释放时，按同一 NT 句柄另开第二个句柄按键 0 取得（`abandon_second_acq_nt`），取得时按交回值释放（`abandon_second_rel_nt`）。电脑上按同一组步骤直接调 D3DKMT 实测（NVIDIA 硬件适配器）：对应 `abandon_acq_nt`、`again_acq_nt`、`abandon_second_acq_nt` 的三次取得都回 `0x00000080`，对应 `abandon_fence`、`again_fence` 的交回值都是 0（遗弃之后键控互斥不再互斥，交回值不是同步对象的当前值，见 [platform.md](platform.md#取得与释放的返回状态)）；开发板上原有字段的期望同前一次的读数（`fence_before=3`、`abandon_acq_nt=0x00000080`、`abandon_fence=0`、`sig_cpu_nt=0xc000000d`、`again_acq_nt=0x00000080`），新字段记录读数 |
| `d3d12` | `d3d12_heap` | 按 `D3D12_HEAP_BIT` 导入共享堆，在偏移 0 放置等长缓冲并逐字节一致 |
| `d3d12` | `d3d12_tex` | 按 `D3D12_RESOURCE_BIT` 导入两张纹理，逐像素一致；明细行记录描述块 |
| `d3d12` | `d3d12_fence` | 两个方向各三步：D3D12 信号 3、Vulkan 等 3；Vulkan CPU 信号 5、D3D12 读完成值；Vulkan 队列信号 7、D3D12 等 7 |
| `d3d12` | `vk_export_to_d3d12` | `TEST vk_export_to_d3d12 PASS`：本驱动导出的 `OPAQUE_WIN32` 内存含 `D12S` 描述块（`desc_flags=0x1`，堆 `0x26` 加覆盖整个堆的缓冲）与 280 字节运行时私有数据（`rt_priv_bytes=280`），D3D12 按 `ID3D12Heap` 打开（`open_heap_hr=0x00000000`），打开后在偏移 0 放置缓冲（`CreatePlacedResource` 成功）并读回与 Vulkan 写入的内容逐字节一致（Vulkan 一侧先自读 `vk_self=match`，D3D12 读回 `d3d_readback=match`）；D3D12 用户态驱动日志没有 `pfnOpenHeapAndResource: opened heap rejected:` 行 |
| `d3d12` | `vk_export_image_to_d3d12` | 本驱动建 `BC1_RGBA_UNORM_BLOCK` 与 `R8G8B8A8_SRGB` 各一张 64x64、`OPTIMAL`、用途 `TRANSFER_DST \| SAMPLED` 的可导出图像（专用分配、`OPAQUE_WIN32`），写入已知数据后导出。两种格式各三处都对上才记 `PASS`：描述块 `desc … resource_flags=0x10 … match=1`（格式 71 与 29、64x64、单级、二维纹理）；D3D12 按 `ID3D12Resource` 打开后 `GetDesc … usage_flags=0x0 … match=1`（`Flags` 只核与用途有关的四位 `ALLOW_RENDER_TARGET \| ALLOW_DEPTH_STENCIL \| ALLOW_UNORDERED_ACCESS \| DENY_SHADER_RESOURCE`，即 `usage_mask=0xf`；运行时另加的无关位，例如 `ALLOW_SIMULTANEOUS_ACCESS` `0x20`，不计入，`flags=` 照打全字）；Vulkan 一侧写入后先自读一致（`vk_self=match`）；D3D12 拷进回读缓冲逐字节一致（`d3d_readback=match`）。Vulkan 的查询对一种格式不报 `OPTIMAL` 采样、写入或导出时这一种格式跳过，另一种通过即整项 `PASS`；两种都跳过记 `SKIP reason=vulkan_format_unsupported query=format_query_supported=0` |
| `d3d12` | `d3d12_heap`、`d3d12_tex`、`vk_export_to_d3d12`、`vk_export_image_to_d3d12` 的 `rt_bytes` 行 | 只记录：运行时私有数据按双字原文打出，D3D12 自建的与本驱动写的逐双字比对（`pan_wddm_rt_priv_pack` 的取值按此核实） |
| `d3d12` | `fence_kmt_fact` | 只记录：D3D12 栅栏按两种 `NoGPUAccess` 打开的返回码 |
| `vk` | `vk_mem_nt`、`vk_mem_kmt`、`vk_mem_name` | 父进程导出并写入，先自读一致（`vk_self=match`），子进程导入并逐字节一致、退出码 0（`peer_readback=match`）；`vk_mem_nt` 的导出带 `bInheritHandle=TRUE`，`handle_inherit=1 want_inherit=1`，子进程只靠驱动交出的可继承句柄导入 |
| `vk` | `vk_timeline` | 父进程 GPU 信号 4，子进程等 4 再 CPU 信号 6，父进程等 6 |
| `vk` | `vk_fence` | 父进程导出并发信号；子进程用不带导出信息建的栅栏永久导入（`child_import=VK_SUCCESS`），等待与复位后退出；父进程读到 `VK_NOT_READY` |


外部内存矩阵另有下列格子（子测试名以 `x_` 开头）。每格的每种形状各写一行 `item=<形状> result=<1|0|-1>`；Vulkan 导出的形状先写查询行（`externalMemoryFeatures` 须含 `EXPORTABLE`）、导出行（`step=… result=…`）、`vk_self=` 行，再写对方的打开与 `d3d_readback=` 或 `peer_readback=` 行。查询回 `VK_ERROR_FORMAT_NOT_SUPPORTED` 的形状按规范不报告跳过（`result=-1`），全部形状都这样跳过时整格记 `SKIP query=format_query_supported=0`；查询成功却不报 `EXPORTABLE` 记 `FAIL`（驱动对两种不透明句柄按整块内存报可导出，与格式无关）。期望值按规范与驱动的设计写：

| 组 | 子测试 | 用例 | 期望 |
|---|---|---|---|
| `d3d12` | `x_d3d12_rgba8` | `R8G8B8A8_UNORM` 64x64 专用导出，D3D12 按 `ID3D12Resource` 打开、`GetDesc … match=1`、读回 | `PASS` |
| `d3d12` | `x_d3d12_small_formats` | `R8_UNORM`、`R8G8_UNORM`、`R16G16_SFLOAT` 可导出的 `OPTIMAL` 图像；描述块行写 `modifier=` 与 `shareable=`，带资源且修饰符在三种可共享布局（线性 `0x0`、16×16 交错 `0x0810000000000001`、AFBC `0x0800000000000051`）之内 | `PASS` |
| `d3d12` | `x_d3d12_interleaved` | `R8G8B8A8_UNORM` 带 `STORAGE` 用途（AFBC 不收存储用途，修饰符落到 16×16 交错） | `PASS`，`modifier=0x0810000000000001` |
| `d3d12` | `x_d3d12_mips_layers` | 256x256 七级 mip；64x64 四层阵列；逐级逐层读回（子资源号 = 级 + 层 × 级数） | `PASS`；两项各一行 `desc …`，`r8g8b8a8_256_mips7` 为 `align=0`，`r8g8b8a8_64_layers4` 为 `align=4096`；输出没有 `footprints invalid` |
| `d3d12` | `x_d3d12_color_attachment` | 64x64、用途带 `COLOR_ATTACHMENT \| SAMPLED` | `PASS`（D3D12 按资源块的对齐打开带渲染目标的小纹理） |
| `d3d12` | `x_d3d12_host_visible` | 导出到带 `HOST_VISIBLE` 的内存类型 | `PASS`：UMA 适配器上 `D3D12_TEXTURE_LAYOUT_UNKNOWN` 的纹理可以放在 CPU 可访问的堆上 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/default-texture-mapping.md:20-38]；D3D12 自己不能建 CPU 可访问的共享堆 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/shared-heaps.md:29]，打开别处导出的这种分配是否受同一限制没有文档 `[推断]` |
| `d3d12` | `x_d3d12_kmt` | 不运行 | `SKIP reason=d3d12_open_shared_handle_takes_nt_handles_only`：`OpenSharedHandle` 的参数是 "The handle that was output by the call to ID3D12Device::CreateSharedHandle" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device-opensharedhandle.md:57-62] |
| `d3d12` | `x_d3d12_heap_image` | D3D12 建共享默认堆并按 Vulkan 线性图像的行距写入图样，Vulkan 以 `D3D12_HEAP` 导入、在偏移 0 绑定线性图像读回 | `PASS` |
| `d3d12` | `x_d3d12_committed_buffer` | D3D12 共享提交缓冲按 `D3D12_RESOURCE` 导入；`requiresDedicatedAllocation=1`，专用导入后读回 | `PASS` |
| `d3d12` | `x_d3d12_memory_type_bits` | 导入 D3D12 默认堆后 `memoryTypeBits` 不含 `HOST_VISIBLE` 的类型；上传堆一半：D3D12 不许建 CPU 可访问的共享堆（shared-heaps.md:29），`shared_create_hr` 写进明细行；运行时若建出，则核类型位含 `HOST_VISIBLE` | `PASS` |
| `d3d12` | `x_d3d11on12_texture` | `D3D11On12CreateDevice` 建在本组的 D3D12 设备与队列上，建 `SHARED_NTHANDLE` 纹理写入图样，Vulkan 以 `D3D11_TEXTURE_BIT` 导入读回 | `PASS` |
| `d3d12` | `x_d3d12_by_name` | Vulkan 带名字导出缓冲内存，D3D12 `OpenSharedHandleByName` 后按 `ID3D12Heap` 打开、放置缓冲读回 | `PASS` |
| `d3d12` | `x_d3d12_over_4gib` | 4 GiB + 64 KiB 的非专用导出，偏移 4 GiB 处绑 64 KiB 缓冲写入并自读；D3D12 按 `ID3D12Heap` 打开，`heap_size` 不小于分配，在同一偏移放置缓冲读回 | `PASS`；设备本地堆小于分配或分配回内存不足时 `SKIP reason=insufficient_memory query=heap_size=<字节>` |
| `d3d12` | `x_import_reverse` | 非法句柄、D3D12 只放缓冲的共享堆的句柄按 `D3D12_RESOURCE` 导入、关闭后的句柄 | 非法句柄与关闭后的句柄回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`（`invalid_handle=`、`closed_handle=`），三次导入之后 Vulkan 设备没有丢失（`device_lost_after=0`）、`d3d12_removed=0x00000000`。堆句柄按资源类型导入的一次只记录：明细行写 `type_mismatch=<结果>`、`type_mismatch_props=<结果>` 与 `type_mismatch_props_bits=`，导入成功时另写 `type_mismatch_app_allocationSize=` 与 `type_mismatch_memoryTypeBits=`。`type_mismatch_props=` 是导入前 `vkGetMemoryWin32HandlePropertiesKHR` 的结果，`type_mismatch_props_bits=` 是该查询报的原始 `memoryTypeBits`（查询失败时写 `n/a`）。`type_mismatch_memoryTypeBits=` 是可选的内存类型位：查询成功时为缓冲的 `memoryTypeBits` 与原始位相与的结果，查询失败时为缓冲自身的位；相与为 0 时探针仍按缓冲的位选内存类型，该字段照实写 0。`type_mismatch_app_allocationSize=` 是探针在 `VkMemoryAllocateInfo::allocationSize` 中填的值（缓冲的 `VkMemoryRequirements::size`），不是导入得到的大小：按 `D3D12_RESOURCE` 导入时实现忽略 `allocationSize`，改向系统查询分配的大小（"allocationSize is ignored. The implementation must: query the size of these allocations from the OS." [参考: ext-src/vulkan-docs/chapters/memory.adoc:1417-1422]）。依据：句柄与 `handleType` 相符是应用的有效用法（`VUID-VkImportMemoryWin32HandleInfoKHR-handleType-00661` [参考: ext-src/vulkan-docs/chapters/memory.adoc:2544-2546]），实现只须保证导入的内存不会导致程序终止、设备丢失、队列停顿或损坏其它资源，做不到时才回 `VK_ERROR_INVALID_EXTERNAL_HANDLE` [参考: ext-src/vulkan-docs/chapters/memory.adoc:1470-1481]。这种堆的描述块带覆盖整个堆的缓冲资源，按资源导入得到的是整堆的缓冲内存，大小取共享分配、描述块同样逐字段核对（[design.md](design.md#导入的来源判定)），导入成功同样合规 |
| `d3d11` | `x_d3d11_mips_layers` | 同 `x_d3d12_mips_layers`，D3D11 `OpenSharedResource1` 打开，经 staging 逐子资源读回 | `PASS` |
| `d3d11` | `x_d3d11_host_visible` | 同 `x_d3d12_host_visible`，D3D11 打开读回 | `PASS` |
| `d3d11` | `x_d3d11_kmt` | `OPAQUE_WIN32_KMT` 导出，D3D11 `OpenSharedResource` 读回 | `PASS` |
| `d3d11` | `x_d3d11_by_name` | 带名字导出的图像，D3D11 `OpenSharedResourceByName` 读回 | `PASS` |
| `d3d11` | `x_d3d11_msrtss` | 带 `MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED` 建图标志查 `D3D11_TEXTURE_BIT` | 查询不报告 `IMPORTABLE`：`SKIP reason=msrtss_d3d11_texture_not_importable query=result=…,externalMemoryFeatures=0x…`；报告了记 `FAIL`；设备不报该扩展时 `SKIP reason=no_extension` |
| `vk` | `x_vk_depth_planar` | `D32_SFLOAT`、`D24_UNORM_S8_UINT`、`G8_B8R8_2PLANE_420_UNORM` 专用导出（D24 深度只比低 24 位），子进程按同一形状建图导入读回 | `PASS`（描述块退回只有堆，`has_resource=0`） |
| `vk` | `x_vk_images` | `OPTIMAL`（AFBC）、带存储用途（16×16 交错）、`LINEAR` 各一张，子进程导入读回 | `PASS` |

- 子进程以 `-vkchild vk_img_<下标> <句柄>` 启动，按探针内同一张形状表建图像；父进程导出时 `bInheritHandle=TRUE`，句柄经 `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 交给子进程。
- 导出图像的用途都带 `TRANSFER_SRC`（交出之前的自读）；传输用途不换算成 D3D 的资源标志。

同步矩阵另有下列格子（子测试名以 `s_` 开头）。期望值按规范与驱动的设计写：已排队的信号值记在每个同步对象上；导出时 `bInheritHandle` 生效；带名字导出失败即建对象失败；键控互斥一次提交全成或全不成，取得超时回 `VK_ERROR_UNKNOWN`；释放与取得不在同一条队列时，释放排在取得那次提交的命令之后；持有方退出后按"已取得"处理。

| 组 | 子测试 | 用例 | 期望 |
|---|---|---|---|
| `vk` | `s_timeline_40` | 本进程 40 个可导出的时间线。先提交一段只占住 GPU 的命令（64 MiB 缓冲连续填写 16 遍），其后逐个排"GPU 信号 4"，每排一个即由主机发 2；等全部到 4。再逐个主机发 5、GPU 信号 6，等全部到 6 并核计数值 | `PASS`，明细行 `host_signal_below_queued=40 gpu_done_before_host=0`；驱动日志没有 `0xC000000D` 的信号拒绝行。主机发 2 时排着 4，符合规范对主机信号的两条要求：大于当前值、小于任何待执行的信号值 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4822-4827]。占住 GPU 的命令先于主机信号执行完时，该对象没有走到"主机值小于排队值"的情形，整项记 `PARTIAL reason=gpu_finished_before_host_signal` |
| `vk` | `s_host_vs_queue` | 时间线由主机置 141；队列在占住 GPU 的命令之后排"发 274"；主机读到 141 后发 228 | `PASS`：主机的 228 成功，等 274 被满足，最终计数值不小于 274。读到的不是 141 时记 `PARTIAL`（同上） |
| `d3d12` | `s_d3d12_fence_xproc` | D3D12 子进程建共享栅栏交出 NT 句柄，父进程以 `D3D12_FENCE` 导入时间线：子进程 CPU 信号 3、父进程等 3；父进程 GPU 信号 5、子进程等 5；子进程队列信号 7、父进程等 7 | `PASS` |
| `d3d11` | `s_d3d11_fence` | `ID3D11Device5::CreateFence(D3D11_FENCE_FLAG_SHARED)` 导出 NT 句柄，Vulkan 以 `D3D12_FENCE` 导入（规范：该句柄类型也指 "ID3D11Device5::CreateFence referring to a Direct3D 11 fence" [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:1626-1629]）；D3D11 上下文信号 3、Vulkan 等 3；Vulkan CPU 信号 5、D3D11 读完成值；Vulkan 队列信号 7、D3D11 等 7 | `PASS`；D3D11 一侧无法创建共享栅栏时 `SKIP reason=d3d11_shared_fence_unavailable query=qi_device5=… create_fence_hr=… share_hr=…` |
| `vk` | `s_fence_kmt_name` | `VkFence` 两项：`OPAQUE_WIN32_KMT` 导出、子进程按全局句柄导入；`OPAQUE_WIN32` 按名字导出、子进程按名字导入。两项都由子进程等待、复位，父进程读到 `VK_NOT_READY` | 按名字一项 `PASS`；KMT 一项先查 `vkGetPhysicalDeviceExternalFenceProperties`，报可导出时照做，报 0 时这一项按规范不报告跳过（`result=-1`，"externalFenceFeatures will be zero" [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:1946-1947]）。驱动的设计是栅栏不提供 KMT 句柄（[design.md](design.md)"设计选择"），整项 `PASS` |
| `vk` | `s_sem_name` | 时间线按名字导出，子进程按同一名字导入、等 4、发 6，父进程等 6 | `PASS` |
| `vk` | `s_inherit` | 正向取 `vk_mem_nt`、`vk_timeline`、`vk_fence` 三项的结果（`bInheritHandle = TRUE` 导出，子进程只靠继承的句柄值导入，各有 `handle_inherit=1 want_inherit=1` 一行）；反向在本进程对内存、信号量、栅栏各以 `bInheritHandle = FALSE` 导出一次，核句柄的继承位 | `PASS`：三项正向都通过，反向三个继承位都是 0 |
| `vk` | `s_name_collision` | 同一名字导出两个时间线 | 第一次成功；第二次 `vkCreateSemaphore` 回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`（`vkCreateSemaphore` 的错误码只有两种内存不足 [参考: ext-src/vulkan-docs/xml/vk.xml 的 `vkCreateSemaphore`]） |
| `d3d11` | `s_km_xproc` | D3D11 子进程建带键控互斥的 NT 纹理，取 0 写图样 A 放 1；父进程以子进程交出的句柄按 `D3D11_TEXTURE` 导入，取 1 读 A、写 B、放 2；子进程取 2 读回 B | `PASS`（`peer_readback=match`） |
| `d3d11` | `s_km_two_queues` | 取得与命令在队列 0 的一次提交，释放在第二条队列上另一次不带命令的提交，探针不另加信号量；D3D11 随后取释放键读回 | `PASS`。设备只报一条可用队列时 `SKIP reason=single_queue query=second_queue=none,queue_families=… family<n>_queue_count=…`：第二条队列取同一族的第 1 条，或另一个带图形、计算或传输能力的族（视频队列族要另开视频扩展，不用）。本驱动的 GPU 队列族报 1 条队列，开发板上预期为 `SKIP` |
| `d3d11` | `s_km_all_or_none` | D3D11 持有键 0；一次 `vkQueueSubmit` 交三项：第 1 项给时间线发 1，第 2 项以 100 ms 取得键 0，第 3 项为空 | 提交回 `VK_ERROR_UNKNOWN`；时间线等 1 回 `VK_TIMEOUT`、计数值为 0（第 1 项没有生效）；之后 D3D11 能取回键 0，Vulkan 一次正常的取放成功。规范对 `vkQueueSubmit` 失败的要求是 pSubmits 引用的信号量 "unaffected by the call or its failure" [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2405-2410]，原句针对两种内存不足，驱动对取得失败按同一要求做。开始前 `device_lost_before=0` |
| `d3d11` | `s_km_holder_exit` | D3D11 子进程取得键 0，父进程导入后子进程不释放、直接结束进程；父进程以取 0 放 0 提交两次（`after_holder_exit`、`second_acquire`，超时 2000 ms），再用本进程的 D3D11 设备按同一 NT 句柄打开纹理，对键 0 `AcquireSync` 与 `ReleaseSync` 各一次 | 与 D3D11 运行时在同一情形下一致：两次提交都回 `VK_ERROR_UNKNOWN`（`vk_submit`、`vk_submit_again`，`expected=VK_ERROR_UNKNOWN`），之后 `device_lost_after=0`；遗弃之后每一次取得都回遗弃状态，驱动每一次都按取得失败拒绝。`d3d11_acq_hr`、`d3d11_rel_hr` 只记录，电脑上按同一情形直接调 D3D11 实测为 `0x00000080`、`0x887a0001`。电脑上的 NVIDIA Vulkan 驱动运行 `-ext d3d11` 时停在更早的 `s_km_two_queues`，本项只在开发板上判。驱动日志：kmod 与 PanVK 的遗弃原因行各 1 行（只写第一次），没有 `acquired with status 0x00000080` 与 `released with status 0x00000080`。开始前 `device_lost_before=0` |
| `vk` | `s_binary_query` | 查二值信号量的 `OPAQUE_WIN32` 外部属性 | 查询为 0：`SKIP reason=binary_semaphore_win32_not_reported query=externalSemaphoreFeatures=0x0`（驱动只给时间线挂 Win32 句柄）；报告了能力记 `FAIL` |

- 由 D3D 一侧建对象的子进程（`s_km_xproc`、`s_km_holder_exit`、`s_d3d12_fence_xproc`）以 `-vkchild <子测试名> <映射句柄>` 启动，不建 Vulkan 设备。父子之间经一块按可继承建的共享内存通信（探针自己的对象，经 `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 交给子进程）：子进程写下被测对象的 NT 句柄值与进度，父进程用 `DuplicateHandle` 把句柄从子进程复制过来。被测对象的句柄不经继承。
- 按名字交接的同步对象名是 `Local\vkinterop-<种类>-<父进程号>`（种类 `sem`、`fence`、`dup`）。父进程按名字导出后仍调一次 `vkGet…Win32HandleKHR`：规范把名字关联到从该对象导出的 NT 句柄所指的同步原语。
- `s_km_all_or_none`、`s_km_holder_exit`（提交被拒时）与 `keyed_mutex_timeout` 之后不拆除设备，原因见 `keyed_mutex_timeout` 一行；这几项排在 `d3d11` 组最后。
- `s_km_holder_exit`、`s_km_all_or_none`、`keyed_mutex_timeout` 三项在同一个 `VkDevice` 上依次运行。每项开始前以 `vkQueueWaitIdle` 核一次设备是否已丢失：设备丢失时它也在有限时间内返回，且只回 `VK_SUCCESS` 或 `VK_ERROR_DEVICE_LOST` [参考: ext-src/vulkan-docs/chapters/devsandqueues.adoc:3496-3504]。明细行写 `device_lost_before=0|1`。为 1 时这一项不运行，记 `FAIL reason=device_lost_by_earlier_item`，失败归前面使设备丢失的那一项；期望值不变，三项都要 `device_lost_before=0` 才各自判出结果。

- 设备没有相应扩展时子测试记 `SKIP reason=no_extension query=device_extension_not_reported`。
- 探针的 `-h` 写明全程离屏、不开窗口。
- `vk_export_image_to_d3d12` 的两个期望值按导出的换算表计算，探针内另写一份同样的表：
  - 描述块的资源标志是 D3D12 DDI 的位值（`D3D12DDI_RESOURCE_FLAGS_0003`）。用途 `SAMPLED` 换成 `SHADER_RESOURCE` `0x10`，传输用途不换算，期望值是 `0x10`。驱动为内部拷贝给这种图像补的颜色附件与存储用途不计入；若按补过的用途换算，BC1 图像（不用 AFBC，补上存储用途）会是 `0x91`，sRGB 图像（用 AFBC，不补存储用途）会是 `0x11` [SDK: WDK 28000 um/d3d12umddi.h:378-398]。
  - `GetDesc` 返回的是 D3D12 API 的位值（`D3D12_RESOURCE_FLAGS`），与 DDI 位值不同：API 用 `DENY_SHADER_RESOURCE` `0x8` 表示不可采样，可采样时不置位；DDI 的 `0x10` 在 API 里是 `ALLOW_CROSS_ADAPTER`。因此可采样、不可渲染、不可存储的纹理期望 `0x0` [SDK: um/d3d12.h:3117-3127]。运行时在两种位值之间按位名换算，这一点没有文档 `[推断]`。
  - 专用于二维纹理的导出分配，运行时私有数据的资源块不带"按堆打开"标志，运行时打开成 `ID3D12Resource`，`GetDesc` 的格式、宽高与资源标志取自资源块（[design.md](design.md#d3d12-怎样打开导出的分配)）。打开失败时，明细行写 `open_resource_hr`、`open_unknown_hr` 与 `opened_as=heap|other|none`，这一项记 `FAIL`。
- 图像在 D3D 与 Vulkan 之间交接时，探针按外部队列族所有权转移的规定写屏障：
  - 与其它 API 共用的资源要显式做所有权转移，与 `VkSharingMode` 无关；`VK_QUEUE_FAMILY_EXTERNAL` 代表同一物理设备、同一驱动版本上本实例以外的队列 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:8051-8065]。
  - Vulkan 读 D3D 写入的图像之前（`kmt_import`、`fmt_*`、`optimal_import`、`bc_optimal_import`、`keyed_mutex_nt`、`keyed_mutex_kmt`、`d3d12_tex`），以 `GENERAL` 从 `VK_QUEUE_FAMILY_EXTERNAL` 获取所有权，不从 `UNDEFINED` 转换：`oldLayout` 为 `UNDEFINED` 的转换允许驱动丢弃内容 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:216-221]，合规的驱动这样做时探针会把正确的导入判成不一致。
  - Vulkan 写完、交给 D3D 读之前（`kmt_import`、`optimal_import`、`keyed_mutex_nt`、`keyed_mutex_kmt` 的第二个方向，`vk_export_image_to_d3d12`），以 `GENERAL` 释放给 `VK_QUEUE_FAMILY_EXTERNAL`。
  - 基础组（`vkinterop` 不带 `-ext`）同样做：每次 Vulkan 读或写导入的图像之前以 `GENERAL` 从 `VK_QUEUE_FAMILY_EXTERNAL` 获取，访问之后以 `GENERAL` 释放回去；不再用 `PREINITIALIZED` 作第一次转换的旧布局（与外部队列族之间转移时规范不收这个布局）。
  - D3D11 纹理句柄导入的图像，与外部队列族之间转移时布局只能是 `GENERAL`（获取另允许 `UNDEFINED`）[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:7764-7778]。D3D12 资源句柄与本驱动导出的 `OPAQUE_WIN32` 图像规范没有专门的规定，D3D12 一侧以 `COMMON` 状态交接，按同一布局 `GENERAL` 处理 `[推断]`。

## 电脑上的核实：资源块的对齐

`GetCopyableFootprints` 的结果与适配器无关，资源块 `Alignment` 的取法可以在电脑上用 WARP 核实（依据见 [platform.md](platform.md#getcopyablefootprints-对无效描述的回答)）。做法：建一个 WARP 设备（`IDXGIFactory4::EnumWarpAdapter` 的适配器交给 `D3D12CreateDevice`），对各描述调 `GetCopyableFootprints`（`FirstSubresource=0`，`NumSubresources` 为级数乘层数），写出总数。程序是临时程序，不在仓库里。

读数（电脑 Windows 11 IoT 企业版 LTSC 2024 10.0.26100，`D3D12Core.dll`、`d3d12.dll`、`d3d10warp.dll` 10.0.26100.9818；逐项表见 [platform.md](platform.md#4-kib-小资源对齐的条件)）：

- 256x256、7 级、`R8G8B8A8_UNORM`：`Alignment` 为 0 与 65536 时总数 359184，为 4096 时 `0xffffffffffffffff`。
- 64x64、4 层：`Alignment` 为 0 与 4096 时都是 65536。
- 128x128 单级（第 0 级正好 64 KiB）取 4096：65536；256x256 单级取 4096：`0xffffffffffffffff`。
- 对照：`SampleDesc.Count=0` 或 `Layout=ROW_MAJOR` 时总数为 `0xffffffffffffffff`。
- 描述无效时足迹、行数与行字节数组被整个填成 0xFF。

读法：资源块写 4096 而第 0 级超过 64 KiB 时描述无效，打开方拿 `UINT64_MAX` 建回读缓冲被拒绝（排障见 [troubleshooting.md](troubleshooting.md)）。按第 0 级大小取对齐时，开发板上期望 `x_d3d12_mips_layers` 的 `r8g8b8a8_256_mips7` `align=0`、`result=1`，`r8g8b8a8_64_layers4` 仍为 `align=4096`；`-umd12.txt` 没有 `Width=18446744073709551615` 与 `ByteSize=18446744073709551615`。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)，切片离屏运行，无人值守。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `hwsch-km` | 硬件调度打开时不报 `VK_KHR_win32_keyed_mutex`：开关 `HwSch` = 2、重启 GPU 设备之后，会话 0 运行一次 ARM64 的 `vkinterop -ext d3d11` | 前提：本次驱动加载的内核日志有 `hwsch: switch 1, os allows 1`，没有时切片判 `INVALID`、不运行探针。驱动写一行 `panvk: VK_KHR_win32_keyed_mutex not advertised: hardware scheduling is enabled on adapter <LUID>, …`；`init` 行 `keyed_mutex=0`，外部内存两项为 1；`keyed_mutex_nt`、`keyed_mutex_kmt`、`keyed_mutex_timeout` 都是 `SKIP reason=no_extension query=device_extension_not_reported`，带键控互斥的各项没有 `PASS`、`FAIL`、`PARTIAL`；没有提交路径的拒绝行；程序跑到 `RESULT` 行；内核日志干净 |

- 期望值取自 [design.md](design.md) 的"设计选择"与 [platform.md](platform.md) 的"硬件调度下的键控互斥"：硬件调度打开时，键控互斥的同步对象是旧式栅栏，排不进硬件队列，驱动在建物理设备时就不报这个扩展。其余各组项在硬件调度下的结果不归这一片判。
- 开关组末尾运行器恢复 `HwSch` 并再重启一次 GPU 设备，回到软件调度。缺省配置（软件调度）下键控互斥的交接由本文"探针 `vkinterop` 的扩展组"一节的各项判，不在判据文件里。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-DEV-W32X[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_keyed_mutex.c`、`mesa:src/panfrost/vulkan/panvk_keyed_mutex.h`、`mesa:src/panfrost/vulkan/vk_wddm_sync.c`、`mesa:src/panfrost/vulkan/vk_wddm_sync.h`、`mesa:src/panfrost/vulkan/panvk_wddm_sync_glue.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_keyed_mutex_status.h`、`mesa:src/panfrost/lib/kmod/pan_wddm_rt_priv.h`、`mesa:src/panfrost/lib/kmod/pan_wddm_rt_version.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_rt_version.h`、`mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panfrost` | `^meson test 退出码 0（` |
| `hwsch-km` | 切片 | `VK-DEV-W32X:hwsch-km` | — |

- `code` 取 [README.md](README.md)"代码位置"表里以本模块为主的源文件：键控互斥、WDDM 同步对象的时间线与栅栏类型、运行时私有数据与全局句柄的传输入口。表里其余各行（`panvk_ext_mem_win32.h`、`panvk_device_memory.c`、`panvk_image.c`、`csf/panvk_vX_gpu_queue.c`、`panvk_vX_physical_device.c`、`pan_wddm_kmod.c`、`pan_wddm_xport.h`、`pan_wddm_fence.c`、`vk_fence.c`、`vk_semaphore.c` 与探针 `vkinterop_ext.h`）同时装着显存、计算、设备与 kmod 后端的代码，写进来会让那些模块的改动把本模块的读数判旧，因此不写；判据文件的 `Paths` 另把切片用到的报扩展、硬件调度查询与探针的路径列进来。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panfrost` 套件，与上面"单测与覆盖"一节写的运行方式相同（表里的测试分属 `src/panfrost/vulkan/`、`src/panfrost/lib/kmod/` 等几处）；套件里别的单测失败时这一项同样不通过。

## 开发板验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-11-27 | 30.0.1127.640 | `vkinterop -ext vk`，ARM64 与 x64 | `RESULT pass=5 fail=0`；`vk_fence` `child_import=VK_SUCCESS wait=VK_SUCCESS reset=VK_SUCCESS`，父进程 `parent_status=VK_NOT_READY`；没有 `Assertion failed` | 通过 |
| 2026-11-27 | 30.0.1127.640 | `vkinterop -ext d3d11`，ARM64 与 x64 | `RESULT pass=17 fail=1`；`optimal_import`、`keyed_mutex_nt`、`keyed_mutex_timeout`、`kmt_import`、各 `fmt_*` 通过；`fmt_r8g8b8a8_mips7` 的 `tiling=optimal` 一行 `vkAllocateMemory=VK_SUCCESS match=1`；`fmt_d16_unorm`、`fmt_d32_float` 为 `SKIP reason=d3d11_create_rejected`（`create_hr=0x887a0005`）；`keyed_mutex_kmt` FAIL，原因行 `imported without a keyed mutex handle: D3D11_TEXTURE_KMT imports carry none` | 除 `keyed_mutex_kmt` 外通过 |
| 2026-11-27 | 30.0.1127.640 | `vkinterop -ext d3d12`，ARM64 与 x64，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` | `RESULT pass=4 fail=1`；`d3d12_heap`、`d3d12_tex`、`d3d12_fence`、`fence_kmt_fact` 通过；`vk_export_to_d3d12` 的打开 `open_nt=0x00000000`，私有数据 `alloc_flags=0x0 desc_flags=0x1`，随后 `open_heap_hr=0x80004002`、`TEST vk_export_to_d3d12 FAIL`；D3D12 用户态驱动日志没有 `opened heap rejected:` 行 | `vk_export_to_d3d12` 不通过，其余通过 |
| 2026-11-28 | 30.0.1128.908 | `vkinterop -ext d3d11`、`-ext d3d12`，ARM64 与 x64，缺省配置 | `vk_export_to_d3d12` PASS；`keyed_mutex_kmt` PASS（`vk_submit=VK_SUCCESS vk_wait=VK_SUCCESS d3d_acq2=0x00000000`，ARM64 两次、x64 一次）；`bc_optimal_import` 的 BC1 `result=1`；`vk_export_image_to_d3d11` PASS；ARM64 `keyed_mutex_kmt` 的同步跟踪 `wait_ms` 0、`failed` 0；没有设备移除行。`vk_export_image_to_d3d12` 的 BC1 打开正确（`shared layout match=yes`），D3D12 用户态驱动按块数解释足迹的物理尺寸、以行距不足跳过拷回 | 这四项通过；BC1 由 D3D12 读回的失败归 D3D12 纹理拷贝 |
| 2026-11-28 | 30.0.1128.908 | 同上，硬件调度打开（`HwSchEnabled=1`） | 扩展照报 `keyed_mutex=1`；`keyed_mutex_nt`、`keyed_mutex_kmt`、`keyed_mutex_timeout` 都 `vk_submit=VK_ERROR_UNKNOWN`，原因行 `keyed mutex sync object is a legacy fence; hardware queues accept monitored fences only`；`d3d12_fence`、`vk_timeline` PASS | 键控互斥在硬件调度下不可用；驱动据此在硬件调度打开时不报这个扩展，这一做法没有开发板读数 |
| 2026-11-28、2026-11-29 | 30.0.1128.2109、30.0.1129.20 | `vkinterop -ext d3d11`、`-ext d3d12`，ARM64 与 x64，两包读数相同 | BC1：`vk_export_image_to_d3d12 item=bc1_unorm` 的 `footprint rows=16 row_bytes=128 row_pitch=256 total=3968`、`d3d_readback=match`、`result=1`；`bc_optimal_import item=bc1_unorm vk_readback=match result=1`。多采样渲染到单采样：`x_d3d11_msrtss SKIP reason=msrtss_d3d11_texture_not_importable query=result=VK_ERROR_FORMAT_NOT_SUPPORTED,externalMemoryFeatures=0x0` | 两处通过。BC1 由 D3D12 读回一致：D3D12 纹理拷贝按纹素读足迹的物理宽高，块压缩纹理的拷回不被当作行距不足跳过。带 `MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED` 的 D3D 纹理句柄查询由判定入口 `panvk_ext_mem_win32_plan` 判为不支持；建多采样子图像失败时 `vkCreateImage` 销毁已建的图像并返回子图像的错误码 |
