# 磁盘着色器缓存的设计

本文件写 Windows 上缓存怎样存放与失效：缓存类型、目录、路径编码、索引文件、建议锁、分片上限、三处驱动的标识与打开时机、失败处理，以及各项的设计选择。职责与代码位置见 [README.md](README.md)，外部规则见 [platform.md](platform.md)。

## 缓存类型

Windows 上只实现数据库类型（`DISK_CACHE_DATABASE`），`disk_cache_create` 缺省选它。

- 当 `MESA_DISK_CACHE_SINGLE_FILE` 为真，或 `MESA_DISK_CACHE_MULTI_FILE` 被显式设为真时，仍用数据库类型，并写一行原因（变量名与取值）。多文件与单文件类型的函数在 Windows 上返回失败、空或什么都不做，`disk_cache.c` 不会以数据库类型调用它们。
- 当 `MESA_DISK_CACHE_COMBINE_RW_WITH_RO_FOZ` 为真时，该开关不生效，写一行原因：只读的 Fossilize 缓存是单文件类型，Windows 上没有这种类型。
- 数据库类型对操作系统的要求只有建目录、打开文件、建议锁、截断与删除；多文件类型另要按目录枚举淘汰，单文件类型没有大小上限。

## 目录

目录按以下次序取根，其下建 `mesa_shader_cache_db`（`cache_dir_name` 非空时用该名字）：

| 次序 | 根的来源 | 取法 |
|---|---|---|
| 1 | 环境变量 `MESA_SHADER_CACHE_DIR` | `GetEnvironmentVariableW` |
| 2 | 环境变量 `LOCALAPPDATA` | `GetEnvironmentVariableW` |
| 3 | 已知文件夹 `FOLDERID_LocalAppData` | `SHGetKnownFolderPath` |
| 4 | 已知文件夹 `FOLDERID_LocalAppDataLow` | `SHGetKnownFolderPath` |

- 当第 2、3 种根在逐级建目录或试开 `index` 时返回 `ERROR_ACCESS_DENIED` 时，换到第 4 种根再做一遍。低完整性进程写不了 `LocalAppData`，它的 `LocalAppDataLow` 仍可写。
- 当 `LOCALAPPDATA` 不存在时换到已知文件夹，不写原因：变量在某些进程里为空，不是配置错误。
- 当第 1 种根失败，或第 2、3 种根遇到其他 Win32 错误时，不换根，按不缓存处理并写一行原因：错误码说明原因不在权限，换根也不会成功。
- 目录逐级建：`CreateDirectoryW` 不建父目录，而 `MESA_SHADER_CACHE_DIR` 与 `LOCALAPPDATA` 的上级目录可能不存在。`ERROR_ALREADY_EXISTS` 按成功。
- 建好之后以读写方式（`OPEN_ALWAYS`）试开一次 `<目录>\index` 再关闭：目录存在但不可写时在这一步发现，早于建索引文件。
- 取不到已知文件夹路径时，`shell32.dll` 与 `ole32.dll` 按名字装载，不增加静态导入，见 [platform.md](platform.md) 的"驱动包隔离"。

## 路径编码

路径在 mesa 内部一律是 UTF-8。Windows 一层用 `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ...)` 换成 UTF-16，之后调用宽字符接口；环境变量用 `GetEnvironmentVariableW` 读。

当用户名含当前 ANSI 代码页以外的字符时，ANSI 接口无法表示这条路径，打开会失败 [推断]。因此缓存目录、索引文件与数据库文件都不经 `fopen`、`_open` 的窄字符版本。

## 索引文件

所有类型的缓存共用 `<目录>\index`。文件长度是 `sizeof(uint64_t) + 65536 × 32` = 2,097,160 字节：前 8 字节是缓存条目总长度，其后 65,536 个 32 字节的键。键的下标由键的前 4 字节取低 16 位。

- 打开用 `CreateFileW(..., GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_ALWAYS)`。
- 文件长度不是 2,097,160 字节时，先写满全 0 的这个长度，过长的文件截短。不用 `CreateFileMappingW` 扩展文件：扩展部分的内容不保证为 0，键的数组会读到垃圾。
- 之后 `CreateFileMappingW(..., PAGE_READWRITE, ...)` 与 `MapViewOfFile(FILE_MAP_WRITE, ...)`，成功后关闭文件与映射两个句柄，视图保持引用。拆缓存时 `UnmapViewOfFile`。

