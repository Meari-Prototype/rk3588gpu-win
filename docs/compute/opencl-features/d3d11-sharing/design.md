# D3D11 互操作的做法

- 文档号：`CMP-FEAT-D3D11`。

`cl_khr_d3d11_sharing` 让应用把 D3D11 的资源当 OpenCL 内存对象用。本节写本项目在 rusticl 与 gallium panfrost 里怎么做到，以及为什么这样选。外部规则见 [platform.md](platform.md)。

依据里的代码路径相对 mesa 源码树 `src/`；`driver/`、`docs/` 相对主仓库。CTS 源码指 OpenCL-CTS 的提交 `43111c0c7c7f`，依据里写作 `OpenCL-CTS 43111c0c7c7f/<路径>`。

## 一条资源要走的路

本节是零拷贝那条路：带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 的单 mip、单层二维纹理。其余资源（不带共享标志或旧式 `MISC_SHARED` 的二维纹理、多 mip 或多层里的一个子资源、缓冲、三维纹理）走[拷贝式影子](#拷贝式影子)。

1. rusticl 的入口只做参数检查，并把 COM 调用交给只在该 Windows 档编译的 C 文件（`rusticl_d3d11.c`）。Rust 经绑定调用它，不直接写 COM。
2. 这个 C 文件把 `ID3D11Resource` 转成 `IDXGIResource1`，调 `CreateSharedHandle`（`DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE`）取 NT 句柄，并取资源描述（类型、格式、宽高、`MiscFlags`）。
3. NT 句柄交给按 NT 句柄打开的导入路径：`pan_wddm_kmod_bo_import_shared_nt_handle` 先 `D3DKMTQueryResourceInfoFromNtHandle` 查询长度，再 `D3DKMTOpenResourceFromNtHandle` 打开，核对两级私有数据，最后按分配句柄导入成不拥有的 BO，见 `src/panfrost/lib/kmod/pan_wddm_kmod.c`。
4. rusticl 按 BO 与表面描述建缓冲或线性二维图像。图像的格式、行距、大小都取自打开时核过的描述，不按应用给的值重算。
   - 图像在设备上的行距是建侧私有数据里的行距：gallium panfrost 打开分配时把它作为布局的行距，`texture_map` 返回的传输对象也报这个行距。
   - 图像描述里另有一份主机一侧的行距与层距，按紧排布局填写：行距等于宽乘以像素字节数，层距等于行距乘以高。`clEnqueueMapImage` 返回给应用的行距、映射用的主机缓冲大小与 `clGetImageInfo(CL_IMAGE_ROW_PITCH)` 都取这一份，与不带主机指针的普通图像相同。
   - 映射与取消映射在两份行距之间逐行拷贝：读侧按传输对象的行距，写侧按主机行距。建侧把行距对齐到 256 字节，宽乘以像素字节数不是 256 的倍数时，两份行距不同，见 `src/gallium/frontends/rusticl/core/memory.rs` 的 `Image::map`、`sync_map` 与 `sync_unmap`。
5. 用完后关这次取到的 NT 句柄。BO 自己持有打开的引用，与 Vulkan 驱动导入交换链纹理的做法相同，见 `src/vulkan/wsi/wsi_common_win32.cpp`。

## 从资源获得分配的几条路

| 路 | 前提 | 结论 | 依据 |
|---|---|---|---|
| A：`MISC_SHARED_NTHANDLE` + NT 句柄 + 按 NT 句柄打开 | 资源由本项目的 D3D 用户态驱动建；单一分配；线性；行距是 256 B 的整数倍 | 采用。开发板实测：一张 1920×1061 的 D3D11 共享纹理按 NT 句柄打开，行距 7680、分配 8148480 字节、资源级私有数据 56 字节；Vulkan 驱动就用这条路导入交换链纹理 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| B：旧式 `MISC_SHARED` + 全局句柄 + 按全局句柄打开 | 资源建时置 `CreateShared` 而不是 `NtSecuritySharing`；kmod 需要新的两个入口（`D3DKMTQueryResourceInfo`、`D3DKMTOpenResource`） | 不做。见下节 | `[SDK: shared/d3dkmthk.h:1608-1640、1642-1662、1765-1770]` |
| C：键控互斥共享 | 应用自己按 `MISC_SHARED_KEYEDMUTEX` 建资源，并调用 `IDXGIKeyedMutex` | 不做。语义不匹配，见"同步"一节的表 | `[SDK: um/d3d11.h:1257]` |
| D：拷贝（GPU 影子纹理或 `STAGING` 资源来回拷） | 无。规范要求收不带共享标志的资源、缓冲与三维纹理 | 采用，作为 A 打不开时的路（第一期）：零拷贝打不开的二维纹理缺省走 NT 共享影子纹理的 GPU 拷贝（设 `RUSTICL_D3D11_GPU_SHADOW=0` 可退回 CPU 暂存），影子建不成或导入失败以及缓冲、三维纹理经 `STAGING` 由 CPU 搬运。代价随每次 acquire 与 release 的数据量涨，见[拷贝式影子](#拷贝式影子) | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1959-1963、5043-5054、5108-5118]` |

### 为什么不加旧式全局句柄这条路

- 收益是零：能经这条路打开的资源，与 A 是同一批（单 mip、单 array、无多重采样的 2D 纹理），见 `src/gallium/frontends/d3d10umd/Resource.cpp`。
- 代价是 kmod 加两个传输入口、两套 `D3DDDI_OPENALLOCATIONINFO` 结构（一版与二版），加拒绝对应的错误路径与单测。
- 全局句柄只在建它的会话里有效，不能给不同进程不同的访问权限 `[推断]`。A 用的 NT 句柄没有这两条限制。

### 收与不收

判定顺序固定，先便宜的先判。每一步拒绝都写对象、字段与取值，同一原因只写第一次。规范只许以下面这几条拒绝，"资源不带共享标志"、mip 与 array 层数、`BindFlags`、`CPUAccessFlags` 都不是拒绝的理由 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1959-1963、5043-5054、5108-5118]`：

| 顺序 | 判什么 | 拒绝时的结果 | 依据 |
|---|---|---|---|
| 1 | 资源维度与入口相符：缓冲入口只收缓冲，二维入口只收二维纹理，三维入口只收三维纹理 | `CL_INVALID_D3D11_RESOURCE_KHR`，日志写资源维度 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1959、5043、5108]` |
| 2 | 子资源号小于 mip 层数乘 array 层数（三维纹理为 mip 层数；缓冲不判） | `CL_INVALID_VALUE`，日志写子资源号 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5041-5042]`；CTS 的 d3d11 用例对出界的子资源号期望的也是这个码 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/misc.cpp:95-101]` |
| 3 | 资源由上下文的 D3D11 设备建：比 `ID3D11DeviceChild::GetDevice` 与上下文属性给的设备 | `CL_INVALID_D3D11_RESOURCE_KHR`，日志写资源指针 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5043-5049]` |
| 4 | 用法不是 `D3D11_USAGE_IMMUTABLE`；二维纹理不带多重采样 | `CL_INVALID_D3D11_RESOURCE_KHR`，日志写用法或采样数 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1959-1963、5043-5048、5108-5112]` |
| 5 | 格式在对照表内（规范的 37 行，加原有的 4 行线性导入格式），且对照出的 OpenCL 格式有设备按这种图像类型（二维或三维）支持 | `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`，日志写 `DXGI_FORMAT` 数值或 OpenCL 通道顺序 | 表见 `src/gallium/frontends/rusticl/rusticl_d3d11.h`；规范的表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:3483-3535]`；错误码 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5050-5054、5114-5118]` |
| 6 | `flags` 只收读写三种（0 按 `CL_MEM_READ_WRITE`） | `CL_INVALID_VALUE`，日志写 `flags` 原值 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1926-1930]` |
| 7 | 同一张资源的同一个子资源还没有对象（不限于本上下文） | `CL_INVALID_D3D11_RESOURCE_KHR`，日志写资源指针与子资源号 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5045-5047]`；CTS 在同一上下文里对同一子资源建第二次，期望的也是这个码 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/misc.cpp:79-93]` |
| 8 | 零拷贝：`CreateSharedHandle` 取 NT 句柄，再打开分配（私有数据、行距、大小） | `CL_INVALID_D3D11_RESOURCE_KHR`，日志写 `MiscFlags` 与 HRESULT，或 kmod 回来的原因行 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 9 | GPU 影子（缺省，`RUSTICL_D3D11_GPU_SHADOW=0` 时跳过）：建影子纹理、取 NT 句柄、导入 | 不拒绝，退到 CPU 暂存，日志写原因、HRESULT 与 DXGI 格式 | 见[拷贝式影子](#拷贝式影子) |
| 10 | CPU 暂存：建 `STAGING` 资源与主机缓冲 | `CL_OUT_OF_RESOURCES` 或 `CL_OUT_OF_HOST_MEMORY`，日志写 HRESULT 或字节数 | 规范的 `CL_OUT_OF_HOST_MEMORY` 一条 |

第 2 项只拒出界的号：有效下标一律收下，按该子资源的大小建对象（mip 层的宽高深逐级减半），零拷贝打不开的形状改走拷贝。第 3 项不判时，另一台设备建的资源也能导入，取得与释放的同步与拷贝却排在上下文那台设备的立即上下文上，对资源所在设备的写不起作用。第 7 项的登记在取共享句柄、建影子与暂存之前做，第二次建同一子资源不再另取句柄、另建一份；登记随对象销毁去掉，建对象中途失败时同样去掉。登记是整个进程一张表（`src/gallium/frontends/rusticl/core/d3d_share.rs`），键是 API 种类、资源指针与子资源号：规范的条件是"这个子资源已用 `clCreateFromD3D11Texture2DKHR` 建过对象"，没有限定上下文，另一个上下文对同一子资源再建同样被拒。

这一层按 `panvk_ext_mem_win32.h` 的写法做成只依赖标准头的纯函数，主机单测直接包含。

## 拷贝式影子

不带共享标志的资源，底层分配是 D3D 用户态驱动经运行时回调建的设备分配，KMT 层能否共享由运行时按应用的 `MiscFlags` 定，rusticl 用自己的 KMT 设备打不开它；应用一侧也取不到驱动句柄或共享句柄：`ID3D11Resource`、`IDXGIResource`、`IDXGIResource1` 都没有取驱动句柄的方法 `[SDK: um/d3d11.h:2251-2264；shared/dxgi.h:607-624；shared/dxgi1_2.h:769-787]`，`GetSharedHandle` 与 `CreateSharedHandle` 对不带共享标志的资源失败 `[参考: ext-src\ms-sdk-api-d3d-share-interop\nf-dxgi1_2-idxgiresource1-createsharedhandle.md:115]`。规范又要求照样收下，只要求内容在 acquire 与 release 两个边界上一致，所以另建一份 CL 能用的存储，在这两个边界上拷。

选路只看维度、`MiscFlags`、形状与 GPU 影子开关，判定在 `rusticl_d3d11.h` 的 `rusticl_d3d11_route`。开关是环境变量 `RUSTICL_D3D11_GPU_SHADOW`，缺省打开，值恰为 `0` 时关闭，每次建对象时读：

| 资源 | 路 | CL 对象 |
|---|---|---|
| 二维纹理，带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`，单 mip、单层 | 零拷贝（上面"一条资源要走的路"，原有做法） | 按 NT 句柄导入的线性二维图像 |
| 其余二维纹理：不带标志、旧式 `MISC_SHARED`、多 mip 或多层里的一个子资源 | 缺省 GPU 影子；设 `RUSTICL_D3D11_GPU_SHADOW=0` 时 CPU 暂存 | 按影子的 NT 句柄导入的线性二维图像；走 CPU 暂存时是普通的 rusticl 二维图像 |
| 缓冲；三维纹理的一个 mip；GPU 影子建不成或导入失败的二维纹理 | CPU 暂存 | 普通的 rusticl 缓冲或二维、三维图像 |

