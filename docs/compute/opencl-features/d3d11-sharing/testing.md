# D3D11 互操作的测试

- 文档号：`CMP-FEAT-D3D11`。

本文件写 `cl_khr_d3d11_sharing` 的互操作测试：用哪个程序、每项判什么、在哪里看结论。做法与接口见 [design.md](design.md)；外部规则见 [platform.md](platform.md)；按 NT 句柄导入外部内存的那几项测试见 [外部内存与同步的测试](../external/testing.md)。

## 测试程序 clinterop

程序在 `mesa/tests/clinterop/clinterop.c`，与外部内存的测试是同一个程序。它是 C 程序，不开窗口，没有可见画面，只做互操作，不测通用计算。入口全部运行时解析，不链 `OpenCL.lib`，`dumpbin /dependents` 里没有 `OpenCL.dll`。本模块的十四项是第二部分的 `d3d11buf`、`d3d11ctxinfo`、`d3d11ctx`、`d3d11args`、`d3d11tex`、`d3d11map`、`d3d11noshare`、`d3d11subres`、`d3d11xdev`、`d3d11misc`、`d3d11fmt`、`d3d11sync`、`d3d11sync2q`、`d3d11waitlist`。第一部分的 `imgmap` 映射一张普通图像，不经 D3D11，核对 `d3d11map` 也走的映射拷贝，电脑上能判。

| 载入方式 | 命令 | 用途 |
|---|---|---|
| 加载器 | `clinterop -loader` | 走系统目录的 `OpenCL.dll`，与多数应用的路径相同。开发板上用这一种 |
| 直连 | `clinterop -icd <DLL 路径>` | 直接载入一份 ICD，入口经平台对象的分派表取。只编了一份 DLL 时用它 |