索引视图是所有进程共享的同一份文件，写入直接对映射地址进行；跨进程的可见性由文件映射本身保证，见 [platform.md](platform.md) 的"文件映射"。

## 建议锁

数据库后端在写条目、压缩与删除条目时持建议锁。数据库要锁两个文件：`part<k>\mesa_cache.db` 与 `part<k>\mesa_cache.idx`。

- `LOCK_EX` 用 `LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &overlapped)`，`LOCK_UN` 用 `UnlockFileEx(h, 0, 1, 0, &overlapped)`；不带 `LOCKFILE_FAIL_IMMEDIATELY`，与 `flock(LOCK_EX)` 一样阻塞等待。句柄取 `_get_osfhandle(_fileno(file))`。
- `overlapped.Offset` 为 0、`OffsetHigh` 为 `0x40000000`，即文件偏移 2^62 处的 1 个字节。锁超出文件末尾不是错误。
- 理由：`LockFileEx` 锁住的区间连同一进程另开的句柄也读写不了。数据库压缩时，持锁的进程要另开句柄读写数据区，锁在数据区上会读不到自己的数据。因此锁在数据之外的一个字节，互斥只发生在加锁之间，与 `flock` 相同。每个分片不超过 1 GiB，文件不会长到这个偏移。
- 加锁次序与 POSIX 一支相同：先缓存文件，后索引文件；解锁时先索引、后缓存。进程结束时系统解锁，时间不确定；下一进程等锁时阻塞，不返回错误。

## 分片与大小上限

总上限缺省 1 GiB，由 `MESA_SHADER_CACHE_MAX_SIZE` 改。数据库类型把总上限平均分给各分片，分片数由 `MESA_DISK_CACHE_DATABASE_NUM_PARTS` 定，缺省 50；50 片时每片 21,474,836 字节。

- Windows 上每片的上限钳到 1 GiB（1,073,741,824 字节）。第一次下调时写一行原因（请求值与采用值），之后只计数。
- 理由：Windows 的 `long` 是 32 位，数据库的 `ftell`、`fseek` 与截断在 2 GiB 以上出错；淘汰按上限的一半计算，1 GiB 留有余量。
- 淘汰在分片内进行：淘汰量是上限的一半减去文件头；分片满时按各分片的最近访问时间算淘汰分数，选分数最高的分片写，被写的分片内按最近访问时间淘汰条目。

## 三处驱动的接入

### 标识串与驱动版本失效

`disk_cache_create` 的第 2 个参数是驱动标识串，它进每个缓存键。三处在 Windows 上把它算成"版本号与模块标识的摘要"：

| 驱动 | 标识串 | 模块标识 |
|---|---|---|
| gallium panfrost（D3D9、D3D10/11、OpenCL 的后端） | `panfrost_shader_cache_driver_key(PACKAGE_VERSION, identifier)` | `disk_cache_get_function_identifier(panfrost_disk_cache_init)` |
| PanVK | `panvk_disk_cache_driver_key(driver_build_sha, identifier)` | `disk_cache_get_function_identifier(init_shader_caches)` |
| zink | BLAKE3 的 `cache_id`，计入模块标识的 SHA1 摘要 | `disk_cache_get_function_identifier(disk_cache_init)` |

- 模块标识是函数所在模块文件最后写入时间的摘要（`GetFileTime` 的第 4 个参数）。换驱动包后模块文件的写入时间改变，标识串与所有键随之改变，旧条目一律不命中。
- 非 Windows 上 gallium panfrost 用 ELF build-id，PanVK 与 zink 用各自的构建标识。
- PanVK 的 `pipelineCacheUUID` 与 `shaderBinaryUUID` 在 Windows 上同样计入模块标识；`driverUUID` 不变，它取自 `driver_build_sha`。理由：zink 把 PanVK 生成的管线缓存数据存进自己的磁盘缓存，下次以 `vkCreatePipelineCache` 的初始数据交回 PanVK，PanVK 只按 `pipelineCacheUUID` 判这份数据能不能用；Windows 的种子不随编译器改动变化，而 zink 的 `libgallium_wgl.dll` 在只改 PanVK 的增量构建里不一定重新链接。
- 代价：每换一次驱动包，应用保存的管线缓存与着色器二进制失效一次。选择这一代价的理由是，打开隐式缓存之后，旧二进制被新驱动接受的风险大于应用缓存失效的代价。
- 三处取不到模块标识时都不打开磁盘缓存，写一行原因（函数名与 `GetLastError()`）。着色器仍然编译。