GPU 影子缺省打开的依据是开发板实测：早期驱动包 30.0.1207.1025 上 CTS 二维两组导入成功的影子（`R16G16B16A16_FLOAT` 127×125 四层 mip、`R8G8B8A8_UNORM` 2048×2048）曾因 release 拷回判据错看主机读回标志与 acquire 栅栏等待时机导致读回出错，当时临时切回缺省 CPU 暂存；修复两处根因后，三架构 `clinterop-shadow`（30.26.1216.415）与完整 OpenCL CTS `cts-d3d11`（30.26.1219.1202，`RUSTICL_D3D11_GPU_SHADOW=1`，268/268 全过、16.57 s、klog `E=0`）均在开发板通过，因此恢复缺省打开，保留 `RUSTICL_D3D11_GPU_SHADOW=0` 作强制退回 CPU 暂存的恢复手段。

- GPU 影子：在上下文的 D3D11 设备上建一张二维纹理，宽高是子资源的宽高，单 mip、单层、格式同应用的资源、`D3D11_USAGE_DEFAULT`，`MiscFlags` 为 `SHARED | SHARED_NTHANDLE`，`BindFlags` 依次试 `SHADER_RESOURCE | RENDER_TARGET`、`SHADER_RESOURCE`、0；再 `CreateSharedHandle(READ | WRITE)` 取 NT 句柄，按零拷贝同一条导入路径导入。影子满足导入侧"单 mip、单层"的核对，D3D 用户态驱动与 kmod 不用改。运行时按 NT 句柄共享的严格校验拒了格式时（D3D11.1 扩展共享的格式表没有 RG 双通道格式 `[参考: ext-src\ms-win32-dxgi-formats-fl111\direct3d-11-1-features.md:174-225]`），退到 CPU 暂存，慢但结果对。
- CPU 暂存：建一份 `STAGING` 资源（CPU 读写）与一块紧排的主机缓冲。缓冲的 `STAGING` 大小同应用的缓冲，结构化缓冲照抄 `BUFFER_STRUCTURED` 与步长；纹理的 `STAGING` 是这个子资源的大小、单 mip。`Map` 回来的行距与层距按 `RowPitch`、`DepthPitch` 逐行搬成紧排，CL 一侧按紧排读写。
- 拷贝都用立即上下文的 `CopySubresourceRegion`（源盒为空，拷整个子资源），运行时自己把两个 COM 指针换成驱动句柄。

acquire 与 release 时插的拷贝，三条同步路都插：

