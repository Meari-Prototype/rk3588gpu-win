# 外部内存与同步的测试

- 文档号：`CMP-FEAT-EXTM`。

本文件写外部内存与信号量的互操作测试：用哪个程序、每项判什么、在哪里看结论。做法与接口见 [design.md](design.md)；D3D11 一侧的规则见 [D3D11 互操作的设计](../d3d11-sharing/design.md)。

## 测试程序 clinterop

程序在 `mesa/tests/clinterop/clinterop.c`，是 C 程序，不开窗口，没有可见画面。它只做互操作，不测通用计算；通用计算由 `clprobe` 与 CTS 覆盖。入口全部运行时解析，不链 `OpenCL.lib`，`dumpbin /dependents` 里没有 `OpenCL.dll`。各项分在几个源文件里：`clinterop.c` 是主文件（载入、平台与设备、第一部分与第二部分），`clinterop_d3d10.c`、`clinterop_dx9.c` 与 `clinterop_gl.c` 各装一组，`clinterop_vk.c` 装与本项目 Vulkan 驱动互操作的两项（`vkexport`、`vkuuid`：Vulkan 入口经 `vulkan-1.dll` 运行时取，同样不链导入库）。

| 载入方式 | 命令 | 用途 |
|---|---|---|
| 加载器 | `clinterop -loader` | 走系统目录的 `OpenCL.dll`，与多数应用的路径相同。开发板上用这一种 |
| 直连 | `clinterop -icd <DLL 路径>` | 直接载入一份 ICD，入口经平台对象的分派表取。只编了一份 DLL 时用它 |