### PanVK 两个 UUID 里的编译环境

PanVK 的 `pipelineCacheUUID` 与 `shaderBinaryUUID` 除驱动构建标识与 GPU 型号之外，还散列编译环境（`panvk_shader_compile_env.h`）里由物理设备与进程决定的各项：

| 字节名 | 取值 | 影响编译的位置 |
|---|---|---|
| `core_max_id` | `shader_present` 的最高位号 | 预处理把最大着色核号内联进着色器 |
| `RK_GS_XFB_TRACE` | 环境变量是否打开 | 带流输出的几何着色器多编写记录 |
| `PANVK_DEBUG=polygon_mode_positions` | 调试开关是否打开 | 多边形模式几何着色器的光栅化段多编位置记录 |
| `subgroupSupportedStages` | 物理设备报告的阶段位，一个字节 | 顶点与域着色器是否为结果取决于通道组成的子组运算多编软件变体；绘制时的选路读同一个值 |

- 这几项在上报 UUID 之前就已确定。`init_shader_caches` 算 UUID 时属性表还没有填，阶段位取属性表所用的同一个函数 `panvk_per_arch(subgroup_supported_stages)`；第 10 代几何链可用时为 `0x3f`，`RK_VK_GS=0` 时为 `0x30`，另报网格着色器时加 `0x80`。PanVK 报出的位都不高于 `VK_SHADER_STAGE_MESH_BIT_EXT`（`0x80`），该函数在编译期核对，编译环境用一个字节存它。
- 依据：规范要求同一 `shaderBinaryUUID` 的二进制在其他设备上建出功能等价的着色器："Binary shaders retrieved from a physical device with a certain shaderBinaryUUID are guaranteed to be compatible with all other physical devices reporting the same shaderBinaryUUID and the same or higher shaderBinaryVersion." [参考: ext-src/vulkan-docs/chapters/shaders.adoc:923-926]；兼容的含义是 "…will result in the successful creation of a shader object functionally equivalent to the shader object that the code was originally queried from." [参考: ext-src/vulkan-docs/chapters/shaders.adoc:906-911]。阶段位不同的两个进程之间，读回的顶点着色器要么缺少绘制要走的软件变体，要么依赖不可用的几何链，建出的着色器与原对象功能不等价。因此阶段位不同的设备或进程报不同的 UUID。
- 同一份编译环境另进着色器缓存键，并写在导出的二进制里。读回时逐字节比对，不同即返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`，原因行写出第一个不同字节的名字与两边的取值。UUID 相同时只有已启用特性会不同：已启用特性属于逻辑设备，上报 UUID 时还不知道，不进 UUID。
- 编译环境的字节数是格式的一部分：增减一项时递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`（`panvk_cache_uuid.h`）。当前为 11，阶段位一项从第 11 版起进入编译环境。

### 打开时机

| 驱动 | 时机 |
|---|---|
| gallium panfrost，D3D9 | `D3D9Adapter.cpp` 的 `CreateDevice` 调 `d3d10_create_device_screen` 时 `open_disk_cache` 传 `true`；d3d10umd target 的 `d3d10_panfrost_create_device_screen` 在 `panfrost_wddm_screen_create` 成功之后、`debug_screen_wrap` 之前调 `panfrost_screen_open_disk_cache`。软件屏不打开 |
| gallium panfrost，OpenCL | pipe-loader 的 WDDM 后端 `wddm_create_screen` 在 `panfrost_wddm_screen_create` 成功之后、`debug_screen_wrap` 之前调 `panfrost_screen_open_disk_cache`；这个后端只有 rusticl 用。rusticl 经 `get_disk_shader_cache` 取到屏的缓存，见 [rusticl 的磁盘着色器缓存](../../../compute/rusticl-win/disk-cache/design.md) |
| gallium panfrost，D3D10/11 | 不打开：`Device.cpp` 的 `CreateDevice` 传 `open_disk_cache = false`。缓存的读写经运行时缓存会话的钩子；钩子为空时不缓存 |
| PanVK，Vulkan 驱动 | `init_shader_caches` 在物理设备初始化时打开 |
| PanVK，D3D12 的内部物理设备 | 不打开。`panvk_d3d12_device.c` 在调 `panvk_physical_device_init` 之前置 `skip_disk_cache`，`init_shader_caches` 照算 UUID 但不建缓存 |
| zink | `disk_cache_init` 在第一次建屏时打开 |

