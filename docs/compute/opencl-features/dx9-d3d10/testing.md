# D3D9 媒体表面与 D3D10 共享的测试

- 文档号：`CMP-FEAT-DX9`。

本文件写 `cl_khr_d3d10_sharing` 与 `cl_khr_dx9_media_sharing` 的互操作测试：用哪个程序、每项判什么、什么情况下记 `SKIP`、在哪里看结论。做法与理由见 [design.md](design.md)；接口、错误码与日志行见 [reference.md](reference.md)；规范、D3D 与 D3DKMT 的外部规则与出处见 [platform.md](platform.md)。

## 测试程序 clinterop

两个测试组都在 `mesa/tests/clinterop/`：

| 文件 | 内容 |
|---|---|
| `clinterop.c` | 主文件：载入与入口解析、平台与设备、LUID、外部内存、图像映射、D3D11 的项，以及本模块两组项在 `main` 里的登记 |
| `clinterop_d3d10.c` | `d3d10dev`、`d3d10ctx`、`d3d10tex`、`d3d10noshare`、`d3d10args` 五项 |
| `clinterop_dx9.c` | `dx9dev`、`dx9rgb`、`dx9nv12`、`dx9noshare` 四项 |
| `clinterop.h` | 三个源文件共用的入口表、报告函数与设备信息 |

三份源文件编成一个程序。入口全部运行时解析，不链 `OpenCL.lib`，`dumpbin /dependents` 里没有 `OpenCL.dll`。D3D 一侧链导入库：`d3d11.lib`、`dxgi.lib`、`d3d10_1.lib`、`d3d9.lib`、`user32.lib`。`dxva2.dll` 只在 `dx9dev` 的 DXVA 一项用，按名字从 `dxva2.dll` 取 `DXVAHD_CreateDevice`，不链导入库。

程序不显示画面。D3D10 不建窗口；D3D9Ex 的设备建在一个 1×1、`WS_POPUP` 的隐藏窗口上，该窗口从不 `ShowWindow`，也不调用 `Present`。

| 载入方式 | 命令 | 用途 |
|---|---|---|
| 加载器 | `clinterop -loader` | 走系统目录的 `OpenCL.dll`，与多数应用的路径相同。开发板上用这一种 |
| 直连 | `clinterop -icd <DLL 路径>` | 直接载入一份 ICD，入口经平台对象的分派表取。只编了一份 DLL 时用它 |