编译：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
```

结果：末行 `BUILD-TESTS PASS arch=arm64 … warnings=0`；产物是 `mesa\tests\out\arm64\clinterop.exe`。x64 换 `-Arch x64`。

设备不报某项要用的扩展、或者取不到要用的入口时，这一项记 `SKIP` 并打印原因，不算失败。输出每项一行 `TEST <名字> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`；退出码 0 表示没有 `FAIL`。

## 每项的判据

| 项 | 前提：设备报的扩展 | 做什么 | 判据 |
|---|---|---|---|
| `luid` | `cl_khr_device_uuid` | 取 `CL_DEVICE_LUID_KHR` 的 8 字节，与 `IDXGIFactory1::EnumAdapters1` 列出的每个 `DXGI_ADAPTER_DESC1.AdapterLuid` 逐字节比 | 有一个适配器相等。打印 CL 的 LUID 与命中的适配器名 |
| `extmem` | `cl_khr_external_memory`、`cl_khr_external_memory_win32` | D3D11 建一张 64×64 `R8G8B8A8_UNORM` 二维纹理，带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`，写入图样，取 NT 句柄；同一个句柄导入两次：`clCreateBufferWithProperties` 按缓冲、`clCreateImageWithProperties` 按线性图像 | 按缓冲导入成功后 `GetHandleInformation` 对 NT 句柄返回成功（导入不转移所有权）；缓冲导入后内核把每个字节加 1；图像导入后内核逐纹素与"图样加 1"比，0 个不符；D3D11 拷到暂存纹理读回，16384 字节全等 |
| `vkexport` | `cl_khr_external_memory`、`cl_khr_external_memory_win32`；有效的 `CL_DEVICE_LUID_KHR`；`vulkan-1.dll` 与同一 LUID 的 Vulkan 物理设备（设备侧报 `VK_KHR_external_memory` 与 `VK_KHR_external_memory_win32`） | 反方向：Vulkan 一侧导出分配、OpenCL 一侧导入。五例，每例打印一行说明：a. 16384 字节的可导出缓冲，分配要能主机映射（`HOST_VISIBLE\|HOST_COHERENT`），Vulkan 映射写 64×64 RGBA8 图样，导出 NT 句柄，CL 按缓冲导入，内核 `addone` 每字节加 1；b. `VK_IMAGE_TILING_LINEAR` 的 64×64 R8G8B8A8_UNORM 图像，按 `vkGetImageSubresourceLayout` 的 `offset` 与 `rowPitch` 写图样，导出 NT 句柄，CL 按 `CL_RGBA`/`CL_UNORM_INT8` 的 `CL_MEM_OBJECT_IMAGE2D` 导入（`image_row_pitch` 给 0），内核 `writeimg` 写回图样加 1；c. 两级 mip 与 d. 两层的二维图像，同一套导出，期望 `clCreateImageWithProperties` 按形状拒绝；c2（可选）`VK_IMAGE_TILING_OPTIMAL` 且着色器可读写的图像，CL 导入成功后写一遍再读回比对，不做 Vulkan 侧的内容比对 | a、b 两例两侧读回都与"图样加 1"逐字节（逐像素）相等：CL 侧 `clEnqueueReadBuffer`／`clEnqueueReadImage` 读回，Vulkan 侧映射内存读回（线性图像按 subresource layout 的 `offset` 与 `rowPitch` 取行）。c、d 两例回 `CL_INVALID_VALUE`、`CL_INVALID_IMAGE_DESCRIPTOR`、`CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 与 `CL_INVALID_IMAGE_SIZE` 之一，并打印一行说明拒绝原因属于形状：`cl_image_desc` 的 `num_mip_levels` 与 `image_array_size` 只对 GL 与 D3D11 的子资源导入有意义，rusticl 的图像对象按单级单层建（`src/gallium/frontends/rusticl/core/memory.rs` 的导入判定），驱动这一层已能按描述块还原这种分配，等 OpenCL 侧放开子资源导入即通。c2 的 CL 写读比对通过即算这一例过。Vulkan 一侧无法创建多 mip、多层或最优布局的导出时，该例打印 `case …: SKIP (…)` 并写停住的那一步与返回码，不影响整项结论。整项 `PASS` 要 a、b 两例过且 c、d 两例被拒；任何一步失败打一行 `FAIL step=… object=… param=… err=…` 并返回 `FAIL`。设备不报两项扩展、没有 `CL_DEVICE_LUID_KHR`、`vulkan-1.dll` 载不到、没有 `vulkan-1.dll` 的入口、没有同一 LUID 的物理设备、或它不报 `VK_KHR_external_memory_win32` 时记 `SKIP` 并写原因 |
| `vkuuid` | `cl_khr_device_uuid`；有效的 `CL_DEVICE_LUID_KHR`；`vulkan-1.dll` 与同一 LUID 的物理设备 | 取 CL 设备报的 `CL_DRIVER_UUID_KHR` 16 字节，与同一 LUID 的 Vulkan 物理设备的 `VkPhysicalDeviceIDProperties::driverUUID` 逐字节比 | 相等。打印两行原值（判据按 `^\s+driver uuid: (opencl\|vulkan) = [0-9a-f]{32}$` 取，见同目录的 `board-checks.psd1`）：`   driver uuid: opencl = <32 位小写十六进制>` 与 `   driver uuid: vulkan = <同>`，再打印一行说明串的来源：两侧同一串、同一取法，`PACKAGE_VERSION` 与 `MESA_GIT_SHA1` 相接之后取摘要的前 16 字节，实现只有一份在 `src/panfrost/lib/pan_driver_uuid.h`。不等时返回 `FAIL` 并写两侧取值。设备不报 `cl_khr_device_uuid`、没有 `CL_DEVICE_LUID_KHR`、或取不到同一 LUID 的 Vulkan 设备时记 `SKIP` 并写原因 |
| `extsema` | `cl_khr_semaphore`、`cl_khr_external_semaphore`、`cl_khr_external_semaphore_dx_fence` | `ID3D11Device5::CreateFence` 建初值为 0 的栅栏，`ID3D11Fence::CreateSharedHandle` 取 NT 句柄，`clCreateSemaphoreWithPropertiesKHR` 按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）导入 | 导入成功后 `GetHandleInformation` 对 NT 句柄返回成功（导入不转移所有权；实现关掉了它时打印 `FAIL step=clCreateSemaphoreWithPropertiesKHR … GetHandleInformation`）。四遍的等待与信号都给取值，依次为 1～5。第一遍 CL 信号 1：`ID3D11DeviceContext4::Wait(1)` 与轮询 `GetCompletedValue` 都完成；第二遍 D3D11 信号 2，`clEnqueueWaitSemaphoresKHR` 等 2 返回；第三遍 CL 等过之后信号 3，`GetCompletedValue` 到 3（不停在 2）；第四遍 D3D11 连发 4、5，CL 连等 4、5，第二次等待之后同一队列排一个 `clEnqueueFillBuffer` 作业：作业的事件在 D3D11 发 5 之前 300 ms 内没有完成，发 5 之后 `clFinish` 返回，读回的值等于作业写入的值。判的是等待之后的作业，不是等待自身的事件：实现可以按批次的栅栏给整批事件置完成，只含 GPU 等待的批次可能取得早已到达的栅栏，等待自身的事件当场完成也不说明错误，CTS 的 `external_semaphores_reuse` 同样判后面的作业。最后一步交 `NULL` 取值表：等待与信号都返回 `CL_INVALID_VALUE`。设备不报 `cl_khr_external_semaphore_dx_fence`、或导入句柄类型表里没有 0x2059 时记 `SKIP` 并写原因 |
| `extsema12` | `cl_khr_semaphore`、`cl_khr_external_semaphore`、`cl_khr_external_semaphore_dx_fence`；导入与导出两张句柄类型表都要有 0x2059；与 CL 设备 LUID 相同的适配器上要建得出 D3D12 设备（开发板上设 `RK_D3D12=1`） | 第一段：D3D12 建初值 0、带 `D3D12_FENCE_FLAG_SHARED` 的栅栏，`ID3D12Device::CreateSharedHandle` 取 NT 句柄，CL 按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）导入成二值信号量（导入成功后 `GetHandleInformation` 对句柄返回成功）；D3D12 先在 CPU 上 `Signal(1)`、再在直接队列上 `Signal(2)`，CL 各等一次；CL 信号取值 3，D3D12 等到 3 之后在队列上 `Wait(3)`、`Signal(本地栅栏, 1)`。第二段：CL 建带 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` = { 0x2059 } 的可导出二值信号量，`CL_SEMAPHORE_EXPORTABLE_KHR` 要为 `CL_TRUE`，`clGetSemaphoreHandleForTypeKHR` 取 NT 句柄，`ID3D12Device::OpenSharedHandle` 按 `IID_ID3D12Fence` 打开它（微软文档只写 `CreateSharedHandle` 交出的句柄，`D3DKMTShareObjects` 交出的句柄能不能打开没有参考）；之后 D3D12 在 CPU 上 `Signal(1)`、CL 等 1，CL 信号取值 2，D3D12 在队列上 `Wait(2)`、`Signal(本地栅栏, 2)` | 两段都在排 CL 等待之前先让对方到点：第一段的两次等待在 `clFinish` 之后返回，本地栅栏轮询到 1、第二段到 2（判本地栅栏而不判等待自身：只含 GPU 等待的批次可以取得早已到达的栅栏）。第二段 `OpenSharedHandle` 成功之后关掉导出的 NT 句柄。每一步成功打一行说明。D3D12 设备建成之后的失败（队列、栅栏、`CreateSharedHandle`、`OpenSharedHandle`、等待与信号）记 `FAIL` 并写步骤、对象、参数与返回码；设备不报三项扩展、两张句柄类型表缺 0x2059、六个信号量入口有一个取不到、没有与 CL 设备 LUID 相同的适配器、或 `D3D12CreateDevice` 失败（`RK_D3D12` 不是 1 时回 0x887a0004，行内写返回码与环境变量的取值）时记 `SKIP` 并写原因 |
| `extsemaexp` | `cl_khr_semaphore`、`cl_khr_external_semaphore`、`cl_khr_external_semaphore_dx_fence`；导出句柄类型表要有 0x2059；`ID3D11Device5` 与 `ID3D11DeviceContext4` 要可获得 | OpenCL 建带 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` = { 0x2059 } 的可导出二值信号量，`CL_SEMAPHORE_EXPORTABLE_KHR` 要为 `CL_TRUE`，`clGetSemaphoreHandleForTypeKHR` 取 NT 句柄，D3D11 的 `ID3D11Device5::OpenSharedFence` 按 `IID_ID3D11Fence` 打开它（微软文档只写 `CreateSharedHandle` 交出的句柄，`D3DKMTShareObjects` 交出的句柄能不能打开没有参考）；之后 D3D11 在上下文上 `Signal(1)`、`Flush` 并轮询 `GetCompletedValue` 到 1，OpenCL 等 1；OpenCL 信号取值 2，D3D11 在上下文上 `Wait(2)`、`Flush` 并轮询到 2 | 两次都在对方到点之后才排等待：OpenCL 的等待在 `clFinish` 之后返回，D3D11 发出与等到的值都到点。`OpenSharedFence` 成功之后关掉导出的 NT 句柄。每一步成功打一行说明。打开失败记 `FAIL` 并写步骤、对象、参数与返回码，不记 `SKIP`：信号量已经建成，打不开就是缺陷。设备不报三项扩展、导出句柄类型表缺 0x2059、六个信号量入口有一个取不到、或无法获得 D3D11 设备、5 代设备、4 代上下文时记 `SKIP` 并写原因 |

| `extmemargs` | `cl_khr_external_memory` | 普通上下文上建一个 256 字节的普通缓冲，调 `clEnqueueAcquireExternalMemObjectsKHR` 与 `clEnqueueReleaseExternalMemObjectsKHR`，不用共享资源 | 0 个对象、对象表 NULL 时回 `CL_SUCCESS`，给出的事件命令类型对（0x2047 与 0x2048），`clFinish` 之后为 `CL_COMPLETE`；0 个对象而表不为 NULL、1 个对象而表为 NULL 回 `CL_INVALID_VALUE`；交普通缓冲（不是按外部句柄导入的）回 `CL_INVALID_MEM_OBJECT`。判据见 [reference.md › acquire 与 release 的参数](reference.md#acquire%20与%20release%20的参数) |

`extmemargs` 之外，D3D11 互操作的 `d3d11misc` 另判外部内存的 acquire 交 D3D11 对象回 `CL_INVALID_MEM_OBJECT`，见 [D3D11 互操作的测试](../d3d11-sharing/testing.md)。

属性的排法照规范：`<句柄类型>=<句柄值>`，内存那侧再列设备，末两项是列表结束与 0；用到的四个键是 `CL_MEM_DEVICE_HANDLE_LIST_KHR`、`CL_MEM_DEVICE_HANDLE_LIST_END_KHR`、`CL_SEMAPHORE_DEVICE_HANDLE_LIST_KHR`、`CL_SEMAPHORE_DEVICE_HANDLE_LIST_END_KHR` `[SDK: include/CL/cl_ext.h:1898-1899、2164-2165]`。句柄不放在 `host_ptr` 里。内存的句柄类型用 `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` `[SDK: include/CL/cl_ext.h:1989]`，信号量的句柄类型用 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` `[SDK: include/CL/cl_ext.h:2060]`。同一排法 OpenCL CTS 也在用 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/opencl_vulkan_wrapper.cpp:698-700、1021-1026]`。

### 测试程序一侧的取值

- 纹理取 64 像素宽、每像素 4 字节：行距正好 256 字节，分配 16384 字节，正好 4 个 4 KiB 页，没有行尾填充。缓冲导入要看的大小因此与分配大小相等，不会被平移或行距的问题干扰。
- 图样四个通道的取值都不超过 250：每个字节加 1 之后仍是同一个字节，回绕不会掩盖比对错误。内核与主机两侧用同一组算式。
- 图像导入的行距给 0：布局由建侧定，实现按打开时核过的行距填，不按应用给的值重算，与 [design.md](design.md) 的"缓冲与图像怎么导入"一节一致。
- 栅栏选 D3D11 的，不用 `D3DKMT` 直接建监视栅栏：只需要 COM，与测试程序已有的 D3D11 设备同适配器。代价是设备要 5 代、上下文要 4 代，无法取得时这一项记 `SKIP`。
- 导入之后不调 `clEnqueueAcquireExternalMemObjectsKHR` 与 `clEnqueueReleaseExternalMemObjectsKHR`：本程序只核对导入与数据通路，占用与释放由调用方自己保证。

## 主机单测

导入判定由 x64 主机单测 `pan_resource_ext_mem_win32`（`src/gallium/drivers/panfrost/pan_resource_ext_mem_win32_test.c`）逐组核对，不建屏、不碰 WDDM。第 8 组是描述块还原路（头部无效、描述块带 `VK_EXPORT`）：私有数据用 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h` 的 `pan_wddm_shared_priv_pack` 与 `struct pan_wddm_shared_desc` 打包（不用 Vulkan 一侧的 `panvk_ext_mem_win32_pack_export`：那个头在 `src/panfrost/vulkan` 下，本测试目标没有那一份包含目录，两个写者按同一结构打包，字节同形），布局各项由两个前端共用的 `pan_wddm_shared_layout` 算。用例与判据：