| 路 | acquire | release |
|---|---|---|
| 共享栅栏 | 持锁：GPU 影子排 `CopySubresourceRegion(影子 ← 子资源)`；CPU 暂存 `CopySubresourceRegion(STAGING ← 子资源)` 再 `Map(READ)` 拷进主机缓冲（阻塞到 D3D11 做完这次拷贝）。拷入排在取点与 `Signal` 之前，`Signal` 前后各 `Flush` 一次，CL 等到的点覆盖拷贝。CPU 暂存的主机缓冲在 acquire 命令执行时（GPU 等待之后）写进 CL 对象 | CPU 暂存的读回排成一条内部命令，排在本命令之前、只依赖本队列此前提交的工作；本命令的提交末尾推 release 栅栏。`Wait` 照排；有要拷回的对象时应用线程等那条读回做完（不等本命令），再持锁拷回：CPU 暂存 `Map(WRITE)` 写进 `STAGING` 再拷回子资源，GPU 影子排 `CopySubresourceRegion(子资源 ← 影子)`。GPU 影子的拷回也在等完之后排，不只靠排在前面的 `Wait`，拷回就不依赖 D3D11 一侧的 GPU 等待是否生效 |
| 事件查询 | 持锁：拷入，再 `Flush` 加事件查询等 D3D11 做完 | 读回同上；应用线程等本队列此前提交的工作做完，持锁拷回，再排空 D3D11 |
| 用户同步 | 应用只同步它自己的工作，实现插入的拷入仍由实现排序：持锁拷入，有 GPU 影子时再用事件查询等拷贝做完 | 读回同上；有要拷回的对象时应用线程等本队列此前提交的工作做完，再持锁拷回 |