编译：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
```

结果：末行 `BUILD-TESTS PASS arch=arm64 … warnings=0`；产物是 `mesa\tests\out\arm64\clinterop.exe`。x64 换 `-Arch x64`。`dumpbin /dependents` 只列系统 DLL 与上面几个 D3D 的 DLL。

两个扩展在 Windows 上缺省报出，开发板上不设 `RUSTICL_FEATURES` 就能测。要验证关掉的写法时分别写 `d3d10=0` 与 `d3d9=0`：

```
clinterop -loader
$env:RUSTICL_FEATURES = 'd3d10=0'
clinterop -loader
$env:RUSTICL_FEATURES = 'd3d9=0'
clinterop -loader
```

两个开关可以同时关（`d3d10=0,d3d9=0`）。`RUSTICL_FEATURES` 在每个进程里只读一次，改完要重新启动进程。`d3d10ctx` 判 D3D10 与 D3D11 属性互斥的一小步另要设备报 `cl_khr_d3d11_sharing`（Windows 上缺省报，`RUSTICL_FEATURES=d3d11=0` 关掉）；不报时属性名先被挡掉、回 `CL_INVALID_PROPERTY`，这一小步打一行 `NOTE`、不判，其余判据照旧。

输出每项一行 `TEST <名字> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`；退出码 0 表示没有 `FAIL`，1 表示有 `FAIL`，64 表示命令行用法错。失败行写哪一步（`step`）、对象（`object`）、参数（`param`）与错误码（`err` 或 `hr`）。

## 两组共同的跳过条件

每项先过前提，缺一条就记 `SKIP` 并打印原因，不算失败：

| 组 | 条件 | 不满足时打印的原因 |
|---|---|---|
| D3D10 | 设备报 `cl_khr_d3d10_sharing` | `the device does not report cl_khr_d3d10_sharing` |
| D3D10 | 六个入口取得到：`clGetDeviceIDsFromD3D10KHR`、`clCreateFromD3D10BufferKHR`、`clCreateFromD3D10Texture2DKHR`、`clCreateFromD3D10Texture3DKHR`、`clEnqueueAcquireD3D10ObjectsKHR`、`clEnqueueReleaseD3D10ObjectsKHR` | `the cl_khr_d3d10_sharing entry points are not resolvable …` |
| D3D10 | 前四项另要 CL 设备报出可用的 LUID，并在同一适配器上建出 D3D10 设备（`D3D10CreateDevice1`） | `the CL device reports no usable adapter LUID …` 或 `no DXGI adapter has the LUID of the CL device` 或 `the D3D10 device could not be created on the CL device adapter` |
| D3D10 | 前两项与后三项各自建得出需要的 D3D10 资源 | 一行 `NOTE`，写出对象的描述与 HRESULT |
| D3D10 | `d3d10args` 只在平台名是 `rusticl` 时运行 | `the platform is not rusticl: the acquire entry crashes on this vendor's driver when the context has no D3D10 device, so d3d10args is only judged on the project's driver` |
| D3D9 | 设备报 `cl_khr_dx9_media_sharing` | `the device does not report cl_khr_dx9_media_sharing` |
| D3D9 | 四个入口取得到：`clGetDeviceIDsFromDX9MediaAdapterKHR`、`clCreateFromDX9MediaSurfaceKHR`、`clEnqueueAcquireDX9MediaSurfacesKHR`、`clEnqueueReleaseDX9MediaSurfacesKHR` | `the cl_khr_dx9_media_sharing entry points are not resolvable …` |
| D3D9 | CL 设备报出可用的 LUID，D3D9Ex 的某个适配器与它相同 | `the CL device reports no usable adapter LUID …` 或 `no D3D9 adapter has the LUID of the CL device` |
| D3D9 | 1×1 隐藏窗口与 D3D9Ex 设备建得出来 | `the hidden window for the D3D9 device could not be created` 或 `the D3D9Ex device could not be created on the CL device adapter`，前面一行写出 HRESULT |
| D3D9 | `dx9dev` 的 DXVA 一支另要建出一台 `IDXVAHD_Device` | 一行 `NOTE`，写出 `DXVAHD_CreateDevice` 的 HRESULT；这一支不判，其余照判 |
| D3D9 | 各项建得出要用的共享表面：`dx9rgb` 的 `A8R8G8B8` 渲染目标、`dx9nv12` 的 NV12 离屏表面、`dx9noshare` 的 `X8R8G8B8` 渲染目标 | 一行 `NOTE`，写出格式与 HRESULT；`dx9rgb` 与 `dx9nv12` 记 `SKIP`，`dx9noshare` 只跳过 `X8R8G8B8` 与 DXVA 两小步、第 1 步照判 |

`d3d10args` 只用普通上下文，不需要 D3D10 设备与 LUID：设备报扩展、入口取得到即做。

D3D9 的适配器只按 LUID 选，不按名称或序号：D3D9 只列出接了显示器的适配器，与 OpenCL 设备的对应只能按 LUID 建立。

## 每项的判据

D3D10 的项用 `D3D10CreateDevice1` 建在 CL 设备适配器上的设备，上下文按 `CL_CONTEXT_D3D10_DEVICE_KHR` 建，不带 `CL_CONTEXT_INTEROP_USER_SYNC`：取得与释放由实现自己做 `D3D10_QUERY_EVENT` 的事件查询。D3D9 的项用同一台 D3D9Ex 设备，上下文按 `CL_CONTEXT_ADAPTER_D3D9EX_KHR` 建，同样不带用户同步。

| 项 | 做什么 | 判据 |
|---|---|---|
| `d3d10dev` | `D3D10CreateDevice1` 在 CL 设备的适配器上建一台 D3D10 设备；`clGetDeviceIDsFromD3D10KHR` 按两种设备源（`CL_D3D10_DEVICE_KHR` 配设备、`CL_D3D10_DXGI_ADAPTER_KHR` 配适配器）与两种设备集（`CL_PREFERRED_DEVICES_FOR_D3D10_KHR`、`CL_ALL_DEVICES_FOR_D3D10_KHR`）各查一次 | 四次都回 `CL_SUCCESS`、`num_devices` 为 1，且返回的设备就是被测的 CL 设备。回别的错误码、台数不对或设备不同都记 `FAIL` |
| `d3d10ctx` | 带 `CL_CONTEXT_D3D10_DEVICE_KHR` 建上下文；查 `CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR`；同一份属性再带非空的 `CL_CONTEXT_D3D11_DEVICE_KHR` 建一次 | 第一次必须建成；查询回 `CL_SUCCESS` 且值为 `CL_TRUE`（本实现只收共享资源）；两次互操作同时指定回 `CL_INVALID_OPERATION`。D3D11 一侧无法创建 WARP 设备时只跳过第三项并打一行 `WARN`，前两项照判；设备不报 `cl_khr_d3d11_sharing` 时第三项同样只打一行 `NOTE`、不判（Windows 上缺省报，设了 `d3d11=0` 才不报） |
| `d3d10tex` | 建一张 64×64、`R8G8B8A8_UNORM`、带 `D3D10_RESOURCE_MISC_SHARED` 的二维纹理，`UpdateSubresource` 写入图样，经 `clCreateFromD3D10Texture2DKHR` 按子资源 0 建对象 | 先设内核参数、不 acquire 直接入队一次，必须回 `CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR`；再 acquire、内核 `drawtex` 用 `write_imagef` 按坐标写图案、release，随即 `CopyResource` 到暂存纹理并 `Map`，16384 字节全等。前一次入队回别的错误码、读回不一致都记 `FAIL` |
| `d3d10noshare` | 不带共享标志的三张资源各建一次对象（64×64 二维纹理、256 字节的缓冲、4×4×4 三维纹理）；再建规范要求拒的几种：带 `D3D10_USAGE_IMMUTABLE` 的二维与三维纹理、多重采样的二维纹理、同一子资源建第二次、另一台 `D3D10CreateDevice1` 设备建的纹理 | 前三张都建成对象（走 CPU 暂存）：纹理与缓冲再取得、内核写、释放，D3D10 一侧拷进暂存资源读回逐字节等于图样（三维纹理只判建对象与三项查询）；后五种都回 `CL_INVALID_D3D10_RESOURCE_KHR`。任一项不符记 `FAIL`。D3D10 一侧无法创建某种资源时写一行 `NOTE` 并跳过那一小步 |
| `d3d10args` | 不带 D3D10 设备的普通上下文上建 256 字节的普通缓冲与 4×4 普通图像 | `clGetMemObjectInfo(缓冲, CL_MEM_D3D10_RESOURCE_KHR)` 与 `clGetImageInfo(图像, CL_IMAGE_D3D10_SUBRESOURCE_KHR)` 回 `CL_INVALID_D3D10_RESOURCE_KHR`；取得与释放各交 0 个对象、对象表 NULL 时回 `CL_SUCCESS`，事件类型是 0x4017 与 0x4018，`clFinish` 之后为 `CL_COMPLETE`；0 个对象而表不为 NULL、1 个对象而表为 NULL 回 `CL_INVALID_VALUE`；交普通缓冲回 `CL_INVALID_CONTEXT` |
| `dx9dev` | 在 1×1 隐藏窗口上建 D3D9Ex 设备（适配器按 LUID 选）；`clGetDeviceIDsFromDX9MediaAdapterKHR` 按三种适配器类型查询 | `CL_ADAPTER_D3D9EX_KHR` 的两种设备集都回 `CL_SUCCESS`、一台设备，且是被测的 CL 设备；把同一台 Ex 设备按 `CL_ADAPTER_D3D9_KHR` 交时同样；只有 `CL_ADAPTER_DXVA_KHR` 时回 `CL_DEVICE_NOT_FOUND`；DXVA 与 D3D9Ex 同列一项时 DXVA 项跳过、仍回被测设备。无法创建 `IDXVAHD_Device` 时 DXVA 两支写 `NOTE`、不判 |
| `dx9rgb` | 建一张 64×64 共享 `A8R8G8B8` 渲染目标表面，`ColorFill` 成 `0xFF336699`，经 `clCreateFromDX9MediaSurfaceKHR` 按平面 0 建对象 | 对象是 `CL_BGRA` + `CL_UNORM_INT8`、64×64，`CL_IMAGE_DX9_MEDIA_PLANE_KHR` 为 0，`CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR` 为 `CL_ADAPTER_D3D9EX_KHR`，`CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR` 的 `resource` 与 `shared_handle` 等于交入的值。取得后内核逐像素核对底色并写新图案（内核的两种形式见下文"读写映像与内核的两种形式"），释放后 `GetRenderTargetData` 拷进 `D3DPOOL_SYSTEMMEM` 的离屏表面，`LockRect` 读回逐字节等于新图案 |
| `dx9nv12` | 建一张 64×64 共享 NV12 离屏表面，`LockRect` 写入亮度与色度图样；两个平面各建一个对象 | 平面 0 是 64×64、`CL_R` + `CL_UNORM_INT8`、平面号 0；平面 1 是 32×32、`CL_RG` + `CL_UNORM_INT8`、平面号 1。取得两个对象、内核核对亮度后每字节加 1（两种形式同 `dx9rgb`）、`chromacheck` 核对色度、释放；`LockRect` 读回亮度等于图样加 1、色度不变。色度平面按 `行距 × 对齐高度` 取（64×64 时是 64 行），读回同时核对这个偏移 |
| `dx9noshare` | 三次建对象：不带共享句柄的 `A8R8G8B8` 渲染目标、带共享句柄的 `X8R8G8B8` 渲染目标、`adapter_type` 为 `CL_ADAPTER_DXVA_KHR` | 第一项在拷贝式路径上线之后建成对象（DEFAULT 池渲染目标，读回走 `GetRenderTargetData`），后两项仍回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 与 `CL_INVALID_OPERATION`。测试程序的旧期望同样要随那张单改，在那之前第一项记 `FAIL` |

## 读写映像与内核的两种形式

OpenCL 3.0 里读写映像是可选特性。设备在 `CL_DEVICE_OPENCL_C_FEATURES` 里报 `__opencl_c_read_write_images`、程序按 `-cl-std=CL3.0` 编译时，内核参数才能写 `__read_write` [参考: ext-src\opencl-docs\OpenCL_C.txt:3604]；不给 `-cl-std` 时编译器按设备支持的最高 OpenCL C 1.x 编译 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:10208]，1.x 没有读写映像。`dx9rgb` 与 `dx9nv12` 按设备能力选内核，因为这两项测的是 D3D9 表面的共享，不是读写映像：

| 设备是否报 `__opencl_c_read_write_images` | 编译选项 | `dx9rgb` 的内核 | `dx9nv12` 亮度平面的内核 |
|---|---|---|---|
| 报 | `-cl-std=CL3.0` | `rgbswap`：一个 `__read_write` 内核读出核对、再写新图案 | `lumaaddone`：一个 `__read_write` 内核核对、再写图样加 1 |
| 不报（含 3.0 以前的设备与查询出错） | 无 | `rgbcheck`（`__read_only`，核对）之后 `rgbwrite`（`__write_only`，写新图案） | `lumacheck`（`__read_only`）之后 `lumawrite`（`__write_only`） |

- 不报时同一个图像对象依次作两个内核的只读与只写参数。两个内核在同一个按序队列里，写入的内核开始时核对的内核已经读完，不存在同一内核内对同一图像又读又写；写入的值只取决于坐标，结果与读写形式相同。
- 两项的输出各有一行 `kernels: read_write …` 或 `kernels: split read_only check + write_only write …`，写明用了哪一种。
- rusticl（完整配置，非嵌入式）只在两个条件都满足时报该特性：屏幕报 `image_load_formatted`；必需读写的各格式在三维以外的各映像类型上都同时支持采样视图与着色器映像绑定（`PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_SHADER_IMAGE`）。任一不满足时，所有格式的 `CL_MEM_KERNEL_READ_AND_WRITE` 一并去掉 [参考: mesa\src\mesa-26.0.8\src\gallium\frontends\rusticl\core\device.rs:303-313, 369-397, 708-711]。

## 测试程序一侧的取值

- D3D10 与 D3D9 的资源都取 64×64、每像素 4 字节：行距正好 256 字节，没有行尾填充，比对可以严格相等。
- `d3d10tex` 与 `dx9rgb` 的新图案四个通道是 `(x*3)%251`、`(y*5)%249`、`(x*7+y*3)%247`、`200`；内核写这些值除以 255 的浮点数，`UNORM8` 按就近取整存回来就是原值。主机与内核两侧各写一遍同一算式；`dx9rgb` 的两种内核形式共用内核源里的同一个图案函数。
- `dx9rgb` 的底色取 `0xFF336699`：`ColorFill` 收的是 `D3DCOLOR`（0xAARRGGBB），四个通道都与新图案不同，写没写进去一眼能看出。内核用主机交入的四个期望值核对，不在内核里再写一遍常量。
- NV12 的亮度图样是 `(x*3+y*5)%251+1`，色度图样是 `((x*2+y*3)%241+1, (x*5+y*7)%239+1)`：取值都从 1 起，加 1 之后不超过 252，不会回绕。
- D3D9 的共享渲染目标取 `Lockable=FALSE`：读回走 `D3DPOOL_SYSTEMMEM` 的暂存表面，不锁渲染目标本身；共享的可锁渲染目标在部分硬件上无法创建。
- NV12 表面用 `CreateOffscreenPlainSurface` 建在 `D3DPOOL_DEFAULT`，初始图样与读回都用 `LockRect`：文档规定只有创建共享资源的进程能锁它，测试程序就是创建方。
- 音频、窗口与消息循环都不需要：隐藏窗口只给 D3D9 建设备用，建完不再访问它。

## 开发板判据

开发板上判两组 clinterop 的五项与五项、两组 OpenCL CTS，写成同目录 [board-checks.psd1](board-checks.psd1) 的四个切片。期望值取自上文"每项的判据"表与 [design.md](design.md) 的选路、拷贝式路径两节，不另立门槛。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `clinterop-d3d10` | 带 `CL_CONTEXT_D3D10_DEVICE_KHR` 的上下文上的五项：`d3d10dev`、`d3d10ctx`、`d3d10tex`、`d3d10noshare`、`d3d10args`；不设 `RUSTICL_FEATURES` | 五项都记 `PASS`；`clEnqueueAcquireD3D10ObjectsKHR` 与 `clEnqueueReleaseD3D10ObjectsKHR` 各一行成功行且写 `sync path = event query`；程序写出 `RESULT` 行，自报的 `exit` 与进程退出码一致；内核日志干净 |
| `clinterop-dx9` | D3D9Ex 媒体表面的四项：`dx9dev`、`dx9rgb`、`dx9nv12`、`dx9noshare`；不设 `RUSTICL_FEATURES`；步骤在控制台会话（会话 1）里运行 | `dx9dev`、`dx9rgb` 记 `PASS`，`dx9nv12` 记 `PASS` 或 `SKIP`；取得与释放各一行成功行且写 `sync path = event query`；`RESULT` 行与退出码同上一行。`dx9noshare` 只记录，理由同上 |
| `cts-d3d10` | OpenCL CTS 的 `cl_khr_d3d10_sharing` 整组（`test_d3d10.exe`） | 总结行 `PASSED <n> of <n> tests.`，没有 `***FAILED***`，退出码 0；`&&&& cl_khr_d3d10_sharing test PASSED` 只记录。产物找不到时整片记 `SKIP` |
| `cts-dx9` | OpenCL CTS 的 `cl_khr_dx9_media_sharing` 整组（`test_cl_khr_dx9_media_sharing.exe`） | 总结行 `PASSED <n> of <n> tests.`，没有 `***FAILED***`，退出码 0；末行只记录；产物找不到时整片记 `SKIP` |

- 四个切片都**不设** `RUSTICL_FEATURES`：两个扩展在 Windows 上缺省报出，这一批判据要的就是缺省行为。验证关闭写法另按上文"测试程序"一节写 `d3d10=0` 与 `d3d9=0`。
- `clinterop` 没有只跑一组的参数（`main` 只认 `-icd`、`-loader` 与 `-help`），一次运行全部各组；`RESULT` 行的计数含外部内存、D3D11 与 GL 各组的项，不判 `fail=0`、`exit=0`，只核程序执行到收尾、自报的退出码与进程相同；各组的 `TEST` 行归各自模块的切片判。
- `d3d10noshare` 已按拷贝式路径改过判据（三种资源建成对象并读回比对，规范要求拒的五种回 `CL_INVALID_D3D10_RESOURCE_KHR`），切片里升为 `match`。`dx9noshare` 仍测旧结论，切片里只记录。
- `cts-d3d10` 的产物要另编：本项目的 CTS 构建脚本给 `-DD3D10_IS_SUPPORTED=OFF`（只做 D3D11 与 D3D12），`test_d3d10.exe` 得单独编一份放到板上 `C:\cts` 下；`test_cl_khr_dx9_media_sharing.exe` 不受该开关控制，缺省构建就有。
- 两组 CTS 都按需在开发板上单独运行，耗时不长于 D3D11 整组（开发板实测 34.1～38.1 秒），预算各取 60 秒 [推断]；`test_d3d10.exe` 开一个 256×256 的静止窗口，测试不 `Present`、内容不绘制，全程静止。
- 切片要 `opencl` 部分；板上包缺这一部分时判 `INVALID`，不判 `FAIL`。`clinterop` 不开窗口，`Visible = none`。

## 电脑上的已知差别

- 电脑上 `clinterop -loader` 载入的 `OpenCL.dll` 列出 NVIDIA 与 Intel 两个平台，程序用平台的第一个设备（NVIDIA）。NVIDIA 报 `cl_khr_d3d10_sharing`，不报 `cl_khr_dx9_media_sharing`；Intel 两个都报，但 Intel 的适配器没有接显示器，D3D9 只列接了显示器的适配器，按 LUID 找不到它。
- 在 NVIDIA 的驱动上：`d3d10dev` 与 `d3d10tex` `PASS`（后者包含建对象、未取得入队被拒、取得、内核写、释放、读回全等）；`d3d10ctx` `FAIL`，`CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR` 回 `CL_FALSE`，D3D10 与 D3D11 同时指定回 `CL_INVALID_DEVICE`（-33）；`d3d10noshare` `FAIL`，不带共享标志的纹理、缓冲与三维纹理都被建成了对象。这些判据写的是本实现的做法，别的厂商的驱动不按它回答。D3D9 四项 `SKIP`：设备不报 `cl_khr_dx9_media_sharing`。
- 在 NVIDIA 与 Intel 的驱动上，对不带对应 D3D 设备的上下文调取得入口（`d3d10args` 里的 0 个对象与普通缓冲两种）会让驱动崩在空指针上，而不是回规范里的码。程序在平台名不是 `rusticl` 时把 `d3d10args` 整个记 `SKIP` 并写出原因，免得它后面的项无法执行；这一项只在开发板与本项目的软件档上判。
- 只带 `D3D10_RESOURCE_MISC_SHARED` 的纹理在 NVIDIA 的驱动上建得出，`d3d10tex` 因此能在电脑上判；它不要求同时带 `D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX`。
- 用 `clinterop -icd <x64 档 DLL>` 并设 `RUSTICL_ENABLE=llvmpipe` 时，llvmpipe 不报 `cl_khr_d3d10_sharing` 与 `cl_khr_dx9_media_sharing`，九项都记 `SKIP` 并写出原因，结果是 `RESULT pass=6 fail=0 skip=23 exit=0`。

## 验证记录

| 日期 | 驱动包与环境 | 结论 |
|---|---|---|
| 2026-11-27 | 30.0.1127.640，开发板 ARM64 与 x64，`clinterop -loader`，`RUSTICL_FEATURES=d3d10,dx9`，经 ssh 在会话 0 运行 | 两个架构 `RESULT pass=15 fail=0 skip=14`。D3D10 各项 `PASS`，`d3d10noshare` 为 `PASS rejected` 并有原因行，D3D10 一组通过。D3D9 四项 `SKIP`：`FAIL step=Direct3DCreate9Ex object=IDirect3D9Ex param=D3D_SDK_VERSION hr=0x8876086a`（`D3DERR_NOTAVAILABLE`）、`skip: the D3D9Ex runtime is not available`；会话 0 无法创建 D3D9 设备的推断未核实，D3D9 一组待在会话 1 复测 |
| 2026-11-27 | 同上，不设 `RUSTICL_FEATURES` | 新加 9 项都 `SKIP`；其余各项与上一个包相同（x64 的 `extsema` 由 FAIL 变为 PASS） |
| 2026-11-28 | 30.0.1128.908，开发板 ARM64 与 x64，`clinterop -loader`，`RUSTICL_FEATURES=d3d10,dx9`，会话 1 | 两个架构 `RESULT pass=19 fail=0 skip=10`，D3D9 四项 `PASS`；会话 0 那次 `Direct3DCreate9Ex` 返回 `D3DERR_NOTAVAILABLE` 是会话的限制，与共享无关 |