编译：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
```

结果：末行 `BUILD-TESTS PASS arch=arm64 … warnings=0`；产物是 `mesa\tests\out\arm64\clinterop.exe`。x64 换 `-Arch x64`。

扩展在 Windows 上缺省报，开发板上直接运行即可：

```
clinterop -loader
```

要判"扩展没报"的一条路时设 `$env:RUSTICL_FEATURES = 'd3d11=0'` 再运行一次。

输出每项一行 `TEST <名字> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`；退出码 0 表示没有 `FAIL`，1 表示有 `FAIL`，64 表示命令行用法错。失败行写哪一步（`step`）、对象（`object`）、参数（`param`）与错误码（`err` 或 `hr`）。

## 第二部分各项共同的跳过条件

`d3d11ctxinfo`、`d3d11ctx`、`d3d11args` 三项不用 D3D11 共享资源与带 D3D11 设备的上下文，设与不设开关都运行并判定。其余各项都先过同一组前提，缺一条就记 `SKIP` 并打印原因，不算失败：

| 条件 | 不满足时打印的原因 |
|---|---|
| 设备报 `cl_khr_d3d11_sharing`（Windows 上缺省报，`RUSTICL_FEATURES=d3d11=0` 关掉） | `the device does not report cl_khr_d3d11_sharing` |
| 四个入口取得到：`clCreateFromD3D11BufferKHR`、`clCreateFromD3D11Texture2DKHR`、`clEnqueueAcquireD3D11ObjectsKHR`、`clEnqueueReleaseD3D11ObjectsKHR` | `the cl_khr_d3d11_sharing entry points are not resolvable …` |
| CL 设备的 LUID 上有可用的 D3D11 设备 | `no usable D3D11 device on the CL device adapter …` |
| CL 设备报 LUID：不报时驱动按规范拒绝带 D3D11 设备的上下文（`CL_INVALID_D3D11_DEVICE_KHR`），电脑上的 llvmpipe 档就是这种情况 | `the CL device reports no adapter LUID, so the D3D11 context is rejected with CL_INVALID_D3D11_DEVICE_KHR (see d3d11ctx)` |
| 带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的上下文建得出来（属性值是上面那台 D3D11 设备） | `the D3D11 context could not be created`，前面一行 `FAIL step=clCreateContext …` 写出错误码 |
| 这个上下文的命令队列建得出来 | `the D3D11 command queue could not be created` |
| D3D11 一侧建得出要用的资源 | `the D3D11 side could not create …`，前面几行写出每次尝试的 HRESULT |

扩展报不报由 rusticl 的缺省与 `RUSTICL_FEATURES=d3d11=0` 决定，见 [design.md](design.md) 的"开关与设备匹配"；扩展在时这一项才做。

别的厂商的驱动不认这个开关，这一条按字面判。电脑上的运行结果因此是 `SKIP`。

## 每项的判据

前四项建对象、取得与释放都用同一个带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的上下文（属性值是建资源的那个 D3D11 设备，另带 `CL_CONTEXT_INTEROP_USER_SYNC=CL_TRUE`）；属性表照 CTS 的 d3d11 用例写（`cl_context_properties = {CL_CONTEXT_D3D11_DEVICE_KHR, 设备, CL_CONTEXT_INTEROP_USER_SYNC, CL_TRUE, 0}`），见 CTS 源码的 `test_conformance/d3d11/main.cpp`。上下文没带设备时，建对象回 `CL_INVALID_D3D11_RESOURCE_KHR`，取得与释放回 `CL_INVALID_CONTEXT`，见 [design.md](design.md) 的"上下文与 D3D11 设备的关系"。

| 项 | 做什么 | 判据 |
|---|---|---|
| `d3d11buf` | D3D11 建一张 16384 字节、带共享标志的缓冲，经 `clCreateFromD3D11BufferKHR` 建对象 | 建成时：`clEnqueueAcquireD3D11ObjectsKHR`、内核 `fillbuf` 按下标写 4096 个 32 位元素、`clEnqueueReleaseD3D11ObjectsKHR`，D3D11 拷到暂存缓冲读回，4096 个元素全等。回 `CL_INVALID_D3D11_RESOURCE_KHR` 也记 `PASS`，`TEST` 行尾写 `rejected`。回别的错误码记 `FAIL` |
| `d3d11ctxinfo` | 在不带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的普通上下文上调 `clGetContextInfo`，查 `CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR` 与 `CL_CONTEXT_D3D11_DEVICE_KHR` | 前一项：设备报 `cl_khr_d3d11_sharing` 时回 `CL_SUCCESS` 且值为 `CL_TRUE`，不报时（`RUSTICL_FEATURES=d3d11=0`）回 `CL_INVALID_VALUE`。后一项：设备报扩展时回 `CL_INVALID_VALUE`；本项目的 rusticl 在不报扩展时（`d3d11=0`）也回 `CL_INVALID_VALUE`，别的厂商的驱动（NVIDIA，CUDA 13.3.80）在这一项上崩溃而不是回规范码，按平台名跳过并打一行 `NOTE` 不判。别的结果记 `FAIL`。这一项不跳过，电脑上设 `d3d11=0` 与缺省各运行一次即可判定 |
| `d3d11ctx` | 用属性值 NULL、WARP 设备、WARP 设备加 `CL_GL_CONTEXT_KHR`、`D3dCreate` 选的 D3D11 设备四种属性表调 `clCreateContext` | 设备报扩展时：NULL 回 `CL_SUCCESS`，且 `CL_CONTEXT_PROPERTIES` 原样回这 3 项；WARP 设备回 `CL_INVALID_D3D11_DEVICE_KHR`（-1006）；WARP 设备加 `CL_GL_CONTEXT_KHR` 回 `CL_INVALID_OPERATION`（-59）；最后一种在 CL 设备报 LUID 时回 `CL_SUCCESS`，不报时回 -1006。设备不报扩展时只做 WARP 一种，回 `CL_INVALID_PROPERTY`（-64）。WARP 设备无法创建时记 `SKIP`。电脑上设 `d3d11=0` 与缺省各运行一次即可判定 |
| `d3d11args` | 普通上下文上建一个 256 字节的普通缓冲与一张 4×4 普通图像 | 设备报扩展时：`clGetMemObjectInfo(缓冲, CL_MEM_D3D11_RESOURCE_KHR)` 与 `clGetImageInfo(图像, CL_IMAGE_D3D11_SUBRESOURCE_KHR)` 回 `CL_INVALID_D3D11_RESOURCE_KHR`（-1007）；`clEnqueueAcquireD3D11ObjectsKHR` 与 `clEnqueueReleaseD3D11ObjectsKHR` 交 0 个对象、对象表 NULL 时回 `CL_SUCCESS`，给出的事件命令类型是 0x4020 与 0x4021，`clFinish` 之后为 `CL_COMPLETE`；0 个对象而表不为 NULL、1 个对象而表为 NULL 回 `CL_INVALID_VALUE`；交普通缓冲回 `CL_INVALID_CONTEXT`（队列的上下文没带 D3D11 设备）。设备不报扩展时只做两项查询，回 `CL_INVALID_VALUE`。电脑上设 `d3d11=0` 与缺省各运行一次即可判定 |
| `d3d11tex` | D3D11 建一张 64×64 `R8G8B8A8_UNORM`、带共享标志的二维纹理，经 `clCreateFromD3D11Texture2DKHR` 按子资源 0 建对象 | 建对象用带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的上下文。建成后 `clGetMemObjectInfo(CL_MEM_PROPERTIES)` 的 `param_value_size_ret` 必须为 0（入口不收属性表）。先 `clSetKernelArg`，不 acquire 直接入队一次，必须回 `CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR`；再 `clEnqueueAcquireD3D11ObjectsKHR`、入队内核 `drawtex` 用 `write_imagef` 逐纹素写图案、`clEnqueueReleaseD3D11ObjectsKHR`，D3D11 读回 16384 字节全等。前一次入队回别的错误码记 `FAIL`。建对象成功后做反向检查：用不带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的普通上下文对同一张纹理再建一次，必须回 `CL_INVALID_D3D11_RESOURCE_KHR`（-1007），回别的错误码或建成了对象都记 `FAIL`。取得与释放成功后 rusticl 各写一行日志（见下面"驱动侧的日志行"） |
| `d3d11map` | D3D11 建一张 60×40 `R8G8B8A8_UNORM`、带共享标志的二维纹理，`UpdateSubresource` 写入图样 A，经 `clCreateFromD3D11Texture2DKHR` 按 `CL_MEM_READ_WRITE` 建对象 | `clGetImageInfo(CL_IMAGE_ROW_PITCH)` 不小于 240，小于时记 `FAIL` 且不映射。`clEnqueueAcquireD3D11ObjectsKHR` 后阻塞映射整张（`CL_MAP_READ \| CL_MAP_WRITE`），返回的行距不小于 240，按这个行距读出的内容等于 A；写入图样 B，`clEnqueueUnmapMemObject`、`clEnqueueReleaseD3D11ObjectsKHR`、`clFinish`，D3D11 读回 9600 字节等于 B |
| `imgmap` | 按图样 A 建一张 64×64 `RGBA`/`CL_UNORM_INT8` 的普通图像（`CL_MEM_COPY_HOST_PTR`），不经 D3D11 | 阻塞映射 x 在 [8, 24)、y 取全部的 16×64 子区域，返回的行距不小于 64，内容等于 A 的这块；写入图样 B、取消映射；`clEnqueueReadImage` 读回整张，区域内等于 B、区域外仍是 A，16384 字节全等 |
| `d3d11noshare` | D3D11 建一张与 `d3d11tex` 同样尺寸（64×64）、不带任何共享标志的二维纹理，经 `clCreateFromD3D11Texture2DKHR` 建对象；再建一张同尺寸、带初值的 `D3D11_USAGE_IMMUTABLE` 纹理 | 用带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的上下文建。不带标志的那张必须建成对象（规范不许以没有共享标志为由拒绝，实现走 GPU 影子），`clGetImageInfo` 的宽高是 64×64；`IMMUTABLE` 的那张必须回 `CL_INVALID_D3D11_RESOURCE_KHR`。两条都满足记 `PASS`，否则记 `FAIL` 并写出实际结果。 |
| `d3d11subres` | D3D11 建纹理 A（64×64、4 个 mip、4 层、不带共享标志，与 CTS 的 d3d11 misc 用例相同）与纹理 B（64×64、单 mip、单层、带共享标志），各按出界或有效的子资源号建对象 | A 的子资源 16 出界，必须回 `CL_INVALID_VALUE`；A 的子资源 15 是有效下标（mip 3、层 3），必须建成 8×8 的图像；B 的子资源 1 出界，必须回 `CL_INVALID_VALUE`。两次出界都不许建成对象，驱动在取共享句柄之前判完；要带 D3D11 设备的上下文，只能在开发板上判 |
| `d3d11xdev` | 在同一适配器上另建一台 D3D11 设备，用它建一张 64×64、带共享标志的二维纹理，交给按第一台设备建的上下文 | 必须回 `CL_INVALID_D3D11_RESOURCE_KHR`，不许建成对象：取得与释放的同步排在第一台设备的立即上下文上，对第二台设备上的命令不起作用。驱动在取共享句柄之前判；要带 D3D11 设备的上下文，只能在开发板上判。第二台设备或纹理无法建立时记 `SKIP` |
| `d3d11misc` | D3D11 建一张 64×64、带共享标志的二维纹理，按子资源 0 建对象 A | 1. 同一纹理、同一子资源再建一次，必须回 `CL_INVALID_D3D11_RESOURCE_KHR`。2. `clEnqueueAcquireExternalMemObjectsKHR` 交 A 必须回 `CL_INVALID_MEM_OBJECT`（-38）：A 不是应用按外部句柄导入的对象（入口取不到时跳过这一步并写明）。3. 随后 `clEnqueueAcquireD3D11ObjectsKHR` 交 A 必须成功；第 2 步若把 A 记成已取得，这里回 `CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR`。release、`clFinish` 都成功。4. 放掉 A 后对同一子资源再建一次，必须成功。第一次建对象要驱动真能导入共享纹理，只能在开发板上判。第一次建失败时对同一子资源再建一次，必须回与第一次相同的码而不是 `CL_INVALID_D3D11_RESOURCE_KHR`，即失败的那次没有占着这个子资源；项目仍记 `FAIL` |
| `d3d11fmt` | D3D11 建两张 64×64、单 mip、单层、带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE \| D3D11_RESOURCE_MISC_SHARED` 的二维纹理：A 是 `B8G8R8X8_UNORM`（88，不在格式表里，又在 D3D11.1 保证可共享的格式里），B 是 `B5G6R5_UNORM`（85，在表里，换出的 `CL_RGB` + `CL_UNORM_SHORT_565` 设备不报） | 两张都必须回 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`（-39），不许建成对象。D3D11 一侧无法创建的那张写一行说明、不判；两张都无法创建时记 `SKIP`。要带 D3D11 设备的上下文，只能在开发板上判 |
| `d3d11sync` | D3D11 建一张 64×64 `R8G8B8A8_UNORM` 共享纹理并清成底色，不 `Flush`。另建一个只带 `CL_CONTEXT_D3D11_DEVICE_KHR`、不带 `CL_CONTEXT_INTEROP_USER_SYNC` 的上下文与队列，同步由实现做 | acquire、内核 `drawtex` 写图案、release，紧接着再做一轮 acquire、内核、release（第二轮的 acquire 紧跟第一轮的 release，D3D11 的 acquire 信号可能先于 CL 的 release 信号排进去），不调 `clFlush` 或 `clFinish`，随即在同一线程上 `CopyResource` 到暂存纹理并 `Map`，16384 字节等于图案记 `PASS`。读回是底色记 `FAIL`（`content mismatch`）：D3D11 的等待没有在 release 返回之前排进 D3D11。读回 10 秒未返回时看门狗写 `FAIL`（`the D3D11 readback did not return`）与 `RESULT` 行并结束进程：CL 一侧的信号一直没有提交。rusticl 的选路日志行写明走的是共享栅栏还是事件查询，两条路都要 `PASS`。读回不对时另写 `DIAG` 判读行（见 `d3d11shadow` 一行），不改结果。clinterop 1.19 起每次写一行 `timing d3d11sync:`（最后一次 release 返回、读回发出与返回的时刻，读回返回时最后一轮 release 事件的状态），时刻与 rusticl 的 `release fence diag` 行同一个时钟（`QueryPerformanceCounter` 换成毫秒）；读回不对时 `DIAG d3d11sync: timing:` 一行写明怎么对：最后一个点的 `CL GPU signal queued at t=` 晚于读回返回时刻，是 D3D11 的拷贝在 CL 排信号之前就做完了（D3D11 的 `Wait` 没挡住）；早于它，是 CL 先排了信号、D3D11 读到的仍是旧内容（信号早于内核的写落地）。`D3D11 Wait queued … fence completed value` 不小于该点，是排 `Wait` 时栅栏已经过了这一点 |
| `d3d11sync2q` | D3D11 建两张 64×64 `R8G8B8A8_UNORM` 共享纹理。另建一个只带 `CL_CONTEXT_D3D11_DEVICE_KHR`、不带 `CL_CONTEXT_INTEROP_USER_SYNC` 的上下文与两个队列 A、B，各导入一张，同步由实现做 | A、B 先各自 acquire 并入队内核 `drawtex`（两个 acquire 都排在 release 之前：按规范，D3D11 在 A 的 release 之后的命令要等 A，acquire 排在其后就会跟着等）；A 的 release 带一个尚未置位的用户事件作等待表，B 的 release 不带。随后 `clFinish(B)` 必须返回：B 的工作与 A、与用户事件都无关。之后置位用户事件、`clFinish(A)`，D3D11 读回两张，各 16384 字节等于图案记 `PASS`。任一步 10 秒未返回时看门狗写 `FAIL`（`step=` 写未返回的那一步，`one queue's release waited on the other queue`）与 `RESULT` 行并结束进程。几个队列共用一个 release 栅栏、B 推点之前先等 A 的点时，停在 `clFinish(queue B) …` 这一步 |
| `d3d11shadow` | GPU 影子路线的检查项（clinterop 1.18 起）。D3D11 建一张 64×64 `R8G8B8A8_UNORM`、`MiscFlags = 0` 的纹理，`UpdateSubresource` 写图样 A、不 `Flush`；另建不带 `CL_CONTEXT_INTEROP_USER_SYNC` 的上下文与队列，并在建对象那一次调用前后显式置 `RUSTICL_D3D11_GPU_SHADOW=1`（之后恢复原值） | acquire 之后 `clEnqueueReadImage` 读整张应是 A（拷入），内核 `drawtex` 写图案、release，随即 D3D11 读回应是图案（拷回），两处都对记 `PASS`。拷回不对时写 `DIAG` 判读：`clFinish` 之后 D3D11 再读一次、CL 一侧 acquire 后再读一次，`verdict=release-order`（`clFinish` 之后 D3D11 读得到：D3D11 的读回排在了 CL 写之前）、`verdict=storage`（CL 读得到、D3D11 读不到：两边看的不是同一份存储）、`verdict=acquire-order`（两边都读不到：acquire 之前排的 D3D11 命令盖了 CL 的写，或内核没写）。GPU 影子已恢复缺省打开，本项纳入开发板 `clinterop-share` 判据要求 `PASS`，另收 `DIAG` 行 |
| `d3d11waithold` | clinterop 1.19 起，排在 D3D11 一组最后。D3D11 建一张 64×64 `R8G8B8A8_UNORM` 共享纹理写图样并 `Flush`，建可共享的 D3D11 栅栏，按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入成 CL 信号量；立即上下文 `Wait(栅栏, 1)`，随后 `CopyResource(暂存 ← 共享纹理)`、`End(事件查询)`、`Flush`，与 `d3d11sync` 的读回同一条拷贝路 | CL 信号之前 300 ms 内查询不许完成；完成即 `FAIL step=early` 与 `DIAG d3d11waithold: verdict=wait-not-held`（D3D11 的 `Wait` 挡不住其后的拷贝）。之后不论结果 CL 都把栅栏信号到 1、`clFlush`，查询要在 5 秒内完成，暂存纹理读回等于图样，两处都对记 `PASS`。设备不报三项信号量扩展、导入类型表没有 0x2059 或 D3D11 一侧无法创建共享纹理、共享栅栏时 `SKIP`。本项不靠时序，D3D11 的 `Wait` 要由 UMD 的同步令牌入口交给运行时排 GPU 等待才挡得住；开发板切片判 `PASS` |
| `d3d11waitlist` | D3D11 建一张 64×64 `R8G8B8A8_UNORM`、`MiscFlags = 0` 的纹理并清成底色（不 `Flush`；不带共享标志，实现按拷贝式对象处理，缺省走 GPU 影子），建一个只带 `CL_CONTEXT_D3D11_DEVICE_KHR`、不带 `CL_CONTEXT_INTEROP_USER_SYNC` 的上下文与一个队列。acquire、内核 `drawtex` 写图案，release 的等待表里放一个尚未置位的用户事件 | 等待表未满足时 D3D11 一侧的 `CopyResource(暂存 ← 纹理)` 不许完成：置位之前 300 ms 内查询不完成记通过，完成即 `FAIL step=early` 与 `DIAG d3d11waitlist: verdict=wait-list-not-honoured`（等待表没挡住，内容已经拷回去了）。之后置位用户事件、`clFinish`，暂存纹理读回 16384 字节等于图案，两处都对记 `PASS`。D3D11 无法创建这张纹理时 `SKIP`。开发板上的读数取切片 `clinterop-share` 的 `TEST d3d11waitlist` 行与 `DIAG` 行 |