- gallium panfrost 在 Windows 上不在建屏时打开：D3D10/11 的设备与 D3D9 的设备用同一个建屏函数，建屏就打开会让 D3D10/11 也缓存一份，与运行时的缓存重复。D3D9 与 OpenCL 没有运行时的着色器缓存接口，由建屏的调用方显式要求打开。
- 两处都在 `debug_screen_wrap` 之前打开：打开函数把参数当作 panfrost 屏本身，设了 `GALLIUM_TRACE`、`GALLIUM_DDEBUG` 等调试包装时，包过的屏不是 panfrost 屏。D3D9 的前端取得的是包过的屏，因此不在前端打开，而是经 `open_disk_cache` 参数交给 target 的建屏函数。
- `panfrost_screen_open_disk_cache` 声明在 `pan_public.h`（d3d10umd target 与 pipe-loader 都包含它），每个屏只打开一次：屏上已有缓存时直接返回；打不开时缓存仍为空，下一次调用再试。
- 打开不加锁：两个调用方都在建屏的线程里、屏交给其它线程之前调用。D3D9 的每个设备在自己的 `CreateDevice` 里建自己的屏（`d3d10_create_device_screen` 每次建一个新屏），不同设备不共用屏，并发的 `CreateDevice` 不会访问同一个屏；rusticl 每个进程只建一次屏。
- OpenCL 与 D3D9 共用 gallium panfrost 的目录与标识串的算法，键不相撞：模块标识分别取 D3D 用户态驱动的 DLL 与 `RusticlOpenCL.dll`，标识串不同，键随之不同。
- 拆除：拆屏、拆物理设备、拆 zink 屏都调 `disk_cache_destroy`。写队列在这里合并，统计行也在这里写。

## 失败处理

建目录、试开索引、读写索引、映射、加锁、取模块标识失败时，按不缓存处理：`disk_cache_create` 返回的缓存类型为 `DISK_CACHE_NONE` 或驱动不建缓存，`disk_cache_put`、`disk_cache_has_key` 直接返回。`disk_cache_create` 回空（分配失败或写队列的线程无法启动）时，gallium panfrost 同样不缓存，写一行原因（屏与渲染器名）。

- 每类失败写一行原因，写对象（路径或函数名）、操作与 `GetLastError` 或 `errno`。同一原因只在第一次出现时写，之后只计数。
- 打开成功时不写任何行。统计用 `MESA_SHADER_CACHE_SHOW_STATS`，拆缓存时写一行命中与未命中数。
- 命中与未命中都按正常结果计数，不写原因：没有这个键是缓存未命中，不是失败。

## 写队列

`disk_cache_put` 把压缩与写盘交给队列，Windows 上只有一个工作线程。