- `CL_MEM_READ_ONLY` 的对象不拷回；`CL_MEM_WRITE_ONLY` 照样拷入：内核可能只写一部分，拷回时没写到的地方要保持原值。
- 对立即上下文的调用（拷贝、`Map`、`Unmap`）与栅栏一样只在应用调用 acquire 或 release 的线程上、持 `InteropLock`、入口返回之前做；队列工作线程只做 CL 一侧对主机缓冲的读写，不碰 D3D11，理由见[线程归属](#线程归属)。用户同步这条路原来不建同步状态，现在为拷贝建一份只有立即上下文的状态（`rusticl_d3d11_sync_init_context`），不建栅栏。
- 同一个队列上同时只排一条读回：读回的依赖是本队列此前提交的最后一个事件（`Queue::last_event`），CL 的各队列按入队顺序执行，读回读到的就是本命令之前那份 CL 工作写下的内容。
- 读回那条命令没执行（它依赖的此前工作失败）时，CPU 暂存的主机缓冲不是 CL 写的内容，不拷回，D3D11 的资源保持 acquire 之前的内容，日志写一行原因。判据是 `rusticl_d3d_wait.h` 的 `rusticl_d3d_copy_back`（读回跑过、且对象要拷回）。
- 显存与内存：GPU 影子每个子资源一张影子纹理；CPU 暂存每个对象一份 `STAGING` 加一块主机缓冲。都随 CL 对象销毁放掉，影子与 `STAGING` 持应用资源的一份 COM 引用。

建对象时写选路日志，同一个入口、同一条路、同一个理由只在第一次与每 1000 次写一行，带计数；退到 CPU 暂存时另写退回的原因、HRESULT 与 DXGI 格式。日志行见[参考 › 选路日志](reference.md#选路日志)。

## 上下文与 D3D11 设备的关系

用这组接口的上下文必须带 `CL_CONTEXT_D3D11_DEVICE_KHR` 建出来，属性值是资源所在的那台 `ID3D11Device`。

建上下文时的判定：

| 情况 | 结果 | 依据 |
|---|---|---|
| 属性值为 NULL | 等于没指定 D3D11 设备，上下文仍然正常建立 | 属性的缺省值是 NULL `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3304-3310]`；`CL_INVALID_D3D11_DEVICE_KHR` 只对非 NULL 的值判 |
| D3D11 设备与某台 OpenCL 设备不在同一个适配器上（按适配器 LUID 比），或 OpenCL 设备不报 LUID | `CL_INVALID_D3D11_DEVICE_KHR`，日志写 D3D11 设备的 LUID 与原因 | 属性值要是"能与这些设备互操作的 D3D11 设备" `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3484-3491]`。本实现靠 NT 句柄在 OpenCL 设备的适配器上打开 D3D 的分配，只有同一个适配器上的设备能互操作，与 `clGetDeviceIDsFromD3D11KHR` 同一判据 |
| 同时带 `CL_GL_CONTEXT_KHR`（非空） | `CL_INVALID_OPERATION` | 同时指定 D3D11 与另一图形 API 的互操作 `[参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3492-3495]` |
| 开关没开 | `CL_INVALID_PROPERTY`：属性名不被接受 | 扩展不报时这个属性不是支持的属性名 |

不报 LUID 的 OpenCL 设备（x64 档的 llvmpipe）因此不能按 D3D11 设备建上下文，D3D11 互操作只在开发板上可用。

上下文没带 D3D11 设备时，各入口的结果：

| 入口组 | 上下文没带设备时 | 依据 |
|---|---|---|
| 建对象：`clCreateFromD3D11Texture2DKHR`、`clCreateFromD3D11BufferKHR`、`clCreateFromD3D11Texture3DKHR` | `CL_INVALID_D3D11_RESOURCE_KHR`，检查放在资源检查之前 | 规范把"上下文不是按建资源的那台 D3D11 设备建的"归到这个码，`CL_INVALID_CONTEXT` 只用于上下文本身无效 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5040、5043-5049]` |
| 取得与释放 | `CL_INVALID_CONTEXT`，在对象检查之前判 | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7422-7423、7504-7505]` |

建对象侧的检查放在三个入口的资源检查之前（取资源描述之前），先把上下文判掉。这样同一张已导入的资源不会被参数检查与共享句柄那几步再访问。"不带设备的上下文对同一张纹理再建一次"的反向检查因此不会触发二次导入。

## acquire 与 release 的同步

`CL_CONTEXT_INTEROP_USER_SYNC` 为真时，全部同步由应用做，实现不动。为假时实现要在两个设备的命令流之间排顺序。三种做法：

| 做法 | 怎么做 | 好处 | 代价 |
|---|---|---|---|
| 事件查询 | 在 D3D11 立即上下文上 `Flush`，再插一个 `D3D11_QUERY_EVENT`，CPU 轮询到完成为止 | 只要 D3D11 能用即可，不依赖设备代次 | CPU 阻塞；排空的是整个 D3D11 上下文，不是这一份资源；每次 acquire 与 release 各摊一次 |
| 键控互斥 | 资源建时带 `MISC_SHARED_KEYEDMUTEX`，两侧对 `IDXGIKeyedMutex` 取放同一个键 | 不需要额外栅栏对象 | 要求应用用了键控互斥建资源；D3D 用户态驱动不实现键控互斥 DDI，互斥由运行时做，见[跨进程共享资源](../../../d3d-umd/resources/shared-resources/README.md) |
| 共享栅栏 | 建可共享的监视栅栏并导出 NT 句柄（每个上下文一个 acquire 栅栏，每个 CL 队列一个 release 栅栏）；D3D11 一侧用 `ID3D11DeviceContext4::Signal` 与 `Wait` 把点排进队列，CL 一侧用 GPU 等待与 GPU 信号 | 不阻塞 CPU；只等这一份资源前后的命令 | 依赖 D3D11 设备是 5 代、上下文是 4 代；多几个栅栏对象与每次一次 GPU 等待 |

选定共享栅栏，事件查询退作后备：

1. acquire：在 D3D11 立即上下文上 `Signal(acquire 栅栏, v)`（该点排在 D3D11 此前命令之后），再让 CL 的提交在 GPU 侧等 `acquire 栅栏 ≥ v`。rusticl 经 `fence_server_sync` 把等待排进 CL 的队列，不需要新增 CL 侧的同步口。
2. release：CL 的提交末尾把本队列的 release 栅栏推到点 `w`，D3D11 一侧在应用此后的命令之前插 `Wait(该队列的 release 栅栏, w)`。
3. 设备或上下文取不到 5 代、4 代接口时，退回事件查询，并写一行日志说明退化。

依据：`ID3D11Device5::CreateFence`、`OpenSharedFence` `[SDK: um/d3d11_4.h:1029、1037]`；`ID3D11Fence::CreateSharedHandle` `[SDK: um/d3d11_3.h:4316]`；`ID3D11DeviceContext4::Signal`、`Wait` `[SDK: um/d3d11_3.h:5813-5826]`；`D3D11_QUERY_EVENT` 与 `Flush` `[SDK: um/d3d11.h:6445、8557]`。

### 同步的实现

两个入口在 `api/memory.rs`，选路与栅栏的点在 `core/d3d11.rs`，COM 调用在 `rusticl_d3d11.c`。一个 OpenCL 上下文只有一份同步状态：第一次 acquire 时建一次，之后每次 acquire 与 release 都用它，上下文销毁时毁。

记账：两个入口按同一张表判，拒绝时日志写对象名、字段名、取值与原因，同一原因只写第一次。取得状态与"同一资源的同一子资源只有一份对象"的登记记在三种 D3D 互操作 API 共用的记账里（`src/gallium/frontends/rusticl/core/d3d_share.rs`），本扩展的判定次序、错误码与日志不变。原因文本按调用与字段分开：不是 D3D11 对象、已 acquire、acquire 时表里重复、未 acquire、release 时表里重复各一句，五种互不相同，日志里分得出是哪一次调用。

| 情况 | 错误码 |
|---|---|
| `num_objects` 为 0 且 `mem_objects` 为 NULL | `CL_SUCCESS`：不同步、不改状态，只排一条空命令给出事件 |
| `num_objects` 为 0 而 `mem_objects` 不为 NULL，或大于 0 而为 NULL | `CL_INVALID_VALUE` |
| 队列的上下文没带 D3D11 设备 | `CL_INVALID_CONTEXT` |
| 对象不是按 D3D11 资源建的 | `CL_INVALID_MEM_OBJECT` |
| 重复 acquire，或同一个对象在 `mem_objects` 里出现两次 | `CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR` |
| 未 acquire 就 release | `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` |
| 未 acquire 就把对象交给内核命令（`clEnqueueNDRangeKernel`） | `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` |

前六行照两个入口的错误表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7409-7427、7491-7510]`；两个专用码的取值见 `[SDK: include/CL/cl_d3d11.h:76-78]`。状态在入队时改，入队失败时退回原值：后面的 release 与内核按队列顺序看到的是同一个状态。

设参数时不判取得状态，内核命令入队时才判。`clSetKernelArg` 只把对象绑到内核上，因此应用可以先设参数、再 acquire。规范只说未取得就使用 D3D11 对象时行为未定义，实现可以让命令失败并把事件状态置为 `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7386-7392]`；本实现在入队时就回这个码，属于"行为未定义"允许的范围。Khronos CTS 的 d3d11 用例先 acquire，再设参数与入队，见 CTS 源码的 `test_conformance/d3d11/texture2d.cpp`，取得与使用之间以入队为界。`clEnqueueNDRangeKernel` 在全部参数校验之后、命令入队之前遍历内核的参数表，对 D3D11 对象判取得状态，没取得回 `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR` 并写一行日志。`clEnqueueTask` 转调同一个入口，检查随之生效。

acquire 与 release 成功入队后各写一行日志，内容是首个对象、对象数、走的同步路径与结果：

```
rusticl: cl_khr_d3d11_sharing: clEnqueueAcquireD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = shared fence result = CL_SUCCESS
rusticl: cl_khr_d3d11_sharing: clEnqueueReleaseD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = shared fence result = CL_SUCCESS
```

`sync path` 一栏有三种取值：`user sync`、`shared fence`、`event query`。多对象时只写第一个对象的指针，个数写在 `count`。拒绝时不写这两行，拒绝日志已经带原因。release 走事件查询时，这一行在 CL 队列排空与 D3D11 队列排空之后写。

共享栅栏这条路，第一次 acquire 时按下面的顺序建一次：

1. 取立即上下文，再查询 `ID3D11DeviceContext4`。
2. 查询 `ID3D11Device5`（引用留在同步状态里，之后建 release 栅栏还要用），调 `CreateFence(0, D3D11_FENCE_FLAG_SHARED)` 建可共享的 acquire 栅栏。
3. 调 `ID3D11Fence::CreateSharedHandle` 取 NT 句柄，访问权限传 `GENERIC_ALL`；资源那条取句柄时传的是 `DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE`，两条不同，见 `src/gallium/frontends/rusticl/rusticl_d3d11.c`。
4. 这个句柄只表示 acquire 栅栏已建成，随即关掉；选定共享栅栏这条路。

CL 一侧导入的 pipe_fence 只能在导入它的设备的管线上下文里等待或推点。一个上下文可以有几台 CL 设备（例如 `RUSTICL_ENABLE` 列了两个驱动），因此 acquire 栅栏按设备各导入一份：某台设备的队列第一次 acquire 时，应用线程持锁为 acquire 栅栏另取一个 NT 句柄（`CreateSharedHandle` 对同一个栅栏可调多次，每次得到一个独立的句柄），交给这台设备的 `create_fence_win32` 导入，导入后关掉句柄，记进上下文的 acquire 栅栏表。队列只等自己设备上的那份。某台设备取句柄或导入失败时不再重试，这台设备上的 acquire 照样由 D3D11 `Signal`，改由队列工作线程在 CPU 上等 acquire 栅栏到这一点（`SetEventOnCompletion` 加 `WaitForSingleObject`，不限时；设备丢失时完成值是 `UINT64_MAX`，立即满足）；别的设备不受影响，选路也不变。等之前队列工作线程先冲刷本队列的管线上下文：本队列此前 release 的信号可能尚未提交，D3D11 排在这一点之前的 `Wait` 正等着它。不在应用线程上持锁等 D3D11 做完：D3D11 可能排着某个队列 release 点的 `Wait`，那个 release 又等着应用随后才置位的用户事件，应用线程停在锁里就永远调不到 `clSetUserEventStatus`，别的线程也卡在锁上。CPU 等待本身失败时，这条 acquire 命令按失败处理，日志写原因（同一原因只写第一次、之后计数）。

release 栅栏每个 CL 队列一个，不在这里建：某个队列第一次 release 时，应用线程持锁建一个（同样是 `CreateFence` 加 `CreateSharedHandle`），在该队列的设备上导入，记进上下文的 release 栅栏表。

每个栅栏只有一个信号方，各有一个 64 位点计数，第一个点是 1。点 0 不用：两侧等 0 都立刻满足，等 0 等于没等。

- acquire：在 acquire 栅栏上取点 v，D3D11 立即上下文 `Signal(acquire 栅栏, v)`，CL 的提交在 GPU 侧等本队列设备导入的那份 `acquire 栅栏 ≥ v`。
- release：在本队列的 release 栅栏上取点 w，CL 的提交末尾把它推到 w，D3D11 立即上下文 `Wait(本队列的 release 栅栏, w)`。

调用都只排队，不阻塞 CPU。代价：每个上下文一个 acquire 栅栏（每台 acquire 过的设备各一份导入）、每个 release 过的队列一个 release 栅栏；每个 acquire 一次 GPU 信号与一次 GPU 等待，每个 release 一次 GPU 信号与一次 D3D11 一侧的 GPU 等待；应用在 acquire 与 release 之间若自己再动这份资源，顺序由它负责。

#### 为什么每个栅栏只有一个信号方

系统按"已排进去的最大信号值"核对监视栅栏的信号：同一个栅栏上已排进一个较大的信号值时，再排一个较小的值被拒。

- 电脑实测 WARP：一台设备的立即上下文排了 `Wait(3)`、`Signal(4)` 之后，另一台设备 `Signal(3)` 回 `E_INVALIDARG`（`0x80070057`），栅栏停在原值；同一个栅栏上先 `Signal(5)` 到点后再 `Signal(3)`，同样回 `E_INVALIDARG`，完成值仍是 5。见 `rusticl_d3d11_sync_test.c` 的诊断行。
- 内核接口层对同一情形的实测是 `D3DKMTSignalSynchronizationObjectFromGpu` 回 `0xC000000D`。

一个栅栏上有两个信号方时，两方排信号的先后不按点的大小，较小的点排在较大的点之后就被拒，等这一点的一方永远停住：

- D3D11 与 CL 共用一个栅栏：最常见的循环"acquire、内核、release、acquire"里，第二次 acquire 的 `Signal(v')` 由应用线程直接排进去，release 的点 w（小于 v'）要等 CL 队列工作线程执行到 release 那条命令才排；w 被拒，D3D11 永远等在 `Wait(w)` 上。
- 同一个 CL 上下文的几个队列共用一个 release 栅栏：点按入队顺序分配，各队列的工作线程排信号与 GPU 执行信号的顺序都不定。先执行的大点让 D3D11 在更小点上的等待提前放行，D3D11 在那个队列写完之前就读；若改成推 w 之前先等 w - 1，又给互不相干的队列加了规范没有的依赖：队列 A 的 release 取 w - 1、等待表里有尚未置位的用户事件，队列 B 的 release 取 w，应用先 `clFinish(B)` 再置位用户事件时 B 永远不返回。

因此 acquire 栅栏只由 D3D11 的立即上下文发信号：取点与 `Signal` 在一把锁里做完，点按大小排进同一个按序执行的立即上下文。release 栅栏每个队列一个，只由该队列发信号：取点与入队在同一把锁里做完，同一队列的点按大小入队；rusticl 的队列工作线程按入队顺序执行命令（依赖失败时的收尾工作也在原位置执行），信号按点的大小排进去，值逐点前进。队列之间没有 GPU 上的等待，也不需要允许栅栏回退。

#### release 栅栏表

上下文的 release 栅栏表每一项是一个栅栏、导入它的 CL 设备与当前用它的队列（弱引用，不让队列活着）。release 时按以下顺序取本队列的栅栏：

1. 表里有本队列的一项：用它。
2. 有一项的队列已销毁、栅栏上最后分配的点已到（`GetCompletedValue` 不小于它），且栅栏在本队列的设备上导入：本队列接手，从最后一个点往上接着推。前两个条件保证原队列不会再推点、D3D11 也没有排着的等待，栅栏仍单调；第三个条件保证本队列的管线上下文能推这个栅栏，别的设备导入的栅栏不接手。
3. 表未满（上限 64 项）：新建一个。
4. 表已满且没有可接手的项，或建栅栏、取句柄、CL 侧导入失败：这次 release 退回在应用线程上等本队列此前提交的工作做完再返回（与 D3D11 不收 `Wait` 时同一做法），日志写原因，同一原因只写第一次、之后计数。下一次 release 再按 1～4 试。

栅栏的生命期：表项与入队的 release 命令各持一份引用，最后一份引用放掉时才毁。毁时先看栅栏上最后分配的点到了没有，没到就在 CPU 上等（`SetEventOnCompletion`），再放 `ID3D11Fence` 的引用。D3D11 一侧排着的 `Wait` 都不大于最后分配的点，这一点到了，它们都已满足，放引用时 D3D11 不再有等这个栅栏的命令；这一顺序不依赖 D3D11 运行时自己是否为排着的 `Wait` 持有引用。表项只在上下文销毁时放；队列销毁时它的栅栏留在表里，等下一个队列接手。

等待的时限：上下文销毁时，表里的栅栏共用一个总时限 5 秒，按表的顺序依次毁，每个栅栏只用前面剩下的时间；时间用完后的栅栏不再等。这样销毁上下文最多阻塞 5 秒，不随表的项数（最多 64）增长。栅栏的最后一份引用在上下文销毁之后才由入队的 release 命令放掉时，单个栅栏最多等 5 秒。到时限仍没到点时照样放引用，写一行日志。设备丢失时完成值是 `UINT64_MAX`，不会等满。

#### 锁

同步状态带一把锁（C 侧的 `SRWLOCK`），保护各栅栏的点计数、acquire 与 release 两张栅栏表、惰性建的事件查询对象，以及设备与立即上下文上的调用。Rust 侧只经 `InteropLock` 调这些函数，持锁的线程负责放锁。两张栅栏表各有一把 Rust 的 `Mutex`，只在持 `InteropLock` 时取（先 `InteropLock`，后表的锁）。

- acquire：取本队列设备的 acquire 栅栏（必要时导入）、取点到 `Signal` 排好整段持锁。`Signal` 失败时点退回。这台设备导入失败时同样取点、`Signal`，另取 acquire 栅栏 `ID3D11Fence` 的一份引用交给这条命令，放锁后由队列工作线程在 CPU 上等，不持锁；引用随命令释放，栅栏活到等完。
- release：取本队列的 release 栅栏（必要时建）、取点、CL 一侧的信号入队、D3D11 的 `Wait` 排好整段持锁。入队失败时在同一把锁内把点退回，栅栏上不留没有信号方的点。`Wait` 排在此后任何 acquire 的 `Signal` 之前。冲刷 CL 队列、等读回那条命令与拷回都不持锁。
- 事件查询：`drain` 持锁；release 在 CPU 上等读回那条命令时不持锁。`drain` 只在这条路上用：这条路上 D3D11 不等任何 CL 栅栏，持锁等 D3D11 做完不依赖 CL 一侧与应用之后的调用。
- 队列工作线程不取这把锁：它只用导入的 pipe_fence，或在 CPU 上等 `ID3D11Fence` 自己的完成事件，不访问 C 侧状态，也不调立即上下文。
- 事件的状态锁：rusticl 每个事件有一把状态锁（`Event` 的 `state`），队列工作线程执行一条命令的工作（work）期间不持它，执行完再取锁置状态，见 `src/gallium/frontends/rusticl/core/event.rs` 的 `Event::call`。acquire 在 CPU 上等 acquire 栅栏的这段时间里，应用线程查询这条命令事件的状态（`clGetEventInfo` 的 `CL_EVENT_COMMAND_EXECUTION_STATUS`，此时为 `CL_QUEUED`）、注册回调（`clSetEventCallback`，回调在事件到达对应状态时执行）、冲刷等待表含这个事件的另一个队列（`clFlush`）都立即返回，也能调 `clSetUserEventStatus` 放行 D3D11 所等的 release。

#### 线程归属

D3D11 的立即上下文同一时刻只许一个 CPU 线程调用 `[参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:7005]`，应用线程在 acquire 与 release 前后随时可能在用它。因此两条路上对 D3D11 的调用（`Signal`、`Wait`、事件查询的 `Flush` 与 `GetData`）全部在应用调用 acquire 或 release 的那个线程上、入口返回之前完成，不放进 rusticl 的队列工作线程。队列工作线程只做 CL 一侧的两件事：GPU 等待（`fence_server_sync`）与 GPU 信号（`fence_server_signal`），这两件用的是 CL 的管线上下文，不访问 D3D11。唯一的例外是导入 acquire 栅栏失败的设备：它的队列工作线程在 CPU 上等 acquire 栅栏，只用 `ID3D11Fence` 自己的 `GetCompletedValue` 与 `SetEventOnCompletion`，这两个方法任意线程可调，不经立即上下文。

| 步骤 | 线程 | 时机 |
|---|---|---|
| acquire：取本队列设备的 acquire 栅栏（这台设备第一次时另取句柄并导入） | 应用线程，持锁 | 入队之前 |
| acquire：分配点 v、D3D11 `Signal(acquire 栅栏, v)` | 应用线程，持锁 | 入队之前 |
| acquire：CL 在 GPU 侧等本设备导入的那份到 v | 队列工作线程 | 执行到这条命令时 |
| acquire（本设备导入失败）：冲刷本队列，在 CPU 上等 acquire 栅栏到 v | 队列工作线程，不持锁 | 执行到这条命令时 |
| release：取本队列的 release 栅栏（第一次时建并导入） | 应用线程，持锁 | 入队之前 |
| release：在本队列的栅栏上分配点 w | 应用线程，持锁 | 入队之前 |
| release：D3D11 `Wait(本队列的 release 栅栏, w)` | 应用线程，持锁 | 入队成功之后、入口返回之前 |
| release：冲刷 CL 队列（不等它做完），发出读回那条命令与本命令 | 应用线程 | 入队成功之后 |
| release：读回把 CPU 暂存的 CL 对象读进主机缓冲 | 队列工作线程 | 命令按队列顺序执行到读回时 |
| release：CL 把本队列的 release 栅栏推到 w | 队列工作线程 | 执行到本命令时（读回之后） |
| release：等读回那条命令做完（有要拷回的对象、或这条同步路没有 GPU 保序时） | 应用线程，不持锁 | `Wait` 排好、放锁之后 |
| release：拷回（CPU 暂存 `Map(WRITE)` 到 `STAGING` 再拷；GPU 影子排 `CopySubresourceRegion`） | 应用线程，持锁 | 等读回之后、入口返回之前 |
| 毁 release 栅栏（先等最后一个点） | 销毁上下文的线程（总时限 5 秒）；或放最后一份引用的线程（单个 5 秒）；不持锁 | 上下文销毁时；栅栏还被入队的 release 命令引用时，在那条命令释放之后 |

release 的规定是：入口返回后，应用再发出的 D3D11 命令排在等待表里的事件与此前提交到该队列的 CL 工作之后 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7475-7481]`；上下文带 `CL_CONTEXT_INTEROP_USER_SYNC = CL_TRUE` 时改由应用保证 `[参考: 同文件:7482-7487]`。`Wait` 在入口返回前排进 D3D11，这一条的两半都满足。入口本身只在应用线程上等本队列此前提交的工作：等待表里若有应用在入口返回之后才置位的用户事件，等它就等于自己等自己（应用在等入口返回，入口在等应用置位），所以入口不等它，改由队列在工作到它时消化；拷回排在入口返回之前，release 事件在拷回之后才完成，应用要更严格的顺序就等这个事件。

release 入口返回时 CL 一侧的信号可能尚未提交。监视栅栏允许 GPU 等一个尚未信号的点，`Wait` 只把等待排进 D3D11 的队列。release 随后冲刷 CL 队列，信号的提交不依赖应用再调 `clFlush` 或 `clFinish`；应用 release 之后直接在 D3D11 上阻塞（例如 `Map` 一张暂存纹理）也不会互等。

不会死锁的理由：队列 Q 推到 w 只依赖 Q 自己在这条命令之前的工作，以及 release 的等待表（应用给的用户事件与别的队列的事件），不依赖 D3D11 在 w 之后的进度，也不依赖别的队列的 release：每个队列的 release 栅栏只有它自己一个信号方，不等别的点。此前 acquire 的 CL 等待点 v 在 acquire 时已由 D3D11 交出。下一次 acquire 的 `Signal(acquire 栅栏, v')` 排在 D3D11 的 `Wait(Q 的 release 栅栏, w)` 之后，CL 一侧对 v' 的等待排在 Q 推 w 之后。剩下的依赖都是规范规定的或应用自己加的：

- 应用在 Q 的 release 返回之后发出的 D3D11 命令（包括另一队列此后的 acquire 在 D3D11 一侧排的 `Signal`）要等 Q 的 release，这是规范对 release 的要求。Q 的 release 等着一个尚未置位的用户事件时，此后的 acquire 在 CL 一侧也跟着等，直到应用置位它。
- 等待表里放了要等 D3D11 进度、或要等 CL 别的工作才置位的用户事件，属于应用自己造成的循环。
- 入口在应用线程上不等等待表，也就不用等"应用之后才置位的用户事件"：读回那条命令只依赖本队列此前提交的工作，此前的工作要等这样的用户事件时，那是应用自己给此前的工作加的依赖。

acquire 的 `Signal` 之后立即在应用线程上 `Flush` 一次立即上下文，作为最后的保障。电脑实测：WARP 与 NVIDIA 硬件设备上，立即上下文里排着一次清屏、不经本实现直接 `Signal` 且之后不再调 D3D11，栅栏都在 2 秒内到点，即这两个运行时已自行交出 `Signal`（D3D11 用户态驱动的 DDI 里没有栅栏信号这一项）。D3D11 的文档不保证这一点：某个驱动若把信号留在立即上下文的命令缓冲里，而应用 acquire 之后不再调 D3D11、只在 CL 一侧阻塞，CL 一侧在 GPU 上等的点永远不满足。`Flush` 不等待，代价只是提前交出已排的命令。实测与这次 `Flush` 都见 `rusticl_d3d11_sync_test.c`。

#### CL 一侧失败时

D3D11 一侧排进 `Wait(Q 的 release 栅栏, w)` 之后，点 w 不到，D3D11 在这之后的命令就永远不执行。rusticl 一侧的处理：

- 取不到本队列的 release 栅栏（表满、建或导入失败）：不排 `Wait`，release 在应用线程上等本队列此前提交的工作做完再返回（判据见 `rusticl_d3d_wait.h`），见上面的"release 栅栏表"。

- release 入队失败（等待表里已有失败的事件等）：不排 `Wait`，点 w 退回，入口返回错误码，对象仍记作已 acquire。
- 等待表里的事件、或同一队列前面的命令在执行时失败：队列工作线程不执行 release 这条命令，但改为执行它的收尾工作，照样把栅栏推到 w 并冲刷，事件状态记为失败。收尾工作的机制是 `Event::set_fallback`，见 `src/gallium/frontends/rusticl/core/event.rs`。
- D3D11 不收 `Wait`（`Wait` 返回失败的 HRESULT）：日志写 HRESULT，release 改为在应用线程上等本队列此前提交的工作做完再返回。
- GPU 信号本身没有交出（`fence_server_signal` 的 GPU 信号被拒）：`fence_server_signal` 没有返回值，补救在 gallium panfrost 里做。`panfrost_fence_server_signal` 先在 CPU 上等 CL 上下文已交出的作业做完（最多 5 秒，超时时先销毁 CL 上下文的组再推，随后重建上下文），再用 CPU 信号把 release 栅栏推到 w，并记上下文失败，这一批 CL 事件报 `CL_OUT_OF_RESOURCES`；D3D11 一侧的 `Wait` 随之放行。日志写一行 `panfrost: fence_server_signal GPU signal failed`，带返回值、组号、同步对象、点与 CPU 一侧两次调用的返回值。CPU 信号也失败时另写一行 `panfrost: fence_server_signal CPU push failed too`，这时 D3D11 一侧停在这次 `Wait` 上，直到设备被判丢失。规则见[外部内存与同步的设计](../external/design.md)。

事件查询这条路：acquire 在 D3D11 立即上下文上 `Flush`，插一个 `D3D11_QUERY_EVENT`，CPU 轮询 `GetData` 到完成为止；release 在应用线程上等本队列此前提交的工作做完，拷回之后 `Flush` 加一次事件查询。代价：每次 acquire 与 release 都阻塞 CPU；排空的是整个 D3D11 上下文与整个 CL 队列（此前提交的那一部分），不是这一份资源。

两条路的代价正好相反：共享栅栏每 acquire 多一次 GPU 同步（信号加等待），事件查询每 acquire 多一次 CPU 等待。

退回条件，按代码里的先后判，见 `src/gallium/frontends/rusticl/rusticl_d3d11.c`：

| 判点 | 退回后 |
|---|---|
| 无法获得 `ID3D11DeviceContext4` | 事件查询，日志写这一次调用与 HRESULT |
| 无法获得 `ID3D11Device5` | 同上 |
| acquire 栅栏的 `CreateFence` 失败 | 同上 |
| acquire 栅栏的 `CreateSharedHandle` 失败 | 同上；已取的 4 代上下文、5 代设备与栅栏的引用都放掉，只留事件查询要用的立即上下文与设备 |

上面每一条退回各写一行日志，内容是调用名、判点、取得的 HRESULT，以及退回后采用哪条路。选路只做一次：这些行在一个上下文里最多出现一次，不会每次 acquire 都写。

选定共享栅栏之后的失败不改选路：

- 某台设备为 acquire 栅栏另取句柄或 CL 侧导入失败：这台设备上的 acquire 改由队列工作线程在 CPU 上等 acquire 栅栏到点，见"acquire 与 release 的同步"开头一段。日志写 HRESULT 或句柄；此后这台设备的每次 acquire 再按另一个原因计数。同一原因只写第一次、之后计数。
- release 栅栏取不到：只退回这一次 release，见"release 栅栏表"。

两条路都要立即上下文。无法获得立即上下文时按硬失败处理：acquire 返回 `CL_INVALID_D3D11_DEVICE_KHR`，日志写调用与 HRESULT。

第一次选定路径时写一行日志说明走哪条路。三种取值各一行：

```
rusticl: cl_khr_d3d11_sharing: shared fence path selected, acquire and release sync on the GPU
rusticl: cl_khr_d3d11_sharing: event query path selected, acquire blocks the CPU until the D3D11 queue drains and release drains the CL queue
rusticl: cl_khr_d3d11_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync
```

`CL_CONTEXT_INTEROP_USER_SYNC` 为 CL_TRUE 时不建栅栏、不调 D3D11 的任何接口：两个入口只记账，并按队列顺序排一条空命令。选路、点的上限与记账这几件事写成只依赖标准头的纯函数，主机单测在 `rusticl_d3d11_test.c` 里输入了用户同步的真假两种、栅栏建没建成的两种，以及记账四个布尔的十六种组合。

依据：`ID3D11Device5::CreateFence` `[SDK: um/d3d11_4.h:1037]`；`D3D11_FENCE_FLAG_SHARED` `[SDK: um/d3d11_3.h:2206]`；`ID3D11Fence::CreateSharedHandle` `[SDK: um/d3d11_3.h:4180]`；`ID3D11DeviceContext4::Signal`、`Wait` `[SDK: um/d3d11_3.h:4351-4362]`；`CreateQuery` 与 `D3D11_QUERY_EVENT`、`Flush`、`GetData` `[SDK: um/d3d11.h:6445、8557]`；`ID3D11Fence::GetCompletedValue`、`SetEventOnCompletion` `[SDK: um/d3d11_3.h:4190-4195]`；导入走 `panfrost_create_fence_win32`，它按 NT 句柄打开同一份监视栅栏，见 `src/gallium/drivers/panfrost/pan_fence.c`；`SRWLOCK` 的零初值即 `SRWLOCK_INIT` `[SDK: um/synchapi.h:32；um/winnt.h:24387]`。

COM 调用用到的 IID（`IID_IDXGIDevice`、`IID_IDXGIResource1`、`IID_ID3D11Device5`、`IID_ID3D11Fence`、`IID_ID3D11DeviceContext4`）直接取 SDK 头的 `DEFINE_GUID`：`rusticl_d3d11.c` 在这些头之前包含 `initguid.h`，定义带 `DECLSPEC_SELECTANY`，不手抄副本 `[SDK: shared/dxgi.h:3118；shared/dxgi1_2.h:2616；um/d3d11_3.h:7263-7264；um/d3d11_4.h:5088]`。

## 开关与设备匹配

- `cl_khr_d3d11_sharing` 在 Windows 上缺省报，`RUSTICL_FEATURES=d3d11=0` 关掉。缺省与开关项名在 `rusticl_sharing_defaults.h` 的纯函数里（有主机单测），Rust 侧的读取在 `load_env`，同一处还有 `fp64` 与 `intel` 两项，见 `src/gallium/frontends/rusticl/core/platform.rs`。
- `clGetDeviceIDsFromD3D11KHR` 按适配器 LUID 与设备 LUID 比对。设备 LUID 取自 kmod 打开适配器用的那个值，与 Vulkan 驱动同一取法，见 `src/panfrost/vulkan/panvk_physical_device.c`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只收 NT 句柄，不收旧式全局句柄 | 能打开的资源与 NT 句柄是同一批；NT 句柄能做权限，全局句柄不能 | 同时支持两种句柄 | 见 `src/gallium/frontends/d3d10umd/Resource.cpp` |
| COM 调用单独放一个只在 Windows 编的 C 文件 | 资源描述与句柄都来自 COM，Rust 侧只接结构体；导入路径与 Rust 的借用规则分开 | 在 Rust 里直接声明 COM 接口 | `[推断]` |
| 任何资源都收：零拷贝只给带 NT 共享标志的单子资源二维纹理，其余走拷贝式影子；Windows 上缺省打开扩展 | 规范不许以"资源不带共享标志"为由拒绝，CTS 的 d3d11 组全按 `MiscFlags = 0` 建资源；非共享资源的分配 rusticl 打不开，只能拷。`CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR` 回 `CL_TRUE` 告诉应用带标志的更快 | 只收共享资源（CTS 268 项只过 7 项）；改 D3D 用户态驱动让缓冲与三维纹理也走共享分配（第二期，按需） | `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1959-1963、5043-5054、5108-5118]`；`[参考: ext-src\opencl-docs\api\cl_khr_d3d10_sharing.asciidoc:91-99]` |
| 格式与行距按导入侧私有数据判，不按应用给的值重算 | 布局是 D3D 一侧建的，重算会与真实布局不符 | 按宽度与格式自己算行距 | 见 `src/panfrost/vulkan/panvk_ext_mem_win32.h` |
| 同步用共享栅栏，事件查询退作后备 | 不阻塞 CPU，只等这一份资源 | 只用事件查询；只用键控互斥 | `[SDK: um/d3d11_3.h:5813-5826]` |
| 导入的 BO 不拥有底层分配，只关本进程打开的句柄 | 分配归建侧，自己释放会让未完成的访问落到已回收的分配 | 导入方也管释放 | 见 `src/panfrost/lib/kmod/pan_wddm_kmod.c` |

## 已知限制

- 缓冲与三维纹理不能零拷贝，走 CPU 暂存。建侧只有单 mip、单 array、无多重采样的 2D 纹理才走共享分配，见 `src/gallium/frontends/d3d10umd/Resource.cpp`；D3D11 也只共享二维纹理，没有可共享的同类拷贝目标。改 D3D 用户态驱动与 kmod 让它们走共享分配是第二期，按需再做。
- acquire 在应用线程上等 D3D11 做完此前的命令：CPU 暂存的 `Map(READ)` 与事件查询路的排空都要等。这一步省不掉——拷入要在 D3D11 的设备上做，而 D3D11 的立即上下文只能在该线程上调用，D3D11 一侧又没有"等 CL 一侧做完"的 GPU 手段（那正是共享栅栏这条路做的事）。共享栅栏路上 D3D11 若排着某个队列 release 点的 `Wait`，而那个 release 等着应用随后才置位的用户事件，acquire 的 `Map` 会一直等：这个用户事件是应用给此前那次 release 加的依赖，属于应用自己造成的循环。
- 多 mip、多 array 的二维纹理不零拷贝，按子资源走 GPU 影子，原因同上，也与打开侧的核对一致，见 `src/panfrost/lib/kmod/pan_wddm_kmod.c`。带多重采样的二维纹理按规范拒绝。
- 拷贝式对象不理会键控互斥：应用按 `MISC_SHARED_KEYEDMUTEX` 建、却不带 `SHARED_NTHANDLE` 或不是单子资源的纹理，拷贝时不取键。
- 只有本项目的 D3D 用户态驱动建的资源能导入。别的厂商的驱动不写 `RKG_SURF_PRIV`，打开在核私有数据时被拒，见 `src/panfrost/lib/kmod/pan_wddm_kmod.c`。
- 格式表 41 行：规范对照表的 37 行（RGBA、RG、R 三组，32、16、8 位），加原有的 4 行线性导入格式（`B8G8R8A8_UNORM_SRGB`、`R8G8B8A8_UNORM_SRGB`、`R10G10B10A2_UNORM`、`B5G6R5_UNORM`）；每种格式换成哪个 OpenCL 格式见 [reference.md](reference.md) 的"图像格式"。对照出的 OpenCL 格式设备不支持时（例如 `CL_RGB` + `CL_UNORM_SHORT_565`）照规范回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`；CTS 的三维用例对不支持的格式只认 `CL_IMAGE_FORMAT_NOT_SUPPORTED` `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/texture3d.cpp:217-227]`，设备对三维图像少报某个格式时那一项会失败。
- RG 双通道格式的 GPU 影子可能被运行时拒绝，退到 CPU 暂存。电脑上 WARP 实测拒了 `R32G32_FLOAT`、`R32G32_UINT`、`R32G32_SINT` 与 `B5G6R5_UNORM` 四种，其余 37 种建得出（`rusticl_d3d11_copy_test.c` 的诊断行）；开发板的用户态驱动以板上的选路日志为准。
- GPU 影子打开时，CL 一侧只导入 panfrost 线性导入表里的 8 种格式（`B8G8R8A8_UNORM`、`B8G8R8A8_UNORM_SRGB`、`R8G8B8A8_UNORM`、`R8G8B8A8_UNORM_SRGB`、`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT`、`B5G6R5_UNORM`、`B5G5R5A1_UNORM`，表在 `src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h`），表外格式的影子导入回 `-39`（`CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`），退到 CPU 暂存。开发板日志写的是 `resource_from_handle ... format is not in the linear import table`，同一行里影子的分配是线性（modifier 0）、行距 256 的整数倍，拒绝来自格式表，不来自分配属性或其它导入条件。
- release 在应用线程上等本队列此前提交的工作做完（有要拷回的对象时），再拷回、返回；等待表由队列消化，入口不等它，所以等待表里有应用在入口返回之后才置位的用户事件也不会互等（判据见 `rusticl_d3d_wait.h`）。代价：没有栅栏那条路（事件查询、取不到 release 栅栏、D3D11 不收 `Wait`）上，规范里"入口返回后发出的 D3D11 命令要等**等待表里的事件**"这一半不再由入口阻塞保证：D3D 一侧排在此前提交的 CL 工作之后，等待表里的事件由 release 那条命令自己等，应用要严格的顺序就 `clWaitForEvents` 等本入口交回的事件（它在等待表做完之后才完成，拷回排在它之前）。
- 一个上下文最多 64 个 release 栅栏。同时 release 过、且仍活着的队列超过 64 个时，多出的队列的 release 在应用线程上等本队列此前提交的工作做完再返回，日志写原因。
- 某个队列的 release 等着一个尚未置位的用户事件时，应用此后发出的 D3D11 命令（包括别的队列此后 acquire 在 D3D11 一侧排的 `Signal`）按规范都等这次 release，别的队列此后的 acquire 也因此跟着等。别的队列已经入队的 release 不受影响。
- CTS 的 d3d11 组按非共享资源建对象（见 [platform.md](platform.md) 的最后一节），全部走拷贝式影子，不覆盖零拷贝路；零拷贝由 clinterop 的 `d3d11tex`、`d3d11map`、`d3d11sync` 等项覆盖。
- OpenCL 报的驱动 UUID 与 Vulkan 驱动不等，取法见 [外部内存与同步](../external/design.md) 的一节。