`d3d11buf` 的 `rejected` 是只收共享资源时的回答：D3D 用户态驱动只给单 mip、单 array、无多重采样的二维纹理建共享分配，见 `src/gallium/frontends/d3d10umd/Resource.cpp`，缓冲即使带共享标志也落在设备分配上。现在缓冲按规范走 CPU 暂存，D3D11 一侧建得出这张缓冲时 CL 一侧应建成对象、比对通过；判据仍收 `rejected`，留给只收共享资源的驱动包。

`d3d11buf` 因"D3D11 一侧无法创建共享缓冲"记 `SKIP`（`CreateBuffer` 对带共享标志的描述回 `E_INVALIDARG`）也算通过：建侧收不下这类描述，测试程序走不到 `clCreateFromD3D11BufferKHR`，记 `SKIP` 与记 `rejected` 表达的是同一个事实。开发板判据按这一条；开发板实测就是这条 `SKIP`，原文见下面"验证记录"。

两件事本程序不判，由 D3D 侧的共享资源探针单独确认：D3D11 运行时收不收带共享标志的缓冲，`IDXGIResource1::CreateSharedHandle` 在这一类资源上成不成功。回 `CL_INVALID_D3D11_RESOURCE_KHR` 以外的错误码说明拒绝的理由不是资源不合规。那是实现的问题，记 `FAIL`。