当多个线程同时等待时，c11 线程在 Windows 上的回退屏障对每个等待的线程都返回真，`util_queue_finish` 因此让每个线程各自销毁同一个屏障，进程崩溃。因此线程数取 1，屏障只销毁一次。代价：缓存项的压缩与写盘不并行。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| D3D9、Vulkan、OpenGL、OpenCL 用 mesa 磁盘缓存；D3D10/11 与 D3D12 用运行时缓存 | D3D10/11 与 D3D12 有系统给的标准接口，系统管目录、上限、清理与驱动版本；D3D9、Vulkan、OpenGL、OpenCL 没有系统接口，翻译层的参考实现都把驱动的持久缓存交给驱动自己 | 每个 API 建两份缓存 | [平台](platform.md)的"D3DSCache"与"其他实现"两节 |
| Windows 上只实现数据库类型 | 数据库类型对操作系统的要求只有建目录、打开文件、建议锁、截断与删除，且有大小上限与按最近使用淘汰；多文件类型另要按目录枚举、原子改名与每文件加锁，单文件类型没有上限 | 照上游 Linux 的缺省实现多文件类型 | `disk_cache.c` 的 `disk_cache_create` |
| 显式选多文件或单文件类型时仍用数据库类型并写一行原因 | `disk_cache.c` 按类型调用不同的函数；Windows 上选另两类时若返回空，调用方会以为缓存被关掉 | 静默改用数据库类型，不写原因 | `disk_cache.c` 的 `disk_cache_create` |
| 根的次序为 `MESA_SHADER_CACHE_DIR`、`LOCALAPPDATA`、`FOLDERID_LocalAppData`，写不进时用 `LocalAppDataLow` | 次序照上游 POSIX 一层"环境变量在前、系统目录在后"；`LocalAppData` 是按用户的已知文件夹；低完整性进程写不了它 | 沿用厂商写法 `<LOCALAPPDATA>\<公司名>\ShaderCache` | `disk_cache_os.c` 的 `disk_cache_generate_cache_dir` |
| 路径在 mesa 内部用 UTF-8，Windows 一层换成 UTF-16 后调宽字符接口 | 用户名可以含当前 ANSI 代码页以外的字符，窄字符接口无法表示这种路径 | 用 ANSI 接口与 `GetEnvironmentVariableA` | `mesa_cache_db_win32.c` 的 `mesa_cache_db_win32_path_from_utf8` |
| 建议锁锁在文件偏移 2^62 的一个字节 | `LockFileEx` 锁住的区间连同一进程另开的句柄也读写不了，而压缩时持锁进程要另开句柄读写数据区；锁在数据之外，互斥只发生在加锁之间 | 锁在数据区（进程读不到自己持锁的文件）；锁在文件开头 | `mesa_cache_db_win32.c` 的 `mesa_cache_db_win32_flock` |
| 每片上限钳到 1 GiB | 32 位 `long` 的偏移在 2 GiB 以上出错；淘汰按上限的一半计算，1 GiB 留有余量 | 不设上限，信任总上限不超过 2 GiB | `mesa_cache_db_win32.c` 的 `mesa_cache_db_win32_clamp_part_size` |
| 索引文件先写零到 2,097,160 字节再映射 | 映射时指定的长度大于文件时文件被扩展，扩展部分的内容不保证为 0，键的数组会读到垃圾 | 靠 `CreateFileMappingW` 扩展文件 | `disk_cache_os.c` 的 `disk_cache_mmap_cache_index` |
| 三处驱动的标识串计入模块文件的最后写入时间；PanVK 的 `pipelineCacheUUID` 与 `shaderBinaryUUID` 同样计入，`driverUUID` 不变 | Windows 的 PE 文件没有 ELF build-id；三处驱动现有的标识要么断言失败（gallium panfrost），要么不随编译器改动变化（PanVK、zink） | 手工递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`：漏递增时 OpenGL 程序读到旧驱动的二进制 | `pan_disk_cache.c`、`panvk_physical_device.c`、`zink_screen.c` |
| PanVK 的两个 UUID 散列子组阶段位 `subgroupSupportedStages` | 阶段位在上报 UUID 之前就已确定，并改变编译结果与绘制选路；规范保证同一 `shaderBinaryUUID` 的二进制建出功能等价的着色器 | 只在文档写明不一致：两个方向的读回都建出功能不等价的着色器；只在读回时比对、不改 UUID：同一 UUID 下拒绝读回同样违反兼容保证 | `panvk_shader_compile_env.h`、`panvk_physical_device.c` 的 `init_shader_caches`；[参考: ext-src/vulkan-docs/chapters/shaders.adoc:906-926] |
| 失败一律按不缓存，原因行只写第一次 | 缓存不影响正确性，重新编译总能得到结果；开发板上的日志被重复行占满后难以找到第一条 | 失败时向应用报错；每次都写一行原因 | `disk_cache.c`、`disk_cache_os.c`、`mesa_cache_db_win32.c` |
| `shell32.dll`、`ole32.dll` 按名字装载，仅在前两种根都不可用时装载 | D3D 用户态驱动装在几乎所有图形进程里，不为两个接口增加静态导入；包的核对只许系统 DLL | 静态链接或静态导入 | `disk_cache_os.c` 的 `win32_known_folder_wide_path` |
| Windows 上的写队列用一个工作线程 | 多个线程时屏障被重复销毁，进程崩溃 | 照上游用 4 个线程 | `disk_cache.c` 的 `disk_cache_init_queue` |
| 不接磁盘清理 | 系统的"D3D Shader Cache"处理程序（`D3DSCache.dll`）只清 D3DSCache 自己的目录；自写 COM 处理程序并在 INF 里登记属私有组件；本模块的缓存有大小上限，用户可以直接删除目录 | 写磁盘清理的 COM 处理程序并在 INF 里登记 | [平台](platform.md)的"运行时着色器缓存"一节；开发电脑实测 |