| 用例 | 输入 | 判据 |
|---|---|---|
| 缓冲 | 覆盖整个堆的 5 GiB 缓冲（32 位的 `width` 装不下，真实大小在 `buffer_byte_size`） | 还原计划是缓冲，`buffer_byte_size` 与宽度（截到 32 位）= 0xFFFFFFFF 对得上；`PIPE_BUFFER` 模板通过、`PIPE_TEXTURE_2D` 模板按目标不符拒；宽度多 1 字节按大小拒 |
| 线性图像 | 256×256 RGBA8、单级单层 | 格式 28、宽高、级数、层数、采样数、修饰符、布局类别、行距 1024、总长 262144、层距与起点为 0；描述块过 `pan_wddm_shared_layout_check`；模板的宽高、级数、层数、目标、格式块几何任一不同各拒一组（同布局的 `SRGB` 算相容）；总长少 1 字节按大小拒 |
| 16×16 交错图像 | 100×100 RGBA8 | 修饰符 0x0810000000000001、类别 2、行距等于共用布局函数算出的值且是 4 的整数倍、总长对得上 |
| AFBC 0x51 图像 | 64×64 BGRA8 | 修饰符 0x0800000000000051、类别 1、行距 256（超级块列数 × 64）且是 16 的整数倍、总长对得上 |
| 多层多 mip 图像 | 64×64 RGBA8、4 层 3 级 | 层距与总长等于共用布局函数算出的值；`last_level = 2` 与 4 层通过，级数或层数取小按形状不符拒 |
| 表外布局类别 | 类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`） | 按描述块核不过拒，交回字段 `layout_class`、原值 4，原因里写着只由 D3D12 驱动打开 |
| 表外修饰符 | AFBC 0x41 | 同上，字段 `modifier` |
| 两平面视频 / 三维纹理 / 4 倍采样 | 类别 3 加两平面、`resource_type` 3D、`sample_count` 4 | 分别按布局类别、资源类型、采样数拒 |
| 缺 `VK_EXPORT` 位 | 同一份描述块清掉这一位 | 按"不是本驱动导出"拒，字段 `flags` |
| 没有描述块 | 56 字节头部、全 0 的私有数据、空指针 | 都回 `VK_NO_DESC`（不是拒绝，调用方按句柄算布局） |
| 头部有效 | 128×64 线性图像，头部有效、描述块带 `HEAD_VALID` | 判定函数不看头部，计划照样还原（分路由调用方按 `head_valid` 决定） |

驱动 UUID 两侧一致另有两处断言：`pan_device_id`（`src/gallium/drivers/panfrost/pan_device_id_test.c` 的 `test_driver_uuid`）对同一组（版本号、提交号）把 `panfrost_driver_id_string` + `_mesa_sha1_compute` 与 `pan_driver_uuid` 各算一遍，要求串与 16 字节逐字节相同、串里不含冒号（编译时刻的写法 `HH:MM:SS`）；`panvk_ext_mem_win32`（`src/panfrost/vulkan/tests/panvk_ext_mem_win32_test.c` 的 `test_driver_uuid_sides`）在 Vulkan 一侧的测试目标里核同一件事，并核 `PAN_DRIVER_UUID_SIZE` 等于 `VK_UUID_SIZE`。三者在 mesa 的 x64 单测构建目录里跑：`meson test pan_resource_ext_mem_win32 pan_device_id panvk_ext_mem_win32`。

二值信号量落到监视栅栏计数值上的规则（`src/gallium/drivers/panfrost/pan_fence_sem.h`）由 x64 主机单测 `pan_fence_sem` 逐序列核对，在 mesa 的 x64 单测构建目录里运行 `meson test --suite panfrost`。单测用一个调度模型重放 GPU 上的排队：同一上下文里排在未满足的等待之后的操作停住；对方（D3D11 立即上下文）用显式的值 `Signal` 与 `Wait`。按句柄导入的信号量有以下几组：

| 组 | 序列 | 期望 |
|---|---|---|
| 本侧先发 | 导入时栅栏为 0（开发板实测初值 0）；CL 信号、D3D11 `Wait(1)`、D3D11 `Signal(2)`、CL 等；再来一轮 | 第一轮 CL 信号到 1、等 2；第二轮 CL 信号到 3、等 4 |
| 对方先发、本侧再发 | D3D11 `Signal(1)`，CL 等，CL 信号，D3D11 `Wait(2)`；CL 取信号点时 D3D11 的信号已执行与未执行各一遍 | CL 信号到 2，D3D11 之后的作业执行完 |
| 对方连发两次 | D3D11 `Signal(1)`，CL 等两次 | 第二次等 2，D3D11 `Signal(2)` 之前其后的作业不执行；对方已发到 2 时第二次等待立即满足 |
| 本侧连发两次 | CL 信号、D3D11 `Wait(1)`、CL 信号、D3D11 `Wait(2)` | 两次都满足 |
| 两个 OpenCL 进程 | A 建信号量并信号；B 导入同一栅栏，等、信号；A 在本进程等一次再信号；B 再等 | B 的信号到 2，A 的第二次信号越过 2 到 3，B 等 3 |
| 边界 | 栅栏当前值读到 TDR 饱和值 `UINT64_MAX` | 不参与取点，信号点与 `next` 不回绕 |

信号量同步对象的生存期（`src/gallium/drivers/panfrost/pan_fence_life.h`）由 x64 主机单测 `pan_fence_life` 核对，运行方式同上。单测用假的同步对象表（记哪些本地句柄打开着、每个句柄上排着几项 GPU 操作）与上下文模型复写 `pan_fence.c` 的引用与关句柄步骤；关一个仍排着操作的句柄记为违例。各组如下：

| 组 | 序列 | 期望 |
|---|---|---|
| 归零时的动作 | 普通快照、信号量、导入的栅栏、句柄为 0、句柄不归快照 | 普通快照只放句柄持有者，信号量与导入的栅栏关句柄，其余不动 |
| 循环建放 | 建、放 10000 个信号量 | 句柄全部关掉、快照全部释放 |
| 导入后释放 | 导入时栅栏为 0（开发板实测），调用方只持一份并放掉 | 导入后引用计数为 1，放掉后句柄关掉 |
| 饱和拒绝 | 导入时读到 TDR 饱和值 `UINT64_MAX` | 不交出快照，已打开的句柄关掉 |
| 替换旧的 | 传入的指针已指向一份导入的快照 | 旧的那一份关掉 |
| 排着操作时释放 | 上下文点 141 时排一次信号，应用随即放掉信号量；上下文到 142 之后再排一项 | 到 142 之前句柄不关，之后关掉；上下文销毁后没有打开的句柄 |
| 同一栅栏两次与设备丢失 | 同一个导入的栅栏在点 228、274 各信号一次（开发板实测值）；上下文栅栏读到 TDR 饱和值 | 表里一项、点为 275、只多持一个引用；读到饱和值后放掉并关句柄 |
| 普通快照 | 普通快照经 `fence_server_sync` 排进别的上下文后放掉，该上下文销毁 | 只放句柄持有者的一个引用，不关上下文栅栏的句柄 |

等待之后的 CPU 路径命令的排序（`src/gallium/drivers/panfrost/pan_server_wait.h`）由 x64 主机单测 `pan_server_wait` 核对，运行方式同上。开发板实测的序列（`extsema` 第四遍：等 4 排进 GPU 并到点、等 5 排进 GPU 之后同一队列排 `clEnqueueFillBuffer`，CPU 填充在 D3D11 信号 5 之前就报完成）之外，还有同一栅栏先加 5 再加 3 只留点 5、`PIPE_MAP_UNSYNCHRONIZED` 不等、`PIPE_MAP_DONTBLOCK` 有未到点的项会阻塞而表空不会、读到 TDR 饱和值按已到点去掉并报设备丢失、表满时第 9 项回"满"与放引用的压缩保序各组。

### 开发板上核对信号量

开发板上运行四个程序，都不开窗口，`RUSTICL_FEATURES=d3d11` 打开 rusticl 的 D3D11 共享：

1. 运行 `test_cl_khr_semaphore.exe`（ARM64 与 x64）。本进程建的信号量各用例都通过，包括 `semaphores_reuse`、`semaphores_cross_queues_*` 与各负向用例。程序在 CTS 产物目录的 `extensions\cl_khr_semaphore` 下，见 [OpenCL CTS › 产物目录](../../opencl-testing/cts/reference.md#产物目录)。
2. `test_cl_khr_external_semaphore_dx_fence.exe` 在开发板上不能用：它按功能等级 12_0 建 D3D12 设备 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/directx_wrapper/directx_wrapper.cpp:25]，本驱动在开发板上报的最高等级是 11_1（[D3D12 › 时间戳查询的设计](../../../d3d12/commands/timestamp-queries/design.md)），设备无法创建来、子测试一个也不运行；这个程序在开发板上没有运行过 [推断]。D3D12 栅栏的导入与导出改由 `clinterop` 的 `extsema12` 判，命令见下一条。
3. 运行 `clinterop -loader`（ARM64、x64 与 x86，设与不设 `RUSTICL_FEATURES=d3d11` 各一次；`clinterop` 三个架构都编，见 `mesa/tests/build-tests.ps1` 的 x86 程序表）。`extsema` 四遍与 `NULL` 一步都 `PASS`，判法见[每项的判据](#每项的判据)的 `extsema` 一行。同一命令另判 `extsema12`（D3D12 栅栏的两个方向），要设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`：两段都 `PASS`，判法见同一张表的 `extsema12` 一行。另一项 `extsemaexp`（D3D11 打开 OpenCL 导出的栅栏）为 `PASS`，判法见同一张表的 `extsemaexp` 一行。
4. 核对同步对象不泄漏：运行 `clprobe -loader -semloop 1000` 与 `-semloop 10000` 各一次，两次的私有字节与句柄数之差不随 N 增长。判据见 [clprobe › semloop](../../opencl-testing/clprobe/testing.md#semloop)。

### 等待永不满足时释放：`clprobe -destroyhang`

`clprobe -loader -destroyhang` 让对端进程导出一个信号量，本进程导入它、排一次 GPU 等待与一个内核，然后释放全部对象，再让对端发信号（见 [clprobe › destroyhang](../../opencl-testing/clprobe/testing.md#destroyhang)）。判据分两段，与规范一致：

1. 对端发信号之前：释放开始 2 秒后打一行 `INFO destroyhang.unsignaled`，写释放是否返回与本队列的线程还剩几个，不判。队列与信号量要等排着的命令完成才删除，这时队列的工作线程与信号线程不退出是符合规范的，原因与依据见 [design.md](design.md) 的"等待永不满足时释放队列与上下文"一节。开发板实测（对端从不发信号时）：建队列之前 7 个线程、建队列之后 9 个，释放之后 120 秒仍有建队列之后出现的线程号在。
2. 让对端发信号：对端回 `peer signaled err=0`，其后 10 秒内释放返回、本队列的线程都退出判 `PASS`，并打印发信号到线程退出的毫秒数。这一步核对"等待满足之后拆除能走完"。对端回不来或 `err` 非 0 判 `FAIL`；10 秒内没有收尾判 `FAIL`，以 2 退出。

通过时：`peer signaled err=0`，`TEST destroyhang PASS`，打印的毫秒数小于 10000，退出码 0。

## 开发板判据

判据按切片组织在同目录的 `board-checks.psd1`（`Schema = 2`，模块 `CMP-FEAT-EXTM`），引用切片写 `CMP-FEAT-EXTM:<切片名>`。本模块的切面有两组：

- D3D11 一侧的外部内存与信号量：`extmem`、`extmemargs`、`extsema`、`extsema12`、`extsemaexp` 各项，判法见本文[每项的判据](#每项的判据)。这些项由 `clinterop` 与其它模块的切片一起判。
- 与本项目 Vulkan 驱动互操作的两组切片（`board-checks.psd1` 的 `Slices`）：

| 切片名 | 运行什么 | 判据行 |
|---|---|---|
| `clinterop-vulkan-mem` | 每个探针架构跑一次 `clinterop -loader`（要 opencl 部分；`clinterop` 不在驱动包里，经 Upload 从电脑的探针产物目录传到板上）；只备了一份 ICD 时改跑 `clinterop -icd <DLL 路径>`，两种载入方式的项名相同，`-icd` 这一种用 `-icd {stage}\<arch>\RusticlOpenCL.dll` 或板上装的那一份 | `^TEST vkexport PASS$`。这一项由 `clinterop` 实现（`mesa/tests/clinterop/` 的第四组，`clinterop_vk.c`）：Vulkan 一侧导出四样东西给 OpenCL——16384 字节的缓冲、线性布局的二维图像、两级 mip 与两层的二维图像，OpenCL 一侧各导入一次；前三样之外另试一张最优布局（`OPTIMAL`）的图像，只在 CL 一侧写一遍再读回比对。缓冲与线性图像的两次读回（CL 侧与 Vulkan 侧）都与"图样加 1"相等，多 mip 与多层这两例要按形状被拒（回 `CL_INVALID_*` 之一），判法见[每项的判据](#每项的判据)的 `vkexport` 一行；任何一项不符打 `FAIL` 并写 `step`。另判 `RESULT` 行与内核日志干净 |
| `clinterop-vulkan-uuid` | 同上，同一次运行的另一项：`clinterop -loader`，或 `clinterop -icd <DLL 路径>` | `^TEST vkuuid (PASS\|SKIP)$`。这一项由 `clinterop` 实现：OpenCL 设备报的 `CL_DRIVER_UUID_KHR` 与本项目 Vulkan 驱动报的 `driverUUID` 逐字节相同（两侧同一串、同一取法，见 `src/panfrost/lib/pan_driver_uuid.h`）。程序打印两行原值 `   driver uuid: opencl = <32 位小写十六进制>` 与 `   driver uuid: vulkan = <同>`，判据按 `^\s+driver uuid: (opencl\|vulkan) = [0-9a-f]{32}$` 另按 `kind = 'info'` 记下，便于不等时看出差在哪一段；取不到同一 LUID 的 Vulkan 设备或它不报 `driverUUID` 时记 `SKIP` 并写原因 |

- 两项就在本仓库的 `mesa/tests/clinterop/clinterop_vk.c` 里，是这个程序的第四组；`board-checks.psd1` 的判据行与程序打印的 `TEST` 行逐字对齐（`^TEST vkexport PASS$`、`^TEST vkuuid (PASS|SKIP)$` 与两行 `driver uuid`）。
- 反向（OpenCL 导出内存给 Vulkan 导入）不做：OpenCL 这一侧没有内存对象的 NT 句柄导出入口，只有信号量能导出，见[每项的判据](#每项的判据)的 `extsemaexp`。
- 最优布局的图像在 Vulkan 一侧按转换布局导出（修饰符是 16x16 交错或 AFBC 0x51），OpenCL 一侧走头部无效、描述块带 `VK_EXPORT` 的还原路，见 [design.md › 头部无效、描述块带 VK_EXPORT 的分配](design.md#头部无效、描述块带%20VK_EXPORT%20的分配)。

## 电脑上的已知差别

- D3D11 的资源只带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 时，NVIDIA 的驱动回 `E_INVALIDARG`；带上 `D3D11_RESOURCE_MISC_SHARED` 才建成。程序先按只带共享 NT 标志建，失败时退到两个标志并打一行 `WARN`。
- 栅栏导出句柄要求建时带 `D3D11_FENCE_FLAG_SHARED`，不带时 `ID3D11Fence::CreateSharedHandle` 回 `E_INVALIDARG`。程序先带这个标志，无法创建时退回不带。
- x64 档（llvmpipe）不报 `cl_khr_external_memory` 与 `cl_khr_external_memory_win32`：llvmpipe 没有 `get_device_luid`，按 NT 句柄导入必失败（见 [reference.md › 报的扩展](reference.md#报的扩展)），`clinterop -icd <x64 档 DLL>` 的 `extmem` 与 `extmemargs` 记 `SKIP`。这两项只在开发板上判。
- `extsema` 在 NVIDIA 的驱动上到 `clCreateSemaphoreWithPropertiesKHR` 就失败，回的是正值 1（不是规范里的错误码）。同一份属性表在 CTS 里也是这个排法。这一项在电脑上无法判定，以开发板结果为准。
- `vkuuid` 在电脑上多半是 `FAIL`：OpenCL 与 Vulkan 来自不同厂商时（例如 NVIDIA 的 OpenCL 驱动与 NVIDIA 的 Vulkan 驱动各有一套 UUID），两侧的 16 字节本来就不相等，程序打印两行原值再打 `FAIL step=compare object=driver UUID`。`board-checks.psd1` 的判据收 `PASS|SKIP`，因此这两项只在开发板上判，板上两侧来自同一个驱动包。
- 按 NT 句柄导入 Vulkan 导出的线性图像在 NVIDIA 的 OpenCL 上回正值 1（不是 CL 错误码）：`vkexport` 的 b 例在电脑上不通（`FAIL step=clCreateImageWithProperties object=image2d (imported) ... err=1 (positive driver code, not a CL error)`），a 例（缓冲）照样通——`OpenCL readback: 0 of 16384 bytes differ` 与 `Vulkan readback: 0 of 16384 bytes differ`。
- 电脑上 NVIDIA 的 Vulkan 无法创建 `vkexport` 的 c、d、c2 三例：多 mip 与多层的 `VK_IMAGE_TILING_LINEAR` 图像回 `VK_ERROR_FORMAT_NOT_SUPPORTED`，最优布局的可导出图像没有 `HOST_VISIBLE|HOST_COHERENT` 的内存类型（`VK_ERROR_FEATURE_NOT_PRESENT`）。三例各打印一行 `case …: SKIP (…)` 并写停住的那一步与返回码，不拉低整项。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-12 | 电脑，`clinterop -loader`（NVIDIA RTX 4070 SUPER 的 OpenCL 与 Vulkan，clinterop 1.19） | `vkexport` `FAIL`：a 例两侧读回全等，b 例按 NT 句柄导入线性图像回正值 1，c、d、c2 三例记 `SKIP`；`vkuuid` `FAIL`：两侧 UUID 不同（`driver uuid: opencl = c6560a07e0ee3e0ece9b2a45e7a4e479`、`vulkan = 8690f1c80a3f54999bf6ea2aee515602`）。两项只在开发板上判，差别见上文[电脑上的已知差别](#电脑上的已知差别) |
| 2026-10-30 | 开发板，0.0.1030.140，ARM64 与 x64，不设 `RUSTICL_FEATURES` | `luid`、`extsema` `PASS`。`extmem` `FAIL`：缓冲那一半通过（`addone: 16384 bytes on the device`），图像导入被拒：`FAIL step=clCreateImageWithProperties object=image2d (imported) param=R8G8B8A8_UNORM 64x64 row pitch 256 err=-65`，rusticl 日志 `image_desc = 4337 rejected: image row or slice pitch is set, the layout comes from the importer (count 1)`。原因是实现先按宽高把行距补齐再判，把"应用传 0"误判成"带了行距"；测试程序传的本来就是 0 |
| 2026-10-30 | 开发板，0.0.1030.956，ARM64 与 x64，设与不设 `RUSTICL_FEATURES=d3d11` | `luid`、`extmem`、`extsema` 四次都 `PASS`：导入图像时行距按应用原值 0 判。clinfo 两个架构的扩展清单与 0.0.1030.140 逐项相同。内核日志只有进程退出拆除的 `FATAL_FAULT (faulted fence 0, none in flight)`，页错误计数 0；系统日志没有 4101、4102 |
| 2026-11-14 | 电脑，`clinterop -icd <x64 档 DLL>`，`RUSTICL_ENABLE=llvmpipe`，设与不设 `RUSTICL_FEATURES=d3d11` | `extmem` `SKIP`：设备不报两项外部内存扩展 |