### 驱动侧的日志行

`d3d11tex` 建对象成功后，rusticl 在取得与释放成功入队后各写一行；测试上下文声明了 `CL_CONTEXT_INTEROP_USER_SYNC`，选路行写 user sync：

```
rusticl: cl_khr_d3d11_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync
rusticl: cl_khr_d3d11_sharing: clEnqueueAcquireD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = user sync result = CL_SUCCESS
rusticl: cl_khr_d3d11_sharing: clEnqueueReleaseD3D11ObjectsKHR: memory object = 2214170670864 count = 1 sync path = user sync result = CL_SUCCESS
```

第一行每个上下文只写一次（第一次取得时），后两行每次 acquire 与 release 各一行，`memory object` 是首个对象的指针。开发板判据要收这两行。

共享栅栏这条路上，每次 release 另写两行诊断（只读，不改同步）：应用线程把 D3D11 的 `Wait` 排好之后一行，队列工作线程把 CL 一侧的 GPU 信号排进之后一行。`t=` 是 `QueryPerformanceCounter` 换成的毫秒，与 clinterop 的时序行同一个时钟；完成值是 D3D11 一侧 `ID3D11Fence::GetCompletedValue` 的读数：

```
rusticl: cl_khr_d3d11_sharing: release fence diag: point 2: D3D11 Wait queued at t=123456.789 ms, fence completed value 1
rusticl: cl_khr_d3d11_sharing: release fence diag: point 2: CL GPU signal queued at t=123457.012 ms (fence completed value 1 before, 1 after)
```

反向检查命中时驱动写拒绝行，`d3d11tex` 的通过行是 `the create in a context without a D3D11 device was rejected with CL_INVALID_D3D11_RESOURCE_KHR`。

### 测试程序一侧的取值

- 缓冲取 16384 字节、4096 个 32 位元素，局部工作组 64：64 个工作组，正好除尽。
- 缓冲的图案是第 `i` 个元素等于 `i * 3 + 7`。内核只按下标写、不读原内容，不必先给缓冲填初值，比对也不会被初值掩盖。
- 缓冲的描述逐档试四份：先按 `D3D11_BIND_UNORDERED_ACCESS` 绑定，再退到不绑定（D3D11 一侧只需 `CopyResource` 拷进暂存缓冲读回，不需要绑定标志）；每档先只带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`，再带上 `D3D11_RESOURCE_MISC_SHARED`。四份都无法创建时记 `SKIP`，原因写出每次尝试的 `BindFlags`、`MiscFlags` 与 HRESULT。
- 纹理取 64 像素宽、每像素 4 字节：行距正好 256 字节，分配 16384 字节，没有行尾填充。
- 纹理的图案四个通道是 `(x*3)%251`、`(y*5)%249`、`(x*7+y*3)%247`、`200`。内核写的是这些值除以 255 的浮点数，`UNORM8` 按就近取整存回来就是原值，比对用严格相等，没有容差。算式在主机与内核两侧各写一遍，取值相同。
- `d3d11map` 的纹理取 60×40：宽不是 64 的倍数，紧排一行 240 字节，建侧按 256 字节对齐行距，设备上每行有 16 字节行尾填充。映射的主机行距与设备行距因此不同，逐行换算错一处就会在比对中出现。
- `d3d11map` 先查 `CL_IMAGE_ROW_PITCH` 再映射：映射按这个行距分配主机缓冲，行距为 0 时驱动在映射里就写出了分配，测试程序可能在给出结论之前崩溃。
- `imgmap` 的子区域取 16×64：高乘以像素字节数等于行距（256），宽乘以像素字节数（64）小于行距。映射拷贝若按区域的高判断"每行正好占满行距"，会把 16×64×4 字节当作连续的一块拷贝，只拷到前 16 整行，比对在映射内容这一步失败。
- 两项映射的图样 A 与 B 按坐标取值，B 在每个像素的第一个通道上都与 A 不同，写回与没写回能分开。
- 带共享标志的纹理先按只带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 建，失败时退到同时带 `D3D11_RESOURCE_MISC_SHARED` 并打一行 `WARN`。理由见下面"电脑上的已知差别"。
- `d3d11noshare` 的纹理用 `D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET`、`MiscFlags` 为 0，与 `d3d11tex` 只差共享标志一项，两项的结论才有可比性。
- `d3d11tex` 的调用顺序固定：设参数、不 acquire 入队（期望拒绝）、acquire、入队、release，建对象成功后再做"不带设备的上下文建对象"的反向检查。先设参数再 acquire 是合法写法，这一条反向检查证明驱动只在命令入队时判取得状态；通过时打印 `the enqueue before acquire was rejected with CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR`。
- 三项都做完 `clFinish` 再让 D3D11 读回。上下文声明了 `CL_CONTEXT_INTEROP_USER_SYNC`，同步由应用排：取得之前资源上没有待完成的 D3D11 工作（纹理或缓冲刚建成，D3D11 侧未排命令），释放之后先 `clFinish` 等 CL 一侧写完，D3D11 读回走 `CopyResource` 加暂存资源 `Map`，`Map` 会等到 GPU 做完。CTS 的 d3d11 用例同样没有显式的 `Flush` 或等待，读回靠 `Map` 阻塞，见 CTS 源码的 `test_conformance/d3d11/texture2d.cpp`。
- 旧式共享（只带 `D3D11_RESOURCE_MISC_SHARED`、按全局句柄打开）不单测：能经它打开的资源与 NT 句柄是同一批，都是单 mip、单 array、无多重采样的二维纹理；本项目的驱动只收 NT 句柄，另建一份只带 `MISC_SHARED` 的纹理不会得出新结论。理由见 [design.md](design.md) 的"为什么不加旧式全局句柄这条路"一节。
- `D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX` 不测：本项目的 D3D 用户态驱动不实现键控互斥 DDI，互斥由 D3D11 运行时做，OpenCL 一侧没有取放键的路径。键控互斥表达的是同步，不改变资源能不能导入，见 [design.md](design.md) 的"acquire 与 release 的同步"一节。

## 开发板判据

开发板上判两组 clinterop 项与一组 D3D11 共享的一致性测试，写成同目录 [board-checks.psd1](board-checks.psd1) 的三个切片。期望值取自上文"每项的判据"表与"驱动侧的日志行"一小节；一致性测试的期望行取自[OpenCL 一致性测试 › D3D 的两个程序](../../opencl-testing/cts/reference.md#d3d-的两个程序)，不另立门槛。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `clinterop-share` | 带 `CL_CONTEXT_D3D11_DEVICE_KHR` 的上下文上的十三项：`d3d11buf`、`d3d11tex`、`d3d11map`、`d3d11noshare`、`d3d11subres`、`d3d11xdev`、`d3d11misc`、`d3d11fmt`、`d3d11sync`、`d3d11sync2q`、`d3d11shadow`、`d3d11waithold`、`d3d11waitlist`；另收三项的 `DIAG` 行、`d3d11sync` 的时序行与 rusticl 的 release 栅栏诊断行（只记录） | 各 `TEST` 行：`d3d11buf` 记 `SKIP`（或 `PASS rejected`）、`d3d11xdev` 与 `d3d11fmt` 记 `SKIP`（环境无法创建时）也算通过，其余 `PASS`；`d3d11tex` 的取得与释放各写一行 `sync path = user sync result = CL_SUCCESS`，另收反向检查的通过行；程序写出 `RESULT` 行，自报的 `exit` 与进程退出码一致；内核日志干净 |
| `clinterop-context` | `d3d11ctxinfo`、`d3d11ctx`、`d3d11args`，`RUSTICL_FEATURES=d3d11=0` 与缺省各一遍；缺省一遍的 `d3d11sync` 只记录 `TEST` 行（归 `clinterop-share` 判） | 两遍里三项都 `PASS`（`d3d11ctx` 在 WARP 无法创建时 `SKIP` 也算通过）；两遍都写出 `RESULT` 行，自报的 `exit` 与进程退出码一致；内核日志干净 |
| `cts-d3d11` | OpenCL CTS 的 D3D11 共享整组（`test_d3d11.exe`，它自己枚举 DXGI 适配器，对每个能建出 D3D11 设备的适配器运行一遍；板上三个适配器共 268 项） | 总结行 `PASSED <n> of <n> tests.`、末行 `&&&& cl_khr_d3d11_sharing test PASSED`、退出码 0，没有 `***FAILED***` 行；内核日志干净；另收选路日志（`route = zero copy`、`gpu shadow`、`cpu staging` 与退回原因，只记录）：CTS 的资源全按 `MiscFlags = 0` 建，缺省二维纹理走 `gpu shadow`（不支持 NT 共享或线性导入的格式退回 `cpu staging`），缓冲与三维走 `cpu staging`；整组耗时按 60 分钟估算、步骤超时 5400 秒 `[推断]` |

- 程序里另有外部内存、D3D10 与 D3D9 各组的项，归各自的模块；本模块只判上表点名的十三项的 `TEST` 行。整份 `RESULT` 行的 `fail` 计数含那些组，不判为 0，只核程序执行到收尾、自报的退出码与进程一致。
- `cts-d3d11` 的步骤在控制台会话运行（`Session = 'console'`），前提是会话 1 有已登录用户。

- 两个 clinterop 切片要 `opencl` 部分：`clinterop` 经 `Upload` 取电脑上 `mesa\tests\out\<架构>\clinterop.exe` 的一份，按板上备好的探针架构各运行一次（三个架构都编）。板上包缺 `opencl` 部分时切片判 `INVALID`，不判 `FAIL`。
- `cts-d3d11` 要 `opencl` 部分；`test_d3d11.exe` 不在驱动包里，上板前先把 ARM64 的 CTS 产物拷到板上 `C:\cts` 下。切片取最新的 `test_d3d11.exe`，把 `OCL_ICD_FILENAMES` 指向板上包里的 `wddm\RusticlOpenCL_arm64.dll`、设 `RUSTICL_FEATURES=d3d11`；找不到产物或这一份 DLL 时写一行 `CTS-D3D11-MISSING`，切片记 `SKIP`。
- 整组的耗时未在开发板上实测；按逐个子测试运行估计数十分钟以上 `[推断]`，切片按 60 分钟估算、步骤超时 5400 秒，按需在开发板上单独运行。
- `test_d3d11.exe` 开一个 256×256 的静止窗口，测试不 `Present`、窗口内容不绘制；画面全程静止，符合[测试画面的防闪烁规则](../../../testing/display-safety.md)。切片写 `Visible = static` 与一句画面说明，不需要有人在场。

## 电脑上的已知差别

- NVIDIA 的驱动报 `cl_nv_d3d11_sharing` 与 `cl_khr_d3d10_sharing`，不报 `cl_khr_d3d11_sharing`。第二部分里 `d3d11buf`、`d3d11tex`、`d3d11map`、`d3d11noshare`、`d3d11subres`、`d3d11xdev`、`d3d11misc`、`d3d11fmt`、`d3d11sync`、`d3d11sync2q` 记 `SKIP` 并写出原因；`d3d11ctxinfo` 记 `PASS`（`PREFER_SHARED` 回 `CL_INVALID_VALUE`，`CL_CONTEXT_D3D11_DEVICE_KHR` 按下面一条不判）；`d3d11ctx`、`d3d11args` 记 `FAIL`（NVIDIA 回 -33 与 -1003/-1007，不是本项目期望的 -64 与 -30）。电脑上的运行验证的是程序本身，第二部分只能在开发板上判。
- 在非 rusticl 平台上，设备不报 `cl_khr_d3d11_sharing` 时，`d3d11ctxinfo` 不查 `CL_CONTEXT_D3D11_DEVICE_KHR`：NVIDIA 的驱动（CUDA 13.3.80）在这一项上崩溃而不是回 `CL_INVALID_VALUE`，程序打一行 `NOTE`、不判这一小步。本项目的 rusticl 在不报扩展时（`d3d11=0`）仍按 `CL_INVALID_VALUE` 判。
- 只带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 的纹理在 NVIDIA 的驱动上无法创建，回 `E_INVALIDARG`（0x80070057）；同时带上 `D3D11_RESOURCE_MISC_SHARED` 才建成。程序先按只带 NT 标志建，失败时退到两个标志并打一行 `WARN`。
- 用 `clinterop -icd <x64 档 DLL>` 并设 `RUSTICL_ENABLE=llvmpipe` 时，llvmpipe 缺省报 `cl_khr_d3d11_sharing`，但不报 LUID，不在任何适配器上：带 D3D11 设备的上下文按规范被拒（`CL_INVALID_D3D11_DEVICE_KHR`），要这个上下文的各项 `SKIP`。设 `RUSTICL_FEATURES=d3d11=0` 时 `d3d11ctxinfo`、`d3d11ctx`、`d3d11args` 都 `PASS`，实测 `RESULT pass=6 fail=0 skip=30 exit=0`。缺省（不写 `d3d11=0`）时 `d3d11ctx`、`d3d11args` 按空开关串判成“不报”，与本驱动缺省报扩展不符，两项 `FAIL`；`d3d11ctxinfo` 仍 `PASS`。带 D3D11 设备的上下文上的各项只能在开发板上判。
- 纹理只能按带 `D3D11_BIND_SHADER_RESOURCE` 或 `D3D11_BIND_RENDER_TARGET` 的描述建，这是 D3D11 对 `MiscFlags` 非 0 的资源的要求，与本项目的驱动无关。

## 验证记录

| 日期 | 驱动包与环境 | 结论 |
|---|---|---|
| 2026-10-29 | 电脑，NVIDIA GeForce RTX 4070 SUPER，`clinterop -loader`（设与不设 `RUSTICL_FEATURES=d3d11` 各一次） | 三项 `SKIP`：设备不报 `cl_khr_d3d11_sharing`。程序本身运行通过，两次都是 `RESULT pass=4 fail=1 skip=3`（`fail` 是外部信号量那一项，属 [外部内存与同步的测试](../external/testing.md)） |
| 2026-10-30 | 开发板，0.0.1030.140，ARM64 与 x64，设 `RUSTICL_FEATURES=d3d11` | `d3d11buf` 按预期 `SKIP`：`CreateBuffer … MiscFlags=0x800\|0x802 hr=0x80070057 (the D3D11 side has no shared buffer)`。`d3d11tex`、`d3d11noshare` 都回 `err=-59 (CL_INVALID_OPERATION)` 且 rusticl 无原因行：调用经 ICD 加载器的分发表跳板，表项为空时加载器替实现回 `CL_INVALID_OPERATION`，调用没到 rusticl。两项都判 `FAIL`，`RESULT pass=4 fail=3 skip=1 exit=1` |
| 2026-10-30 | 开发板，0.0.1030.956，ARM64 与 x64，设 `RUSTICL_FEATURES=d3d11` | `d3d11noshare` `PASS`；`d3d11buf` `SKIP`（D3D11 一侧无法创建带共享标志的缓冲）。`d3d11tex` 建对象通过（`image2d from the D3D11 texture …`），设内核参数回 `err=-1009 (CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR)`，这一项 `FAIL`。不设开关时三项 `SKIP` |
| 2026-11-14 | 电脑，`clinterop -icd <x64 档 DLL>`，`RUSTICL_ENABLE=llvmpipe`、`RUSTICL_FEATURES=d3d11` | `d3d11subres`、`d3d11xdev` `PASS`。`d3d11misc` 第一次建对象回 -39，属上面的电脑差别，待开发板判 |
| 2026-11-14 | 电脑，`clinterop -icd <x64 档 DLL>`，`RUSTICL_ENABLE=llvmpipe`，设与不设 `RUSTICL_FEATURES=d3d11` 各一次 | `d3d11ctxinfo` 两次都 `PASS`：设开关时 `PREFER_SHARED` 为 `CL_TRUE`、`CL_CONTEXT_D3D11_DEVICE_KHR` 回 -1006；不设开关时两项都回 `CL_INVALID_VALUE`。`d3d11tex` 里 `CL_MEM_PROPERTIES` 的判据在建对象之后，电脑上建对象回 -39，待开发板判 |
| 2026-11-15 | 电脑，clinterop 1.11，`clinterop -icd <x64 档 DLL>`，`RUSTICL_ENABLE=llvmpipe`，设与不设 `RUSTICL_FEATURES=d3d11` 各一次 | 两次都是 `RESULT pass=6 fail=0 skip=14`，`d3d11ctxinfo`、`d3d11ctx`、`d3d11args` `PASS`。`d3d11fmt`、`d3d11misc` 第 2 步与 `d3d11tex` 的反向检查要带 D3D11 设备的上下文，待开发板判 |
| 2026-12-07 | 电脑，WARP；mesa 的 x64 OpenCL 档单独编译 | 拷贝式影子第一期的主机单测：`rusticl_d3d11: all checks passed`、`rusticl_d3d11_copy: all checks passed`（WARP 上被拒的影子格式 `16 17 18 85`，37 of 41 建得出），`rusticl_d3d11_sync`、`rusticl_d3d10` 照旧通过；新用例对改动前的头文件与 `rusticl_d3d11.c` 编不过。clinterop 1.17 的 x64 单编 `BUILD-TESTS PASS … warnings=0`。开发板上的 `cts-d3d11` 与两个 clinterop 切片待判 |
| 2026-12-07 | 开发板，30.0.1207.1025 | `cts-d3d11` `PASSED 262 of 268`：三轮里各错两项，都是导入成功的 GPU 影子（`R16G16B16A16_FLOAT` 127×125 四层 mip、`R8G8B8A8_UNORM` 2048×2048），CTS 在 `texture2d.cpp` 的 `SubTestTexture2D` 末尾的 `memcmp` 判错（报错文字是 `Failed to map staging buffer`，并非映射失败）；走 CPU 暂存的二维、缓冲与三维全部通过。`clinterop-share` 的 `d3d11sync` x64 一次 `FAIL`（读回是底色），`clinterop-context` on 的 x86 同样一次；off 的 x86 末行被拆成 `RESULT … exit` 与 `exit=0` 两行（该行之前 stdout 正好 12288 字节，跨在 4096 字节缓冲边界上）。改为：GPU 影子缺省不开；`Signal` 之前先 `Flush`；GPU 影子的拷回排在 CPU 等完 release 之后；clinterop 1.18 的 stdout 不带缓冲、读回不对时写 `DIAG` 判读，新增 `d3d11shadow` 取证项 |
| 2026-12-08 | 开发板，30.0.1208.50 | 通过：切片 `CMP-FEAT-D3D11:cts-d3d11` `PASSED 268 of 268 tests.`，没有 `FAILED` 行；同模块的 `clinterop-share`、`clinterop-context` 两个切片在 30.0.1207.2032 与 30.0.1207.1630 通过 |
| 2026-12-19 | 开发板，30.26.1219.1202（设 `RUSTICL_D3D11_GPU_SHADOW=1`） | 通过：`test_d3d11.exe` `PASSED 268 of 268 tests.` / `&&&& cl_khr_d3d11_sharing test PASSED`（16.57 s，klog `E=0`），12-07 失败的两类二维纹理全部真实命中 `route = gpu shadow` 并通过，其余 34 种不支持 NT 共享或线性导入的格式平滑退回 `cpu staging`；连同 30.26.1216.415 上 `CMP-FEAT-D3D11:clinterop-shadow` 三架构 PASS，GPU 影子正式恢复缺省打开（`RUSTICL_D3D11_GPU_SHADOW=0` 可退回 CPU 暂存），`d3d11shadow` 升格进 `clinterop-share` 判据 |

## 判据汇总

本表列出本模块的源码范围与开发板判据切片：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module CMP-FEAT-D3D11[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

本模块自己的代码是 rusticl 的 D3D11 三个文件；`api/memory.rs`、`api/platform.rs` 与 `api/context.rs` 另装着 D3D9、D3D10 与外部内存的入口，别的模块改动会让本模块的读数变旧，因此不写进 `源码` 行。判据文件的 `Paths` 照 README 的"代码位置"表列全，改动这些文件时切片同样入选。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/rusticl/rusticl_d3d11.h`、`mesa:src/gallium/frontends/rusticl/rusticl_d3d11.c`、`mesa:src/gallium/frontends/rusticl/core/d3d11.rs` | — |
| `share` | 切片 | `CMP-FEAT-D3D11:clinterop-share` | — |
| `context` | 切片 | `CMP-FEAT-D3D11:clinterop-context` | — |
| `cts` | 切片 | `CMP-FEAT-D3D11:cts-d3d11` | — |

主机单测是 mesa 套件 `rusticl` 里的 `rusticl_d3d11`（格式表、维度与入口、用法、子资源号、选路、子资源解码、重排与 LUID 的字节序）、`rusticl_d3d11_sync`（WARP 设备上的共享栅栏）与 `rusticl_d3d11_copy`（WARP 设备上拷贝式影子的 GPU 影子与 CPU 暂存来回拷），运行 `meson test -C <OpenCL 档的 x64 构建目录> --suite rusticl`；这三个程序只在打开 rusticl 的构建目录里编，见 `src/gallium/frontends/rusticl/meson.build`。用例见[参考 › 单测](reference.md#单测)。


## 开发板切片：GPU 影子路线

`CMP-FEAT-D3D11:clinterop-shadow` 与 `clinterop-share` 运行同一个 `clinterop -loader`，进程显式设 `RUSTICL_D3D11_GPU_SHADOW=1`：选路行写出 `gpu shadow`、没有退回 CPU 暂存，`d3d11shadow`、`d3d11tex`、`d3d11sync` 都 PASS。GPU 影子已于 2026-12-19 恢复缺省打开，同时保留本切片作显式回归，并将 `d3d11shadow` 纳入 `clinterop-share` 的 PASS 判据。
