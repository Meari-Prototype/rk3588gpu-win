/*
 * gpu-win/mesa/tests/clinterop/clinterop.c：OpenCL 互操作测试程序
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-D3D11、CMP-FEAT-EXTM、CMP-FEAT-GLSH、CMP-FEAT-DX9
 *
 * 用途：核对 OpenCL 与 D3D11 之间的互操作，另核对图像映射。第一部分是设备标识（LUID）、按 NT
 * 句柄导入外部内存、共享栅栏当外部信号量用（luid、extmem、extsema、extsema12、extsemaexp），
 * 以及普通图像的映射（imgmap，不经 D3D11，电脑上也能判）与外部内存取得、释放的参数检查
 * （extmemargs）；第二部分是把 D3D11 的资源直接当 OpenCL 内存对象用（d3d11buf、d3d11tex、
 * d3d11map 等），以及建上下文、查询与取得、释放入口按规范的参数检查（d3d11ctx、d3d11args
 * 电脑上也能判）；第三部分是 D3D10 的共享纹理与上下文（d3d10dev、d3d10ctx、d3d10tex 等）；
 * 第四部分是 D3D9Ex 的共享媒体表面，RGB 与 NV12 两个平面（dx9dev、dx9rgb、dx9nv12 等）；
 * 第五部分是 OpenGL 的缓冲、纹理、取得时的同步与两种拒绝（glctx、glbuf、gltex、glsync、
 * glreject）。第一部分还紧挨着 extmem 装两项与本项目 Vulkan 驱动互操作的对端：Vulkan 一侧导出
 * 分配、OpenCL 一侧导入（vkexport），以及两侧驱动 UUID 的比对（vkuuid）。
 * 第三、第四、第五部分在单独的源文件里：clinterop_d3d10.c、clinterop_dx9.c 与 clinterop_gl.c；
 * 这两项是第四个源文件组，在 clinterop_vk.c 里。
 * 不开窗口，没有可见画面。D3D9Ex 的设备建在一个 1x1 的 WS_POPUP 隐藏窗口上，OpenGL 的 WGL
 * 上下文建在另一个 1x1 的 WS_POPUP 隐藏窗口上，两者都从不 ShowWindow；D3D9Ex 不调用 Present，
 * OpenGL 不调用 SwapBuffers；D3D10 不建窗口。
 *
 * 两个模式（与 clprobe 相同）：
 *   -icd <DLL 路径>  直接用 LoadLibraryW 载入 ICD。核心入口从平台对象里的 ICD 分派表取
 *                    （cl_icd.h 的 struct _cl_icd_dispatch），扩展入口经分派表里的
 *                    clGetExtensionFunctionAddressForPlatform 取，取不到再按名字从模块导出取。
 *   -loader          载入 OpenCL.dll，每个入口按名字 GetProcAddress。
 *
 * 不链 OpenCL.lib：两个模式都在运行时解析入口，dumpbin /dependents 里没有 OpenCL.dll。
 * D3D11、D3D12 与 DXGI 链导入库（d3d11.lib、d3d12.lib、dxgi.lib），取得的设备按 CL 设备的 LUID 选适配器。
 *
 * 测试项（每项一行 TEST <名字> PASS|FAIL|SKIP）：
 *   luid     设备报 cl_khr_device_uuid 时，CL_DEVICE_LUID_KHR 的 8 字节等于某个 DXGI 适配器的
 *            AdapterLuid（应用靠它把 OpenCL 设备与 D3D11、Vulkan 设备对上）。
 *   extmem   D3D11 建一张 64x64 R8G8B8A8_UNORM、带 D3D11_RESOURCE_MISC_SHARED_NTHANDLE 的二维
 *            纹理（行距正好 256 字节，没有行尾填充），写入图样，取 NT 句柄。同一个句柄导入两次：
 *            clCreateBufferWithProperties 按缓冲导入，内核把每个字节加 1；clCreateImageWithProperties
 *            按线性图像导入，内核逐纹素核对。最后 D3D11 拷到暂存纹理读回比对。按缓冲导入成功后
 *            GetHandleInformation 核对 NT 句柄仍有效：导入不转移句柄的所有权，句柄由本程序关。
 *   vkexport 反方向：Vulkan 一侧导出分配，OpenCL 一侧按 NT 句柄导入。物理设备按 CL 设备的 LUID
 *            选（vulkan-1.dll 运行时载入，不经导入库）。四例：a. 16384 字节的缓冲，Vulkan 侧写
 *            64x64 RGBA8 图样，CL 内核 addone 每字节加 1，两侧各读一遍与"图样加 1"逐字节比；
 *            b. 线性二维图像 64x64 RGBA8，按 vkGetImageSubresourceLayout 的行距写图样，CL 按
 *            CL_MEM_OBJECT_IMAGE2D 导入（image_row_pitch 给 0），内核 writeimg 写回图样加 1，两侧
 *            各读一遍逐像素比（Vulkan 侧按 subresource layout 的 offset 与 rowPitch）；c. 两级 mip
 *            与 d. 两层的二维图像，期望 CL 按形状拒（回 CL_INVALID_* 之一即算过：cl_image_desc 的
 *            num_mip_levels 与 image_array_size 只对 GL 与 D3D11 的子资源导入有意义，rusticl 的图像
 *            对象按单级单层建），Vulkan 一侧建不出这种形状时 c、d 记 SKIP。另加可选的 c2：最优布局
 *            图像的写读比对（CL 导入成功后写一遍再读回，比对通过即算过；建不出时记 SKIP）。设备不报
 *            cl_khr_external_memory 与 cl_khr_external_memory_win32、没有 CL_DEVICE_LUID_KHR、没有
 *            vulkan-1.dll、没有同一 LUID 的 Vulkan 设备、或它不报 VK_KHR_external_memory_win32 时
 *            SKIP 并写原因。
 *   vkuuid   CL 设备报 cl_khr_device_uuid 时，CL_DRIVER_UUID_KHR 的 16 字节与同一 LUID 的 Vulkan
 *            设备报的 driverUUID 逐字节相同；两侧的取值各打印一行（32 位小写十六进制）。两侧同一串、
 *            同一取法，实现只有一份（src/panfrost/lib/pan_driver_uuid.h：PACKAGE_VERSION 与
 *            MESA_GIT_SHA1 相接之后取摘要的前 16 字节）。取不到 Vulkan 设备时 SKIP 并写原因。
 *   extsema  用 ID3D11Device5::CreateFence 建栅栏并导出 NT 句柄，CL 用
 *            CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR（0x2059）导入成二值信号量。这一句柄类型的项在
 *            等待与信号时都要由应用给取值：等待等到栅栏值不小于给的值，信号把栅栏推到给的值。
 *            导入成功后 GetHandleInformation 核对 NT 句柄仍有效（导入不转移所有权，与 extmem
 *            相同）。四遍依次给 1～5：CL 信号到 1、D3D11 等 1；D3D11 信号到 2、CL 等 2；CL 等过之后
 *            紧接着信号到 3、D3D11 等 3；D3D11 信号到 4、CL 等 4，CL 再等 5 并在同一队列里排一个
 *            填充作业，作业在 D3D11 发 5 之前不能完成，发 5 之后完成且写入的值正确。最后一步交
 *            NULL payload 的等待与信号，期望回 CL_INVALID_VALUE。设备不报
 *            cl_khr_external_semaphore_dx_fence、或导入句柄类型表里没有 0x2059 时 SKIP 并写原因。
 *   extsema12  与同一个 D3D12 栅栏的两个方向。第一段：D3D12 建初值 0、带
 *            D3D12_FENCE_FLAG_SHARED 的栅栏并导出 NT 句柄，CL 按
 *            CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入成二值信号量（导入后 GetHandleInformation
 *            核对句柄仍有效）；D3D12 在 CPU 上发 1、在直接队列上发 2，CL 各等一次；CL 发 3
 *            之后 D3D12 在队列上等 3、发本地栅栏 1，本地栅栏到 1 说明 GPU 上的等待放行了
 *            CL 推到的点。第二段：CL 建带 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR = { 0x2059 }
 *            的可导出二值信号量（CL_SEMAPHORE_EXPORTABLE_KHR 为 CL_TRUE），用
 *            clGetSemaphoreHandleForTypeKHR 取 NT 句柄，D3D12 的 OpenSharedHandle 按
 *            IID_ID3D12Fence 打开它，之后 D3D12 在 CPU 上发 1、CL 等 1，CL 发 2、D3D12 在
 *            队列上等 2。两段都在排 CL 等待之前先让对方到点。设备不报三项同步扩展、导入或
 *            导出句柄类型表里没有 0x2059、取不到六个信号量入口、没有与 CL 设备 LUID 相同的
 *            适配器、或 D3D12 设备建不出（要设 RK_D3D12=1）时 SKIP 并写原因；D3D12 设备建成
 *            之后的失败记 FAIL。
 *   extsemaexp  CL 建带 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR = { 0x2059 } 的可导出二值信号量
 *            （CL_SEMAPHORE_EXPORTABLE_KHR 为 CL_TRUE），用 clGetSemaphoreHandleForTypeKHR 取 NT
 *            句柄，D3D11 的 ID3D11Device5::OpenSharedFence 按 IID_ID3D11Fence 打开它（微软文档只写
 *            CreateSharedHandle 交出的句柄，D3DKMTShareObjects 交出的句柄能不能打开没有参考），
 *            成功后关掉句柄。之后 D3D11 在上下文上发 1、CL 等 1，CL 发 2、D3D11 在上下文上等 2。
 *            两次都在对方到点之后才排等待。设备不报三项同步扩展、导出句柄类型表里没有
 *            0x2059、取不到六个信号量入口、或无法获得 D3D11 设备、5 代设备、4 代上下文时 SKIP 并
 *            写原因；信号量建成之后的失败记 FAIL。
 *   imgmap   按图样建一张 64x64 R8G8B8A8_UNORM 的普通图像，映射 16x64 的窄高子区域，比对后写入
 *            第二组图样、取消映射，再读回整张：区域内是新图样，区域外不变。
 *   extmemargs  外部内存 acquire 与 release 的参数检查（普通上下文、普通缓冲）：0 个对象且对象表为 NULL
 *            回 CL_SUCCESS、事件完成；个数与对象表不一致回 CL_INVALID_VALUE；普通缓冲回 CL_INVALID_MEM_OBJECT。
 *            设备不报 cl_khr_external_memory 时 SKIP。
 *   d3d11buf  D3D11 建一张 16384 字节、带 D3D11_RESOURCE_MISC_SHARED_NTHANDLE 的缓冲，经
 *            clCreateFromD3D11BufferKHR 建对象：acquire、内核按元素写下图案、release，D3D11
 *            拷到暂存缓冲读回比对。驱动回 CL_INVALID_D3D11_RESOURCE_KHR 时也记 PASS，行尾写
 *            rejected：本项目的 D3D 用户态驱动不给缓冲建共享分配，缓冲能不能收另由探针确认。
 *   d3d11ctxinfo  普通上下文上查 CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR 与 CL_CONTEXT_D3D11_DEVICE_KHR：
 *            设备报 cl_khr_d3d11_sharing 时前者为 CL_TRUE，不报时回 CL_INVALID_VALUE；后者只是建上下文的属性名，
 *            两种情况都回 CL_INVALID_VALUE。
 *   d3d11ctx  clCreateContext 的 CL_CONTEXT_D3D11_DEVICE_KHR：值为 NULL 时建成；WARP 设备回
 *            CL_INVALID_D3D11_DEVICE_KHR；WARP 设备加 CL_GL_CONTEXT_KHR 回 CL_INVALID_OPERATION；CL 设备适配器上的
 *            D3D11 设备在 CL 设备报 LUID 时建成，不报 LUID 时回 CL_INVALID_D3D11_DEVICE_KHR。
 *   d3d11args  普通上下文上：普通缓冲与图像查 CL_MEM_D3D11_RESOURCE_KHR、CL_IMAGE_D3D11_SUBRESOURCE_KHR 回
 *            CL_INVALID_D3D11_RESOURCE_KHR（不报扩展时 CL_INVALID_VALUE）；D3D11 的 acquire 与 release 交 0 个对象且
 *            对象表为 NULL 回 CL_SUCCESS、事件完成，个数与对象表不一致回 CL_INVALID_VALUE，交普通缓冲回
 *            CL_INVALID_CONTEXT。
 *   d3d11tex  D3D11 建一张 64x64 R8G8B8A8_UNORM、带共享标志的二维纹理，经
 *            clCreateFromD3D11Texture2DKHR 建对象，CL_MEM_PROPERTIES 要为空（大小 0）。先设内核参数，未 acquire 就入队一次，期望
 *            驱动回 CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR；再 acquire、入队，内核用 write_imagef
 *            按坐标写图案，release，D3D11 读回逐字节比对。
 *   d3d11map  D3D11 建一张 60x40 R8G8B8A8_UNORM、带共享标志的二维纹理（设备上的行距大于宽 x 4）并
 *            写入图样，经 clCreateFromD3D11Texture2DKHR 建对象。先判 CL_IMAGE_ROW_PITCH 不小于 240，
 *            再 acquire、整张映射，比对后写入第二组图样、取消映射、release，D3D11 读回逐字节比对。
 *   d3d11noshare  D3D11 建一张不带共享标志的二维纹理，期望 clCreateFromD3D11Texture2DKHR 建成对象
 *            （规范不许以没有共享标志为由拒绝，实现走拷贝式影子），图像是 64x64；再建一张
 *            D3D11_USAGE_IMMUTABLE 的纹理，期望 CL_INVALID_D3D11_RESOURCE_KHR（规范允许拒绝的一条）。
 *   d3d11subres  子资源号出界：4 mip、4 层、不带共享标志的纹理给子资源 16，单 mip 单层的共享纹理给
 *            子资源 1，期望 CL_INVALID_VALUE；4 mip、4 层的纹理给有效下标 15（mip 3、层 3），期望
 *            建成 8x8 的图像。
 *   d3d11xdev  同一适配器上另建一台 D3D11 设备，用它建的共享纹理交给按第一台设备建的上下文，期望
 *            CL_INVALID_D3D11_RESOURCE_KHR。
 *   d3d11misc  同一共享纹理的同一子资源建第二份对象，期望 CL_INVALID_D3D11_RESOURCE_KHR；
 *            clEnqueueAcquireExternalMemObjectsKHR 交 D3D11 对象期望 CL_INVALID_MEM_OBJECT，之后
 *            clEnqueueAcquireD3D11ObjectsKHR 仍能取得；放掉第一份对象后同一子资源能再建。
 *   d3d11fmt  带共享标志的 B8G8R8X8_UNORM（不在对照表里）与 B5G6R5_UNORM（对照出的格式设备不支持）纹理，期望
 *            clCreateFromD3D11Texture2DKHR 回 CL_INVALID_IMAGE_FORMAT_DESCRIPTOR。D3D11 一侧建不出
 *            的那张写一行 NOTE、不判（那是 D3D11 一侧的限制，CL 一侧还没被问到）；两张都建不出时 SKIP。
 *   d3d11sync  上下文不带 CL_CONTEXT_INTEROP_USER_SYNC（同步由实现做）。D3D11 把共享纹理清成
 *            底色、不 Flush；acquire、内核 drawtex 写图案、release，紧接着再来一轮 acquire、
 *            内核、release，不调 clFlush 或 clFinish，随即在 D3D11 上读回，必须是图案。读回超过
 *            10 秒未返回时判挂住，记 FAIL 并结束进程。
 *   d3d11sync2q  同一个上下文（同样不带用户同步）的两个队列 A、B 各 acquire 一张共享纹理并入队
 *            drawtex；A 的 release 等一个尚未置位的用户事件，B 的 release 不等。clFinish(B) 必须
 *            返回（B 不依赖 A），之后才置位用户事件、clFinish(A)，D3D11 读回两张都必须是图案。
 *            任一步超过 10 秒未返回时判挂住，记 FAIL（写卡住的那一步）并结束进程。
 *   d3d11shadow  GPU 影子路线的检查项：MiscFlags = 0 的 64x64 纹理，建对象前后显式设
 *            RUSTICL_D3D11_GPU_SHADOW=1（缺省已开，显式置 1 保证不受外层环境影响）。D3D11 写图样 A（不 Flush），acquire 之后 CL 读整张应是 A，
 *            drawtex 写图案、release，随即 D3D11 读回应是图案。不对时写 DIAG 判读（d3d11sync 读回
 *            不对时同样写）：clFinish 之后 D3D11 再读一次、CL 一侧再读一次，verdict 分
 *            release-order、storage、acquire-order 三种。d3d11sync 另写一行 timing（最后一次 release
 *            返回、读回发出与返回的时刻，读回返回时最后一轮 release 事件的状态），与 rusticl 的
 *            "release fence diag" 行同一个时钟，读回不对时再写一行 DIAG 指明怎么对。
 *   d3d11waithold  取证项：D3D11 立即上下文 Wait(共享栅栏, 1) 之后排 CopyResource(暂存 ←
 *            共享纹理) 与事件查询，CL 信号之前 300 ms 内查询不许完成（完成即 FAIL step=early，判读
 *            verdict=wait-not-held）；CL 把栅栏信号到 1 之后 5 秒内完成，暂存纹理读回是图样。
 *   d3d11waitlist  拷贝式对象（MiscFlags = 0 的 64x64 纹理，实现按 CPU 暂存的副本处理）上，单队列、
 *            不带用户同步，release 的等待表里放一个尚未置位的用户事件：D3D11 一侧在这之后排
 *            CopyResource(暂存 ← 纹理) 与事件查询，置位之前 300 ms 内查询不许完成（完成即 FAIL
 *            step=early，判读 verdict=wait-list-not-honoured）；置位用户事件、clFinish 之后 D3D11
 *            读回必须是图案。
 *   d3d10dev  D3D10CreateDevice1 在 CL 设备的适配器（按 CL_DEVICE_LUID_KHR 选）上建设备；
 *            clGetDeviceIDsFromD3D10KHR 的两种设备源（D3D10 设备、DXGI 适配器）与两种设备集
 *            （preferred、all）各查一次，都要回被测的那台 CL 设备。
 *   d3d10ctx  带 CL_CONTEXT_D3D10_DEVICE_KHR 建上下文；查 CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR
 *            为 CL_TRUE；同一份属性再带非空的 CL_CONTEXT_D3D11_DEVICE_KHR 时期望 CL_INVALID_OPERATION
 *            （设备不报 cl_khr_d3d11_sharing 时这一小步不判）。
 *   d3d10tex  64x64 R8G8B8A8_UNORM、带 D3D10_RESOURCE_MISC_SHARED 的二维纹理，建图像对象；先设参数、
 *            未取得就入队一次，期望 CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR；再取得、内核 write_imagef
 *            按坐标写图案、释放，D3D10 拷到暂存纹理读回逐字节比对。
 *   d3d10noshare  不带共享标志的二维纹理、缓冲、三维纹理，期望都是 CL_INVALID_D3D10_RESOURCE_KHR。
 *   d3d10args  查询与取得、释放的参数检查，照 d3d11args（含 0 个对象的空调用）。
 *   dx9dev    在 1x1 的隐藏窗口上建 D3D9Ex 设备（适配器按 CL_DEVICE_LUID_KHR 选）；
 *            clGetDeviceIDsFromDX9MediaAdapterKHR 按 CL_ADAPTER_D3D9_KHR、CL_ADAPTER_D3D9EX_KHR、
 *            CL_ADAPTER_DXVA_KHR 三种类型查询：前两种回被测设备，只有 DXVA 时期望 CL_DEVICE_NOT_FOUND。
 *   dx9rgb    64x64 共享 A8R8G8B8 渲染目标表面 ColorFill 成已知颜色，建图像对象、取得、内核核对
 *            底色并写新图案、释放，GetRenderTargetData 读回逐字节比对。
 *   dx9nv12   64x64 共享 NV12 离屏表面，LockRect 写入亮度与色度图样；两个平面各建一个对象（平面 0
 *            64x64 CL_R，平面 1 32x32 CL_RG），内核核对、亮度平面每字节加 1、释放，LockRect 读回。
 *            dx9rgb 与 dx9nv12 的"读出核对、再写"在设备报 __opencl_c_read_write_images 时用一个
 *            __read_write 内核，否则拆成只读与只写两个内核；输出的 kernels: 一行写明用了哪一种。
 *   dx9noshare  不带共享句柄的表面、X8R8G8B8 的表面、adapter_type 为 DXVA，期望依次是
 *            CL_INVALID_DX9_MEDIA_SURFACE_KHR、CL_INVALID_IMAGE_FORMAT_DESCRIPTOR 与 CL_INVALID_OPERATION。
 *   glctx    在 1x1 隐藏窗口上建 WGL 上下文并保持当前；取 wglMesaGLInteropQueryDeviceInfo 的
 *            设备 UUID；clGetGLContextInfoKHR 的 CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR 与
 *            CL_DEVICES_FOR_GL_CONTEXT_KHR 都要回被测设备；带 CL_GL_CONTEXT_KHR 与
 *            CL_WGL_HDC_KHR 建 CL 上下文。取不到 mesa 的入口时写出入口名并 FAIL。
 *   glbuf    16384 字节的 GL 缓冲写入图样，经 clCreateFromGLBuffer 建对象，取得、内核每字节加 1、
 *            释放、clFinish，glGetBufferSubData 读回与图样加 1 逐字节比对。
 *   gltex    64x64 GL_RGBA8 单级二维纹理，经 clCreateFromGLTexture(GL_TEXTURE_2D) 建对象，取得、
 *            内核 write_imagef 写图案、释放、clFinish，glGetTexImage 读回逐字节比对。
 *   glsync   二维纹理用 FBO 清成已知颜色，不 glFinish、上下文保持当前，随即建对象、取得并读回：
 *            取得时实现要在应用线程上等 GLsync，读到的必须是清除后的值。
 *   glreject 二维数组纹理 4 层且 2 级 mip（优先用 glTextureView 建出 view_numlevels=2 的视图，
 *            本机没有纹理视图时用普通多级 mip 纹理）与 4 采样的渲染缓冲，两者都要被规范码拒绝，
 *            TEST 行尾写 rejected。
 *
 * 第二部分前四项共用一个按 CL_CONTEXT_D3D11_DEVICE_KHR 建的上下文（属性值是建资源的那个
 * D3D11 设备，另带 CL_CONTEXT_INTEROP_USER_SYNC=CL_TRUE，应用自己同步），取得、释放与建
 * 对象都要求上下文这样建。d3d11tex 另有一项反向检查：用不带 D3D11 设备的普通上下文对同一
 * 张共享纹理建对象，期望 CL_INVALID_D3D11_RESOURCE_KHR。CL 设备不报 LUID 时（电脑上的 llvmpipe）驱动按
 * 规范拒绝建这个上下文（CL_INVALID_D3D11_DEVICE_KHR），用到它的各项记 SKIP。
 *
 * 第三、第四部分按 CL_DEVICE_LUID_KHR 选同一块适配器上的 D3D 设备，上下文不带
 * CL_CONTEXT_INTEROP_USER_SYNC：取得与释放由实现自己做事件查询。CL 设备不报 LUID 时
 * （电脑上的 llvmpipe）这两组各项记 SKIP。第五部分用一个隐藏窗口上的 WGL 上下文与按
 * CL_GL_CONTEXT_KHR、CL_WGL_HDC_KHR 建的上下文；设备不报 cl_khr_gl_sharing 时五项都记 SKIP。
 *
 * 设备不报对应的扩展、取不到要用的入口（第二部分的 cl_khr_d3d11_sharing 在 Windows 上缺省
 * 报，设 RUSTICL_FEATURES=d3d11=0 可关掉；第三、第四部分的 cl_khr_d3d10_sharing 与
 * cl_khr_dx9_media_sharing 只在 RUSTICL_FEATURES 含 d3d10、dx9 时报，第五部分的 cl_khr_gl_sharing
 * 只在它含 gl 时报）、或 D3D、GL 一侧建不出要用的资源时，这一项记 SKIP 并写出原因。
 * extsema12 另要 D3D12：本项目的 D3D12 用户态驱动只在环境变量 RK_D3D12 为 1 时
 * 启用，不设时 D3D12CreateDevice 回 0x887a0004，这一项记 SKIP 并写出返回码与环境变量的取值。
 * 扩展名与判据见 docs/compute/opencl-features/external/testing.md、
 * docs/compute/opencl-features/d3d11-sharing/testing.md、
 * docs/compute/opencl-features/dx9-d3d10/testing.md 与
 * docs/compute/opencl-features/gl-sharing/testing.md。
 *
 * 失败时打印一行 FAIL，写哪一步（step）、对象（object）、参数（param）与错误码（err、名字或 hr）。
 * 逐元素比对不一致时只打前几处，不重复打出大量行。
 *
 * 输出末行 RESULT pass=<n> fail=<n> skip=<n> exit=<n>；退出码 0 = 没有 FAIL，1 = 有 FAIL，64 = 用法错。
 *
 * 用法：clinterop -icd <DLL 路径>
 *       clinterop -loader
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64（clang-cl /W4 /WX，-I <源码树>\include，
 *       不链 OpenCL.lib，链 d3d11.lib、d3d12.lib、dxgi.lib、d3d10_1.lib、d3d9.lib、
 *       user32.lib、opengl32.lib 与 gdi32.lib）
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告），所以先定义成 OpenCL 3.0。 */
#define CL_TARGET_OPENCL_VERSION 300

#include <windows.h>

/* initguid.h 要在接口头之前：IID_IDXGIFactory1、IID_IDXGIResource1、IID_ID3D11Device5、
 * IID_ID3D11DeviceContext4、IID_ID3D11Fence、IID_ID3D12Device、IID_ID3D12CommandQueue 与
 * IID_ID3D12Fence 在头里只有声明，靠这个文件把它们定义出来。 */
#include <initguid.h>
#include <d3d11_4.h>
/* d3d12.h 用在 extsema12：D3D12CreateDevice 与栅栏、队列的接口。 */
#include <d3d12.h>
#include <dxgi1_2.h>

/* cl_khr_external_semaphore_win32 的句柄类型（CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR）在头文件里
 * 归在 beta 扩展的开关下，不定义这个宏就取不到那几个常量。 */
#define CL_ENABLE_BETA_EXTENSIONS 1

#include <CL/cl.h>
/* cl_d3d11.h 自己包含 <d3d11.h>；d3d11_4.h 已在前，两个头不冲突。 */
#include <CL/cl_d3d11.h>
/* cl_d3d10.h 与 cl_dx9_media_sharing.h 只为错误码的名字表（ClErrorName）：两个扩展的码与
 * D3D11 的重号不重，报告时不能写错名字。 */
#include <CL/cl_d3d10.h>
#include <d3d9.h>
#include <CL/cl_dx9_media_sharing.h>
#include <CL/cl_ext.h>
/* cl_gl.h 只为 d3d11ctx 第 3 步的属性名 CL_GL_CONTEXT_KHR。 */
#include <CL/cl_gl.h>
#include <CL/cl_icd.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* 本程序的公共接口：入口表、报告函数与设备信息，定义都在本文件。 */
#include "clinterop.h"

#define CLINTEROP_VERSION "1.19 (gpu-win, 2026-12-07)"

#define ADDONE_LOCAL 64u                          /* addone 的局部工作组；16384 / 64 = 256 组 */
#define BUF_ELEMS (TOTAL_BYTES / sizeof(cl_uint))  /* d3d11buf 的元素数：4096 个，64 组 x 64 */
#define GPU_WAIT_MS 5000                          /* 等 D3D11 的 GPU 工作做完的上限 */
#define FENCE_WAIT_MS 5000                        /* 等共享栅栏到某一点的上限 */
#define EXTSEMA_EARLY_MS 300u                     /* extsema 第四遍：第二次等待之后的作业在 D3D11 发 5 之前不能完成，观察这么久 */
#define EXTSEMA_MARK 0x5E3A0005u                  /* extsema 第四遍：第二次等待之后的填充作业写入的值 */
#define SYNC_WATCHDOG_MS 10000u                   /* d3d11sync：release 之后 D3D11 读回的上限，超过即判挂住 */
#define SYNC_ROUNDS 2                             /* d3d11sync：acquire、内核、release 连做的轮数 */
#define WAITHOLD_EARLY_MS 300u                    /* d3d11waithold：CL 信号之前观察这么久，Wait 之后的拷贝不能完成 */
#define BUILDLOG_LINES 20                         /* 内核编译失败时打印的构建日志行数 */
/* d3d11map 的纹理：宽 60 不是 64 的倍数，紧排一行 240 字节；建侧按 256 字节对齐行距，设备
 * 上每行有 16 字节行尾填充，映射的主机行距与设备行距因此不同 */
#define MAP_W 60u
#define MAP_H 40u
/* imgmap 映射的子区域：64x64 图像里 x 取 [8, 24)、y 取全部。区域窄而高（16 x 64），
 * 高 x 像素字节 = 256 = 行距，宽 x 像素字节 = 64 小于行距 */
#define SUB_X 8u
#define SUB_W 16u
#define MAP_SEED_B 17u                            /* 映射后写回的第二组图样 */

/* ---- 入口表 -------------------------------------------------------------------------------------- */
/* 入口名字表：-loader 模式按名字取，-icd 模式查分派表；也用来报告缺了哪个。 */
typedef struct {
    const char *Name;
    size_t Offset;
} ENTRY;

static const ENTRY g_entries[] = {
    {"clGetPlatformInfo", offsetof(API, GetPlatformInfo)},
    {"clGetDeviceIDs", offsetof(API, GetDeviceIDs)},
    {"clGetDeviceInfo", offsetof(API, GetDeviceInfo)},
    {"clCreateContext", offsetof(API, CreateContext)},
    {"clGetContextInfo", offsetof(API, GetContextInfo)},
    {"clCreateCommandQueueWithProperties", offsetof(API, CreateCommandQueueWithProperties)},
    {"clCreateCommandQueue", offsetof(API, CreateCommandQueue)},
    {"clCreateBuffer", offsetof(API, CreateBuffer)},
    {"clCreateBufferWithProperties", offsetof(API, CreateBufferWithProperties)},
    {"clCreateImageWithProperties", offsetof(API, CreateImageWithProperties)},
    {"clCreateProgramWithSource", offsetof(API, CreateProgramWithSource)},
    {"clBuildProgram", offsetof(API, BuildProgram)},
    {"clGetProgramBuildInfo", offsetof(API, GetProgramBuildInfo)},
    {"clCreateKernel", offsetof(API, CreateKernel)},
    {"clSetKernelArg", offsetof(API, SetKernelArg)},
    {"clEnqueueNDRangeKernel", offsetof(API, EnqueueNDRangeKernel)},
    {"clEnqueueFillBuffer", offsetof(API, EnqueueFillBuffer)},
    {"clEnqueueReadBuffer", offsetof(API, EnqueueReadBuffer)},
    {"clEnqueueReadImage", offsetof(API, EnqueueReadImage)},
    {"clEnqueueMapImage", offsetof(API, EnqueueMapImage)},
    {"clEnqueueUnmapMemObject", offsetof(API, EnqueueUnmapMemObject)},
    {"clGetImageInfo", offsetof(API, GetImageInfo)},
    {"clGetMemObjectInfo", offsetof(API, GetMemObjectInfo)},
    {"clFinish", offsetof(API, Finish)},
    {"clFlush", offsetof(API, Flush)},
    {"clGetEventInfo", offsetof(API, GetEventInfo)},
    {"clCreateUserEvent", offsetof(API, CreateUserEvent)},
    {"clSetUserEventStatus", offsetof(API, SetUserEventStatus)},
    {"clReleaseEvent", offsetof(API, ReleaseEvent)},
    {"clReleaseKernel", offsetof(API, ReleaseKernel)},
    {"clReleaseProgram", offsetof(API, ReleaseProgram)},
    {"clReleaseMemObject", offsetof(API, ReleaseMemObject)},
    {"clReleaseCommandQueue", offsetof(API, ReleaseCommandQueue)},
    {"clReleaseContext", offsetof(API, ReleaseContext)},
};

/* 信号量的入口不在 ICD 分派表里（cl_icd.h 没有这几项），只能经扩展取地址。后两项只有 extsema12
 * 要：导出句柄与查 CL_SEMAPHORE_EXPORTABLE_KHR。 */
typedef struct {
    clCreateSemaphoreWithPropertiesKHR_fn CreateSemaphore;
    clEnqueueSignalSemaphoresKHR_fn SignalSemaphores;
    clEnqueueWaitSemaphoresKHR_fn WaitSemaphores;
    clReleaseSemaphoreKHR_fn ReleaseSemaphore;
    clGetSemaphoreHandleForTypeKHR_fn GetHandleForType;
    clGetSemaphoreInfoKHR_fn GetInfo;
} SEMA_API;

/* cl_khr_d3d11_sharing 的入口同样不在 ICD 分派表里，只能经扩展取地址。 */
typedef struct {
    clCreateFromD3D11BufferKHR_fn CreateFromBuffer;
    clCreateFromD3D11Texture2DKHR_fn CreateFromTexture2D;
    clEnqueueAcquireD3D11ObjectsKHR_fn Acquire;
    clEnqueueReleaseD3D11ObjectsKHR_fn Release;
} D3D11_API;

/* extmem 的两个内核：源码嵌在程序里，避免运行时找 .cl 文件。
 * addone 按字节加 1（缓冲导入）；checkimg 逐纹素核对（线性图像导入），期望值是图样加 1：
 * 图的四个通道取值都不超过 250，加 1 不会溢出，核对结果与主机侧逐个字节比对的口径一致。 */
static const char *g_extmemSource =
    "__kernel void addone(__global uchar *buf)\n"
    "{\n"
    "    size_t i = get_global_id(0);\n"
    "    buf[i] = (uchar)(buf[i] + 1u);\n"
    "}\n"
    "\n"
    "__kernel void checkimg(__read_only image2d_t img, __global uint *bad)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    uint4 got = convert_uint4_sat_rte(read_imagef(img, (int2)(x, y)) * 255.0f);\n"
    "    uint4 want;\n"
    "    want.x = ((uint)x * 3u) % 251u + 1u;\n"
    "    want.y = ((uint)y * 5u) % 249u + 1u;\n"
    "    want.z = ((uint)x * 7u + (uint)y * 3u) % 247u + 1u;\n"
    "    want.w = 200u + 1u;\n"
    "    if (got.x != want.x || got.y != want.y || got.z != want.z || got.w != want.w)\n"
    "        atomic_inc(&bad[0]);\n"
    "}\n";

/* 第二部分的两个内核。fillbuf 按元素写下图案（d3d11buf）；drawtex 用 write_imagef 按坐标写
 * 图案（d3d11tex）。两者写的值与主机侧同一组算式逐项相同：主机侧不必重算，直接比对。 */
static const char *g_d3d11Source =
    "__kernel void fillbuf(__global uint *buf)\n"
    "{\n"
    "    size_t i = get_global_id(0);\n"
    "    buf[i] = (uint)i * 3u + 7u;\n"
    "}\n"
    "\n"
    "__kernel void drawtex(__write_only image2d_t img)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    float4 c;\n"
    /* 四个通道都写 n / 255.0f：UNORM8 按就近取整存回来就是 n 本身，比对可以逐字节严格相等。 */
    "    c.x = (float)(((uint)x * 3u) % 251u) / 255.0f;\n"
    "    c.y = (float)(((uint)y * 5u) % 249u) / 255.0f;\n"
    "    c.z = (float)(((uint)x * 7u + (uint)y * 3u) % 247u) / 255.0f;\n"
    "    c.w = 200.0f / 255.0f;\n"
    "    write_imagef(img, (int2)(x, y), c);\n"
    "}\n";

/* ---- 计数、状态与输出 ---------------------------------------------------------------------------- */
static int g_pass;
static int g_fail;
static int g_skip;

/* 下面七项由 clinterop.h 声明为 extern：clinterop_d3d10.c 与 clinterop_dx9.c 也读它们。 */
cl_platform_id g_platform;
cl_device_id g_device;
char g_devExt[EXT_BUF];                /* 设备的扩展列表原样，判据用 HasExtension */
unsigned char g_clLuid[CL_LUID_SIZE_KHR];
int g_clLuidOk;
const char *g_skipWhy;                 /* 这一项记 SKIP 的原因，由 ReportTest 打印 */
const char *g_passNote;                /* PASS 行尾的补充说明（d3d11buf 的 rejected），由 ReportTest 打印 */

static IDXGIFactory1 *g_factory;
static IDXGIAdapter1 *g_adapter;
static ID3D11Device *g_d3d;
static ID3D11DeviceContext *g_ctx;
static ID3D11Device5 *g_dev5;          /* 5 代接口：建栅栏；拿不到时 extsema 记 SKIP */
static ID3D11DeviceContext4 *g_ctx4;   /* 4 代上下文：Signal 与 Wait */
static ID3D11Texture2D *g_tex;         /* 共享纹理 */
static HANDLE g_texNt;                 /* 共享纹理的 NT 句柄 */
static cl_context g_d3dctx;            /* 第二部分四项共用的上下文：带 CL_CONTEXT_D3D11_DEVICE_KHR 建 */
static cl_command_queue g_d3dqueue;    /* g_d3dctx 的命令队列 */

const char *
ClErrorName(cl_int err)
{
    switch (err) {
    case CL_SUCCESS: return "CL_SUCCESS";
    case CL_DEVICE_NOT_FOUND: return "CL_DEVICE_NOT_FOUND";
    case CL_DEVICE_NOT_AVAILABLE: return "CL_DEVICE_NOT_AVAILABLE";
    case CL_COMPILER_NOT_AVAILABLE: return "CL_COMPILER_NOT_AVAILABLE";
    case CL_MEM_OBJECT_ALLOCATION_FAILURE: return "CL_MEM_OBJECT_ALLOCATION_FAILURE";
    case CL_OUT_OF_RESOURCES: return "CL_OUT_OF_RESOURCES";
    case CL_OUT_OF_HOST_MEMORY: return "CL_OUT_OF_HOST_MEMORY";
    case CL_BUILD_PROGRAM_FAILURE: return "CL_BUILD_PROGRAM_FAILURE";
    case CL_INVALID_VALUE: return "CL_INVALID_VALUE";
    case CL_INVALID_DEVICE_TYPE: return "CL_INVALID_DEVICE_TYPE";
    case CL_INVALID_PLATFORM: return "CL_INVALID_PLATFORM";
    case CL_INVALID_DEVICE: return "CL_INVALID_DEVICE";
    case CL_INVALID_CONTEXT: return "CL_INVALID_CONTEXT";
    case CL_INVALID_QUEUE_PROPERTIES: return "CL_INVALID_QUEUE_PROPERTIES";
    case CL_INVALID_MEM_OBJECT: return "CL_INVALID_MEM_OBJECT";
    case CL_INVALID_PROGRAM: return "CL_INVALID_PROGRAM";
    case CL_INVALID_KERNEL_NAME: return "CL_INVALID_KERNEL_NAME";
    case CL_INVALID_KERNEL: return "CL_INVALID_KERNEL";
    case CL_INVALID_ARG_INDEX: return "CL_INVALID_ARG_INDEX";
    case CL_INVALID_ARG_VALUE: return "CL_INVALID_ARG_VALUE";
    case CL_INVALID_ARG_SIZE: return "CL_INVALID_ARG_SIZE";
    case CL_INVALID_WORK_GROUP_SIZE: return "CL_INVALID_WORK_GROUP_SIZE";
    case CL_INVALID_OPERATION: return "CL_INVALID_OPERATION";
    case CL_INVALID_BUFFER_SIZE: return "CL_INVALID_BUFFER_SIZE";
    case CL_INVALID_IMAGE_FORMAT_DESCRIPTOR: return "CL_INVALID_IMAGE_FORMAT_DESCRIPTOR";
    case CL_INVALID_IMAGE_DESCRIPTOR: return "CL_INVALID_IMAGE_DESCRIPTOR";
    case CL_INVALID_IMAGE_SIZE: return "CL_INVALID_IMAGE_SIZE";
    case CL_INVALID_PROPERTY: return "CL_INVALID_PROPERTY";
    case CL_INVALID_EVENT: return "CL_INVALID_EVENT";
    case CL_INVALID_EVENT_WAIT_LIST: return "CL_INVALID_EVENT_WAIT_LIST";
    case CL_INVALID_COMMAND_QUEUE: return "CL_INVALID_COMMAND_QUEUE";
    case CL_INVALID_PROGRAM_EXECUTABLE: return "CL_INVALID_PROGRAM_EXECUTABLE";
    case CL_INVALID_KERNEL_ARGS: return "CL_INVALID_KERNEL_ARGS";
    case CL_INVALID_GLOBAL_WORK_SIZE: return "CL_INVALID_GLOBAL_WORK_SIZE";
    case CL_INVALID_GL_OBJECT: return "CL_INVALID_GL_OBJECT";
    case CL_INVALID_MIP_LEVEL: return "CL_INVALID_MIP_LEVEL";
    case CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR: return "CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR";
    case CL_MAP_FAILURE: return "CL_MAP_FAILURE";
    case CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST: return "CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST";
    case CL_INVALID_SEMAPHORE_KHR: return "CL_INVALID_SEMAPHORE_KHR";
    case CL_INVALID_D3D11_DEVICE_KHR: return "CL_INVALID_D3D11_DEVICE_KHR";
    case CL_INVALID_D3D11_RESOURCE_KHR: return "CL_INVALID_D3D11_RESOURCE_KHR";
    case CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR: return "CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR";
    case CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR: return "CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR";
    case CL_INVALID_D3D10_DEVICE_KHR: return "CL_INVALID_D3D10_DEVICE_KHR";
    case CL_INVALID_D3D10_RESOURCE_KHR: return "CL_INVALID_D3D10_RESOURCE_KHR";
    case CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR: return "CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR";
    case CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR: return "CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR";
    case CL_INVALID_DX9_MEDIA_ADAPTER_KHR: return "CL_INVALID_DX9_MEDIA_ADAPTER_KHR";
    case CL_INVALID_DX9_MEDIA_SURFACE_KHR: return "CL_INVALID_DX9_MEDIA_SURFACE_KHR";
    case CL_DX9_MEDIA_SURFACE_ALREADY_ACQUIRED_KHR: return "CL_DX9_MEDIA_SURFACE_ALREADY_ACQUIRED_KHR";
    case CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR: return "CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR";
    /* 规范里的错误码都是负值。正值是驱动自己的返回值（NVIDIA 的驱动会这样回），不是 CL 错误码。 */
    default: return err > 0 ? "positive driver code, not a CL error" : "unknown";
    }
}

/* 事件执行状态的名字（CL_EVENT_COMMAND_EXECUTION_STATUS）。负值是失败的命令，写成 "failed"。
 * 只在本文件里用。 */
static const char *
ClEventStatusName(cl_int status)
{
    switch (status) {
    case CL_COMPLETE: return "CL_COMPLETE";
    case CL_RUNNING: return "CL_RUNNING";
    case CL_SUBMITTED: return "CL_SUBMITTED";
    case CL_QUEUED: return "CL_QUEUED";
    default: return status < 0 ? "failed" : "unknown";
    }
}

/* 一行失败：哪一步、对象、参数、错误码。 */
void
FailStep(const char *step, const char *object, const char *param, cl_int err)
{
    printf("   FAIL step=%s object=%s param=%s err=%d (%s)\n", step, object, param, (int)err, ClErrorName(err));
}

/* 一行失败的 D3D11 或 Win32 调用：错误码是 HRESULT 或 Win32 错误值。 */
void
FailHr(const char *step, const char *object, const char *param, long code)
{
    printf("   FAIL step=%s object=%s param=%s hr=0x%08lx\n", step, object, param, (unsigned long)code);
}

/* 一项测试的结论。 */
static void
TestResult(const char *name, int ok)
{
    printf("TEST %s %s\n", name, ok ? "PASS" : "FAIL");
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
    }
}

/* 设备不报扩展、或环境缺东西时这一项跑不了：仍打印 TEST 行，计入 skip，并写原因。 */
static void
TestSkip(const char *name, const char *why)
{
    printf("TEST %s SKIP\n", name);
    printf("   skip: %s\n", why);
    g_skip++;
}

/* 一项测试的三种结论在 clinterop.h 里定义：TEST_FAIL、TEST_PASS、TEST_SKIP。跑不了的项把
 * 原因放 g_skipWhy，由这里统一打印 TEST 行。 */

static void
ReportTest(const char *name, int status)
{
    if (status == TEST_SKIP) {
        TestSkip(name, g_skipWhy != NULL ? g_skipWhy : "not run");
    } else if (status == TEST_PASS && g_passNote != NULL) {
        /* PASS 行尾还要写一句话时走这里（d3d11buf 走"驱动拒绝了资源"那一支时写 rejected）。 */
        printf("TEST %s PASS %s\n", name, g_passNote);
        g_pass++;
        g_passNote = NULL;
    } else {
        TestResult(name, status == TEST_PASS);
    }
    g_passNote = NULL;
}

/* 回码比对，定义在测试项之后（d3d11misc 也用它）。 */
int ExpectErr(const char *step, const char *object, const char *param, cl_int got, cl_int want);

static void
Usage(void)
{
    printf("clinterop %s\n", CLINTEROP_VERSION);
    printf("no window; checks the OpenCL device LUID, NT-handle memory import, a shared fence used\n");
    printf("as an external semaphore, mapping a plain image, a D3D11 shared buffer and a D3D11\n");
    printf("shared texture used as OpenCL memory objects (drawn by a kernel, and mapped), and that\n");
    printf("a texture without a shared flag is taken (copied at acquire and release) while an\n");
    printf("IMMUTABLE one is rejected, and that a D3D11 readback right after\n");
    printf("release (driver-side sync, no clFinish) sees the CL write, and that two queues of one\n");
    printf("context releasing to D3D11 do not wait on each other.\n");
    printf("it also checks a D3D12 fence imported by OpenCL and a CL-exported semaphore opened by\n");
    printf("D3D12, both directions waiting and signalling; that item needs RK_D3D12=1 and a D3D12\n");
    printf("device at feature level 11_0.\n");
    printf("it also checks a CL-exported semaphore opened by D3D11 with OpenSharedFence, signalling\n");
    printf("and waiting both ways.\n");
    printf("it also checks OpenGL buffers, 2D textures, the acquire-time GLsync wait, and that a\n");
    printf("multi-level layered texture and a multisample renderbuffer are rejected. The OpenGL\n");
    printf("items need cl_khr_gl_sharing and RUSTICL_FEATURES containing gl; they are skipped when\n");
    printf("either is missing. They use a 1x1 hidden window that is never shown and never swapped.\n");
    printf("it also checks the other direction against this project's Vulkan driver: a buffer and\n");
    printf("a linear 2D image exported by Vulkan are imported by OpenCL and both sides are read\n");
    printf("back, a multi-mip and a layered image must be refused for the shape, and the two\n");
    printf("sides must report the same driver UUID. The Vulkan entry points come from\n");
    printf("vulkan-1.dll at run time; a missing loader, LUID or device skips those two items.\n");
    printf("it also checks D3D10 shared textures (device match, context, create, acquire, readback)\n");
    printf("and D3D9Ex shared media surfaces (RGB render target and both NV12 planes). The D3D11\n");
    printf("items need cl_khr_d3d11_sharing (reported by default on Windows), the D3D10 items\n");
    printf("cl_khr_d3d10_sharing and RUSTICL_FEATURES containing d3d10, the D3D9 items\n");
    printf("cl_khr_dx9_media_sharing and RUSTICL_FEATURES containing dx9; they are skipped when\n");
    printf("either is missing. The D3D9 device uses a 1x1 hidden window that is never shown and\n");
    printf("never presented.\n");
    printf("usage:\n");
    printf("  clinterop -icd <DLL path>\n");
    printf("      load the ICD directly (LoadLibraryW) and resolve the entry points through the\n");
    printf("      platform dispatch table\n");
    printf("  clinterop -loader\n");
    printf("      load OpenCL.dll (the Khronos ICD loader) and resolve every entry point by name\n");
    printf("output: one TEST <name> PASS|FAIL|SKIP line per test, last line\n");
    printf("        RESULT pass=<n> fail=<n> skip=<n> exit=<n>\n");
    printf("exit codes: 0 no failure, 1 a test failed, 64 usage error\n");
}

/* 毫秒计时用性能计数器，频率只取一次。 */
static double
NowMs(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;

    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* 扩展列表按空白分开，逐个整词比，避免 cl_khr_external_memory 命中
 * cl_khr_external_memory_win32 这种前缀相同的长名。 */
int
HasExtension(const char *list, const char *name)
{
    size_t nameLen = strlen(name);
    const char *p = list;

    while (*p != '\0') {
        const char *start;
        size_t len;

        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
            p++;
        }
        start = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
            p++;
        }
        len = (size_t)(p - start);
        if (len == nameLen && strncmp(start, name, nameLen) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ---- 入口解析 ------------------------------------------------------------------------------------ */
/* 从模块按名字取全部入口，取到的打一行地址；取不到的不算失败，由 CheckApi 按需要判。 */
static void
ResolveFromModule(HMODULE mod, API *api)
{
    size_t i;

    memset(api, 0, sizeof *api);
    for (i = 0; i < sizeof g_entries / sizeof g_entries[0]; i++) {
        void *fn = (void *)GetProcAddress(mod, g_entries[i].Name);
        *(void **)((char *)api + g_entries[i].Offset) = fn;
        if (fn != NULL) {
            printf("   %-38s %p (module export)\n", g_entries[i].Name, fn);
        }
    }
}

/* -icd 模式：从平台对象取 ICD 分派表（平台对象的第一个指针指向它）。
 * 分派表里没有的入口（信号量那几个）留给调用方按名字再找。 */
static int
ResolveFromDispatch(API *api, cl_platform_id platform)
{
    struct _cl_icd_dispatch *const *slot = (struct _cl_icd_dispatch *const *)(const void *)platform;
    struct _cl_icd_dispatch *d;

    memset(api, 0, sizeof *api);
    if (slot == NULL || *slot == NULL) {
        printf("   FAIL step=ResolveFromDispatch object=platform param=dispatch table err=0 (null dispatch table)\n");
        return 0;
    }
    d = *slot;
    api->GetPlatformInfo = d->clGetPlatformInfo;
    api->GetDeviceIDs = d->clGetDeviceIDs;
    api->GetDeviceInfo = d->clGetDeviceInfo;
    api->CreateContext = d->clCreateContext;
    api->GetContextInfo = d->clGetContextInfo;
    api->CreateCommandQueue = d->clCreateCommandQueue;
    api->CreateBuffer = d->clCreateBuffer;
    api->CreateBufferWithProperties = d->clCreateBufferWithProperties;
    api->CreateImageWithProperties = d->clCreateImageWithProperties;
    api->CreateProgramWithSource = d->clCreateProgramWithSource;
    api->BuildProgram = d->clBuildProgram;
    api->GetProgramBuildInfo = d->clGetProgramBuildInfo;
    api->CreateKernel = d->clCreateKernel;
    api->SetKernelArg = d->clSetKernelArg;
    api->EnqueueNDRangeKernel = d->clEnqueueNDRangeKernel;
    api->EnqueueFillBuffer = d->clEnqueueFillBuffer;
    api->EnqueueReadBuffer = d->clEnqueueReadBuffer;
    api->EnqueueReadImage = d->clEnqueueReadImage;
    api->EnqueueMapImage = d->clEnqueueMapImage;
    api->EnqueueUnmapMemObject = d->clEnqueueUnmapMemObject;
    api->GetImageInfo = d->clGetImageInfo;
    api->GetMemObjectInfo = d->clGetMemObjectInfo;
    api->Finish = d->clFinish;
    api->Flush = d->clFlush;
    api->GetEventInfo = d->clGetEventInfo;
    api->CreateUserEvent = d->clCreateUserEvent;
    api->SetUserEventStatus = d->clSetUserEventStatus;
    api->ReleaseEvent = d->clReleaseEvent;
    api->ReleaseKernel = d->clReleaseKernel;
    api->ReleaseProgram = d->clReleaseProgram;
    api->ReleaseMemObject = d->clReleaseMemObject;
    api->ReleaseCommandQueue = d->clReleaseCommandQueue;
    api->ReleaseContext = d->clReleaseContext;
#ifdef CL_VERSION_2_0
    api->CreateCommandQueueWithProperties = d->clCreateCommandQueueWithProperties;
#endif
    return 1;
}

/* -icd 模式下取分派表里的 clGetExtensionFunctionAddressForPlatform，扩展入口走它；
 * 取不到时退回模块导出的 clGetExtensionFunctionAddress。 */
static PFN_GetExtensionFunctionAddressForPlatform
IcdExtensionLookup(cl_platform_id platform)
{
    struct _cl_icd_dispatch *const *slot = (struct _cl_icd_dispatch *const *)(const void *)platform;
    PFN_GetExtensionFunctionAddressForPlatform fn = NULL;

    if (slot != NULL && *slot != NULL) {
        fn = (PFN_GetExtensionFunctionAddressForPlatform)(void *)(*slot)->clGetExtensionFunctionAddressForPlatform;
    }
    return fn;
}

/* 按名字取一个扩展入口：平台的取地址入口优先，再退到模块导出（加载器与部分 ICD 直接导出）。 */
void *
ResolveExtFunction(HMODULE mod, cl_platform_id platform, PFN_GetExtensionFunctionAddressForPlatform extPlatform,
                   const char *name)
{
    void *fn = NULL;

    if (extPlatform != NULL) {
        fn = extPlatform(platform, name);
    }
    if (fn == NULL) {
        fn = (void *)GetProcAddress(mod, name);
    }
    return fn;
}

/* 检查做测试要用的核心入口都在。缺一个就写名字，返回 0。 */
static int
CheckApi(const API *api, const char *when)
{
    static const ENTRY required[] = {
        {"clGetPlatformInfo", offsetof(API, GetPlatformInfo)},
        {"clGetDeviceIDs", offsetof(API, GetDeviceIDs)},
        {"clGetDeviceInfo", offsetof(API, GetDeviceInfo)},
        {"clCreateContext", offsetof(API, CreateContext)},
        {"clReleaseKernel", offsetof(API, ReleaseKernel)},
        {"clReleaseProgram", offsetof(API, ReleaseProgram)},
        {"clReleaseMemObject", offsetof(API, ReleaseMemObject)},
        {"clReleaseCommandQueue", offsetof(API, ReleaseCommandQueue)},
        {"clReleaseContext", offsetof(API, ReleaseContext)},
    };
    size_t i;
    int ok = 1;

    for (i = 0; i < sizeof required / sizeof required[0]; i++) {
        const void *fn = *(void *const *)((const char *)api + required[i].Offset);
        if (fn == NULL) {
            printf("   FAIL step=%s object=entry point param=%s err=0 (null entry)\n", when, required[i].Name);
            ok = 0;
        }
    }
    if (api->CreateCommandQueueWithProperties == NULL && api->CreateCommandQueue == NULL) {
        printf("   FAIL step=%s object=entry point param=clCreateCommandQueueWithProperties|clCreateCommandQueue err=0 (null entry)\n",
               when);
        ok = 0;
    }
    return ok;
}

/* ---- 平台、设备与 LUID --------------------------------------------------------------------------- */
static void
PrintPlatform(const API *api, cl_platform_id p, unsigned idx)
{
    char buf[INFO_BUF];
    char object[32];
    cl_int err;

    snprintf(object, sizeof object, "platform[%u]", idx);
    buf[0] = '\0';
    err = api->GetPlatformInfo(p, CL_PLATFORM_NAME, sizeof buf, buf, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetPlatformInfo", object, "CL_PLATFORM_NAME", err);
        return;
    }
    buf[sizeof buf - 1] = '\0';
    printf("%s name=%s\n", object, buf);
    if (api->GetPlatformInfo(p, CL_PLATFORM_VERSION, sizeof buf, buf, NULL) == CL_SUCCESS) {
        buf[sizeof buf - 1] = '\0';
        printf("   version    %s\n", buf);
    }
    if (api->GetPlatformInfo(p, CL_PLATFORM_EXTENSIONS, sizeof buf, buf, NULL) == CL_SUCCESS) {
        buf[sizeof buf - 1] = '\0';
        printf("   extensions %s\n", buf);
    }
}

/* 把 LUID 的 8 字节按内存序写成 "0x<HighPart>:0x<LowPart>"，与 kmtprobe 的写法一致：
 * 头 4 字节是 LowPart（小端），后 4 字节是 HighPart。 */
static void
LuidStr(const unsigned char *luid, char *buf, size_t cap)
{
    unsigned long low = (unsigned long)luid[0] | ((unsigned long)luid[1] << 8) | ((unsigned long)luid[2] << 16) |
                        ((unsigned long)luid[3] << 24);
    unsigned long high = (unsigned long)luid[4] | ((unsigned long)luid[5] << 8) | ((unsigned long)luid[6] << 16) |
                         ((unsigned long)luid[7] << 24);

    snprintf(buf, cap, "0x%08lx:0x%08lx", high, low);
}

/* 取设备的 CL_DEVICE_LUID_KHR。设备不报这一项或者报 LUID 无效时不填，返回 0。 */
static int
QueryDeviceLuid(const API *api, cl_device_id dev)
{
    cl_bool valid = CL_FALSE;
    cl_int err;

    err = api->GetDeviceInfo(dev, CL_DEVICE_LUID_VALID_KHR, sizeof valid, &valid, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_LUID_VALID_KHR", err);
        return 0;
    }
    if (valid == CL_FALSE) {
        printf("   CL_DEVICE_LUID_VALID_KHR is CL_FALSE\n");
        return 0;
    }
    err = api->GetDeviceInfo(dev, CL_DEVICE_LUID_KHR, sizeof g_clLuid, g_clLuid, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_LUID_KHR", err);
        return 0;
    }
    return 1;
}

/* ---- D3D11 侧 ------------------------------------------------------------------------------------ */
/* 建 D3D11 设备。CL 设备有 LUID 时按 LUID 选同一个适配器：NT 句柄只能在建它的适配器上打开。
 * 返回 0 时调用方记 SKIP（这台机器上没有能用的 D3D11 设备）。 */
static int
D3dCreate(void)
{
    HRESULT hr;
    DXGI_ADAPTER_DESC1 desc;
    UINT i;
    D3D_FEATURE_LEVEL fls[4];
    D3D_FEATURE_LEVEL got = 0;
    unsigned attempt;

    hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&g_factory);
    if (FAILED(hr) || g_factory == NULL) {
        FailHr("CreateDXGIFactory1", "DXGI factory", "IID_IDXGIFactory1", (long)hr);
        return 0;
    }
    for (i = 0;; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC1 d;
        unsigned char *bytes = (unsigned char *)&d.AdapterLuid;
        char luid[32];
        int match;

        if (g_factory->lpVtbl->EnumAdapters1(g_factory, i, &a) != S_OK || a == NULL) {
            break;
        }
        memset(&d, 0, sizeof d);
        a->lpVtbl->GetDesc1(a, &d);
        LuidStr(bytes, luid, sizeof luid);
        printf("   adapter[%u] \"%S\" luid=%s flags=0x%x vendor=0x%04x device=0x%04x\n", (unsigned)i, d.Description, luid,
               (unsigned)d.Flags, (unsigned)d.VendorId, (unsigned)d.DeviceId);
        /* 有 CL 设备 LUID 时只认 LUID 相同的那个适配器；没有时退到第一个非软件适配器。 */
        if (g_clLuidOk) {
            match = (memcmp(bytes, g_clLuid, CL_LUID_SIZE_KHR) == 0);
        } else {
            match = ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0);
        }
        if (match && g_adapter == NULL) {
            g_adapter = a;
        } else {
            a->lpVtbl->Release(a);
        }
    }
    if (g_adapter == NULL) {
        char luid[32];

        /* 选不到适配器不算失败：调用方把这项记 SKIP。这一行按 WARN 打，写出查的 LUID 与去向。 */
        if (g_clLuidOk) {
            LuidStr(g_clLuid, luid, sizeof luid);
            printf("   WARN step=select adapter object=DXGI adapter param=luid=%s err=0 (no adapter with this LUID; "
                   "the tests that need D3D11 will be skipped)\n", luid);
        } else {
            printf("   WARN step=select adapter object=DXGI adapter err=0 (the device reports no usable LUID, and no "
                   "adapter without the software flag exists; the tests that need D3D11 will be skipped)\n");
        }
        return 0;
    }
    memset(&desc, 0, sizeof desc);
    g_adapter->lpVtbl->GetDesc1(g_adapter, &desc);
    printf("   picked \"%S\"\n", desc.Description);

    fls[0] = D3D_FEATURE_LEVEL_11_1;
    fls[1] = D3D_FEATURE_LEVEL_11_0;
    fls[2] = D3D_FEATURE_LEVEL_10_1;
    fls[3] = D3D_FEATURE_LEVEL_10_0;
    for (attempt = 0; attempt < 4 && g_d3d == NULL; attempt++) {
        hr = D3D11CreateDevice((IDXGIAdapter *)g_adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[attempt], 1,
                               D3D11_SDK_VERSION, &g_d3d, &got, &g_ctx);
        if (FAILED(hr)) {
            g_d3d = NULL;
            g_ctx = NULL;
        }
    }
    if (g_d3d == NULL) {
        FailHr("D3D11CreateDevice", "D3D11 device", "feature levels 11_1..10_0", (long)hr);
        return 0;
    }
    printf("   D3D11 device feature level 0x%x\n", (unsigned)got);
    /* 5 代设备与 4 代上下文只有 extsema 要，缺了记 SKIP 不记 FAIL。 */
    if (SUCCEEDED(g_d3d->lpVtbl->QueryInterface(g_d3d, &IID_ID3D11Device5, (void **)&g_dev5)) && g_dev5 != NULL) {
        printf("   ID3D11Device5 available\n");
    } else {
        g_dev5 = NULL;
        printf("   ID3D11Device5 unavailable (external semaphore test will be skipped)\n");
    }
    if (SUCCEEDED(g_ctx->lpVtbl->QueryInterface(g_ctx, &IID_ID3D11DeviceContext4, (void **)&g_ctx4)) && g_ctx4 != NULL) {
        printf("   ID3D11DeviceContext4 available\n");
    } else {
        g_ctx4 = NULL;
        printf("   ID3D11DeviceContext4 unavailable (external semaphore test will be skipped)\n");
    }
    return 1;
}

/* cl_khr_d3d11_sharing 在 Windows 上缺省报（共享路径已在开发板判过）。报不报只看设备
 * 的扩展清单：别的厂商的驱动报 cl_nv_d3d11_sharing 一类的名字，不报本扩展，第二部分
 * 因此记 SKIP。要关掉本实现这一项，设 RUSTICL_FEATURES=d3d11=0；关掉之后设备不报扩展，
 * 同样走 SKIP 的那条路（d3d11ctxinfo 等三项另按"扩展不在"运行）。 */

/* 取第二部分的四个入口：平台的取地址入口优先，再退到模块导出（与信号量那几个同一做法）。 */
static void
D3d11InteropResolve(HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, D3D11_API *iapi)
{
    memset(iapi, 0, sizeof *iapi);
    iapi->CreateFromBuffer =
        (clCreateFromD3D11BufferKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clCreateFromD3D11BufferKHR");
    iapi->CreateFromTexture2D = (clCreateFromD3D11Texture2DKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform,
                                                                                   "clCreateFromD3D11Texture2DKHR");
    iapi->Acquire =
        (clEnqueueAcquireD3D11ObjectsKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueAcquireD3D11ObjectsKHR");
    iapi->Release =
        (clEnqueueReleaseD3D11ObjectsKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueReleaseD3D11ObjectsKHR");
}

/* 第二部分的共同前提：设备报扩展、四个入口取得到、D3D11 设备可用，且带
 * CL_CONTEXT_D3D11_DEVICE_KHR 的上下文与它的命令队列建得出来（取得、释放与建对象都要求
 * 上下文按 D3D11 设备建；属性照 CTS 的 d3d11 用例写，CL_CONTEXT_INTEROP_USER_SYNC=CL_TRUE
 * 即应用自己同步：释放之后本程序先 clFinish 再让 D3D11 读回）。
 * 返回 1 时调用方可以往下走；返回 0 时 g_skipWhy 已写好，调用方记 SKIP。 */
static int
D3d11InteropReady(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform, D3D11_API *iapi)
{
    if (!HasExtension(g_devExt, "cl_khr_d3d11_sharing")) {
        g_skipWhy = "the device does not report cl_khr_d3d11_sharing";
        return 0;
    }
    D3d11InteropResolve(mod, extPlatform, iapi);
    if (iapi->CreateFromBuffer == NULL || iapi->CreateFromTexture2D == NULL || iapi->Acquire == NULL ||
        iapi->Release == NULL) {
        g_skipWhy = "the cl_khr_d3d11_sharing entry points are not resolvable through the extension lookup";
        return 0;
    }
    if (g_d3d == NULL && !D3dCreate()) {
        g_skipWhy = "no usable D3D11 device on the CL device adapter (see the lines above)";
        return 0;
    }
    if (g_d3dctx == NULL) {
        cl_context_properties props[5];
        cl_int err;

        props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
        props[1] = (cl_context_properties)g_d3d;
        props[2] = (cl_context_properties)CL_CONTEXT_INTEROP_USER_SYNC;
        props[3] = (cl_context_properties)CL_TRUE;
        props[4] = (cl_context_properties)0;
        g_d3dctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
        if (!g_clLuidOk && err == CL_INVALID_D3D11_DEVICE_KHR) {
            /* CL 设备不报 LUID（电脑上的 llvmpipe）：它不在任何适配器上，与哪台 D3D11 设备都不能互操作，
             * 驱动按规范在建上下文时就拒绝。这是期望的结果，第二部分各项记 SKIP；回码本身由 d3d11ctx 判 */
            printf("   clCreateContext with the D3D11 device returned CL_INVALID_D3D11_DEVICE_KHR: the CL device "
                   "reports no LUID, so no D3D11 device can share resources with it\n");
            g_d3dctx = NULL;
            g_skipWhy = "the CL device reports no adapter LUID, so the D3D11 context is rejected with "
                        "CL_INVALID_D3D11_DEVICE_KHR (see d3d11ctx)";
            return 0;
        }
        if (g_d3dctx == NULL || err != CL_SUCCESS) {
            FailStep("clCreateContext", "context (D3D11)", "CL_CONTEXT_D3D11_DEVICE_KHR INTEROP_USER_SYNC=TRUE", err);
            g_skipWhy = "the D3D11 context could not be created";
            return 0;
        }
    }
    if (g_d3dqueue == NULL) {
        cl_int err;

        if (api->CreateCommandQueueWithProperties != NULL) {
            cl_queue_properties qprops = 0;

            g_d3dqueue = api->CreateCommandQueueWithProperties(g_d3dctx, g_device, &qprops, &err);
            if (g_d3dqueue == NULL || err != CL_SUCCESS) {
                FailStep("clCreateCommandQueueWithProperties", "command queue (D3D11)", "CL_QUEUE_PROPERTIES=0", err);
            }
        } else {
            g_d3dqueue = api->CreateCommandQueue(g_d3dctx, g_device, 0, &err);
            if (g_d3dqueue == NULL || err != CL_SUCCESS) {
                FailStep("clCreateCommandQueue", "command queue (D3D11)", "properties=0", err);
            }
        }
        if (g_d3dqueue == NULL) {
            g_skipWhy = "the D3D11 command queue could not be created";
            return 0;
        }
    }
    return 1;
}

/* D3D11 立即上下文上插一个 EVENT 查询，CPU 等到做完。等不到时退回一次暂存读回：
 * Map 会阻塞到拷贝完，只当同步用。 */
static int
D3dWaitGpu(void)
{
    D3D11_QUERY_DESC qd;
    ID3D11Query *q = NULL;
    HRESULT hr;
    double t0;

    memset(&qd, 0, sizeof qd);
    qd.Query = D3D11_QUERY_EVENT;
    hr = g_d3d->lpVtbl->CreateQuery(g_d3d, &qd, &q);
    if (FAILED(hr) || q == NULL) {
        printf("   WARN CreateQuery(D3D11_QUERY_EVENT) hr=0x%08lx; relying on the staging readback\n", (unsigned long)hr);
        return 1;
    }
    g_ctx->lpVtbl->End(g_ctx, (ID3D11Asynchronous *)q);
    g_ctx->lpVtbl->Flush(g_ctx);
    t0 = NowMs();
    for (;;) {
        BOOL done = FALSE;
        HRESULT d = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)q, &done, sizeof done, 0);

        if (d == S_OK) {
            q->lpVtbl->Release(q);
            return 1;
        }
        if (d != S_FALSE || NowMs() - t0 > (double)GPU_WAIT_MS) {
            printf("   WARN GetData(D3D11_QUERY_EVENT) hr=0x%08lx after %.0f ms; falling back to a staging readback\n",
                   (unsigned long)d, NowMs() - t0);
            q->lpVtbl->Release(q);
            return 1; /* 后面的读回会阻塞到 GPU 做完，判据不受影响 */
        }
        Sleep(1);
    }
}

/* 图样：四个通道都取不超过 250 的值，加 1 之后仍是同一个字节，不会回绕。
 * 与内核 checkimg 里的算式逐项相同。 */
void
PatternFill(unsigned char *buf)
{
    unsigned x;
    unsigned y;

    for (y = 0; y < IMG_H; y++) {
        for (x = 0; x < IMG_W; x++) {
            unsigned char *p = buf + ((size_t)y * IMG_W + x) * IMG_BPP;

            p[0] = (unsigned char)((x * 3u) % 251u);
            p[1] = (unsigned char)((y * 5u) % 249u);
            p[2] = (unsigned char)((x * 7u + y * 3u) % 247u);
            p[3] = 200u;
        }
    }
}

/* 期望值：图样每个字节加 1（addone 内核做的），D3D11 读回与内核核对都用它。 */
static void
ExpectedFill(unsigned char *buf)
{
    size_t i;

    PatternFill(buf);
    for (i = 0; i < TOTAL_BYTES; i++) {
        buf[i] = (unsigned char)(buf[i] + 1u);
    }
}

/* d3d11buf 的图案：第 i 个 32 位元素是 i * 3 + 7，与内核 fillbuf 的算式逐项相同。
 * 元素值只取决于下标、不读原内容，所以不必先给缓冲填初值。 */
static void
BufFill(uint32_t *buf, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        buf[i] = (uint32_t)i * 3u + 7u;
    }
}

/* 建不出时的一行：noteOnly 为 0 写 FAIL step=（这一项要判），为 1 写 NOTE（D3D11 一侧建不出不算
 * CL 这一侧的结果，d3d11fmt 用）。 */
static void
D3dCreateFailLine(int noteOnly, const char *step, const char *what, const char *param, long hr)
{
    if (noteOnly) {
        printf("   NOTE step=%s object=%s param=%s hr=0x%08lx (the D3D11 side could not create it; not judged)\n", step,
               what, param, (unsigned long)hr);
    } else {
        FailHr(step, what, param, hr);
    }
}

/* 在 D3D11 设备 dev 上建二维纹理。描述里带共享标志而只带 SHARED_NTHANDLE 时，电脑上的驱动会回 E_INVALIDARG
 * （见 docs/compute/opencl-features/d3d11-sharing/testing.md 的"电脑上的已知差别"）：这时退到
 * 再置上 SHARED 建一次，并写明原因。两个共享标志都已置上时退回重试只会用同一份描述，不再重试。
 * 描述里没有共享标志时也不重试，那样的纹理是按原样要的（d3d11noshare 用）。失败打印一行原因，返回 0。
 * noteOnly 为 1 时那一行写 NOTE 而不写 FAIL step=（d3d11fmt 用）。 */
static int
D3dCreateTexture2DOnEx(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *desc, const char *what, int noteOnly,
                       ID3D11Texture2D **out)
{
    D3D11_TEXTURE2D_DESC td = *desc;
    char param[96];
    HRESULT hr;

    *out = NULL;
    hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, out);
    if (FAILED(hr) || *out == NULL) {
        *out = NULL;
        if ((td.MiscFlags & (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE)) == 0) {
            snprintf(param, sizeof param, "DXGI format %u %ux%u MiscFlags=0", (unsigned)td.Format, (unsigned)td.Width,
                     (unsigned)td.Height);
            D3dCreateFailLine(noteOnly, "CreateTexture2D", what, param, (long)hr);
            return 0;
        }
        if ((td.MiscFlags & D3D11_RESOURCE_MISC_SHARED) != 0) {
            /* 两个共享标志都在描述里：退回重试与第一次是同一份描述，不再重试 */
            snprintf(param, sizeof param, "DXGI format %u %ux%u MiscFlags=SHARED_NTHANDLE|SHARED", (unsigned)td.Format,
                     (unsigned)td.Width, (unsigned)td.Height);
            D3dCreateFailLine(noteOnly, "CreateTexture2D", what, param, (long)hr);
            return 0;
        }
        printf("   WARN CreateTexture2D (%s, MiscFlags=0x%x) hr=0x%08lx; retrying with 0x%x\n", what,
               (unsigned)td.MiscFlags, (unsigned long)hr, (unsigned)(td.MiscFlags | D3D11_RESOURCE_MISC_SHARED));
        td.MiscFlags = td.MiscFlags | D3D11_RESOURCE_MISC_SHARED;
        hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, out);
        if (FAILED(hr) || *out == NULL) {
            *out = NULL;
            snprintf(param, sizeof param, "DXGI format %u %ux%u MiscFlags=SHARED_NTHANDLE|SHARED", (unsigned)td.Format,
                     (unsigned)td.Width, (unsigned)td.Height);
            D3dCreateFailLine(noteOnly, "CreateTexture2D", what, param, (long)hr);
            return 0;
        }
    }
    return 1;
}

/* 要判的那一侧用：建不出时写 FAIL step=。 */
static int
D3dCreateTexture2DOn(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *desc, const char *what, ID3D11Texture2D **out)
{
    return D3dCreateTexture2DOnEx(dev, desc, what, 0, out);
}

/* 在第二部分共用的 D3D11 设备上建二维纹理，做法同上。 */
static int
D3dCreateTexture2D(const D3D11_TEXTURE2D_DESC *desc, const char *what, ID3D11Texture2D **out)
{
    return D3dCreateTexture2DOn(g_d3d, desc, what, out);
}

/* d3d11fmt 用：D3D11 一侧建不出时写 NOTE、不写 FAIL step=。 */
static int
D3dCreateTexture2DNote(const D3D11_TEXTURE2D_DESC *desc, const char *what, ID3D11Texture2D **out)
{
    return D3dCreateTexture2DOnEx(g_d3d, desc, what, 1, out);
}

/* 建共享纹理并取 NT 句柄。只收 R8G8B8A8_UNORM 的二维纹理（本项目的 D3D 用户态驱动只给这一批
 * 建共享分配）。 */
static int
D3dCreateSharedTexture(void)
{
    D3D11_TEXTURE2D_DESC td;
    IDXGIResource1 *res1 = NULL;
    HRESULT hr;

    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (extmem)", &g_tex)) {
        return 0;
    }
    hr = g_tex->lpVtbl->QueryInterface(g_tex, &IID_IDXGIResource1, (void **)&res1);
    if (FAILED(hr) || res1 == NULL) {
        FailHr("QueryInterface", "texture", "IID_IDXGIResource1", (long)hr);
        return 0;
    }
    hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                          &g_texNt);
    res1->lpVtbl->Release(res1);
    if (FAILED(hr) || g_texNt == NULL) {
        FailHr("CreateSharedHandle", "texture", "DXGI_SHARED_RESOURCE_READ|WRITE", (long)hr);
        return 0;
    }
    printf("   %ux%u R8G8B8A8_UNORM row pitch %u bytes, NT handle 0x%llx\n", (unsigned)IMG_W, (unsigned)IMG_H,
           (unsigned)ROW_PITCH, (unsigned long long)(uintptr_t)g_texNt);
    return 1;
}

/* 建一张带共享标志的 D3D11 缓冲（d3d11buf 用）。逐档试四份描述：先按 UNORDERED_ACCESS 绑定，
 * 再退到不绑定（D3D11 一侧只需 CopyResource 拷进暂存缓冲读回，不需要绑定标志）；每档先只带
 * SHARED_NTHANDLE，再带上 SHARED（电脑上的驱动只带 NT 标志时回 E_INVALIDARG，与纹理同样的
 * 已知差别）。建不出时打印一行原因并回 NULL，调用方记 SKIP：那是 D3D11 一侧的限制，
 * CL 一侧还没被问到。 */
static ID3D11Buffer *
D3dCreateSharedBuffer(void)
{
    static const UINT miscFlags[2] = {D3D11_RESOURCE_MISC_SHARED_NTHANDLE,
                                      D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    static const UINT bindFlags[2] = {D3D11_BIND_UNORDERED_ACCESS, 0u};
    D3D11_BUFFER_DESC bd;
    ID3D11Buffer *buf = NULL;
    unsigned usedBind = 0;
    unsigned usedMisc = 0;
    HRESULT hr = E_FAIL;
    unsigned b;
    unsigned m;

    for (b = 0; b < 2; b++) {
        for (m = 0; m < 2; m++) {
            memset(&bd, 0, sizeof bd);
            bd.ByteWidth = (UINT)TOTAL_BYTES;
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.BindFlags = bindFlags[b];
            bd.MiscFlags = miscFlags[m];
            hr = g_d3d->lpVtbl->CreateBuffer(g_d3d, &bd, NULL, &buf);
            if (SUCCEEDED(hr) && buf != NULL) {
                usedBind = b;
                usedMisc = m;
                goto built;
            }
            buf = NULL;
            printf("   WARN CreateBuffer (BindFlags=0x%x MiscFlags=0x%x) hr=0x%08lx\n", (unsigned)bindFlags[b],
                   (unsigned)miscFlags[m], (unsigned long)hr);
        }
    }
    printf("   WARN step=CreateBuffer object=buffer param=ByteWidth=%u BindFlags=0x%x|0x%x MiscFlags=0x%x|0x%x "
           "hr=0x%08lx (the D3D11 side has no shared buffer)\n",
           (unsigned)TOTAL_BYTES, (unsigned)bindFlags[0], (unsigned)bindFlags[1], (unsigned)miscFlags[0],
           (unsigned)miscFlags[1], (unsigned long)hr);
    return NULL;

built:
    printf("   %u-byte D3D11 buffer, BindFlags=0x%x MiscFlags=0x%x\n", (unsigned)TOTAL_BYTES,
           (unsigned)bindFlags[usedBind], (unsigned)miscFlags[usedMisc]);
    return buf;
}

/* 把图样写进共享纹理（UpdateSubresource 的行距是 256 字节，与分配的行距相同），并等 GPU 做完。 */
static int
D3dWritePattern(void)
{
    unsigned char *want = (unsigned char *)malloc(TOTAL_BYTES);

    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        return 0;
    }
    PatternFill(want);
    g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)g_tex, 0, NULL, want, ROW_PITCH, 0);
    free(want);
    return D3dWaitGpu();
}

/* 纹理 → 暂存纹理（CopyResource）→ Map(READ)：按 Map 给的行距逐行拷进紧凑缓冲（每像素
 * 4 字节，通道序原样，行距 = 宽 x 4）。宽高取自纹理描述。失败回 NULL，原因打在 printf 里。 */
static unsigned char *
D3dReadbackTexture(ID3D11Texture2D *tex)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_TEXTURE2D_DESC sd;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *stg = NULL;
    unsigned char *img = NULL;
    size_t rowBytes;
    size_t total;
    HRESULT hr;
    unsigned y;

    tex->lpVtbl->GetDesc(tex, &td);
    rowBytes = (size_t)td.Width * IMG_BPP;
    total = rowBytes * td.Height;
    sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateTexture2D", "staging texture", "CPU_ACCESS_READ", (long)hr);
        return NULL;
    }
    g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
    memset(&m, 0, sizeof m);
    hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(hr) || m.pData == NULL) {
        FailHr("Map", "staging texture", "D3D11_MAP_READ", (long)hr);
        stg->lpVtbl->Release(stg);
        return NULL;
    }
    img = (unsigned char *)malloc(total);
    if (img != NULL) {
        for (y = 0; y < td.Height; y++) {
            memcpy(img + (size_t)y * rowBytes, (const unsigned char *)m.pData + (size_t)y * m.RowPitch, rowBytes);
        }
    }
    g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
    stg->lpVtbl->Release(stg);
    if (img == NULL) {
        printf("   FAIL step=malloc object=readback buffer param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)total);
    }
    return img;
}

/* 按行比对一张紧排图像：got 的行距是 gotPitch 字节，want 的行距是 w x 4。只比每行前
 * w x 4 字节，行尾填充不比。不一致时只打前 MISMATCH_SHOWN 处，写出坐标与通道。 */
int
CompareRows(const unsigned char *got, size_t gotPitch, const unsigned char *want, unsigned w, unsigned h,
            const char *what)
{
    const size_t rowBytes = (size_t)w * IMG_BPP;
    unsigned long long bad = 0;
    unsigned long long shown = 0;
    unsigned y;
    size_t i;

    for (y = 0; y < h; y++) {
        const unsigned char *g = got + (size_t)y * gotPitch;
        const unsigned char *e = want + (size_t)y * rowBytes;

        for (i = 0; i < rowBytes; i++) {
            if (g[i] != e[i]) {
                if (shown < (unsigned long long)MISMATCH_SHOWN) {
                    printf("   mismatch %s got=%u want=%u (x=%u y=%u channel=%u)\n", what, (unsigned)g[i],
                           (unsigned)e[i], (unsigned)(i / IMG_BPP), y, (unsigned)(i % IMG_BPP));
                    shown++;
                }
                bad++;
            }
        }
    }
    printf("   %s: %llu of %llu bytes differ\n", what, bad, (unsigned long long)rowBytes * h);
    return bad == 0;
}

/* 逐字节比对一张 64x64 的紧排图像，不一致时只打前 MISMATCH_SHOWN 处。 */
int
CompareBytes(const unsigned char *got, const unsigned char *want, const char *what)
{
    return CompareRows(got, ROW_PITCH, want, IMG_W, IMG_H, what);
}

/* 映射测试的图样：w x h 的紧排 RGBA8，四个通道按坐标与 seed 取值。seed 不同的两组在每个
 * 像素上至少差一个通道，写回之后能与原内容分开。 */
static void
MapPatternFill(unsigned char *buf, unsigned w, unsigned h, unsigned seed)
{
    unsigned x;
    unsigned y;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            unsigned char *p = buf + ((size_t)y * w + x) * IMG_BPP;

            p[0] = (unsigned char)((x * 3u + seed) % 251u);
            p[1] = (unsigned char)((y * 5u + seed) % 249u);
            p[2] = (unsigned char)((x * 7u + y * 3u + seed) % 247u);
            p[3] = (unsigned char)((200u + seed) % 256u);
        }
    }
}

/* 缓冲 → 暂存缓冲（CopyResource）→ Map(READ) → dst。D3D11 的规矩：暂存缓冲用
 * Usage=STAGING、BindFlags=0、CPUAccessFlags=READ，字节数与源缓冲相同。失败打印原因，返回 0。 */
static int
D3dReadbackBuffer(ID3D11Buffer *src, void *dst, size_t bytes)
{
    D3D11_BUFFER_DESC bd;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Buffer *stg = NULL;
    HRESULT hr;

    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = (UINT)bytes;
    bd.Usage = D3D11_USAGE_STAGING;
    bd.BindFlags = 0;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = g_d3d->lpVtbl->CreateBuffer(g_d3d, &bd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateBuffer", "staging buffer", "CPU_ACCESS_READ", (long)hr);
        return 0;
    }
    g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)src);
    memset(&m, 0, sizeof m);
    hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(hr) || m.pData == NULL) {
        FailHr("Map", "staging buffer", "D3D11_MAP_READ", (long)hr);
        stg->lpVtbl->Release(stg);
        return 0;
    }
    memcpy(dst, m.pData, bytes);
    g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
    stg->lpVtbl->Release(stg);
    return 1;
}

/* 逐元素比对 d3d11buf 的 32 位图案，不一致时只打前 MISMATCH_SHOWN 处。 */
static int
CompareUint32(const uint32_t *got, const uint32_t *want, size_t count, const char *what)
{
    size_t i;
    unsigned long long bad = 0;
    unsigned long long shown = 0;

    for (i = 0; i < count; i++) {
        if (got[i] != want[i]) {
            if (shown < (unsigned long long)MISMATCH_SHOWN) {
                printf("   mismatch %s element[%llu] got=0x%08lx want=0x%08lx\n", what, (unsigned long long)i,
                       (unsigned long)got[i], (unsigned long)want[i]);
                shown++;
            }
            bad++;
        }
    }
    printf("   %s: %llu of %llu elements differ\n", what, bad, (unsigned long long)count);
    return bad == 0;
}

/* ---- 测试项 -------------------------------------------------------------------------------------- */
/* luid：CL 设备报的 8 字节 LUID 等于某个 DXGI 适配器的 AdapterLuid。
 * 应用靠它把 OpenCL 设备与 D3D11、Vulkan 设备对上，所以只比"有一个适配器相等"，
 * 不按设备名比：两边给的名字不同。 */
static int
RunLuid(const API *api)
{
    char clLuid[32];
    char adapterLuid[32];
    char matched[160];
    UINT i = 0;
    int found = 0;

    if (!HasExtension(g_devExt, "cl_khr_device_uuid")) {
        g_skipWhy = "the device does not report cl_khr_device_uuid";
        return TEST_SKIP;
    }
    if (!QueryDeviceLuid(api, g_device)) {
        g_skipWhy = "the device reports cl_khr_device_uuid but not a valid CL_DEVICE_LUID_KHR";
        return TEST_SKIP;
    }
    g_clLuidOk = 1;
    LuidStr(g_clLuid, clLuid, sizeof clLuid);
    printf("   CL_DEVICE_LUID_KHR %s\n", clLuid);

    matched[0] = '\0';
    for (;;) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC1 d;

        if (g_factory == NULL) {
            HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&g_factory);

            if (FAILED(hr) || g_factory == NULL) {
                FailHr("CreateDXGIFactory1", "DXGI factory", "IID_IDXGIFactory1", (long)hr);
                return TEST_FAIL;
            }
        }
        if (g_factory->lpVtbl->EnumAdapters1(g_factory, i, &a) != S_OK || a == NULL) {
            break;
        }
        memset(&d, 0, sizeof d);
        a->lpVtbl->GetDesc1(a, &d);
        LuidStr((const unsigned char *)&d.AdapterLuid, adapterLuid, sizeof adapterLuid);
        printf("   adapter[%u] \"%S\" luid=%s\n", (unsigned)i, d.Description, adapterLuid);
        if (!found && memcmp((const unsigned char *)&d.AdapterLuid, g_clLuid, CL_LUID_SIZE_KHR) == 0) {
            found = 1;
            snprintf(matched, sizeof matched, "%S", d.Description);
        }
        a->lpVtbl->Release(a);
        i++;
    }
    if (i == 0) {
        printf("   FAIL step=EnumAdapters1 object=DXGI adapter param=count err=0 (no adapter)\n");
        return TEST_FAIL;
    }
    if (!found) {
        printf("   FAIL step=compare object=adapter LUID param=CL_DEVICE_LUID_KHR=%s err=0 (no adapter matches)\n", clLuid);
        return TEST_FAIL;
    }
    printf("   CL LUID equals adapter \"%s\"\n", matched);
    return TEST_PASS;
}

/* 按 NT 句柄导入成功之后，应用交出的句柄必须仍然有效：导入不转移句柄的所有权，句柄由应用
 * 自己 CloseHandle（与 Vulkan 的 VK_KHR_external_memory_win32、VK_KHR_external_semaphore_win32
 * 相同）。实现若在导入时关掉了它，GetHandleInformation 回 ERROR_INVALID_HANDLE，应用之后的
 * CloseHandle 就成了重复关闭，句柄值已被复用时会关掉别的对象。 */
static int
ExpectHandleStillOpen(HANDLE h, const char *step, const char *object)
{
    DWORD flags = 0;

    if (!GetHandleInformation(h, &flags)) {
        printf("   FAIL step=%s object=%s param=GetHandleInformation(handle=0x%llx) err=%lu "
               "(the implementation closed the application's NT handle on import)\n",
               step, object, (unsigned long long)(uintptr_t)h, (unsigned long)GetLastError());
        return 0;
    }
    printf("   NT handle 0x%llx is still open after %s\n", (unsigned long long)(uintptr_t)h, step);
    return 1;
}

/* extmem：D3D11 建共享纹理取 NT 句柄，同一个句柄导入两次。
 * 缓冲导入用内核按字节加 1；图像导入用内核逐纹素核对；最后 D3D11 读回比对。 */
static int
RunExtmem(const API *api, cl_context ctx, cl_command_queue queue)
{
    cl_mem_properties props[6];
    cl_mem buf = NULL;
    cl_mem img = NULL;
    cl_mem bad = NULL;
    cl_program program = NULL;
    cl_kernel addKernel = NULL;
    cl_kernel chkKernel = NULL;
    cl_image_format fmt;
    cl_image_desc desc;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    cl_uint badCount = 0;
    const char *src = g_extmemSource;
    cl_int err = CL_SUCCESS;
    size_t global = TOTAL_BYTES;
    size_t local = ADDONE_LOCAL;
    size_t globalImg[2];
    char log[2048];
    int ok = 0;

    if (!HasExtension(g_devExt, "cl_khr_external_memory") || !HasExtension(g_devExt, "cl_khr_external_memory_win32")) {
        g_skipWhy = "the device does not report cl_khr_external_memory and cl_khr_external_memory_win32";
        return TEST_SKIP;
    }
    if (api->CreateBufferWithProperties == NULL || api->CreateImageWithProperties == NULL) {
        g_skipWhy = "clCreateBufferWithProperties or clCreateImageWithProperties is not resolvable";
        return TEST_SKIP;
    }
    if (g_d3d == NULL && !D3dCreate()) {
        g_skipWhy = "no usable D3D11 device on the CL device adapter (see the lines above)";
        return TEST_SKIP;
    }
    if (!D3dCreateSharedTexture() || !D3dWritePattern()) {
        goto done;
    }

    /* 属性的排法照规范与 CTS：<句柄类型>=<句柄值>，再列设备，最后两个 0 结束。
     * 句柄不做成 host_ptr，clCreateBufferWithProperties 的 host_ptr 传 NULL。 */
    props[0] = (cl_mem_properties)CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR;
    props[1] = (cl_mem_properties)(uintptr_t)g_texNt;
    props[2] = (cl_mem_properties)CL_MEM_DEVICE_HANDLE_LIST_KHR;
    props[3] = (cl_mem_properties)(uintptr_t)g_device;
    props[4] = (cl_mem_properties)CL_MEM_DEVICE_HANDLE_LIST_END_KHR;
    props[5] = 0;

    buf = api->CreateBufferWithProperties(ctx, props, CL_MEM_READ_WRITE, TOTAL_BYTES, NULL, &err);
    if (buf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBufferWithProperties", "buffer (imported)", "size=16384 handle=NT", err);
        goto done;
    }
    printf("   buffer from the NT handle %p\n", (void *)buf);
    if (!ExpectHandleStillOpen(g_texNt, "clCreateBufferWithProperties", "buffer (imported)")) {
        goto done;
    }

    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=1 source=embedded", err);
        goto done;
    }
    err = api->BuildProgram(program, 1, &g_device, "", NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", "program:extmem", "kernels=addone,checkimg", err);
        log[0] = '\0';
        if (api->GetProgramBuildInfo(program, g_device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL) == CL_SUCCESS) {
            log[sizeof log - 1] = '\0';
            printf("   build log: %s\n", log);
        }
        goto done;
    }

    addKernel = api->CreateKernel(program, "addone", &err);
    if (addKernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:addone", "name=addone", err);
        goto done;
    }
    err = api->SetKernelArg(addKernel, 0, sizeof buf, &buf);
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, addKernel, 1, NULL, &global, &local, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("kernel:addone", "buffer (imported)", "per-byte add 1", err);
        goto done;
    }
    printf("   addone: %llu bytes on the device\n", (unsigned long long)TOTAL_BYTES);

    /* 同一个 NT 句柄再按线性二维图像导入一次。行距给 0：布局是建侧定的，实现按导入口核过的
     * 行距填，不按应用给的值重算。 */
    memset(&desc, 0, sizeof desc);
    desc.image_type = CL_MEM_OBJECT_IMAGE2D;
    desc.image_width = IMG_W;
    desc.image_height = IMG_H;
    desc.image_row_pitch = 0;
    desc.image_slice_pitch = 0;
    desc.num_mip_levels = 0;
    desc.num_samples = 0;
    fmt.image_channel_order = CL_RGBA;
    fmt.image_channel_data_type = CL_UNORM_INT8;
    img = api->CreateImageWithProperties(ctx, props, CL_MEM_READ_ONLY, &fmt, &desc, NULL, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateImageWithProperties", "image2d (imported)",
                 "R8G8B8A8_UNORM 64x64 pitch 0 given (texture pitch 256)", err);
        goto done;
    }
    printf("   image2d from the same NT handle %p\n", (void *)img);

    bad = api->CreateBuffer(ctx, CL_MEM_WRITE_ONLY, sizeof badCount, NULL, &err);
    if (bad == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:badcount", "size=4 flags=WRITE_ONLY", err);
        goto done;
    }
    chkKernel = api->CreateKernel(program, "checkimg", &err);
    if (chkKernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:checkimg", "name=checkimg", err);
        goto done;
    }
    err = api->SetKernelArg(chkKernel, 0, sizeof img, &img);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(chkKernel, 1, sizeof bad, &bad);
    }
    globalImg[0] = IMG_W;
    globalImg[1] = IMG_H;
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, chkKernel, 2, NULL, globalImg, NULL, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->EnqueueReadBuffer(queue, bad, CL_TRUE, 0, sizeof badCount, &badCount, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("kernel:checkimg", "image2d (imported)", "per-texel check", err);
        goto done;
    }
    printf("   checkimg: %u mismatching texels on the device\n", (unsigned)badCount);
    if (badCount != 0) {
        printf("   FAIL step=checkimg object=image2d (imported) param=texel count err=0 (%u texels differ)\n",
               (unsigned)badCount);
        goto done;
    }

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=expected pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    ExpectedFill(want);
    got = D3dReadbackTexture(g_tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareBytes(got, want, "D3D11 readback");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 readback param=64x64 R8G8B8A8_UNORM err=0 (content mismatch)\n");
    }

done:
    free(got);
    free(want);
    if (chkKernel != NULL) {
        api->ReleaseKernel(chkKernel);
    }
    if (addKernel != NULL) {
        api->ReleaseKernel(addKernel);
    }
    if (bad != NULL) {
        api->ReleaseMemObject(bad);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (buf != NULL) {
        api->ReleaseMemObject(buf);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 轮询共享栅栏到 want，超过 FENCE_WAIT_MS 记 FAIL 并写停在的值 */
static int
PollFence(ID3D11Fence *fence, UINT64 want)
{
    double t0 = NowMs();
    UINT64 value = 0;

    for (;;) {
        value = fence->lpVtbl->GetCompletedValue(fence);
        if (value >= want) {
            return 1;
        }
        if (NowMs() - t0 > (double)FENCE_WAIT_MS) {
            printf("   FAIL step=GetCompletedValue object=fence param=value >= %llu err=0 (timed out after %u ms, value %llu)\n",
                   (unsigned long long)want, (unsigned)FENCE_WAIT_MS, (unsigned long long)value);
            return 0;
        }
        Sleep(1);
    }
}

/* 轮询 D3D12 栅栏到 want，超过 FENCE_WAIT_MS 记 FAIL 并写停在的值。D3D12 的 CPU 信号与队列上的信号
 * 都不等做完就返回，所以每一步之后都先轮询到点，再让 CL 等，clFinish 不会挂住。 */
static int
PollD12Fence(ID3D12Fence *fence, UINT64 want)
{
    double t0 = NowMs();
    UINT64 value = 0;

    for (;;) {
        value = fence->lpVtbl->GetCompletedValue(fence);
        if (value >= want) {
            return 1;
        }
        if (NowMs() - t0 > (double)FENCE_WAIT_MS) {
            printf("   FAIL step=ID3D12Fence::GetCompletedValue object=fence param=value >= %llu err=0 "
                   "(timed out after %u ms, value %llu)\n",
                   (unsigned long long)want, (unsigned)FENCE_WAIT_MS, (unsigned long long)value);
            return 0;
        }
        Sleep(1);
    }
}

/* 设备报的句柄类型表（导入或导出，由 prop 选）里有没有 want。查询本身失败时把错误码写进 *errOut
 * （非 CL_SUCCESS）并回 0。表逐项打印一行：开发板上判 SKIP 时能看出设备报了哪些类型。 */
static int
HasHandleType(const API *api, cl_device_info prop, const char *propName, cl_external_semaphore_handle_type_khr want,
              cl_int *errOut)
{
    cl_external_semaphore_handle_type_khr *types;
    size_t bytes = 0;
    size_t count;
    size_t i;
    int found = 0;
    cl_int err;

    *errOut = CL_SUCCESS;
    err = api->GetDeviceInfo(g_device, prop, 0, NULL, &bytes);
    if (err != CL_SUCCESS) {
        *errOut = err;
        return 0;
    }
    if (bytes == 0) {
        printf("   %s is empty\n", propName);
        return 0;
    }
    types = (cl_external_semaphore_handle_type_khr *)malloc(bytes);
    if (types == NULL) {
        printf("   FAIL step=malloc object=%s param=%llu bytes err=0 (out of host memory)\n", propName,
               (unsigned long long)bytes);
        *errOut = CL_OUT_OF_HOST_MEMORY;
        return 0;
    }
    err = api->GetDeviceInfo(g_device, prop, bytes, types, NULL);
    if (err != CL_SUCCESS) {
        *errOut = err;
        free(types);
        return 0;
    }
    count = bytes / sizeof types[0];
    printf("   %s:", propName);
    for (i = 0; i < count; i++) {
        printf(" 0x%04x", (unsigned)types[i]);
        if (types[i] == want) {
            found = 1;
        }
    }
    printf("\n");
    free(types);
    return found;
}

/* 把栅栏的 NT 句柄导入成二值信号量：属性表是 <句柄类型>=<句柄值> 加二值语义。D3D11 与 D3D12 栅栏的
 * NT 句柄都按 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入：规范把两种 CreateSharedHandle 给出的句柄都
 * 归在这一类型下。设备列表有的实现要有的不要，所以第一遍不写，第一遍失败时带上设备列表再试一次，
 * 两次都失败才打印一行 FAIL 并回 NULL。object 是那一行写的对象名。 */
static cl_semaphore_khr
CreateImportedFenceSemaphore(const SEMA_API *sema, cl_context ctx, HANDLE nt, const char *object)
{
    cl_semaphore_properties_khr props[5];
    cl_semaphore_properties_khr withDev[9];
    cl_semaphore_khr obj;
    cl_int errFirst;
    cl_int err = CL_SUCCESS;

    props[0] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_KHR;
    props[1] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[2] = (cl_semaphore_properties_khr)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR;
    props[3] = (cl_semaphore_properties_khr)(uintptr_t)nt;
    props[4] = 0;
    obj = sema->CreateSemaphore(ctx, props, &err);
    if (obj != NULL && err == CL_SUCCESS) {
        return obj;
    }
    errFirst = err;
    printf("   WARN clCreateSemaphoreWithPropertiesKHR err=%d (%s); retrying with CL_SEMAPHORE_DEVICE_HANDLE_LIST_KHR\n",
           (int)errFirst, ClErrorName(errFirst));
    withDev[0] = props[0];
    withDev[1] = props[1];
    withDev[2] = props[2];
    withDev[3] = props[3];
    withDev[4] = (cl_semaphore_properties_khr)CL_SEMAPHORE_DEVICE_HANDLE_LIST_KHR;
    withDev[5] = (cl_semaphore_properties_khr)(uintptr_t)g_device;
    withDev[6] = (cl_semaphore_properties_khr)CL_SEMAPHORE_DEVICE_HANDLE_LIST_END_KHR;
    withDev[7] = 0;
    withDev[8] = 0;
    obj = sema->CreateSemaphore(ctx, withDev, &err);
    if (obj == NULL || err != CL_SUCCESS) {
        printf("   FAIL step=clCreateSemaphoreWithPropertiesKHR object=%s param=binary "
               "handle=D3D12_FENCE_KHR (0x2059) err=%d (%s) [first attempt err=%d] sema=%p\n",
               object, (int)err, ClErrorName(err), (int)errFirst, (void *)obj);
        return NULL;
    }
    return obj;
}

/* extsema：D3D11 建共享栅栏并导出 NT 句柄，CL 按 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入成二值信号量。
 * 这一句柄类型的项在等待与信号时都要由应用给取值
 * [参考: ext-src/opencl-docs/api/opencl_runtime_layer.asciidoc:13904-13925]：等待等到栅栏值不小于给的
 * 值，信号把栅栏推到给的值。四遍依次给 1～5：
 *   1. CL 信号到 1，D3D11 等 1。
 *   2. D3D11 信号到 2，CL 等 2。
 *   3. CL 等过之后紧接着信号到 3，D3D11 等 3。
 *   4. D3D11 信号到 4，CL 等 4；CL 再等 5，并在同一队列里排一个填充作业。D3D11 发 5 之前这个作业不能
 *      完成，发 5 之后 clFinish 返回、写入的值读回正确。
 * 最后一步：交 NULL payload 的等待与信号，期望回 CL_INVALID_VALUE（同文件 :13922-13925、:14087-14089）。
 * 设备不报 cl_khr_external_semaphore_dx_fence、或导入句柄类型表里没有 0x2059 时记 SKIP 并写原因。 */
static int
RunExtsema(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
           PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    SEMA_API sema;
    cl_semaphore_khr semaObj = NULL;
    ID3D11Fence *semaFence = NULL;
    HANDLE semaNt = NULL;
    cl_mem mark = NULL;   /* 第四遍：第二次等待之后的作业写这个缓冲 */
    cl_int err = CL_SUCCESS;
    cl_int typeErr = CL_SUCCESS;
    HRESULT hr;
    int ok = 0;
    int fenceSkip = 0;   /* D3D11 一侧建不出可共享的栅栏时记 SKIP：那是环境限制，不是 CL 这一侧的结果 */

    if (!HasExtension(g_devExt, "cl_khr_semaphore") || !HasExtension(g_devExt, "cl_khr_external_semaphore") ||
        !HasExtension(g_devExt, "cl_khr_external_semaphore_dx_fence")) {
        g_skipWhy = "the device does not report cl_khr_semaphore, cl_khr_external_semaphore and "
                    "cl_khr_external_semaphore_dx_fence";
        return TEST_SKIP;
    }
    if (!HasHandleType(api, CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR,
                       "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR,
                       &typeErr)) {
        if (typeErr != CL_SUCCESS) {
            printf("   FAIL step=clGetDeviceInfo object=device param=CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR "
                   "err=%d (%s)\n",
                   (int)typeErr, ClErrorName(typeErr));
            return TEST_FAIL;
        }
        g_skipWhy = "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR has no CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        return TEST_SKIP;
    }
    memset(&sema, 0, sizeof sema);
    sema.CreateSemaphore =
        (clCreateSemaphoreWithPropertiesKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clCreateSemaphoreWithPropertiesKHR");
    sema.SignalSemaphores =
        (clEnqueueSignalSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueSignalSemaphoresKHR");
    sema.WaitSemaphores =
        (clEnqueueWaitSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueWaitSemaphoresKHR");
    sema.ReleaseSemaphore =
        (clReleaseSemaphoreKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clReleaseSemaphoreKHR");
    if (sema.CreateSemaphore == NULL || sema.SignalSemaphores == NULL || sema.WaitSemaphores == NULL ||
        sema.ReleaseSemaphore == NULL) {
        g_skipWhy = "the semaphore entry points are not resolvable through the extension lookup";
        return TEST_SKIP;
    }
    if (g_d3d == NULL && !D3dCreate()) {
        g_skipWhy = "no usable D3D11 device on the CL device adapter (see the lines above)";
        return TEST_SKIP;
    }
    if (g_dev5 == NULL || g_ctx4 == NULL) {
        g_skipWhy = "ID3D11Device5 or ID3D11DeviceContext4 is unavailable";
        return TEST_SKIP;
    }

    /* D3D11 的规矩是"要导出句柄的栅栏建时带 D3D11_FENCE_FLAG_SHARED"：电脑上的驱动按这一条核对，
     * 不带时 CreateSharedHandle 回 E_INVALIDARG。先按带共享标志建，建不出时退回不带（本项目的驱动
     * 是否也这样还没在板上验证过）。 */
    hr = g_dev5->lpVtbl->CreateFence(g_dev5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&semaFence);
    if (FAILED(hr) || semaFence == NULL) {
        printf("   WARN CreateFence (D3D11_FENCE_FLAG_SHARED) hr=0x%08lx; retrying with D3D11_FENCE_FLAG_NONE\n",
               (unsigned long)hr);
        semaFence = NULL;
        hr = g_dev5->lpVtbl->CreateFence(g_dev5, 0, D3D11_FENCE_FLAG_NONE, &IID_ID3D11Fence, (void **)&semaFence);
    }
    if (FAILED(hr) || semaFence == NULL) {
        printf("   WARN ID3D11Device5::CreateFence hr=0x%08lx\n", (unsigned long)hr);
        g_skipWhy = "the D3D11 fence could not be created (ID3D11Device5::CreateFence)";
        fenceSkip = 1;
        goto done;
    }
    hr = semaFence->lpVtbl->CreateSharedHandle(semaFence, NULL, GENERIC_ALL, NULL, &semaNt);
    if (FAILED(hr) || semaNt == NULL) {
        printf("   WARN ID3D11Fence::CreateSharedHandle hr=0x%08lx\n", (unsigned long)hr);
        g_skipWhy = "the D3D11 fence could not be shared (ID3D11Fence::CreateSharedHandle)";
        fenceSkip = 1;
        goto done;
    }
    printf("   D3D11 fence NT handle 0x%llx\n", (unsigned long long)(uintptr_t)semaNt);

    /* 导入：D3D11 栅栏的 NT 句柄按 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入（规范把
     * ID3D11Fence::CreateSharedHandle 给出的句柄归在这一类型下）。 */
    semaObj = CreateImportedFenceSemaphore(&sema, ctx, semaNt, "semaphore (imported)");
    if (semaObj == NULL) {
        goto done;
    }
    printf("   semaphore from the fence handle %p\n", (void *)semaObj);
    if (!ExpectHandleStillOpen(semaNt, "clCreateSemaphoreWithPropertiesKHR", "semaphore (imported)")) {
        goto done;
    }

    /* 第一遍：CL 信号到 1，D3D11 等 1。D3D12_FENCE 类型的项要由应用给取值；给 0 等于没给（驱动把
     * value == 0 当作没有给值），所以四遍的取值从 1 起。 */
    {
        const cl_semaphore_payload_khr payload = 1;

        err = sema.SignalSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (imported)", "payload 1", err);
        goto done;
    }
    hr = g_ctx4->lpVtbl->Wait(g_ctx4, semaFence, 1);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Wait", "fence", "value 1", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(semaFence, 1)) {
        goto done;
    }
    printf("   CL signalled 1, D3D11 waited for 1 and the fence reached %llu\n",
           (unsigned long long)semaFence->lpVtbl->GetCompletedValue(semaFence));

    /* 第二遍：D3D11 信号到 2，CL 等 2。先等到值落地再让 CL 等，测试程序不会挂住。 */
    hr = g_ctx4->lpVtbl->Signal(g_ctx4, semaFence, 2);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Signal", "fence", "value 2", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(semaFence, 2)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 2;

        err = sema.WaitSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (imported)", "payload 2", err);
        goto done;
    }
    printf("   D3D11 signalled 2 and the CL wait for 2 returned\n");

    /* 第三遍：CL 刚等过 D3D11 的信号，紧接着信号到 3，D3D11 等 3。CL 若把栅栏推到已到的 2，
     * 栅栏停在 2，D3D11 的 Wait(3) 永远等不到。 */
    {
        const cl_semaphore_payload_khr payload = 3;

        err = sema.SignalSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (imported)", "payload 3", err);
        goto done;
    }
    hr = g_ctx4->lpVtbl->Wait(g_ctx4, semaFence, 3);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Wait", "fence", "value 3", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(semaFence, 3)) {
        goto done;
    }
    printf("   CL signalled 3 after its wait and the fence reached 3\n");

    /* 第四遍：D3D11 信号到 4，CL 等 4；CL 再等 5，并在同一队列里排一个填充作业。D3D11 发 5 之前
     * 这个作业不能完成（第二次等待若仍等 4 就不挡它）；D3D11 发 5 之后 clFinish 返回、作业写入的
     * 值读回正确。判作业而不判等待自身的事件：实现可以按批次的栅栏给整批事件置完成，只含 GPU
     * 等待、没有作业的批次可能取得早已到达的栅栏，等待自身的事件当场完成，不说明等待放行了后面
     * 的作业（与 CTS external_semaphores_reuse 的判法相同）。 */
    hr = g_ctx4->lpVtbl->Signal(g_ctx4, semaFence, 4);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Signal", "fence", "value 4", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(semaFence, 4)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 4;

        err = sema.WaitSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (imported)", "fourth pass, payload 4", err);
        goto done;
    }
    if (api->EnqueueFillBuffer == NULL) {
        printf("   FAIL step=clEnqueueFillBuffer object=queue param=entry point err=0 (not resolvable)\n");
        goto done;
    }
    {
        const cl_uint zero = 0;

        /* 作业写的缓冲先清零并做完，读回的标记值只能来自第二次等待之后的作业 */
        mark = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof(cl_uint), NULL, &err);
        if (mark == NULL || err != CL_SUCCESS) {
            FailStep("clCreateBuffer", "buffer:mark", "size=4 flags=READ_WRITE", err);
            goto done;
        }
        err = api->EnqueueFillBuffer(queue, mark, &zero, sizeof zero, 0, sizeof zero, 0, NULL, NULL);
        if (err == CL_SUCCESS) {
            err = api->Finish(queue);
        }
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueFillBuffer", "buffer:mark", "pattern=0", err);
            goto done;
        }
    }
    {
        const cl_uint pattern = EXTSEMA_MARK;
        const cl_semaphore_payload_khr payload = 5;
        cl_event job = NULL;
        cl_int status = CL_COMPLETE;

        err = sema.WaitSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (imported)", "fourth pass, payload 5", err);
            goto done;
        }
        err = api->EnqueueFillBuffer(queue, mark, &pattern, sizeof pattern, 0, sizeof pattern, 0, NULL, &job);
        if (err == CL_SUCCESS) {
            err = api->Flush(queue);
        }
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueFillBuffer", "buffer:mark", "after the second wait", err);
            if (job != NULL) {
                api->ReleaseEvent(job);
            }
            /* 第二次等待已入队，放行后再退出，CL 队列不会留着一个永远等不到的等待 */
            g_ctx4->lpVtbl->Signal(g_ctx4, semaFence, 5);
            g_ctx->lpVtbl->Flush(g_ctx);
            goto done;
        }
        Sleep(EXTSEMA_EARLY_MS);
        err = api->GetEventInfo(job, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof status, &status, NULL);
        if (err == CL_SUCCESS && status == CL_COMPLETE) {
            printf("   FAIL step=clEnqueueFillBuffer object=event (job after the second wait) param=CL_EVENT_COMMAND_EXECUTION_STATUS err=0 (complete %u ms before D3D11 signalled 5)\n",
                   (unsigned)EXTSEMA_EARLY_MS);
        }
        /* 先放行再判，CL 队列不会留着一个永远等不到的等待 */
        hr = g_ctx4->lpVtbl->Signal(g_ctx4, semaFence, 5);
        g_ctx->lpVtbl->Flush(g_ctx);
        api->ReleaseEvent(job);
        if (err != CL_SUCCESS) {
            FailStep("clGetEventInfo", "event (job after the second wait)", "CL_EVENT_COMMAND_EXECUTION_STATUS", err);
            goto done;
        }
        if (status == CL_COMPLETE) {
            goto done;
        }
        if (FAILED(hr)) {
            FailHr("ID3D11DeviceContext4::Signal", "fence", "value 5", (long)hr);
            goto done;
        }
    }
    err = api->Finish(queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue", "fourth pass, after D3D11 signalled 5", err);
        goto done;
    }
    {
        cl_uint got = 0;

        err = api->EnqueueReadBuffer(queue, mark, CL_TRUE, 0, sizeof got, &got, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueReadBuffer", "buffer:mark", "size=4 blocking", err);
            goto done;
        }
        if (got != EXTSEMA_MARK) {
            printf("   FAIL step=clEnqueueReadBuffer object=buffer:mark param=value err=0 (got 0x%08x, want 0x%08x)\n",
                   (unsigned)got, (unsigned)EXTSEMA_MARK);
            goto done;
        }
    }
    printf("   D3D11 signalled 4 and 5, the job after the second CL wait ran only after 5\n");

    /* 最后一步：NULL payload。D3D12_FENCE 类型的项要取值，sema_payload_list 为 NULL 时等待与信号都
     * 回 CL_INVALID_VALUE [参考: ext-src/opencl-docs/api/opencl_runtime_layer.asciidoc:13922-13925、
     * :14087-14089]。这一步放在最后：栅栏已到 5，实现若错误地接受了 NULL 并排下一次等待，那次等待
     * 立即满足，不会把队列扣住。 */
    err = sema.WaitSemaphores(queue, 1, &semaObj, NULL, 0, NULL, NULL);
    if (!ExpectErr("clEnqueueWaitSemaphoresKHR", "semaphore (imported)", "payload list NULL", err, CL_INVALID_VALUE)) {
        goto done;
    }
    err = sema.SignalSemaphores(queue, 1, &semaObj, NULL, 0, NULL, NULL);
    if (!ExpectErr("clEnqueueSignalSemaphoresKHR", "semaphore (imported)", "payload list NULL", err, CL_INVALID_VALUE)) {
        goto done;
    }
    ok = 1;

done:
    if (mark != NULL) {
        api->ReleaseMemObject(mark);
    }
    if (semaObj != NULL) {
        sema.ReleaseSemaphore(semaObj);
    }
    if (semaNt != NULL) {
        CloseHandle(semaNt);
    }
    if (semaFence != NULL) {
        semaFence->lpVtbl->Release(semaFence);
    }
    if (fenceSkip) {
        return TEST_SKIP;
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* extsema12：同一个 D3D12 栅栏的两个方向，判 OpenCL 与 D3D12 之间的导入与导出。
 * 第一段（D3D12 建、CL 导入）：D3D12 建初值 0、带 D3D12_FENCE_FLAG_SHARED 的栅栏 A 并导出 NT 句柄，
 * CL 按 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入成二值信号量。
 *   1. D3D12 在 CPU 上发 1，CL 等 1。
 *   2. D3D12 在直接队列上发 2，CL 等 2。
 *   3. CL 发 3；D3D12 等到 3 之后在队列上等 3、发本地栅栏 1，本地栅栏到 1 说明 GPU 上的等待放行了
 *      CL 推到的点。
 * 第二段（CL 建、D3D12 打开）：CL 建带 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR = { 0x2059 } 的可导出
 * 二值信号量，clGetSemaphoreHandleForTypeKHR 取 NT 句柄，D3D12 的 OpenSharedHandle 按 IID_ID3D12Fence
 * 打开它（微软文档只写 CreateSharedHandle 交出的句柄，D3DKMTShareObjects 交出的句柄能不能打开没有
 * 参考，由开发板判定）。
 *   1. D3D12 在 CPU 上发 1，CL 等 1。
 *   2. CL 发 2；D3D12 等到 2 之后在队列上等 2、发本地栅栏 2，本地栅栏到 2。
 * 两段都在排 CL 等待之前先让对方到点，clFinish 不会挂住。
 * 设备不报三项同步扩展、导入或导出句柄类型表里没有 0x2059、取不到六个入口、没有与 CL 设备 LUID 相同
 * 的适配器、或 D3D12 设备建不出（要设 RK_D3D12=1）时记 SKIP 并写原因；D3D12 设备建成之后的失败记
 * FAIL：那几步失败就是缺陷。
 */
static int
RunExtsema12(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
             PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    SEMA_API sema;
    cl_semaphore_properties_khr props[6];
    cl_semaphore_khr semaObj = NULL;   /* 第一段：CL 按 D3D12 栅栏的句柄导入的信号量 */
    cl_semaphore_khr expObj = NULL;    /* 第二段：CL 建的可导出信号量 */
    ID3D12Device *dev = NULL;
    ID3D12CommandQueue *d12queue = NULL;
    ID3D12Fence *fenceA = NULL;        /* 第一段：D3D12 建、CL 导入的栅栏 */
    ID3D12Fence *local = NULL;         /* 队列上的完成栅栏：判 GPU 上的等待放行了后面的操作 */
    ID3D12Fence *opened = NULL;        /* 第二段：CL 导出、D3D12 打开的栅栏 */
    HANDLE fenceNt = NULL;             /* 第一段导入用的句柄，归本程序 */
    HANDLE expNt = NULL;               /* 第二段导出的句柄，打开之后关掉 */
    cl_int err = CL_SUCCESS;
    cl_int typeErr = CL_SUCCESS;
    HRESULT hr;
    int hasImport;
    int hasExport;
    int ok = 0;

    if (!HasExtension(g_devExt, "cl_khr_semaphore") || !HasExtension(g_devExt, "cl_khr_external_semaphore") ||
        !HasExtension(g_devExt, "cl_khr_external_semaphore_dx_fence")) {
        g_skipWhy = "the device does not report cl_khr_semaphore, cl_khr_external_semaphore and "
                    "cl_khr_external_semaphore_dx_fence";
        return TEST_SKIP;
    }
    hasImport = HasHandleType(api, CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR,
                              "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR,
                              &typeErr);
    if (typeErr != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", typeErr);
        return TEST_FAIL;
    }
    hasExport = HasHandleType(api, CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR,
                              "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR", CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR,
                              &typeErr);
    if (typeErr != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR", typeErr);
        return TEST_FAIL;
    }
    if (!hasImport || !hasExport) {
        if (!hasImport && !hasExport) {
            g_skipWhy = "neither CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR nor "
                        "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR has "
                        "CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        } else if (!hasImport) {
            g_skipWhy = "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR has no "
                        "CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        } else {
            g_skipWhy = "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR has no "
                        "CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        }
        return TEST_SKIP;
    }
    memset(&sema, 0, sizeof sema);
    sema.CreateSemaphore =
        (clCreateSemaphoreWithPropertiesKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clCreateSemaphoreWithPropertiesKHR");
    sema.SignalSemaphores =
        (clEnqueueSignalSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueSignalSemaphoresKHR");
    sema.WaitSemaphores =
        (clEnqueueWaitSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueWaitSemaphoresKHR");
    sema.ReleaseSemaphore =
        (clReleaseSemaphoreKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clReleaseSemaphoreKHR");
    sema.GetHandleForType =
        (clGetSemaphoreHandleForTypeKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clGetSemaphoreHandleForTypeKHR");
    sema.GetInfo = (clGetSemaphoreInfoKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clGetSemaphoreInfoKHR");
    if (sema.CreateSemaphore == NULL || sema.SignalSemaphores == NULL || sema.WaitSemaphores == NULL ||
        sema.ReleaseSemaphore == NULL || sema.GetHandleForType == NULL || sema.GetInfo == NULL) {
        printf("   WARN the semaphore entry points are not all resolvable: create=%d signal=%d wait=%d release=%d "
               "handle=%d info=%d\n", sema.CreateSemaphore != NULL, sema.SignalSemaphores != NULL,
               sema.WaitSemaphores != NULL, sema.ReleaseSemaphore != NULL, sema.GetHandleForType != NULL,
               sema.GetInfo != NULL);
        g_skipWhy = "one of the six semaphore entry points is not resolvable through the extension lookup";
        return TEST_SKIP;
    }

    /* 只要适配器：选适配器靠枚举 DXGI，D3dCreate 顺带把 D3D11 设备建起来。这一项不判 D3D11，
     * 设备建不出而适配器选到了就往下走。 */
    if (g_adapter == NULL) {
        (void)D3dCreate();
    }
    if (g_adapter == NULL) {
        g_skipWhy = "no DXGI adapter matches the CL device LUID (see the lines above)";
        return TEST_SKIP;
    }

    /* 功能等级按 11_0 建：本驱动在开发板上报的最高等级是 11_1，按 12_0 建一定失败。开发板上不设
     * RK_D3D12=1 时 CreateDevice 回 0x887a0004，这里按 SKIP 并写出返回码与环境变量的取值。 */
    hr = D3D12CreateDevice((IUnknown *)g_adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
    if (FAILED(hr) || dev == NULL) {
        const char *rk = getenv("RK_D3D12");

        printf("   WARN step=D3D12CreateDevice object=D3D12 device param=feature level 11_0 hr=0x%08lx "
               "RK_D3D12=%s (the D3D12 user-mode driver is off unless RK_D3D12=1)\n", (unsigned long)hr,
               rk != NULL ? rk : "(unset)");
        g_skipWhy = "D3D12CreateDevice failed on the CL device adapter (see the WARN line above)";
        return TEST_SKIP;
    }
    {
        DXGI_ADAPTER_DESC1 desc;

        memset(&desc, 0, sizeof desc);
        g_adapter->lpVtbl->GetDesc1(g_adapter, &desc);
        printf("   D3D12 device on \"%S\" at D3D_FEATURE_LEVEL_11_0\n", desc.Description);
    }

    /* D3D12 设备建成之后的失败都是缺陷：记 FAIL 并写步骤、对象、参数与返回码。 */
    {
        D3D12_COMMAND_QUEUE_DESC qd;

        memset(&qd, 0, sizeof qd);
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        hr = dev->lpVtbl->CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&d12queue);
        if (FAILED(hr) || d12queue == NULL) {
            FailHr("ID3D12Device::CreateCommandQueue", "queue (D3D12)", "DIRECT", (long)hr);
            goto done;
        }
    }
    hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_SHARED, &IID_ID3D12Fence, (void **)&fenceA);
    if (FAILED(hr) || fenceA == NULL) {
        FailHr("ID3D12Device::CreateFence", "fence (shared)", "initial value 0 D3D12_FENCE_FLAG_SHARED", (long)hr);
        goto done;
    }
    hr = dev->lpVtbl->CreateSharedHandle(dev, (ID3D12DeviceChild *)fenceA, NULL, GENERIC_ALL, NULL, &fenceNt);
    if (FAILED(hr) || fenceNt == NULL) {
        FailHr("ID3D12Device::CreateSharedHandle", "fence (shared)", "attributes=NULL access=GENERIC_ALL", (long)hr);
        goto done;
    }
    hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&local);
    if (FAILED(hr) || local == NULL) {
        FailHr("ID3D12Device::CreateFence", "fence (local)", "initial value 0 D3D12_FENCE_FLAG_NONE", (long)hr);
        goto done;
    }
    printf("   D3D12 fence NT handle 0x%llx\n", (unsigned long long)(uintptr_t)fenceNt);

    /* 第一段：D3D12 建栅栏、CL 导入。 */
    semaObj = CreateImportedFenceSemaphore(&sema, ctx, fenceNt, "semaphore (imported from D3D12)");
    if (semaObj == NULL) {
        goto done;
    }
    printf("   semaphore from the D3D12 fence handle %p\n", (void *)semaObj);
    if (!ExpectHandleStillOpen(fenceNt, "clCreateSemaphoreWithPropertiesKHR", "semaphore (imported from D3D12)")) {
        goto done;
    }

    /* 第一段第 1 步：D3D12 在 CPU 上发 1，CL 等 1。先让对方到点再排 CL 等待，clFinish 不会挂住。 */
    hr = fenceA->lpVtbl->Signal(fenceA, 1);
    if (FAILED(hr)) {
        FailHr("ID3D12Fence::Signal", "fence (shared)", "value 1 on the CPU", (long)hr);
        goto done;
    }
    if (!PollD12Fence(fenceA, 1)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 1;

        err = sema.WaitSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (imported from D3D12)", "payload 1", err);
        goto done;
    }
    printf("   D3D12 CPU signal 1 and the CL wait for 1 returned\n");

    /* 第一段第 2 步：D3D12 在队列上发 2，CL 等 2。 */
    hr = d12queue->lpVtbl->Signal(d12queue, fenceA, 2);
    if (FAILED(hr)) {
        FailHr("ID3D12CommandQueue::Signal", "queue (D3D12)", "fence value 2", (long)hr);
        goto done;
    }
    if (!PollD12Fence(fenceA, 2)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 2;

        err = sema.WaitSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (imported from D3D12)", "payload 2", err);
        goto done;
    }
    printf("   D3D12 queue signal 2 and the CL wait for 2 returned\n");

    /* 第一段第 3 步：CL 发 3；D3D12 在队列上等 3、发本地栅栏 1。本地栅栏到 1 说明 GPU 上的等待放行
     * 了 CL 推到的点（只判本地栅栏，不判等待自身：只含 GPU 等待的批次可以取得早已到达的栅栏）。 */
    {
        const cl_semaphore_payload_khr payload = 3;

        err = sema.SignalSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (imported from D3D12)", "payload 3", err);
        goto done;
    }
    if (!PollD12Fence(fenceA, 3)) {
        goto done;
    }
    hr = d12queue->lpVtbl->Wait(d12queue, fenceA, 3);
    if (FAILED(hr)) {
        FailHr("ID3D12CommandQueue::Wait", "queue (D3D12)", "fence value 3", (long)hr);
        goto done;
    }
    hr = d12queue->lpVtbl->Signal(d12queue, local, 1);
    if (FAILED(hr)) {
        FailHr("ID3D12CommandQueue::Signal", "queue (D3D12)", "local fence value 1", (long)hr);
        goto done;
    }
    if (!PollD12Fence(local, 1)) {
        goto done;
    }
    printf("   CL signalled 3 and the D3D12 wait for 3 on the queue released it\n");

    /* 第二段：CL 建可导出的信号量，D3D12 打开它。属性表照一致性测试的导出用例：二值语义，可导出的
     * 句柄类型只有 0x2059，表的末项是 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR（0）。 */
    props[0] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_KHR;
    props[1] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[2] = (cl_semaphore_properties_khr)CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR;
    props[3] = (cl_semaphore_properties_khr)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR;
    props[4] = (cl_semaphore_properties_khr)CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR;
    props[5] = 0;
    expObj = sema.CreateSemaphore(ctx, props, &err);
    if (expObj == NULL || err != CL_SUCCESS) {
        FailStep("clCreateSemaphoreWithPropertiesKHR", "semaphore (exportable)", "binary export handle types { 0x2059 }",
                 err);
        goto done;
    }
    {
        cl_bool isExportable = CL_FALSE;

        err = sema.GetInfo(expObj, CL_SEMAPHORE_EXPORTABLE_KHR, sizeof isExportable, &isExportable, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clGetSemaphoreInfoKHR", "semaphore (exportable)", "CL_SEMAPHORE_EXPORTABLE_KHR", err);
            goto done;
        }
        if (!isExportable) {
            printf("   FAIL step=clGetSemaphoreInfoKHR object=semaphore (exportable) param=CL_SEMAPHORE_EXPORTABLE_KHR "
                   "err=0 (CL_FALSE although it was created with an export handle type)\n");
            goto done;
        }
    }
    err = sema.GetHandleForType(expObj, g_device, CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, sizeof expNt, &expNt, NULL);
    if (err != CL_SUCCESS || expNt == NULL) {
        printf("   FAIL step=clGetSemaphoreHandleForTypeKHR object=semaphore (exportable) "
               "param=CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR handle=0x%llx err=%d (%s)\n",
               (unsigned long long)(uintptr_t)expNt, (int)err, ClErrorName(err));
        goto done;
    }
    printf("   semaphore NT handle 0x%llx from the CL semaphore\n", (unsigned long long)(uintptr_t)expNt);
    /* 没有参考：微软文档只写 CreateSharedHandle 交出的句柄，D3DKMTShareObjects 交出的句柄能不能打开
     * 没有写，这一步的结果由开发板判定。 */
    hr = dev->lpVtbl->OpenSharedHandle(dev, expNt, &IID_ID3D12Fence, (void **)&opened);
    if (FAILED(hr) || opened == NULL) {
        FailHr("ID3D12Device::OpenSharedHandle", "fence (exported by OpenCL)", "IID_ID3D12Fence", (long)hr);
        goto done;
    }
    CloseHandle(expNt);
    expNt = NULL;
    printf("   D3D12 opened the fence exported by OpenCL %p\n", (void *)opened);

    /* 第二段第 1 步：D3D12 在 CPU 上发 1，CL 等 1。 */
    hr = opened->lpVtbl->Signal(opened, 1);
    if (FAILED(hr)) {
        FailHr("ID3D12Fence::Signal", "fence (opened)", "value 1 on the CPU", (long)hr);
        goto done;
    }
    if (!PollD12Fence(opened, 1)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 1;

        err = sema.WaitSemaphores(queue, 1, &expObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (exportable)", "payload 1", err);
        goto done;
    }
    printf("   D3D12 CPU signal 1 and the CL wait for 1 returned on the exported semaphore\n");

    /* 第二段第 2 步：CL 发 2；D3D12 在队列上等 2、发本地栅栏 2。 */
    {
        const cl_semaphore_payload_khr payload = 2;

        err = sema.SignalSemaphores(queue, 1, &expObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (exportable)", "payload 2", err);
        goto done;
    }
    if (!PollD12Fence(opened, 2)) {
        goto done;
    }
    hr = d12queue->lpVtbl->Wait(d12queue, opened, 2);
    if (FAILED(hr)) {
        FailHr("ID3D12CommandQueue::Wait", "queue (D3D12)", "opened fence value 2", (long)hr);
        goto done;
    }
    hr = d12queue->lpVtbl->Signal(d12queue, local, 2);
    if (FAILED(hr)) {
        FailHr("ID3D12CommandQueue::Signal", "queue (D3D12)", "local fence value 2", (long)hr);
        goto done;
    }
    if (!PollD12Fence(local, 2)) {
        goto done;
    }
    printf("   CL signalled 2 and the D3D12 wait for 2 on the opened fence released it\n");
    ok = 1;

done:
    if (semaObj != NULL) {
        sema.ReleaseSemaphore(semaObj);
    }
    if (expObj != NULL) {
        sema.ReleaseSemaphore(expObj);
    }
    if (opened != NULL) {
        opened->lpVtbl->Release(opened);
    }
    if (local != NULL) {
        local->lpVtbl->Release(local);
    }
    if (fenceA != NULL) {
        fenceA->lpVtbl->Release(fenceA);
    }
    if (d12queue != NULL) {
        d12queue->lpVtbl->Release(d12queue);
    }
    if (dev != NULL) {
        dev->lpVtbl->Release(dev);
    }
    if (fenceNt != NULL) {
        CloseHandle(fenceNt);
    }
    if (expNt != NULL) {
        CloseHandle(expNt);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* extsemaexp：CL 建可导出的二值信号量，D3D11 用 ID3D11Device5::OpenSharedFence 打开它，两个方向互发互等。
 * 判的是本驱动导出的 NT 句柄 D3D11 能不能打开：微软文档写这个入口收 ID3D11Fence::CreateSharedHandle 或
 * ID3D12Device::CreateSharedHandle 交出的句柄，D3DKMTShareObjects 交出的句柄能不能打开没有写，由开发板判定。
 *   1. CL 建带 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR = { 0x2059 } 的可导出二值信号量
 *      （CL_SEMAPHORE_EXPORTABLE_KHR 为 CL_TRUE），clGetSemaphoreHandleForTypeKHR 取 NT 句柄。
 *   2. OpenSharedFence 按 IID_ID3D11Fence 打开它；成功后关掉句柄，句柄归调用方。
 *   3. D3D11 在上下文上发 1、Flush、轮询到 1，再排 CL 等待（取值 1）并 clFinish。
 *   4. CL 发 2 并 clFinish；D3D11 在上下文上等 2、Flush、轮询到 2。
 * 两次都在对方到点之后才排等待，clFinish 与 D3D11 的等待都不会挂住。
 * 设备不报三项同步扩展、导出句柄类型表里没有 0x2059、取不到六个信号量入口、或 D3D11 设备、5 代设备、
 * 4 代上下文无法获得时记 SKIP 并写原因；信号量建成之后的失败记 FAIL：那几步失败就是缺陷。
 */
static int
RunExtsemaexp(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
              PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    SEMA_API sema;
    cl_semaphore_properties_khr props[6];
    cl_semaphore_khr expObj = NULL;   /* CL 建的可导出信号量 */
    ID3D11Fence *opened = NULL;       /* D3D11 打开的信号量栅栏 */
    HANDLE expNt = NULL;              /* 导出的句柄，打开之后关掉 */
    cl_int err = CL_SUCCESS;
    cl_int typeErr = CL_SUCCESS;
    HRESULT hr;
    int ok = 0;

    if (!HasExtension(g_devExt, "cl_khr_semaphore") || !HasExtension(g_devExt, "cl_khr_external_semaphore") ||
        !HasExtension(g_devExt, "cl_khr_external_semaphore_dx_fence")) {
        g_skipWhy = "the device does not report cl_khr_semaphore, cl_khr_external_semaphore and "
                    "cl_khr_external_semaphore_dx_fence";
        return TEST_SKIP;
    }
    /* 只查导出表：本项把 CL 建的信号量交给 D3D11 打开，不导入句柄。 */
    if (!HasHandleType(api, CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR,
                       "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR", CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR,
                       &typeErr)) {
        if (typeErr != CL_SUCCESS) {
            FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR", typeErr);
            return TEST_FAIL;
        }
        g_skipWhy = "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR has no "
                    "CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        return TEST_SKIP;
    }
    memset(&sema, 0, sizeof sema);
    sema.CreateSemaphore =
        (clCreateSemaphoreWithPropertiesKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clCreateSemaphoreWithPropertiesKHR");
    sema.SignalSemaphores =
        (clEnqueueSignalSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueSignalSemaphoresKHR");
    sema.WaitSemaphores =
        (clEnqueueWaitSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueWaitSemaphoresKHR");
    sema.ReleaseSemaphore =
        (clReleaseSemaphoreKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clReleaseSemaphoreKHR");
    sema.GetHandleForType =
        (clGetSemaphoreHandleForTypeKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clGetSemaphoreHandleForTypeKHR");
    sema.GetInfo = (clGetSemaphoreInfoKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clGetSemaphoreInfoKHR");
    if (sema.CreateSemaphore == NULL || sema.SignalSemaphores == NULL || sema.WaitSemaphores == NULL ||
        sema.ReleaseSemaphore == NULL || sema.GetHandleForType == NULL || sema.GetInfo == NULL) {
        printf("   WARN the semaphore entry points are not all resolvable: create=%d signal=%d wait=%d release=%d "
               "handle=%d info=%d\n", sema.CreateSemaphore != NULL, sema.SignalSemaphores != NULL,
               sema.WaitSemaphores != NULL, sema.ReleaseSemaphore != NULL, sema.GetHandleForType != NULL,
               sema.GetInfo != NULL);
        g_skipWhy = "one of the six semaphore entry points is not resolvable through the extension lookup";
        return TEST_SKIP;
    }
    if (g_d3d == NULL && !D3dCreate()) {
        g_skipWhy = "no usable D3D11 device on the CL device adapter (see the lines above)";
        return TEST_SKIP;
    }
    if (g_dev5 == NULL || g_ctx4 == NULL) {
        g_skipWhy = "ID3D11Device5 or ID3D11DeviceContext4 is unavailable";
        return TEST_SKIP;
    }

    /* 属性表照一致性测试的导出用例：二值语义，可导出的句柄类型只有 0x2059，表的末项是
     * CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR（0）。 */
    props[0] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_KHR;
    props[1] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[2] = (cl_semaphore_properties_khr)CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR;
    props[3] = (cl_semaphore_properties_khr)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR;
    props[4] = (cl_semaphore_properties_khr)CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR;
    props[5] = 0;
    expObj = sema.CreateSemaphore(ctx, props, &err);
    if (expObj == NULL || err != CL_SUCCESS) {
        FailStep("clCreateSemaphoreWithPropertiesKHR", "semaphore (exportable)", "binary export handle types { 0x2059 }",
                 err);
        goto done;
    }
    printf("   semaphore %p built with the export handle type 0x%04x\n", (void *)expObj,
           (unsigned)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR);
    {
        cl_bool isExportable = CL_FALSE;

        err = sema.GetInfo(expObj, CL_SEMAPHORE_EXPORTABLE_KHR, sizeof isExportable, &isExportable, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clGetSemaphoreInfoKHR", "semaphore (exportable)", "CL_SEMAPHORE_EXPORTABLE_KHR", err);
            goto done;
        }
        if (!isExportable) {
            printf("   FAIL step=clGetSemaphoreInfoKHR object=semaphore (exportable) param=CL_SEMAPHORE_EXPORTABLE_KHR "
                   "err=0 (CL_FALSE although it was created with an export handle type)\n");
            goto done;
        }
    }
    err = sema.GetHandleForType(expObj, g_device, CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, sizeof expNt, &expNt, NULL);
    if (err != CL_SUCCESS || expNt == NULL) {
        printf("   FAIL step=clGetSemaphoreHandleForTypeKHR object=semaphore (exportable) "
               "param=CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR handle=0x%llx err=%d (%s)\n",
               (unsigned long long)(uintptr_t)expNt, (int)err, ClErrorName(err));
        goto done;
    }
    printf("   semaphore NT handle 0x%llx from the CL semaphore\n", (unsigned long long)(uintptr_t)expNt);

    /* 没有参考：微软文档只写 CreateSharedHandle 交出的句柄，D3DKMTShareObjects 交出的句柄能不能打开
     * 没有写，这一步的结果由开发板判定。打不开记 FAIL 而不是 SKIP：信号量已经建成，打不开就是缺陷。 */
    hr = g_dev5->lpVtbl->OpenSharedFence(g_dev5, expNt, &IID_ID3D11Fence, (void **)&opened);
    if (FAILED(hr) || opened == NULL) {
        FailHr("ID3D11Device5::OpenSharedFence", "fence (exported by OpenCL)", "IID_ID3D11Fence", (long)hr);
        goto done;
    }
    CloseHandle(expNt);
    expNt = NULL;
    printf("   D3D11 opened the fence exported by OpenCL %p\n", (void *)opened);

    /* 第一步：D3D11 发 1、轮询到 1，再排 CL 等待（取值 1）。先让对方到点再排 CL 等待，clFinish 不会挂住。 */
    hr = g_ctx4->lpVtbl->Signal(g_ctx4, opened, 1);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Signal", "fence (opened)", "value 1", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(opened, 1)) {
        goto done;
    }
    {
        const cl_semaphore_payload_khr payload = 1;

        err = sema.WaitSemaphores(queue, 1, &expObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWaitSemaphoresKHR", "semaphore (exportable)", "payload 1", err);
        goto done;
    }
    printf("   D3D11 signalled 1 and the CL wait for 1 returned on the exported semaphore\n");

    /* 第二步：CL 发 2，D3D11 等 2 并轮询到 2。 */
    {
        const cl_semaphore_payload_khr payload = 2;

        err = sema.SignalSemaphores(queue, 1, &expObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (exportable)", "payload 2", err);
        goto done;
    }
    hr = g_ctx4->lpVtbl->Wait(g_ctx4, opened, 2);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Wait", "fence (opened)", "value 2", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->Flush(g_ctx);
    if (!PollFence(opened, 2)) {
        goto done;
    }
    printf("   CL signalled 2 and the D3D11 wait for 2 on the opened fence released it\n");
    ok = 1;

done:
    if (expObj != NULL) {
        sema.ReleaseSemaphore(expObj);
    }
    if (opened != NULL) {
        opened->lpVtbl->Release(opened);
    }
    if (expNt != NULL) {
        CloseHandle(expNt);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* ---- 第二部分：把 D3D11 的资源直接当 OpenCL 内存对象 ---------------------------------------------- */
/* 编第二部分的两个内核。失败时打印构建日志，回 NULL。 */
/* 映射测试共用的一段：阻塞映射 region（READ|WRITE），判返回的行距不小于 宽 x 4，按这个行距
 * 逐行与 want 比对，再把 next 逐行写进映射、取消映射并等队列做完。want 与 next 都是区域大小
 * 的紧排图像。任何一步不对都打一行 FAIL，返回 0。 */
static int
MapCompareWrite(const API *api, cl_command_queue queue, cl_mem img, const size_t origin[3], const size_t region[3],
                const unsigned char *want, const unsigned char *next, const char *what)
{
    const size_t rowBytes = region[0] * IMG_BPP;
    unsigned char *p;
    size_t rowPitch = 0;
    cl_int err = CL_SUCCESS;
    cl_int unmapErr;
    unsigned y;
    int ok;

    p = (unsigned char *)api->EnqueueMapImage(queue, img, CL_TRUE, CL_MAP_READ | CL_MAP_WRITE, origin, region,
                                              &rowPitch, NULL, 0, NULL, NULL, &err);
    if (p == NULL || err != CL_SUCCESS) {
        FailStep("clEnqueueMapImage", what, "CL_MAP_READ|CL_MAP_WRITE blocking", err);
        return 0;
    }
    printf("   clEnqueueMapImage origin=(%u,%u) region=%ux%u image_row_pitch=%llu\n", (unsigned)origin[0],
           (unsigned)origin[1], (unsigned)region[0], (unsigned)region[1], (unsigned long long)rowPitch);
    ok = (rowPitch >= rowBytes);
    if (!ok) {
        printf("   FAIL step=clEnqueueMapImage object=%s param=image_row_pitch=%llu err=0 (below width x 4 = %llu)\n",
               what, (unsigned long long)rowPitch, (unsigned long long)rowBytes);
    } else {
        ok = CompareRows(p, rowPitch, want, (unsigned)region[0], (unsigned)region[1], "mapped content");
        if (!ok) {
            printf("   FAIL step=compare object=%s param=mapped region err=0 (content mismatch)\n", what);
        }
        for (y = 0; y < region[1]; y++) {
            memcpy(p + (size_t)y * rowPitch, next + (size_t)y * rowBytes, rowBytes);
        }
    }
    unmapErr = api->EnqueueUnmapMemObject(queue, img, p, 0, NULL, NULL);
    if (unmapErr != CL_SUCCESS) {
        FailStep("clEnqueueUnmapMemObject", what, "mapped pointer", unmapErr);
        return 0;
    }
    err = api->Finish(queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", what, "after clEnqueueUnmapMemObject", err);
        return 0;
    }
    return ok;
}

/* 映射测试要用的四个入口。缺了写名字，返回 0。 */
static int
MapEntriesReady(const API *api)
{
    int ok = 1;

    if (api->EnqueueMapImage == NULL || api->EnqueueUnmapMemObject == NULL || api->EnqueueReadImage == NULL ||
        api->GetImageInfo == NULL || api->CreateImageWithProperties == NULL) {
        printf("   FAIL step=resolve object=entry point param=clEnqueueMapImage|clEnqueueUnmapMemObject|"
               "clEnqueueReadImage|clGetImageInfo|clCreateImageWithProperties err=0 (null entry)\n");
        ok = 0;
    }
    return ok;
}

/* imgmap：普通 OpenCL 图像的映射与读写，不经 D3D11，电脑上也能判。64x64 R8G8B8A8_UNORM 的
 * 图像按图样 A 建（CL_MEM_COPY_HOST_PTR），映射 x 在 [8, 24)、y 取全部的窄高子区域，比对
 * 区域内容等于 A，写入图样 B，取消映射；再用 clEnqueueReadImage 读回整张，区域内是 B、区域外
 * 仍是 A。区域的高 x 像素字节正好等于行距、宽更窄：映射拷贝若按高判"整行连续"，只会拷到
 * 前几整行，比对在这一步失败。 */
static int
RunImgMap(const API *api, cl_context ctx, cl_command_queue queue)
{
    const size_t origin[3] = {SUB_X, 0, 0};
    const size_t region[3] = {SUB_W, IMG_H, 1};
    const size_t full[3] = {IMG_W, IMG_H, 1};
    const size_t zero[3] = {0, 0, 0};
    cl_image_format fmt;
    cl_image_desc desc;
    cl_bool images = CL_FALSE;
    cl_mem img = NULL;
    unsigned char *a = NULL;
    unsigned char *subA = NULL;
    unsigned char *subB = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    const size_t subRow = (size_t)SUB_W * IMG_BPP;
    cl_int err = CL_SUCCESS;
    unsigned y;
    int ok = 0;

    err = api->GetDeviceInfo(g_device, CL_DEVICE_IMAGE_SUPPORT, sizeof images, &images, NULL);
    if (err != CL_SUCCESS || images == CL_FALSE) {
        g_skipWhy = "the device does not report CL_DEVICE_IMAGE_SUPPORT";
        return TEST_SKIP;
    }
    if (!MapEntriesReady(api)) {
        return TEST_FAIL;
    }
    a = (unsigned char *)malloc(TOTAL_BYTES);
    want = (unsigned char *)malloc(TOTAL_BYTES);
    got = (unsigned char *)malloc(TOTAL_BYTES);
    subA = (unsigned char *)malloc(subRow * IMG_H);
    subB = (unsigned char *)malloc(subRow * IMG_H);
    if (a == NULL || want == NULL || got == NULL || subA == NULL || subB == NULL) {
        printf("   FAIL step=malloc object=host patterns param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(3 * TOTAL_BYTES + 2 * subRow * IMG_H));
        goto done;
    }
    MapPatternFill(a, IMG_W, IMG_H, 0);
    MapPatternFill(subB, SUB_W, IMG_H, MAP_SEED_B);
    memcpy(want, a, TOTAL_BYTES);
    for (y = 0; y < IMG_H; y++) {
        memcpy(subA + (size_t)y * subRow, a + (size_t)y * ROW_PITCH + (size_t)SUB_X * IMG_BPP, subRow);
        memcpy(want + (size_t)y * ROW_PITCH + (size_t)SUB_X * IMG_BPP, subB + (size_t)y * subRow, subRow);
    }

    memset(&fmt, 0, sizeof fmt);
    fmt.image_channel_order = CL_RGBA;
    fmt.image_channel_data_type = CL_UNORM_INT8;
    memset(&desc, 0, sizeof desc);
    desc.image_type = CL_MEM_OBJECT_IMAGE2D;
    desc.image_width = IMG_W;
    desc.image_height = IMG_H;
    img = api->CreateImageWithProperties(ctx, NULL, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, &fmt, &desc, a, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateImageWithProperties", "image2d", "RGBA UNORM_INT8 64x64 READ_WRITE|COPY_HOST_PTR", err);
        goto done;
    }
    if (!MapCompareWrite(api, queue, img, origin, region, subA, subB, "image2d 64x64")) {
        goto done;
    }
    err = api->EnqueueReadImage(queue, img, CL_TRUE, zero, full, 0, 0, got, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReadImage", "image2d 64x64", "region=64x64 row_pitch=0 blocking", err);
        goto done;
    }
    ok = CompareBytes(got, want, "image readback");
    if (!ok) {
        printf("   FAIL step=compare object=image readback param=64x64 err=0 (content mismatch)\n");
    }

done:
    free(subB);
    free(subA);
    free(got);
    free(want);
    free(a);
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

static cl_program
BuildD3d11Program(const API *api, cl_context ctx, const char *what)
{
    const char *src = g_d3d11Source;
    cl_program program;
    char log[2048];
    cl_int err;

    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=1 source=embedded", err);
        return NULL;
    }
    err = api->BuildProgram(program, 1, &g_device, "", NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", what, "kernels=fillbuf,drawtex", err);
        log[0] = '\0';
        if (api->GetProgramBuildInfo(program, g_device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL) == CL_SUCCESS) {
            log[sizeof log - 1] = '\0';
            printf("   build log: %s\n", log);
        }
        api->ReleaseProgram(program);
        return NULL;
    }
    return program;
}

/* d3d11buf：带共享标志的 D3D11 缓冲经 clCreateFromD3D11BufferKHR 建对象。
 * 建成时：acquire、内核 fillbuf 写下图案、release，D3D11 拷到暂存缓冲读回比对。
 * 驱动回 CL_INVALID_D3D11_RESOURCE_KHR 时也记 PASS（行尾写 rejected）：本项目的 D3D 用户态驱动
 * 只给单 mip、单 array、无多重采样的二维纹理建共享分配，缓冲落在设备分配上，没有能导出的句柄。
 * D3D 侧共享缓冲运行时收不收，另由探针确认。回别的错误码记 FAIL。 */
static int
RunD3d11Buf(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    ID3D11Buffer *res = NULL;
    cl_mem mem = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    uint32_t *want = NULL;
    uint32_t *got = NULL;
    size_t global = BUF_ELEMS;
    size_t local = ADDONE_LOCAL;
    cl_int err = CL_SUCCESS;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    res = D3dCreateSharedBuffer();
    if (res == NULL) {
        g_skipWhy = "the D3D11 side could not create a buffer with a shared flag (see the lines above)";
        return TEST_SKIP;
    }
    mem = iapi.CreateFromBuffer(g_d3dctx, CL_MEM_READ_WRITE, res, &err);
    if (mem == NULL || err != CL_SUCCESS) {
        if (err == CL_INVALID_D3D11_RESOURCE_KHR) {
            printf("   clCreateFromD3D11BufferKHR err=%d (%s): this driver does not take D3D11 buffers, which is the "
                   "expected answer here\n", (int)err, ClErrorName(err));
            g_passNote = "rejected";
            ok = 1;
        } else {
            FailStep("clCreateFromD3D11BufferKHR", "buffer (D3D11, MiscFlags=SHARED_NTHANDLE)",
                     "ByteWidth=16384 flags=READ_WRITE", err);
        }
        goto done;
    }
    printf("   buffer from the D3D11 resource %p\n", (void *)mem);

    program = BuildD3d11Program(api, g_d3dctx, "program:d3d11buf");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "fillbuf", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:fillbuf", "name=fillbuf", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof mem, &mem);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:fillbuf", "index=0 buffer", err);
        goto done;
    }
    err = iapi.Acquire(g_d3dqueue, 1, &mem, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "buffer (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(g_d3dqueue, kernel, 1, NULL, &global, &local, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("kernel:fillbuf", "buffer (from D3D11)", "global=4096 local=64", err);
        goto done;
    }
    err = iapi.Release(g_d3dqueue, 1, &mem, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "buffer (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_d3dqueue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (D3D11)", "after kernel:fillbuf", err);
        goto done;
    }
    printf("   fillbuf: %llu elements on the device\n", (unsigned long long)BUF_ELEMS);

    want = (uint32_t *)malloc(TOTAL_BYTES);
    got = (uint32_t *)malloc(TOTAL_BYTES);
    if (want == NULL || got == NULL) {
        printf("   FAIL step=malloc object=host pattern and readback param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(2 * TOTAL_BYTES));
        goto done;
    }
    BufFill(want, BUF_ELEMS);
    if (!D3dReadbackBuffer(res, got, TOTAL_BYTES)) {
        goto done;
    }
    ok = CompareUint32(got, want, BUF_ELEMS, "D3D11 buffer readback");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 buffer readback param=16384 bytes err=0 (content mismatch)\n");
    }

done:
    free(got);
    free(want);
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (mem != NULL) {
        api->ReleaseMemObject(mem);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (res != NULL) {
        res->lpVtbl->Release(res);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 平台是不是本项目的 rusticl。d3d11ctxinfo 的跳过只在别的厂商的平台上生效：Rusticl 上
 * 设备不报扩展时仍按 CL_INVALID_VALUE 判。 */
static int
PlatformIsRusticl(const API *api)
{
    char name[64];

    name[0] = '\0';
    if (api->GetPlatformInfo(g_platform, CL_PLATFORM_NAME, sizeof name, name, NULL) != CL_SUCCESS) {
        return 0;
    }
    name[sizeof name - 1] = '\0';
    return strncmp(name, "rusticl", 7) == 0;
}

/* d3d11ctxinfo：cl_khr_d3d11_sharing 的两个上下文查询项跟着扩展走。ctx 是不带
 * CL_CONTEXT_D3D11_DEVICE_KHR 的普通上下文。
 *   - 设备报 cl_khr_d3d11_sharing：CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR 回 CL_SUCCESS，
 *     值为 CL_TRUE（本实现只收共享资源）。
 *   - 设备不报：CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR 按不认识的查询项回 CL_INVALID_VALUE。
 *   - CL_CONTEXT_D3D11_DEVICE_KHR 只是 clCreateContext 的属性名，不在 clGetContextInfo 的查询项
 *     表里（应用经 CL_CONTEXT_PROPERTIES 读回），本项目的 rusticl 按 CL_INVALID_VALUE 回。
 * 不报扩展时只在非 rusticl 平台跳过这一项：NVIDIA 的驱动在这条查询上崩溃，而不是回规范码。
 * 电脑上的 llvmpipe 档报扩展，设 d3d11=0 时仍按 CL_INVALID_VALUE 判。 */
static int
RunD3d11CtxInfo(const API *api, cl_context ctx)
{
    const int reported = HasExtension(g_devExt, "cl_khr_d3d11_sharing");
    const cl_int wantDevice = CL_INVALID_VALUE;
    cl_bool prefer = CL_FALSE;
    void *dev = NULL;
    cl_int err;

    printf("   the device %s cl_khr_d3d11_sharing\n", reported ? "reports" : "does not report");
    err = api->GetContextInfo(ctx, CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR, sizeof prefer, &prefer, NULL);
    if (reported) {
        if (err != CL_SUCCESS) {
            FailStep("clGetContextInfo", "context", "CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR", err);
            return TEST_FAIL;
        }
        if (prefer != CL_TRUE) {
            printf("   FAIL step=clGetContextInfo object=context param=CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR "
                   "err=0 (value %u, expected CL_TRUE)\n",
                   (unsigned)prefer);
            return TEST_FAIL;
        }
    } else if (err != CL_INVALID_VALUE) {
        FailStep("clGetContextInfo", "context", "CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR without the extension",
                 err);
        return TEST_FAIL;
    }
    printf("   CL_CONTEXT_D3D11_PREFER_SHARED_RESOURCES_KHR returned %s\n", ClErrorName(err));

    if (!reported && !PlatformIsRusticl(api)) {
        /* CL_CONTEXT_D3D11_DEVICE_KHR 只是 cl_khr_d3d11_sharing 的建上下文属性名。非 rusticl
         * 平台上设备不报这个扩展时，NVIDIA 的驱动（CUDA 13.3.80）在 clGetContextInfo 上对这一项
         * 崩溃，而不是回 CL_INVALID_VALUE，因此打一行说明、不判这一小步。本项目的 rusticl 不报
         * 扩展时（d3d11=0）仍按 CL_INVALID_VALUE 判。 */
        printf("   NOTE step=clGetContextInfo object=context param=CL_CONTEXT_D3D11_DEVICE_KHR "
               "(the platform is not rusticl, the device does not report cl_khr_d3d11_sharing and this driver "
               "crashes on the query; not judged)\n");
    } else {
        err = api->GetContextInfo(ctx, CL_CONTEXT_D3D11_DEVICE_KHR, sizeof dev, &dev, NULL);
        if (err != wantDevice) {
            FailStep("clGetContextInfo", "context (no D3D11 device)", "CL_CONTEXT_D3D11_DEVICE_KHR", err);
            return TEST_FAIL;
        }
        printf("   CL_CONTEXT_D3D11_DEVICE_KHR returned %s\n", ClErrorName(err));
    }
    return TEST_PASS;
}

/* d3d11tex：R8G8B8A8_UNORM 的二维纹理经 clCreateFromD3D11Texture2DKHR 建对象，内核 drawtex 用
 * write_imagef 按坐标写图案，D3D11 读回逐字节比对。图案与 extmem 的相同（PatternFill）：extmem
 * 那一路是先写它再由 addone 加 1，这里直接写它。建对象成功后做一项反向检查：ctx 是不带
 * CL_CONTEXT_D3D11_DEVICE_KHR 的普通上下文，对同一张纹理建对象要回 CL_INVALID_D3D11_RESOURCE_KHR
 * （规范把"上下文不是按建资源的那台 D3D11 设备建的"归到这个码），驱动在建对象的资源检查之前判这一点，
 * 纹理不会被二次导入。 */
static int
RunD3d11Tex(const API *api, cl_context ctx, HMODULE mod,
            PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex = NULL;
    cl_mem img = NULL;
    cl_mem imgNoCtx = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    size_t global[2];
    cl_int err = CL_SUCCESS;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (d3d11tex)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        return TEST_SKIP;
    }
    /* 子资源 0 = mip 0、数组层 0。纹理单 mip 单层，只有这一份。 */
    img = iapi.CreateFromTexture2D(g_d3dctx, CL_MEM_WRITE_ONLY, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (D3D11, MiscFlags=SHARED_NTHANDLE)",
                 "R8G8B8A8_UNORM 64x64 subresource=0 flags=WRITE_ONLY", err);
        goto done;
    }
    printf("   image2d from the D3D11 texture %p\n", (void *)img);

    /* clCreateFromD3D11Texture2DKHR 不收属性表，CL_MEM_PROPERTIES 要回空（大小 0），与其它不带
     * 属性表的建对象入口相同。驱动内部导入用的句柄属性表不能报给应用。 */
    {
        size_t propsSize = 1;

        err = api->GetMemObjectInfo(img, CL_MEM_PROPERTIES, 0, NULL, &propsSize);
        if (err != CL_SUCCESS) {
            FailStep("clGetMemObjectInfo", "image2d (from D3D11)", "CL_MEM_PROPERTIES size query", err);
            goto done;
        }
        if (propsSize != 0) {
            printf("   FAIL step=clGetMemObjectInfo object=image2d (from D3D11) param=CL_MEM_PROPERTIES "
                   "err=0 (param_value_size_ret=%zu, expected 0: the entry point takes no properties)\n",
                   propsSize);
            goto done;
        }
        printf("   CL_MEM_PROPERTIES of the D3D11 image is empty (param_value_size_ret=0)\n");
    }

    /* 反向检查：不带 D3D11 设备的上下文建对象要被拒。建成了对象、或回的不是
     * CL_INVALID_D3D11_RESOURCE_KHR，都记 FAIL。 */
    imgNoCtx = iapi.CreateFromTexture2D(ctx, CL_MEM_WRITE_ONLY, tex, 0, &err);
    if (imgNoCtx != NULL) {
        printf("   FAIL step=clCreateFromD3D11Texture2DKHR object=image2d (D3D11, MiscFlags=SHARED_NTHANDLE) "
               "param=context=no D3D11 device err=%d (%s) (the driver took a D3D11 texture in a context without a D3D11 device)\n",
               (int)err, ClErrorName(err));
        api->ReleaseMemObject(imgNoCtx);
        goto done;
    }
    if (err != CL_INVALID_D3D11_RESOURCE_KHR) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (D3D11, MiscFlags=SHARED_NTHANDLE)",
                 "context=no D3D11 device", err);
        goto done;
    }
    printf("   the create in a context without a D3D11 device was rejected with CL_INVALID_D3D11_RESOURCE_KHR\n");

    program = BuildD3d11Program(api, g_d3dctx, "program:d3d11tex");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "drawtex", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof img, &img);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
        goto done;
    }
    global[0] = IMG_W;
    global[1] = IMG_H;
    /* 反向检查：参数已经设好、对象还没 acquire，入队必须回 CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR。
     * 取得的判点在入队，设参数只绑定对象；这一条与下面的"先 acquire 后入队"配对。 */
    err = api->EnqueueNDRangeKernel(g_d3dqueue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR) {
        FailStep("clEnqueueNDRangeKernel", "kernel:drawtex", "global=64x64 before acquire", err);
        goto done;
    }
    printf("   the enqueue before acquire was rejected with CL_D3D11_RESOURCE_NOT_ACQUIRED_KHR\n");
    err = iapi.Acquire(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(g_d3dqueue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("kernel:drawtex", "image2d (from D3D11)", "global=64x64", err);
        goto done;
    }
    err = iapi.Release(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_d3dqueue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (D3D11)", "after kernel:drawtex", err);
        goto done;
    }
    printf("   drawtex: %ux%u texels on the device\n", (unsigned)IMG_W, (unsigned)IMG_H);

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    got = D3dReadbackTexture(tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareBytes(got, want, "D3D11 texture readback");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 texture readback param=64x64 R8G8B8A8_UNORM err=0 (content mismatch)\n");
    }

done:
    free(got);
    free(want);
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11map：映射 D3D11 共享纹理。纹理 60x40 R8G8B8A8_UNORM：宽不是 64 的倍数，紧排一行 240
 * 字节，建侧的行距按 256 字节对齐，设备上的行距大于 宽 x 4。D3D11 先用 UpdateSubresource
 * 写进图样 A。CL 建对象后先查 CL_IMAGE_ROW_PITCH，小于 240 记 FAIL 且不再映射：映射按这个
 * 行距分配主机缓冲，行距为 0 时驱动会写出分配。然后 acquire、整张映射（READ|WRITE），比对
 * 等于 A，写入图样 B，取消映射、release，D3D11 读回逐字节等于 B。 */
static int
RunD3d11Map(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    const size_t origin[3] = {0, 0, 0};
    const size_t region[3] = {MAP_W, MAP_H, 1};
    const size_t rowBytes = (size_t)MAP_W * IMG_BPP;
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex = NULL;
    cl_mem img = NULL;
    unsigned char *a = NULL;
    unsigned char *b = NULL;
    unsigned char *got = NULL;
    size_t infoPitch = 0;
    cl_int err = CL_SUCCESS;
    int acquired = 0;   /* acquire 成功、还没 release 时为 1：失败路径据此先 release 再放对象 */
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    if (!MapEntriesReady(api)) {
        return TEST_FAIL;
    }
    a = (unsigned char *)malloc(rowBytes * MAP_H);
    b = (unsigned char *)malloc(rowBytes * MAP_H);
    if (a == NULL || b == NULL) {
        printf("   FAIL step=malloc object=host patterns param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(2 * rowBytes * MAP_H));
        goto done;
    }
    MapPatternFill(a, MAP_W, MAP_H, 0);
    MapPatternFill(b, MAP_W, MAP_H, MAP_SEED_B);

    memset(&td, 0, sizeof td);
    td.Width = MAP_W;
    td.Height = MAP_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (d3d11map)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        free(b);
        free(a);
        return TEST_SKIP;
    }
    g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, a, (UINT)rowBytes, 0);
    if (!D3dWaitGpu()) {
        goto done;
    }

    img = iapi.CreateFromTexture2D(g_d3dctx, CL_MEM_READ_WRITE, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (D3D11, MiscFlags=SHARED_NTHANDLE)",
                 "R8G8B8A8_UNORM 60x40 subresource=0 flags=READ_WRITE", err);
        goto done;
    }
    err = api->GetImageInfo(img, CL_IMAGE_ROW_PITCH, sizeof infoPitch, &infoPitch, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetImageInfo", "image2d (from D3D11)", "CL_IMAGE_ROW_PITCH", err);
        goto done;
    }
    printf("   image2d from the D3D11 texture %p, CL_IMAGE_ROW_PITCH=%llu\n", (void *)img,
           (unsigned long long)infoPitch);
    if (infoPitch < rowBytes) {
        printf("   FAIL step=clGetImageInfo object=image2d (from D3D11) param=CL_IMAGE_ROW_PITCH=%llu err=0 "
               "(below width x 4 = %llu; the map is not attempted)\n",
               (unsigned long long)infoPitch, (unsigned long long)rowBytes);
        goto done;
    }

    err = iapi.Acquire(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (from D3D11)", "num_objects=1", err);
        goto done;
    }
    acquired = 1;
    if (!MapCompareWrite(api, g_d3dqueue, img, origin, region, a, b, "image2d (from D3D11) 60x40")) {
        goto done;
    }
    acquired = 0;
    err = iapi.Release(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_d3dqueue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (D3D11)", "after the unmap and release", err);
        goto done;
    }

    got = D3dReadbackTexture(tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareRows(got, rowBytes, b, MAP_W, MAP_H, "D3D11 texture readback");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 texture readback param=60x40 R8G8B8A8_UNORM err=0 (content mismatch)\n");
    }

done:
    /* 映射或比对失败时对象仍处于取得状态：先 release 并等队列做完，再放对象，
     * 不把取得状态留给 clReleaseMemObject。 */
    if (acquired) {
        err = iapi.Release(g_d3dqueue, 1, &img, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (from D3D11)", "num_objects=1 (failure path)", err);
        }
        api->Finish(g_d3dqueue);
    }
    free(got);
    free(b);
    free(a);
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 两张 64x64 的紧排图像里不一致的字节数，不打印逐处的差 */
static unsigned long long
CountDiffBytes(const unsigned char *got, const unsigned char *want)
{
    unsigned long long bad = 0;
    size_t i;

    for (i = 0; i < TOTAL_BYTES; i++) {
        if (got[i] != want[i]) {
            bad++;
        }
    }
    return bad;
}

/* release 之后 D3D11 读回不对时的判读（d3d11sync 与 d3d11shadow 共用）：先 clFinish 等 CL
 * 做完，D3D11 再读一次；再在 CL 一侧 acquire、clEnqueueReadImage 读同一个对象、release、
 * clFinish。两次读数合起来分开三种情形，各写一行 DIAG：
 *   - clFinish 之后 D3D11 读到 CL 写的内容：CL 的写是在第一次读回之后才落下的，release 排给
 *     D3D11 的等待没有挡住那次读回（release 一侧的顺序）；
 *   - D3D11 仍读不到、CL 读得到：两边看的不是同一份存储（导入或拷回没有把 CL 写的内容交给
 *     D3D11）；
 *   - 两边都读不到：CL 写之后 D3D11 在 acquire 之前排的命令（底色）又盖了一遍（acquire 一侧
 *     的顺序），或内核没有写。
 * 只写判读，不改测试结果：调用方已经判过 FAIL。 */
static void
D3d11ReadbackDiagnose(const API *api, const D3D11_API *iapi, cl_command_queue q, cl_mem img,
                      ID3D11Texture2D *tex, const unsigned char *want, const char *test)
{
    size_t origin[3] = {0, 0, 0};
    size_t region[3] = {IMG_W, IMG_H, 1};
    unsigned char *again = NULL;
    unsigned char *clview = NULL;
    unsigned long long d3dBad = 0;
    unsigned long long clBad = 0;
    int d3dRead = 0;
    int clRead = 0;
    cl_int err;

    err = api->Finish(q);
    if (err != CL_SUCCESS) {
        printf("   DIAG %s: clFinish before the second readback returned %d, no diagnosis\n", test, (int)err);
        return;
    }
    again = D3dReadbackTexture(tex);
    if (again != NULL) {
        d3dBad = CountDiffBytes(again, want);
        d3dRead = 1;
        printf("   DIAG %s: D3D11 readback after clFinish: %llu of %llu bytes differ\n", test, d3dBad,
               (unsigned long long)TOTAL_BYTES);
    }

    clview = (unsigned char *)malloc(TOTAL_BYTES);
    err = iapi->Acquire(q, 1, &img, 0, NULL, NULL);
    if (err == CL_SUCCESS && clview != NULL) {
        err = api->EnqueueReadImage(q, img, CL_TRUE, origin, region, ROW_PITCH, 0, clview, 0, NULL, NULL);
        if (err == CL_SUCCESS) {
            clBad = CountDiffBytes(clview, want);
            clRead = 1;
            printf("   DIAG %s: CL read of the same object after clFinish: %llu of %llu bytes differ\n", test,
                   clBad, (unsigned long long)TOTAL_BYTES);
        } else {
            printf("   DIAG %s: clEnqueueReadImage for the diagnosis returned %d\n", test, (int)err);
        }
        err = iapi->Release(q, 1, &img, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            printf("   DIAG %s: clEnqueueReleaseD3D11ObjectsKHR for the diagnosis returned %d\n", test, (int)err);
        }
        api->Finish(q);
    } else if (err != CL_SUCCESS) {
        printf("   DIAG %s: clEnqueueAcquireD3D11ObjectsKHR for the diagnosis returned %d\n", test, (int)err);
    }

    if (d3dRead && d3dBad == 0) {
        printf("   DIAG %s: verdict=release-order (the CL write landed after the first D3D11 readback: the "
               "D3D11 wait queued by release did not hold that readback back)\n",
               test);
    } else if (d3dRead && clRead && clBad == 0) {
        printf("   DIAG %s: verdict=storage (CL reads its write but D3D11 does not: the two sides do not see "
               "the same storage)\n",
               test);
    } else if (d3dRead && clRead) {
        printf("   DIAG %s: verdict=acquire-order (neither side sees the CL write: D3D11 work queued before "
               "acquire overwrote it, or the kernel did not write)\n",
               test);
    } else {
        printf("   DIAG %s: verdict=unknown (a diagnosis readback failed, see the lines above)\n", test);
    }
    free(again);
    free(clview);
}

/* d3d11sync 的看门狗：主线程在 D3D11 读回上卡住时，到时写出 FAIL 与 RESULT 行并结束进程，
 * 不让测试程序挂住。主线程读回完成后置事件，看门狗随即退出。 */
static HANDLE g_syncDoneEvent;

static DWORD WINAPI
D3d11SyncWatchdog(LPVOID arg)
{
    (void)arg;
    if (WaitForSingleObject(g_syncDoneEvent, SYNC_WATCHDOG_MS) == WAIT_OBJECT_0) {
        return 0;
    }
    printf("   FAIL step=D3D11 readback after release object=texture (d3d11sync) param=timeout=%u ms err=0 "
           "(the D3D11 readback did not return; the D3D11 wait on the shared fence point was never satisfied)\n",
           (unsigned)SYNC_WATCHDOG_MS);
    printf("TEST d3d11sync FAIL\n");
    printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail + 1, g_skip);
    fflush(stdout);
    ExitProcess(1);
    return 1;
}

/* d3d11sync：实现自己同步（上下文不带 CL_CONTEXT_INTEROP_USER_SYNC）时，release 返回后应用
 * 直接在 D3D11 上读这张纹理，不先调 clFlush 或 clFinish。规范要求 release 之后发出的 D3D11
 * 命令排在 CL 的写之后，读回必须是内核写的图案。
 *
 * 步骤：D3D11 建 64x64 R8G8B8A8_UNORM 共享纹理，清成底色（不 Flush，D3D11 一侧留着未提交的
 * 命令）；按 CL_CONTEXT_D3D11_DEVICE_KHR 建一个不带用户同步的上下文与队列；acquire、内核
 * drawtex 写图案、release，连做 SYNC_ROUNDS 轮；随即在本线程上 CopyResource 到暂存纹理并
 * Map，逐字节比对图案。除第一次外，每次 acquire 都紧跟上一次的 release：D3D11 一侧的 acquire
 * 信号可能先于 CL 队列工作线程排进 release 的信号，实现要保证 CL 的这次信号仍被系统收下。
 * 读回得到底色：D3D11 的等待没有在 release 返回前排进 D3D11。读回卡住超过 SYNC_WATCHDOG_MS：
 * CL 一侧的信号一直没有提交，看门狗写 FAIL 并结束进程。 */
static int
RunD3d11Sync(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static const float clearColor[4] = {0.0625f, 0.125f, 0.25f, 1.0f};
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    cl_context sctx = NULL;
    cl_command_queue squeue = NULL;
    cl_context_properties props[3];
    cl_mem img = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    HANDLE watchdog = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    size_t global[2];
    double t0;
    double tRel = 0.0;        /* 诊断：最后一次 release 返回的时刻 */
    double tBack = 0.0;       /* 诊断：D3D11 读回（CopyResource 加 Map）返回的时刻 */
    cl_event relEv = NULL;    /* 诊断：最后一轮 release 的事件，读回返回时查它的状态 */
    cl_int relStatus = 0;
    cl_int relStatusErr = CL_INVALID_EVENT;
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (d3d11sync)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        return TEST_SKIP;
    }
    hr = g_d3d->lpVtbl->CreateRenderTargetView(g_d3d, (ID3D11Resource *)tex, NULL, &rtv);
    if (FAILED(hr) || rtv == NULL) {
        FailHr("CreateRenderTargetView", "texture (d3d11sync)", "R8G8B8A8_UNORM 64x64", (long)hr);
        goto done;
    }

    /* 不带 CL_CONTEXT_INTEROP_USER_SYNC：同步由实现做 */
    props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
    props[1] = (cl_context_properties)g_d3d;
    props[2] = (cl_context_properties)0;
    sctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    if (sctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (d3d11sync)", "CL_CONTEXT_D3D11_DEVICE_KHR without INTEROP_USER_SYNC", err);
        goto done;
    }
    squeue = api->CreateCommandQueue(sctx, g_device, 0, &err);
    if (squeue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueue", "command queue (d3d11sync)", "properties=0", err);
        goto done;
    }
    img = iapi.CreateFromTexture2D(sctx, CL_MEM_WRITE_ONLY, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (d3d11sync)", "R8G8B8A8_UNORM 64x64 subresource=0 flags=WRITE_ONLY",
                 err);
        goto done;
    }
    program = BuildD3d11Program(api, sctx, "program:d3d11sync");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "drawtex", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof img, &img);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
        goto done;
    }

    /* D3D11 一侧的底色，故意不 Flush：acquire 要把 CL 的写排在它之后 */
    g_ctx->lpVtbl->ClearRenderTargetView(g_ctx, rtv, clearColor);

    global[0] = IMG_W;
    global[1] = IMG_H;
    for (int round = 0; round < SYNC_ROUNDS; round++) {
        char param[32];

        snprintf(param, sizeof param, "num_objects=1 round=%d", round);
        err = iapi.Acquire(squeue, 1, &img, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (d3d11sync)", param, err);
            goto done;
        }
        err = api->EnqueueNDRangeKernel(squeue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("kernel:drawtex", "image2d (d3d11sync)", "global=64x64", err);
            goto done;
        }
        /* 最后一轮要事件：只多一份引用，不改实现做的同步 */
        err = iapi.Release(squeue, 1, &img, 0, NULL, round == SYNC_ROUNDS - 1 ? &relEv : NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (d3d11sync)", param, err);
            goto done;
        }
    }
    tRel = NowMs();

    /* release 已返回：不调 clFlush 或 clFinish，直接在 D3D11 上读回 */
    g_syncDoneEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_syncDoneEvent != NULL) {
        watchdog = CreateThread(NULL, 0, D3d11SyncWatchdog, NULL, 0, NULL);
    }
    if (watchdog == NULL) {
        printf("   WARN the watchdog thread could not be started (error %lu); a hang will not be reported\n",
               (unsigned long)GetLastError());
    }
    t0 = NowMs();
    got = D3dReadbackTexture(tex);
    /* 诊断（只读）：读回返回的时刻与此刻最后一轮 release 的状态，先于其它调用取 */
    tBack = NowMs();
    if (relEv != NULL) {
        relStatusErr = api->GetEventInfo(relEv, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof relStatus, &relStatus, NULL);
    }
    if (g_syncDoneEvent != NULL) {
        SetEvent(g_syncDoneEvent);
    }
    if (watchdog != NULL) {
        WaitForSingleObject(watchdog, INFINITE);
        CloseHandle(watchdog);
    }
    if (got == NULL) {
        goto done;
    }
    printf("   D3D11 readback right after release returned in %.0f ms\n", tBack - t0);
    /* 与 rusticl 的 "release fence diag" 两行同一个时钟（QueryPerformanceCounter 换成毫秒） */
    printf("   timing d3d11sync: last release returned at t=%.3f ms, readback issued at t=%.3f ms, "
           "readback returned at t=%.3f ms, last release event %s then\n",
           tRel, t0, tBack, relStatusErr == CL_SUCCESS ? ClEventStatusName(relStatus) : "status unavailable");

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    ok = CompareBytes(got, want, "D3D11 texture readback right after release");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 texture readback param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch: the D3D11 readback was not ordered after the CL write)\n");
        /* 判读时序的那一半要拿驱动日志对：最后一个点的 "CL GPU signal queued at t=" 晚于这里的
         * 读回返回时刻，D3D11 的拷贝在 CL 排信号之前就做完了，是 D3D11 的 Wait 没挡住；早于它，
         * 是 CL 先排了信号、D3D11 读到的仍是旧内容（信号早于内核的写落地） */
        printf("   DIAG d3d11sync: timing: readback returned at t=%.3f ms with the last release event %s; compare it "
               "with the rusticl line 'release fence diag: point N: CL GPU signal queued at t=...' of the last point "
               "(a later signal means the D3D11 copy finished before CL queued its signal)\n",
               tBack, relStatusErr == CL_SUCCESS ? ClEventStatusName(relStatus) : "status unavailable");
        D3d11ReadbackDiagnose(api, &iapi, squeue, img, tex, want, "d3d11sync");
    }

done:
    if (squeue != NULL) {
        api->Finish(squeue);
    }
    if (relEv != NULL) {
        api->ReleaseEvent(relEv);
    }
    free(got);
    free(want);
    if (g_syncDoneEvent != NULL) {
        CloseHandle(g_syncDoneEvent);
        g_syncDoneEvent = NULL;
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (squeue != NULL) {
        api->ReleaseCommandQueue(squeue);
    }
    if (sctx != NULL) {
        api->ReleaseContext(sctx);
    }
    if (rtv != NULL) {
        rtv->lpVtbl->Release(rtv);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11sync2q 的看门狗：某一步卡住超过 SYNC_WATCHDOG_MS 时写出 FAIL（含卡住的那一步）与
 * RESULT 行并结束进程。主线程每走一步改 g_sync2qStep，做完置 g_syncDoneEvent。 */
static const char *volatile g_sync2qStep;

static DWORD WINAPI
D3d11Sync2qWatchdog(LPVOID arg)
{
    (void)arg;
    if (WaitForSingleObject(g_syncDoneEvent, SYNC_WATCHDOG_MS) == WAIT_OBJECT_0) {
        return 0;
    }
    printf("   FAIL step=%s object=command queue (d3d11sync2q) param=timeout=%u ms err=0 "
           "(the step did not return; one queue's release waited on the other queue)\n",
           g_sync2qStep != NULL ? g_sync2qStep : "(unknown)", (unsigned)SYNC_WATCHDOG_MS);
    printf("TEST d3d11sync2q FAIL\n");
    printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail + 1, g_skip);
    fflush(stdout);
    ExitProcess(1);
    return 1;
}

/* d3d11sync2q：同一个上下文（不带 CL_CONTEXT_INTEROP_USER_SYNC）的两个队列各自 release，
 * 两个队列之间不许有规范之外的依赖。
 *
 * 步骤：D3D11 建两张 64x64 R8G8B8A8_UNORM 共享纹理；按 CL_CONTEXT_D3D11_DEVICE_KHR 建上下文与
 * 队列 A、B，各导入一张。A、B 先各自 acquire（两个 acquire 都排在任何 release 之前：D3D11 在
 * release 之后的命令按规范要等那次 release，acquire 排在 A 的 release 之后就会等 A），各入队
 * drawtex；A 的 release 带一个尚未置位的用户事件作等待表，B 的 release 不带。随后 clFinish(B)
 * 必须返回：B 的工作与 A、与用户事件都无关。之后才置位用户事件、clFinish(A)，D3D11 读回两张
 * 纹理，都必须是图案。任一步卡住超过 SYNC_WATCHDOG_MS，看门狗写 FAIL 与卡住的那一步并结束
 * 进程。 */
static int
RunD3d11Sync2q(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex[2] = {NULL, NULL};
    cl_context sctx = NULL;
    cl_command_queue q[2] = {NULL, NULL};
    cl_context_properties props[3];
    cl_mem img[2] = {NULL, NULL};
    cl_program program = NULL;
    cl_kernel kernel[2] = {NULL, NULL};
    cl_event user = NULL;
    HANDLE watchdog = NULL;
    unsigned char *want = NULL;
    unsigned char *got[2] = {NULL, NULL};
    size_t global[2];
    cl_int err = CL_SUCCESS;
    int userSet = 0;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    for (int i = 0; i < 2; i++) {
        if (!D3dCreateTexture2D(&td, "texture (d3d11sync2q)", &tex[i])) {
            g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
            if (tex[0] != NULL) {
                tex[0]->lpVtbl->Release(tex[0]);
            }
            return TEST_SKIP;
        }
    }

    props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
    props[1] = (cl_context_properties)g_d3d;
    props[2] = (cl_context_properties)0;
    sctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    if (sctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (d3d11sync2q)", "CL_CONTEXT_D3D11_DEVICE_KHR without INTEROP_USER_SYNC", err);
        goto done;
    }
    program = BuildD3d11Program(api, sctx, "program:d3d11sync2q");
    if (program == NULL) {
        goto done;
    }
    for (int i = 0; i < 2; i++) {
        q[i] = api->CreateCommandQueue(sctx, g_device, 0, &err);
        if (q[i] == NULL || err != CL_SUCCESS) {
            FailStep("clCreateCommandQueue", "command queue (d3d11sync2q)", i == 0 ? "queue A" : "queue B", err);
            goto done;
        }
        img[i] = iapi.CreateFromTexture2D(sctx, CL_MEM_WRITE_ONLY, tex[i], 0, &err);
        if (img[i] == NULL || err != CL_SUCCESS) {
            FailStep("clCreateFromD3D11Texture2DKHR", "image2d (d3d11sync2q)", i == 0 ? "texture A" : "texture B", err);
            goto done;
        }
        kernel[i] = api->CreateKernel(program, "drawtex", &err);
        if (kernel[i] == NULL || err != CL_SUCCESS) {
            FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
            goto done;
        }
        err = api->SetKernelArg(kernel[i], 0, sizeof img[i], &img[i]);
        if (err != CL_SUCCESS) {
            FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
            goto done;
        }
    }
    user = api->CreateUserEvent(sctx, &err);
    if (user == NULL || err != CL_SUCCESS) {
        FailStep("clCreateUserEvent", "user event (d3d11sync2q)", "-", err);
        goto done;
    }

    /* 两个 acquire 都排在 release 之前 */
    global[0] = IMG_W;
    global[1] = IMG_H;
    for (int i = 0; i < 2; i++) {
        err = iapi.Acquire(q[i], 1, &img[i], 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (d3d11sync2q)", i == 0 ? "queue A" : "queue B", err);
            goto done;
        }
        err = api->EnqueueNDRangeKernel(q[i], kernel[i], 2, NULL, global, NULL, 0, NULL, NULL);
        if (err != CL_SUCCESS) {
            FailStep("kernel:drawtex", "image2d (d3d11sync2q)", i == 0 ? "queue A" : "queue B", err);
            goto done;
        }
    }
    /* A 的 release 等用户事件，先入队；B 的 release 随后入队 */
    err = iapi.Release(q[0], 1, &img[0], 1, &user, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (d3d11sync2q)", "queue A, wait list = user event", err);
        goto done;
    }
    err = iapi.Release(q[1], 1, &img[1], 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (d3d11sync2q)", "queue B", err);
        goto done;
    }

    g_syncDoneEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_syncDoneEvent != NULL) {
        watchdog = CreateThread(NULL, 0, D3d11Sync2qWatchdog, NULL, 0, NULL);
    }
    if (watchdog == NULL) {
        printf("   WARN the watchdog thread could not be started (error %lu); a hang will not be reported\n",
               (unsigned long)GetLastError());
    }

    g_sync2qStep = "clFinish(queue B) while queue A's release waits on a user event";
    err = api->Finish(q[1]);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "command queue (d3d11sync2q)", "queue B", err);
    }
    g_sync2qStep = "clFinish(queue A) after the user event is set";
    if (api->SetUserEventStatus(user, CL_COMPLETE) == CL_SUCCESS) {
        userSet = 1;
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(q[0]);
        if (err != CL_SUCCESS) {
            FailStep("clFinish", "command queue (d3d11sync2q)", "queue A", err);
        }
    }
    g_sync2qStep = "D3D11 readback of both textures";
    if (err == CL_SUCCESS) {
        got[0] = D3dReadbackTexture(tex[0]);
        got[1] = D3dReadbackTexture(tex[1]);
    }
    if (g_syncDoneEvent != NULL) {
        SetEvent(g_syncDoneEvent);
    }
    if (watchdog != NULL) {
        WaitForSingleObject(watchdog, INFINITE);
        CloseHandle(watchdog);
    }
    if (got[0] == NULL || got[1] == NULL) {
        goto done;
    }

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    ok = CompareBytes(got[0], want, "D3D11 readback of texture A") &
         CompareBytes(got[1], want, "D3D11 readback of texture B");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 texture readback param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch: a D3D11 readback was not ordered after its CL write)\n");
    }

done:
    if (user != NULL) {
        if (!userSet) {
            api->SetUserEventStatus(user, CL_COMPLETE);
        }
        api->ReleaseEvent(user);
    }
    for (int i = 0; i < 2; i++) {
        if (q[i] != NULL) {
            api->Finish(q[i]);
        }
    }
    free(got[0]);
    free(got[1]);
    free(want);
    if (g_syncDoneEvent != NULL) {
        CloseHandle(g_syncDoneEvent);
        g_syncDoneEvent = NULL;
    }
    for (int i = 0; i < 2; i++) {
        if (kernel[i] != NULL) {
            api->ReleaseKernel(kernel[i]);
        }
        if (img[i] != NULL) {
            api->ReleaseMemObject(img[i]);
        }
        if (q[i] != NULL) {
            api->ReleaseCommandQueue(q[i]);
        }
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (sctx != NULL) {
        api->ReleaseContext(sctx);
    }
    for (int i = 0; i < 2; i++) {
        if (tex[i] != NULL) {
            tex[i]->lpVtbl->Release(tex[i]);
        }
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11waitlist：拷贝式对象（D3D11 纹理不带共享标志，实现按 CPU 暂存的副本处理）上，单队列、不带
 * 用户同步，release 的等待表里放一个尚未置位的用户事件。
 *
 * 步骤：D3D11 建 64x64 R8G8B8A8_UNORM、MiscFlags = 0 的纹理并清成底色（不 Flush）；按
 * CL_CONTEXT_D3D11_DEVICE_KHR 建不带用户同步的上下文与一个队列，建对象；acquire、内核 drawtex 写
 * 图案、release 带一个尚未置位的用户事件；随即在 D3D11 上排 CopyResource(暂存 ← 纹理) 与一个事件
 * 查询并 Flush，WAITHOLD_EARLY_MS 之内查询不许完成（完成即 FAIL step=early，判读
 * verdict=wait-list-not-honoured：等待表还没满足就把内容拷回去了）。之后置位用户事件、clFinish，
 * D3D11 读回必须是图案。等待表是 release 的最后一个入队参数，拷贝式与零拷贝两条路都要照它定序，
 * 这一项只覆盖拷贝式（MiscFlags = 0）。 */
static int
RunD3d11WaitList(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static const float clearColor[4] = {0.0625f, 0.125f, 0.25f, 1.0f};
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    D3D11_TEXTURE2D_DESC sd;
    D3D11_QUERY_DESC qd;
    ID3D11Texture2D *tex = NULL;
    ID3D11Texture2D *stg = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    ID3D11Query *query = NULL;
    cl_context sctx = NULL;
    cl_command_queue squeue = NULL;
    cl_context_properties props[3];
    cl_mem img = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    cl_event user = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    size_t global[2];
    double t0;
    HRESULT hr;
    HRESULT early = E_FAIL;
    cl_int err = CL_SUCCESS;
    int userSet = 0;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = 0;
    if (!D3dCreateTexture2D(&td, "texture (d3d11waitlist)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture without a shared flag (see the lines above)";
        return TEST_SKIP;
    }
    hr = g_d3d->lpVtbl->CreateRenderTargetView(g_d3d, (ID3D11Resource *)tex, NULL, &rtv);
    if (FAILED(hr) || rtv == NULL) {
        FailHr("CreateRenderTargetView", "texture (d3d11waitlist)", "R8G8B8A8_UNORM 64x64 MiscFlags=0", (long)hr);
        goto done;
    }

    /* 不带 CL_CONTEXT_INTEROP_USER_SYNC：同步由实现做；MiscFlags = 0 使对象走拷贝式 */
    props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
    props[1] = (cl_context_properties)g_d3d;
    props[2] = (cl_context_properties)0;
    sctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    if (sctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (d3d11waitlist)", "CL_CONTEXT_D3D11_DEVICE_KHR without INTEROP_USER_SYNC", err);
        goto done;
    }
    squeue = api->CreateCommandQueue(sctx, g_device, 0, &err);
    if (squeue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueue", "command queue (d3d11waitlist)", "properties=0", err);
        goto done;
    }
    img = iapi.CreateFromTexture2D(sctx, CL_MEM_READ_WRITE, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (d3d11waitlist)",
                 "R8G8B8A8_UNORM 64x64 MiscFlags=0 subresource=0 flags=READ_WRITE", err);
        goto done;
    }
    program = BuildD3d11Program(api, sctx, "program:d3d11waitlist");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "drawtex", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof img, &img);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
        goto done;
    }
    user = api->CreateUserEvent(sctx, &err);
    if (user == NULL || err != CL_SUCCESS) {
        FailStep("clCreateUserEvent", "user event (d3d11waitlist)", "-", err);
        goto done;
    }

    /* 暂存纹理与查询在取用之前建好：release 排进去之后只剩不会失败的几步 */
    sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateTexture2D", "staging texture (d3d11waitlist)", "CPU_ACCESS_READ", (long)hr);
        goto done;
    }
    memset(&qd, 0, sizeof qd);
    qd.Query = D3D11_QUERY_EVENT;
    hr = g_d3d->lpVtbl->CreateQuery(g_d3d, &qd, &query);
    if (FAILED(hr) || query == NULL) {
        FailHr("CreateQuery", "event query (d3d11waitlist)", "D3D11_QUERY_EVENT", (long)hr);
        goto done;
    }

    /* D3D11 一侧的底色，故意不 Flush：acquire 的拷入要排在它之后 */
    g_ctx->lpVtbl->ClearRenderTargetView(g_ctx, rtv, clearColor);

    global[0] = IMG_W;
    global[1] = IMG_H;
    err = iapi.Acquire(squeue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (d3d11waitlist)", "num_objects=1", err);
        goto done;
    }
    err = api->EnqueueNDRangeKernel(squeue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("kernel:drawtex", "image2d (d3d11waitlist)", "global=64x64", err);
        goto done;
    }
    err = iapi.Release(squeue, 1, &img, 1, &user, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (d3d11waitlist)", "num_objects=1 wait list = user event", err);
        goto done;
    }

    /* 观察窗：等待表还没满足，D3D11 的拷贝不许完成。轮询不替被测代码冲刷（DONOTFLUSH），上面已 Flush 过。 */
    g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
    g_ctx->lpVtbl->End(g_ctx, (ID3D11Asynchronous *)query);
    g_ctx->lpVtbl->Flush(g_ctx);
    t0 = NowMs();
    while (NowMs() - t0 < (double)WAITHOLD_EARLY_MS) {
        early = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)query, NULL, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (early != S_FALSE) {
            break;
        }
        Sleep(5);
    }
    if (early == S_FALSE) {
        printf("   the D3D11 copy was still pending after %u ms while the release waited on the user event\n",
               (unsigned)WAITHOLD_EARLY_MS);
    } else if (early != S_OK) {
        /* 查询本身出错（设备丢失等）：不是"没挡住"，照写返回码 */
        FailHr("GetData", "event query (d3d11waitlist)", "while the release waited on the user event", (long)early);
    } else {
        printf("   FAIL step=early object=D3D11 CopyResource after the CL release param=wait list = user event "
               "err=0x%08lx (the copy finished %.1f ms after it was queued while the user event was still unset: "
               "the copy-style object did not wait for the wait list of the release)\n",
               (unsigned long)early, NowMs() - t0);
        printf("   DIAG d3d11waitlist: verdict=wait-list-not-honoured (the content was copied back before the wait "
               "list of the release was satisfied)\n");
    }

    /* 放行：不论上面结果都置位用户事件，CL 一侧不会停在这次 release 上 */
    if (api->SetUserEventStatus(user, CL_COMPLETE) == CL_SUCCESS) {
        userSet = 1;
    } else {
        printf("   FAIL step=clSetUserEventStatus object=user event (d3d11waitlist) param=CL_COMPLETE err=0\n");
    }
    if (api->Finish(squeue) != CL_SUCCESS) {
        printf("   FAIL step=clFinish object=command queue (d3d11waitlist) param=after the user event was set err=0\n");
    }

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    PatternFill(want);
    got = D3dReadbackTexture(tex);
    if (got == NULL) {
        goto done;
    }
    ok = CompareBytes(got, want, "D3D11 texture readback after the user event was set");
    if (!ok) {
        printf("   FAIL step=compare object=D3D11 texture readback param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch: the copy-style object did not take the CL write back after the wait list was "
               "satisfied)\n");
        D3d11ReadbackDiagnose(api, &iapi, squeue, img, tex, want, "d3d11waitlist");
    }

done:
    if (user != NULL && !userSet) {
        api->SetUserEventStatus(user, CL_COMPLETE);
    }
    if (user != NULL) {
        api->ReleaseEvent(user);
    }
    free(got);
    free(want);
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (squeue != NULL) {
        api->ReleaseCommandQueue(squeue);
    }
    if (sctx != NULL) {
        api->ReleaseContext(sctx);
    }
    if (query != NULL) {
        query->lpVtbl->Release(query);
    }
    if (stg != NULL) {
        stg->lpVtbl->Release(stg);
    }
    if (rtv != NULL) {
        rtv->lpVtbl->Release(rtv);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11shadow：GPU 影子路线的检查项。零拷贝打不开的二维纹理缺省走 GPU 影子（D3D11 一侧建一张
 * NT 共享的影子纹理，CL 按 NT 句柄导入，acquire 与 release 时在 D3D11 的 GPU 上拷；环境变量
 * RUSTICL_D3D11_GPU_SHADOW=0 时可退回 CPU 暂存）。本项在建对象的那一次调用前后显式置为 1（之后
 * 恢复原值），确保不受外层环境变量影响。
 *
 * 步骤：D3D11 建 64x64 R8G8B8A8_UNORM、MiscFlags = 0 的纹理，UpdateSubresource 写图样 A（不
 * Flush）；按 CL_CONTEXT_D3D11_DEVICE_KHR 建不带用户同步的上下文与队列，建对象；acquire 之后
 * clEnqueueReadImage 读整张，应是 A（拷入）；内核 drawtex 写图案、release，随即在 D3D11 上读回，
 * 应是图案（拷回）。拷回不对时写 DIAG 判读（D3d11ReadbackDiagnose）。走了哪条路看 rusticl 的
 * 选路行（route = gpu shadow 或退回 cpu staging 的原因）。 */
#define GPU_SHADOW_ENV_NAME "RUSTICL_D3D11_GPU_SHADOW"

static int
RunD3d11Shadow(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex = NULL;
    cl_context sctx = NULL;
    cl_command_queue squeue = NULL;
    cl_context_properties props[3];
    cl_mem img = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    unsigned char *patA = NULL;
    unsigned char *want = NULL;
    unsigned char *got = NULL;
    char saved[64];
    DWORD savedLen;
    size_t origin[3] = {0, 0, 0};
    size_t region[3] = {IMG_W, IMG_H, 1};
    size_t global[2];
    cl_int err = CL_SUCCESS;
    int copyIn = 0;
    int copyOut = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    patA = (unsigned char *)malloc(TOTAL_BYTES);
    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (patA == NULL || want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    MapPatternFill(patA, IMG_W, IMG_H, 17u);
    PatternFill(want);

    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = 0;
    if (!D3dCreateTexture2D(&td, "texture (d3d11shadow)", &tex)) {
        goto done;
    }
    /* D3D11 一侧的图样 A，故意不 Flush：acquire 的拷入要排在它之后 */
    g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, patA, ROW_PITCH, 0);

    props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
    props[1] = (cl_context_properties)g_d3d;
    props[2] = (cl_context_properties)0;
    sctx = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    if (sctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context (d3d11shadow)", "CL_CONTEXT_D3D11_DEVICE_KHR without INTEROP_USER_SYNC", err);
        goto done;
    }
    squeue = api->CreateCommandQueue(sctx, g_device, 0, &err);
    if (squeue == NULL || err != CL_SUCCESS) {
        FailStep("clCreateCommandQueue", "command queue (d3d11shadow)", "properties=0", err);
        goto done;
    }

    /* 只在这一次建对象时打开 GPU 影子，之后恢复建对象之前的值（那时没设就删掉） */
    savedLen = GetEnvironmentVariableA(GPU_SHADOW_ENV_NAME, saved, (DWORD)sizeof saved);
    SetEnvironmentVariableA(GPU_SHADOW_ENV_NAME, "1");
    img = iapi.CreateFromTexture2D(sctx, CL_MEM_READ_WRITE, tex, 0, &err);
    SetEnvironmentVariableA(GPU_SHADOW_ENV_NAME, (savedLen > 0 && savedLen < sizeof saved) ? saved : NULL);
    if (img == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (d3d11shadow)",
                 "R8G8B8A8_UNORM 64x64 MiscFlags=0 subresource=0 RUSTICL_D3D11_GPU_SHADOW=1", err);
        goto done;
    }
    program = BuildD3d11Program(api, sctx, "program:d3d11shadow");
    if (program == NULL) {
        goto done;
    }
    kernel = api->CreateKernel(program, "drawtex", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:drawtex", "name=drawtex", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof img, &img);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:drawtex", "index=0 image", err);
        goto done;
    }

    err = iapi.Acquire(squeue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d (d3d11shadow)", "num_objects=1", err);
        goto done;
    }
    got = (unsigned char *)malloc(TOTAL_BYTES);
    if (got == NULL) {
        printf("   FAIL step=malloc object=readback buffer param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        goto done;
    }
    err = api->EnqueueReadImage(squeue, img, CL_TRUE, origin, region, ROW_PITCH, 0, got, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReadImage", "image2d (d3d11shadow)", "after acquire, region=64x64 blocking", err);
        goto done;
    }
    copyIn = CompareBytes(got, patA, "CL read after acquire (copy-in)");
    free(got);
    got = NULL;

    global[0] = IMG_W;
    global[1] = IMG_H;
    err = api->EnqueueNDRangeKernel(squeue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("kernel:drawtex", "image2d (d3d11shadow)", "global=64x64", err);
        goto done;
    }
    err = iapi.Release(squeue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d (d3d11shadow)", "num_objects=1", err);
        goto done;
    }

    /* release 已返回：不调 clFlush 或 clFinish，直接在 D3D11 上读回 */
    got = D3dReadbackTexture(tex);
    if (got == NULL) {
        goto done;
    }
    copyOut = CompareBytes(got, want, "D3D11 readback right after release (copy-out)");
    if (!copyIn) {
        printf("   FAIL step=compare object=CL read after acquire param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch: the copy into the GPU shadow did not reach CL before its read)\n");
    }
    if (!copyOut) {
        printf("   FAIL step=compare object=D3D11 texture readback param=64x64 R8G8B8A8_UNORM err=0 "
               "(content mismatch: the CL write did not come back to the D3D11 texture)\n");
        D3d11ReadbackDiagnose(api, &iapi, squeue, img, tex, want, "d3d11shadow");
    }

done:
    if (squeue != NULL) {
        api->Finish(squeue);
    }
    free(got);
    free(want);
    free(patA);
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    if (squeue != NULL) {
        api->ReleaseCommandQueue(squeue);
    }
    if (sctx != NULL) {
        api->ReleaseContext(sctx);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    return (copyIn && copyOut) ? TEST_PASS : TEST_FAIL;
}

/* d3d11waithold（取证项，开发板切片只记录、不判）：D3D11 立即上下文上 Wait(共享栅栏, 1) 之后排的
 * CopyResource 是否真等到 CL 一侧把栅栏推到 1。d3d11sync 读回不对、判读为 release-order 时有两种
 * 成因：D3D11 的 Wait 没挡住它之后的拷贝，或 Wait 挡得住、CL 一侧栅栏的点早于内核的写落地。本项
 * 不靠时序，单独测前一种：
 *   1. 建 64x64 R8G8B8A8_UNORM 共享纹理（标志同 d3d11sync，0x800 不收时退 0x802），UpdateSubresource
 *      写图样，Flush；建暂存纹理与事件查询；
 *   2. 建可共享的 D3D11 栅栏、取 NT 句柄，按 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 导入成 CL 信号量；
 *   3. 立即上下文 Wait(栅栏, 1)，CopyResource(暂存 ← 共享纹理)、End(事件查询)、Flush，与 d3d11sync
 *      的读回同一条拷贝路；
 *   4. 观察 WAITHOLD_EARLY_MS 毫秒，查询完成即 FAIL step=early：Wait 没挡住拷贝；
 *   5. 不论第 4 步结果，CL 在同一队列上把栅栏信号到 1、clFlush（放行 D3D11）；查询要在 FENCE_WAIT_MS
 *      内完成，Map 读回暂存纹理要是图样。
 * 设备不报三项信号量扩展、导入类型表没有 0x2059、入口取不到、D3D11 一侧建不出共享纹理或共享栅栏时
 * 记 SKIP。排在 D3D11 一组的最后：CL 信号失败时 D3D11 一侧停在这次 Wait 上，不影响前面各项。 */
static int
RunD3d11WaitHold(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
                 PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    SEMA_API sema;
    D3D11_TEXTURE2D_DESC td;
    D3D11_TEXTURE2D_DESC sd;
    D3D11_QUERY_DESC qd;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *tex = NULL;
    ID3D11Texture2D *stg = NULL;
    ID3D11Query *query = NULL;
    ID3D11Fence *fence = NULL;
    HANDLE nt = NULL;
    cl_semaphore_khr semaObj = NULL;
    unsigned char *want = NULL;
    unsigned long long badRows = 0;
    double t0;
    double tSig;
    cl_int err = CL_SUCCESS;
    cl_int typeErr = CL_SUCCESS;
    HRESULT hr;
    HRESULT early = S_FALSE;
    int held = 0;
    int content = 0;
    int skip = 0;
    unsigned y;

    if (!HasExtension(g_devExt, "cl_khr_semaphore") || !HasExtension(g_devExt, "cl_khr_external_semaphore") ||
        !HasExtension(g_devExt, "cl_khr_external_semaphore_dx_fence")) {
        g_skipWhy = "the device does not report cl_khr_semaphore, cl_khr_external_semaphore and "
                    "cl_khr_external_semaphore_dx_fence";
        return TEST_SKIP;
    }
    if (!HasHandleType(api, CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR,
                       "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR,
                       &typeErr)) {
        if (typeErr != CL_SUCCESS) {
            FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", typeErr);
            return TEST_FAIL;
        }
        g_skipWhy = "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR has no CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059)";
        return TEST_SKIP;
    }
    memset(&sema, 0, sizeof sema);
    sema.CreateSemaphore =
        (clCreateSemaphoreWithPropertiesKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clCreateSemaphoreWithPropertiesKHR");
    sema.SignalSemaphores =
        (clEnqueueSignalSemaphoresKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clEnqueueSignalSemaphoresKHR");
    sema.ReleaseSemaphore =
        (clReleaseSemaphoreKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform, "clReleaseSemaphoreKHR");
    if (sema.CreateSemaphore == NULL || sema.SignalSemaphores == NULL || sema.ReleaseSemaphore == NULL) {
        g_skipWhy = "the semaphore entry points are not resolvable through the extension lookup";
        return TEST_SKIP;
    }
    if (g_d3d == NULL && !D3dCreate()) {
        g_skipWhy = "no usable D3D11 device on the CL device adapter (see the lines above)";
        return TEST_SKIP;
    }
    if (g_dev5 == NULL || g_ctx4 == NULL) {
        g_skipWhy = "ID3D11Device5 or ID3D11DeviceContext4 is unavailable";
        return TEST_SKIP;
    }

    want = (unsigned char *)malloc(TOTAL_BYTES);
    if (want == NULL) {
        printf("   FAIL step=malloc object=host pattern param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)TOTAL_BYTES);
        return TEST_FAIL;
    }
    PatternFill(want);

    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (d3d11waithold)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        skip = 1;
        goto done;
    }
    g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, want, ROW_PITCH, 0);
    g_ctx->lpVtbl->Flush(g_ctx);

    /* 暂存纹理与查询在 Wait 之前建好：Wait 排进去之后只剩不会失败的几步，CL 信号前不会中途退出 */
    sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
    if (FAILED(hr) || stg == NULL) {
        FailHr("CreateTexture2D", "staging texture (d3d11waithold)", "CPU_ACCESS_READ", (long)hr);
        goto done;
    }
    memset(&qd, 0, sizeof qd);
    qd.Query = D3D11_QUERY_EVENT;
    hr = g_d3d->lpVtbl->CreateQuery(g_d3d, &qd, &query);
    if (FAILED(hr) || query == NULL) {
        FailHr("CreateQuery", "event query (d3d11waithold)", "D3D11_QUERY_EVENT", (long)hr);
        goto done;
    }

    hr = g_dev5->lpVtbl->CreateFence(g_dev5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&fence);
    if (FAILED(hr) || fence == NULL) {
        printf("   WARN ID3D11Device5::CreateFence (D3D11_FENCE_FLAG_SHARED) hr=0x%08lx\n", (unsigned long)hr);
        fence = NULL;
        g_skipWhy = "the shared D3D11 fence could not be created (ID3D11Device5::CreateFence)";
        skip = 1;
        goto done;
    }
    hr = fence->lpVtbl->CreateSharedHandle(fence, NULL, GENERIC_ALL, NULL, &nt);
    if (FAILED(hr) || nt == NULL) {
        printf("   WARN ID3D11Fence::CreateSharedHandle hr=0x%08lx\n", (unsigned long)hr);
        nt = NULL;
        g_skipWhy = "the D3D11 fence could not be shared (ID3D11Fence::CreateSharedHandle)";
        skip = 1;
        goto done;
    }
    semaObj = CreateImportedFenceSemaphore(&sema, ctx, nt, "semaphore (d3d11waithold)");
    if (semaObj == NULL) {
        goto done;
    }

    hr = g_ctx4->lpVtbl->Wait(g_ctx4, fence, 1);
    if (FAILED(hr)) {
        FailHr("ID3D11DeviceContext4::Wait", "fence (d3d11waithold)", "value 1", (long)hr);
        goto done;
    }
    g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
    g_ctx->lpVtbl->End(g_ctx, (ID3D11Asynchronous *)query);
    g_ctx->lpVtbl->Flush(g_ctx);

    /* 观察窗：轮询不替被测代码冲刷（DONOTFLUSH），上面已 Flush 过 */
    t0 = NowMs();
    while (NowMs() - t0 < (double)WAITHOLD_EARLY_MS) {
        early = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)query, NULL, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (early != S_FALSE) {
            break;
        }
        Sleep(5);
    }
    held = (early == S_FALSE);
    if (held) {
        printf("   the copy after Wait(fence, 1) was still pending after %u ms (fence value %llu)\n",
               (unsigned)WAITHOLD_EARLY_MS, (unsigned long long)fence->lpVtbl->GetCompletedValue(fence));
    } else if (early != S_OK) {
        /* 查询本身出错（设备丢失等）：不是"没挡住"，照写返回码 */
        FailHr("GetData", "event query (d3d11waithold)", "before the CL signal", (long)early);
    } else {
        printf("   FAIL step=early object=D3D11 CopyResource after ID3D11DeviceContext4::Wait param=fence point 1 "
               "err=0x%08lx (the event query after the copy finished %.1f ms after the Wait while the fence was at "
               "%llu: the D3D11 Wait did not hold the copy back)\n",
               (unsigned long)early, NowMs() - t0, (unsigned long long)fence->lpVtbl->GetCompletedValue(fence));
        printf("   DIAG d3d11waithold: verdict=wait-not-held (D3D11 work queued after a Wait on a fence below its point "
               "ran anyway)\n");
    }

    /* 放行：不论上面结果都让 CL 把栅栏推到 1，D3D11 一侧不会停在这次 Wait 上 */
    {
        const cl_semaphore_payload_khr payload = 1;

        err = sema.SignalSemaphores(queue, 1, &semaObj, &payload, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Flush(queue);
    }
    tSig = NowMs();
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueSignalSemaphoresKHR", "semaphore (d3d11waithold)", "payload 1, then clFlush", err);
        held = 0;
        goto done;
    }
    for (;;) {
        hr = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)query, NULL, 0, 0);
        if (hr == S_OK) {
            break;
        }
        if (hr != S_FALSE) {
            FailHr("GetData", "event query (d3d11waithold)", "after the CL signal", (long)hr);
            held = 0;
            goto done;
        }
        if (NowMs() - tSig > (double)FENCE_WAIT_MS) {
            printf("   FAIL step=GetData object=event query (d3d11waithold) param=after the CL signal err=0 "
                   "(the copy did not finish within %u ms after CL signalled 1; fence value %llu)\n",
                   (unsigned)FENCE_WAIT_MS, (unsigned long long)fence->lpVtbl->GetCompletedValue(fence));
            held = 0;
            goto done;
        }
        Sleep(1);
    }
    printf("   CL signalled 1 and the copy finished %.1f ms later\n", NowMs() - tSig);

    memset(&m, 0, sizeof m);
    hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(hr) || m.pData == NULL) {
        FailHr("Map", "staging texture (d3d11waithold)", "D3D11_MAP_READ", (long)hr);
        goto done;
    }
    for (y = 0; y < IMG_H; y++) {
        if (memcmp((const unsigned char *)m.pData + (size_t)y * m.RowPitch, want + (size_t)y * ROW_PITCH,
                   ROW_PITCH) != 0) {
            badRows++;
        }
    }
    g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
    content = (badRows == 0);
    if (!content) {
        printf("   FAIL step=compare object=staging texture (d3d11waithold) param=64x64 R8G8B8A8_UNORM err=0 "
               "(%llu of %u rows differ from the pattern written before the Wait)\n",
               badRows, (unsigned)IMG_H);
    }

done:
    if (semaObj != NULL) {
        /* 信号已入队时先等它做完，再放信号量 */
        api->Finish(queue);
        sema.ReleaseSemaphore(semaObj);
    }
    if (nt != NULL) {
        CloseHandle(nt);
    }
    if (fence != NULL) {
        fence->lpVtbl->Release(fence);
    }
    if (query != NULL) {
        query->lpVtbl->Release(query);
    }
    if (stg != NULL) {
        stg->lpVtbl->Release(stg);
    }
    if (tex != NULL) {
        tex->lpVtbl->Release(tex);
    }
    free(want);
    if (skip) {
        return TEST_SKIP;
    }
    return (held && content) ? TEST_PASS : TEST_FAIL;
}

/* 建对象的两种期望，定义在 d3d11noshare 之后（d3d11subres、d3d11xdev、d3d11fmt 也用） */
static int ExpectCreateReject(const API *api, const D3D11_API *iapi, cl_context ctx, ID3D11Texture2D *tex, UINT sub,
                              cl_int want, const char *object, const char *why);
static int ExpectCreateAccept(const API *api, const D3D11_API *iapi, cl_context ctx, ID3D11Texture2D *tex, UINT sub,
                              size_t wantW, size_t wantH, const char *object, const char *why);

/* d3d11noshare：不带任何共享标志的二维纹理，clCreateFromD3D11Texture2DKHR 必须建成对象：规范的错误表里
 * 没有"资源不带共享标志"这一条，cl_khr_d3d10_sharing 的 Issue 1 明文要求带不带 MISC_SHARED 都要支持
 * [参考: ext-src/opencl-docs/api/opencl_runtime_layer.asciidoc:1959-1963；
 * ext-src/opencl-docs/api/cl_khr_d3d10_sharing.asciidoc:91-99]，实现另建一份 CL 能用的存储、在 acquire 与
 * release 时拷贝（缺省走 NT 共享的 GPU 影子纹理，不支持的格式或设 RUSTICL_D3D11_GPU_SHADOW=0 时经 STAGING 在 CPU 上拷）。图像的宽高要是 64x64。另建一张 D3D11_USAGE_IMMUTABLE 的纹理，期望
 * CL_INVALID_D3D11_RESOURCE_KHR：这是规范允许拒绝的一条。回别的结果都记 FAIL，并写出实际结果。 */
static int
RunD3d11Noshare(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static uint32_t immutableInit[IMG_W * IMG_H];
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init;
    ID3D11Texture2D *tex = NULL;
    HRESULT hr;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = 0;
    if (!D3dCreateTexture2D(&td, "texture (d3d11noshare)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture without shared flags (see the lines above)";
        return TEST_SKIP;
    }
    ok = ExpectCreateAccept(api, &iapi, g_d3dctx, tex, 0, IMG_W, IMG_H, "image2d (D3D11, MiscFlags=0)",
                            "the spec takes resources without a shared flag");
    tex->lpVtbl->Release(tex);
    tex = NULL;

    /* IMMUTABLE 要带初值才建得出 */
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&init, 0, sizeof init);
    init.pSysMem = immutableInit;
    init.SysMemPitch = ROW_PITCH;
    hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, &init, &tex);
    if (FAILED(hr) || tex == NULL) {
        FailHr("CreateTexture2D", "texture (d3d11noshare, IMMUTABLE)", "DXGI format 28 64x64 MiscFlags=0", (long)hr);
        return TEST_FAIL;
    }
    ok = ExpectCreateReject(api, &iapi, g_d3dctx, tex, 0, CL_INVALID_D3D11_RESOURCE_KHR,
                            "image2d (D3D11, IMMUTABLE)", "the spec rejects D3D11_USAGE_IMMUTABLE resources") && ok;
    tex->lpVtbl->Release(tex);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 建对象必须被拒、且回 want。建成了对象、或回的不是 want，都记 FAIL，写出实际结果与期望。 */
static int
ExpectCreateReject(const API *api, const D3D11_API *iapi, cl_context ctx, ID3D11Texture2D *tex, UINT sub, cl_int want,
                   const char *object, const char *why)
{
    cl_int err = CL_SUCCESS;
    cl_mem img = iapi->CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, tex, sub, &err);

    if (img != NULL) {
        printf("   FAIL step=clCreateFromD3D11Texture2DKHR object=%s param=subresource=%u err=%d (%s) "
               "(the driver created an object; expected %s: %s)\n",
               object, (unsigned)sub, (int)err, ClErrorName(err), ClErrorName(want), why);
        api->ReleaseMemObject(img);
        return 0;
    }
    if (err != want) {
        printf("   FAIL step=clCreateFromD3D11Texture2DKHR object=%s param=subresource=%u err=%d (%s) (expected %s: %s)\n",
               object, (unsigned)sub, (int)err, ClErrorName(err), ClErrorName(want), why);
        return 0;
    }
    printf("   %s subresource=%u was rejected with %s\n", object, (unsigned)sub, ClErrorName(want));
    return 1;
}

/* 建对象必须成功，图像的宽高是 wantW x wantH（子资源的大小）。建不成、或宽高不对，都记 FAIL，写出实际结果。 */
static int
ExpectCreateAccept(const API *api, const D3D11_API *iapi, cl_context ctx, ID3D11Texture2D *tex, UINT sub, size_t wantW,
                   size_t wantH, const char *object, const char *why)
{
    cl_int err = CL_SUCCESS;
    size_t w = 0;
    size_t h = 0;
    int ok = 1;
    cl_mem img = iapi->CreateFromTexture2D(ctx, CL_MEM_READ_WRITE, tex, sub, &err);

    if (img == NULL || err != CL_SUCCESS) {
        printf("   FAIL step=clCreateFromD3D11Texture2DKHR object=%s param=subresource=%u err=%d (%s) "
               "(expected an object: %s)\n",
               object, (unsigned)sub, (int)err, ClErrorName(err), why);
        if (img != NULL) {
            api->ReleaseMemObject(img);
        }
        return 0;
    }
    err = api->GetImageInfo(img, CL_IMAGE_WIDTH, sizeof w, &w, NULL);
    if (err == CL_SUCCESS) {
        err = api->GetImageInfo(img, CL_IMAGE_HEIGHT, sizeof h, &h, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep("clGetImageInfo", object, "CL_IMAGE_WIDTH|CL_IMAGE_HEIGHT", err);
        ok = 0;
    } else if (w != wantW || h != wantH) {
        printf("   FAIL step=clGetImageInfo object=%s param=subresource=%u size=%zux%zu (expected %zux%zu)\n", object,
               (unsigned)sub, w, h, wantW, wantH);
        ok = 0;
    } else {
        printf("   %s subresource=%u was created as a %zux%zu image (%s)\n", object, (unsigned)sub, w, h, why);
    }
    api->ReleaseMemObject(img);
    return ok;
}

/* d3d11subres：子资源号不是纹理的有效下标时，clCreateFromD3D11Texture2DKHR 回 CL_INVALID_VALUE。
 * 纹理 A：64x64、4 个 mip、4 层、不带共享标志（与 CTS 的 d3d11 misc 用例相同），共 16 个子资源。
 * 子资源 16 出界，期望 CL_INVALID_VALUE；子资源 15 是有效下标（mip 3、层 3），期望建成 8x8 的图像：规范要
 * 收任意有效子资源，图像大小取该子资源的大小 [参考: ext-src/opencl-docs/api/opencl_runtime_layer.asciidoc:5014-5016]。
 * 纹理 B：64x64、单 mip、单层、带共享标志，子资源 1 出界，期望 CL_INVALID_VALUE。两次出界都在驱动取共享
 * 句柄之前判完；要按 D3D11 设备建的上下文（CL 设备须报 LUID），只能在开发板上判。 */
static int
RunD3d11Subres(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *texA = NULL;
    ID3D11Texture2D *texB = NULL;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 4;
    td.ArraySize = 4;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = 0;
    if (!D3dCreateTexture2D(&td, "texture A (d3d11subres, 4 mips x 4 layers)", &texA)) {
        g_skipWhy = "the D3D11 side could not create a texture with 4 mips and 4 layers (see the lines above)";
        return TEST_SKIP;
    }
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture B (d3d11subres, shared)", &texB)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        texA->lpVtbl->Release(texA);
        return TEST_SKIP;
    }
    ok = ExpectCreateReject(api, &iapi, g_d3dctx, texA, 16, CL_INVALID_VALUE, "image2d (D3D11, 4 mips x 4 layers)",
                            "16 is past the last subresource 15");
    ok = ExpectCreateAccept(api, &iapi, g_d3dctx, texA, 15, IMG_W >> 3, IMG_H >> 3, "image2d (D3D11, 4 mips x 4 layers)",
                            "15 is mip 3 of layer 3") && ok;
    ok = ExpectCreateReject(api, &iapi, g_d3dctx, texB, 1, CL_INVALID_VALUE, "image2d (D3D11, shared, 1 mip x 1 layer)",
                            "the texture has only subresource 0") && ok;
    texB->lpVtbl->Release(texB);
    texA->lpVtbl->Release(texA);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11xdev：资源来自另一台 D3D11 设备。在同一个适配器上另建一台 D3D11 设备，用它建一张带共享
 * 标志的 64x64 纹理，交给按第一台设备建的上下文，期望 CL_INVALID_D3D11_RESOURCE_KHR：取得与
 * 释放的同步排在第一台设备的立即上下文上，对第二台设备上的命令不起作用。驱动在取共享句柄之前
 * 判；要按 D3D11 设备建的上下文，只能在开发板上判。 */
static int
RunD3d11Xdev(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Device *dev2 = NULL;
    ID3D11DeviceContext *ctx2 = NULL;
    ID3D11Texture2D *tex = NULL;
    HRESULT hr;
    int status;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    hr = D3D11CreateDevice((IDXGIAdapter *)g_adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                           &dev2, NULL, &ctx2);
    if (FAILED(hr) || dev2 == NULL) {
        printf("   WARN D3D11CreateDevice (second device on the same adapter) hr=0x%08lx\n", (unsigned long)hr);
        g_skipWhy = "a second D3D11 device could not be created on the adapter";
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2DOn(dev2, &td, "texture (d3d11xdev, second device)", &tex)) {
        g_skipWhy = "the second D3D11 device could not create a texture with a shared flag (see the lines above)";
        status = TEST_SKIP;
    } else {
        status = ExpectCreateReject(api, &iapi, g_d3dctx, tex, 0, CL_INVALID_D3D11_RESOURCE_KHR,
                                    "image2d (D3D11, shared, from a second D3D11 device)",
                                    "the context was created with another D3D11 device")
                     ? TEST_PASS
                     : TEST_FAIL;
        tex->lpVtbl->Release(tex);
    }
    if (ctx2 != NULL) {
        ctx2->lpVtbl->Release(ctx2);
    }
    dev2->lpVtbl->Release(dev2);
    return status;
}

/* d3d11misc：同一子资源在一个上下文里只建一份对象；外部内存的取得入口不收 D3D11 对象。
 *   1. 共享纹理（64x64、单 mip、单层）的子资源 0 建对象 A，必须成功。失败时（例如电脑上
 *      llvmpipe 导入不了 D3D 驱动建的分配）对同一子资源再建一次，必须回与第一次相同的码，
 *      不许回 CL_INVALID_D3D11_RESOURCE_KHR：失败的那次不能占着这个子资源。此后记 FAIL。
 *   2. 同一纹理、同一子资源再建一次，期望 CL_INVALID_D3D11_RESOURCE_KHR。
 *   3. clEnqueueAcquireExternalMemObjectsKHR 交 A，期望 CL_INVALID_MEM_OBJECT：A 不是应用按外部句柄导入
 *      的对象。入口取不到时跳过这一步并写明。
 *   4. clEnqueueAcquireD3D11ObjectsKHR 交 A 必须成功：第 3 步若把 A 记成已取得，这里会回
 *      CL_D3D11_RESOURCE_ALREADY_ACQUIRED_KHR。随后 release、clFinish。
 *   5. 放掉 A，对同一子资源再建一次，必须成功（对象销毁时登记随之去掉）。
 * 第 1 步要驱动真能导入共享纹理，只能在开发板上判。 */
static int
RunD3d11Misc(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *tex = NULL;
    clEnqueueAcquireExternalMemObjectsKHR_fn extAcquire;
    cl_mem img = NULL;
    cl_mem again = NULL;
    cl_int err = CL_SUCCESS;
    int ok = 0;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    memset(&td, 0, sizeof td);
    td.Width = IMG_W;
    td.Height = IMG_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (!D3dCreateTexture2D(&td, "texture (d3d11misc)", &tex)) {
        g_skipWhy = "the D3D11 side could not create a texture with a shared flag (see the lines above)";
        return TEST_SKIP;
    }
    img = iapi.CreateFromTexture2D(g_d3dctx, CL_MEM_READ_WRITE, tex, 0, &err);
    if (img == NULL || err != CL_SUCCESS) {
        cl_int firstErr = err;

        FailStep("clCreateFromD3D11Texture2DKHR", "image2d A (D3D11, shared)", "subresource=0 first create", err);
        /* 第一次建失败时，驱动对这个子资源的登记必须随之去掉：同一子资源再建一次要回与第一次
         * 相同的码。回 CL_INVALID_D3D11_RESOURCE_KHR 说明失败的那次仍占着这个子资源 */
        if (img != NULL) {
            api->ReleaseMemObject(img);
            img = NULL;
        }
        again = iapi.CreateFromTexture2D(g_d3dctx, CL_MEM_READ_WRITE, tex, 0, &err);
        if (again == NULL && err == firstErr) {
            printf("   the second create after the failed first one returned the same %d (%s): "
                   "the failed create left no registration of the subresource\n",
                   (int)err, ClErrorName(err));
        } else {
            printf("   FAIL step=clCreateFromD3D11Texture2DKHR object=image2d (D3D11, shared) "
                   "param=subresource=0 second create after the failed first one err=%d (%s) "
                   "(expected the first error %d (%s))\n",
                   (int)err, ClErrorName(err), (int)firstErr, ClErrorName(firstErr));
        }
        goto done;
    }
    if (!ExpectCreateReject(api, &iapi, g_d3dctx, tex, 0, CL_INVALID_D3D11_RESOURCE_KHR, "image2d (D3D11, shared)",
                            "an object was already created from this subresource in this context")) {
        goto done;
    }
    extAcquire = (clEnqueueAcquireExternalMemObjectsKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform,
                                                                             "clEnqueueAcquireExternalMemObjectsKHR");
    if (extAcquire == NULL) {
        printf("   clEnqueueAcquireExternalMemObjectsKHR is not resolvable; step 3 skipped\n");
    } else {
        err = extAcquire(g_d3dqueue, 1, &img, 0, NULL, NULL);
        if (!ExpectErr("clEnqueueAcquireExternalMemObjectsKHR", "image2d A (from D3D11)", "num_mem_objects=1", err,
                       CL_INVALID_MEM_OBJECT)) {
            goto done;
        }
    }
    err = iapi.Acquire(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueAcquireD3D11ObjectsKHR", "image2d A (from D3D11)", "num_objects=1 after the external acquire",
                 err);
        goto done;
    }
    err = iapi.Release(g_d3dqueue, 1, &img, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReleaseD3D11ObjectsKHR", "image2d A (from D3D11)", "num_objects=1", err);
        goto done;
    }
    err = api->Finish(g_d3dqueue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue (D3D11)", "after the release", err);
        goto done;
    }
    api->ReleaseMemObject(img);
    img = NULL;
    again = iapi.CreateFromTexture2D(g_d3dctx, CL_MEM_READ_WRITE, tex, 0, &err);
    if (again == NULL || err != CL_SUCCESS) {
        FailStep("clCreateFromD3D11Texture2DKHR", "image2d (D3D11, shared)",
                 "subresource=0 after the first object was released", err);
        goto done;
    }
    printf("   the subresource could be created again after the first object was released\n");
    ok = 1;

done:
    if (again != NULL) {
        api->ReleaseMemObject(again);
    }
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    tex->lpVtbl->Release(tex);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* 一次调用的回码要等于 want：不等时写一行 FAIL（实际与期望），相等时写一行说明。返回 1 表示相等。 */
int
ExpectErr(const char *step, const char *object, const char *param, cl_int got, cl_int want)
{
    if (got != want) {
        printf("   FAIL step=%s object=%s param=%s err=%d (%s) (expected %d (%s))\n", step, object, param, (int)got,
               ClErrorName(got), (int)want, ClErrorName(want));
        return 0;
    }
    printf("   %s object=%s param=%s returned %s\n", step, object, param, ClErrorName(want));
    return 1;
}

/* 0 个对象、对象表为 NULL 的取得或释放：回 CL_SUCCESS，给出的事件命令类型为 wantType，clFinish 之后
 * 状态为 CL_COMPLETE。返回 1 表示三项都对。 */
int
ExpectEmptyInterop(const API *api, cl_command_queue queue, PFN_InteropEnqueue fn, const char *step,
                   cl_command_type wantType)
{
    cl_event ev = NULL;
    cl_command_type type = 0;
    cl_int status = CL_QUEUED;
    cl_int err;
    int ok = 0;

    err = fn(queue, 0, NULL, 0, NULL, &ev);
    if (!ExpectErr(step, "queue", "num_objects=0 mem_objects=NULL", err, CL_SUCCESS)) {
        return 0;
    }
    if (ev == NULL) {
        printf("   FAIL step=%s object=event param=num_objects=0 err=0 (no event was returned)\n", step);
        return 0;
    }
    err = api->Finish(queue);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue", "after the empty interop command", err);
        goto done;
    }
    err = api->GetEventInfo(ev, CL_EVENT_COMMAND_TYPE, sizeof type, &type, NULL);
    if (err != CL_SUCCESS || type != wantType) {
        printf("   FAIL step=clGetEventInfo object=event of %s param=CL_EVENT_COMMAND_TYPE err=%d (%s) "
               "(type 0x%x, expected 0x%x)\n", step, (int)err, ClErrorName(err), (unsigned)type, (unsigned)wantType);
        goto done;
    }
    err = api->GetEventInfo(ev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof status, &status, NULL);
    if (err != CL_SUCCESS || status != CL_COMPLETE) {
        printf("   FAIL step=clGetEventInfo object=event of %s param=CL_EVENT_COMMAND_EXECUTION_STATUS err=%d (%s) "
               "(status %d, expected CL_COMPLETE after clFinish)\n", step, (int)err, ClErrorName(err), (int)status);
        goto done;
    }
    printf("   the event of the empty %s has type 0x%x and is CL_COMPLETE after clFinish\n", step, (unsigned)type);
    ok = 1;

done:
    api->ReleaseEvent(ev);
    return ok;
}

/* d3d11ctx：clCreateContext 的 CL_CONTEXT_D3D11_DEVICE_KHR 按规范判，只用属性值 NULL、WARP 设备与 CL 设备
 * 适配器上的 D3D11 设备，不用共享资源，电脑上也能判。设备报 cl_khr_d3d11_sharing 时：
 *   1. 属性值为 NULL（属性的缺省值，等于没指定 D3D11 设备）：期望 CL_SUCCESS，CL_CONTEXT_PROPERTIES 原样回
 *      这一对。
 *   2. 属性值是 WARP 设备：WARP 是另一个适配器，不能与 CL 设备互操作，期望 CL_INVALID_D3D11_DEVICE_KHR。
 *   3. WARP 设备再加 CL_GL_CONTEXT_KHR（同时指定 D3D11 与 OpenGL 的互操作）：期望 CL_INVALID_OPERATION。
 *   4. D3dCreate 选的 D3D11 设备：CL 设备报 LUID 时它在同一个适配器上，期望 CL_SUCCESS；CL 设备不报 LUID 时
 *      （电脑上的 llvmpipe）期望 CL_INVALID_D3D11_DEVICE_KHR。
 * 设备不报这个扩展时属性名不被接受：第 2 步期望 CL_INVALID_PROPERTY，其余不做。 */
static int
RunD3d11Ctx(const API *api)
{
    const int reported = HasExtension(g_devExt, "cl_khr_d3d11_sharing");
    ID3D11Device *warp = NULL;
    cl_context_properties props[5];
    cl_context c = NULL;
    cl_int err = CL_SUCCESS;
    HRESULT hr;
    int ok = 1;

    printf("   the device %s cl_khr_d3d11_sharing with the switch on\n", reported ? "reports" : "does not report");
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &warp, NULL, NULL);
    if (FAILED(hr) || warp == NULL) {
        printf("   WARN D3D11CreateDevice (WARP) hr=0x%08lx\n", (unsigned long)hr);
        g_skipWhy = "a WARP D3D11 device could not be created";
        return TEST_SKIP;
    }

    props[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
    props[1] = (cl_context_properties)warp;
    props[2] = 0;
    if (!reported) {
        c = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
        ok = ExpectErr("clCreateContext", "context", "CL_CONTEXT_D3D11_DEVICE_KHR=WARP without the extension", err,
                       CL_INVALID_PROPERTY);
        goto done;
    }

    /* 1. NULL 值 */
    {
        cl_context_properties nullProps[3];
        cl_context_properties got[8];
        size_t gotSize = 0;

        nullProps[0] = (cl_context_properties)CL_CONTEXT_D3D11_DEVICE_KHR;
        nullProps[1] = 0;
        nullProps[2] = 0;
        c = api->CreateContext(nullProps, 1, &g_device, NULL, NULL, &err);
        if (!ExpectErr("clCreateContext", "context", "CL_CONTEXT_D3D11_DEVICE_KHR=NULL", err, CL_SUCCESS) || c == NULL) {
            ok = 0;
        } else {
            memset(got, 0xff, sizeof got);
            err = api->GetContextInfo(c, CL_CONTEXT_PROPERTIES, sizeof got, got, &gotSize);
            if (err != CL_SUCCESS || gotSize != sizeof nullProps || memcmp(got, nullProps, sizeof nullProps) != 0) {
                printf("   FAIL step=clGetContextInfo object=context (D3D11 device NULL) param=CL_CONTEXT_PROPERTIES "
                       "err=%d (%s) (size %zu, expected the 3 entries given to clCreateContext)\n",
                       (int)err, ClErrorName(err), gotSize);
                ok = 0;
            } else {
                printf("   CL_CONTEXT_PROPERTIES returned the 3 entries given to clCreateContext\n");
            }
        }
        if (c != NULL) {
            api->ReleaseContext(c);
            c = NULL;
        }
    }

    /* 2. WARP 设备 */
    c = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    ok = ExpectErr("clCreateContext", "context", "CL_CONTEXT_D3D11_DEVICE_KHR=WARP device", err,
                   CL_INVALID_D3D11_DEVICE_KHR) && ok;
    if (c != NULL) {
        api->ReleaseContext(c);
        c = NULL;
    }

    /* 3. D3D11 与 OpenGL 同时指定。GL 上下文的值不会被用到：驱动在看它之前就拒绝 */
    props[2] = (cl_context_properties)CL_GL_CONTEXT_KHR;
    props[3] = (cl_context_properties)1;
    props[4] = 0;
    c = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
    ok = ExpectErr("clCreateContext", "context", "CL_CONTEXT_D3D11_DEVICE_KHR=WARP device + CL_GL_CONTEXT_KHR", err,
                   CL_INVALID_OPERATION) && ok;
    if (c != NULL) {
        api->ReleaseContext(c);
        c = NULL;
    }

    /* 4. CL 设备适配器上的 D3D11 设备 */
    if (g_d3d == NULL && !D3dCreate()) {
        printf("   no D3D11 device for step 4 (see the lines above); step 4 skipped\n");
    } else {
        props[1] = (cl_context_properties)g_d3d;
        props[2] = 0;
        c = api->CreateContext(props, 1, &g_device, NULL, NULL, &err);
        ok = ExpectErr("clCreateContext", "context",
                       g_clLuidOk ? "CL_CONTEXT_D3D11_DEVICE_KHR=device on the CL device adapter"
                                  : "CL_CONTEXT_D3D11_DEVICE_KHR=hardware device, the CL device reports no LUID",
                       err, g_clLuidOk ? CL_SUCCESS : CL_INVALID_D3D11_DEVICE_KHR) && ok;
    }

done:
    if (c != NULL) {
        api->ReleaseContext(c);
    }
    warp->lpVtbl->Release(warp);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11args：不带 D3D11 设备的普通上下文（ctx、queue）上的参数检查，电脑上也能判。设备报
 * cl_khr_d3d11_sharing 时：
 *   1. clGetMemObjectInfo(普通缓冲, CL_MEM_D3D11_RESOURCE_KHR) 与 clGetImageInfo(普通图像,
 *      CL_IMAGE_D3D11_SUBRESOURCE_KHR)：对象不是由 clCreateFromD3D11* 建的，期望 CL_INVALID_D3D11_RESOURCE_KHR。
 *   2. acquire 与 release 各交 0 个对象、对象表为 NULL：期望 CL_SUCCESS，事件类型对，clFinish 后为 CL_COMPLETE。
 *   3. 0 个对象而表不为 NULL、1 个对象而表为 NULL：期望 CL_INVALID_VALUE。
 *   4. acquire 与 release 交普通缓冲：队列的上下文不是按 D3D11 设备建的，期望 CL_INVALID_CONTEXT。
 * 设备不报时：第 1 步两项不是支持的查询项，期望 CL_INVALID_VALUE；其余不做。 */
static int
RunD3d11Args(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
             PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    const int reported = HasExtension(g_devExt, "cl_khr_d3d11_sharing");
    const cl_int wantInfo = reported ? CL_INVALID_D3D11_RESOURCE_KHR : CL_INVALID_VALUE;
    D3D11_API iapi;
    cl_mem buf = NULL;
    cl_mem img = NULL;
    void *res = NULL;
    cl_uint sub = 0;
    cl_int err = CL_SUCCESS;
    int ok = 1;

    printf("   the device %s cl_khr_d3d11_sharing with the switch on\n", reported ? "reports" : "does not report");
    buf = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, 256, NULL, &err);
    if (buf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer", "256 bytes", err);
        return TEST_FAIL;
    }

    /* 1. 两项查询 */
    err = api->GetMemObjectInfo(buf, CL_MEM_D3D11_RESOURCE_KHR, sizeof res, &res, NULL);
    ok = ExpectErr("clGetMemObjectInfo", "plain buffer", "CL_MEM_D3D11_RESOURCE_KHR", err, wantInfo) && ok;
    if (api->CreateImageWithProperties == NULL) {
        printf("   clCreateImageWithProperties is not resolvable; the CL_IMAGE_D3D11_SUBRESOURCE_KHR query skipped\n");
    } else {
        cl_image_format fmt;
        cl_image_desc desc;

        fmt.image_channel_order = CL_RGBA;
        fmt.image_channel_data_type = CL_UNORM_INT8;
        memset(&desc, 0, sizeof desc);
        desc.image_type = CL_MEM_OBJECT_IMAGE2D;
        desc.image_width = 4;
        desc.image_height = 4;
        img = api->CreateImageWithProperties(ctx, NULL, CL_MEM_READ_WRITE, &fmt, &desc, NULL, &err);
        if (img == NULL || err != CL_SUCCESS) {
            printf("   clCreateImageWithProperties (4x4 RGBA UNORM_INT8) returned %d (%s); "
                   "the CL_IMAGE_D3D11_SUBRESOURCE_KHR query skipped\n", (int)err, ClErrorName(err));
        } else {
            err = api->GetImageInfo(img, CL_IMAGE_D3D11_SUBRESOURCE_KHR, sizeof sub, &sub, NULL);
            ok = ExpectErr("clGetImageInfo", "plain image", "CL_IMAGE_D3D11_SUBRESOURCE_KHR", err, wantInfo) && ok;
        }
    }
    if (!reported) {
        goto done;
    }

    D3d11InteropResolve(mod, extPlatform, &iapi);
    if (iapi.Acquire == NULL || iapi.Release == NULL) {
        printf("   FAIL step=resolve object=clEnqueueAcquire/ReleaseD3D11ObjectsKHR err=0 "
               "(the extension is reported but the entry points are not resolvable)\n");
        ok = 0;
        goto done;
    }

    /* 2. 0 个对象、表为 NULL */
    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)iapi.Acquire, "clEnqueueAcquireD3D11ObjectsKHR",
                            CL_COMMAND_ACQUIRE_D3D11_OBJECTS_KHR) && ok;
    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)iapi.Release, "clEnqueueReleaseD3D11ObjectsKHR",
                            CL_COMMAND_RELEASE_D3D11_OBJECTS_KHR) && ok;

    /* 3. 个数与表不一致 */
    err = iapi.Acquire(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D11ObjectsKHR", "queue", "num_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = iapi.Acquire(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D11ObjectsKHR", "queue", "num_objects=1 mem_objects=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = iapi.Release(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D11ObjectsKHR", "queue", "num_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = iapi.Release(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D11ObjectsKHR", "queue", "num_objects=1 mem_objects=NULL", err,
                   CL_INVALID_VALUE) && ok;

    /* 4. 普通上下文 */
    err = iapi.Acquire(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireD3D11ObjectsKHR", "plain buffer", "context without a D3D11 device", err,
                   CL_INVALID_CONTEXT) && ok;
    err = iapi.Release(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseD3D11ObjectsKHR", "plain buffer", "context without a D3D11 device", err,
                   CL_INVALID_CONTEXT) && ok;

done:
    if (img != NULL) {
        api->ReleaseMemObject(img);
    }
    api->ReleaseMemObject(buf);
    return ok ? TEST_PASS : TEST_FAIL;
}

/* d3d11fmt：DXGI 格式不在对照表里、或对照出的 OpenCL 格式设备不支持时，clCreateFromD3D11Texture2DKHR 回
 * CL_INVALID_IMAGE_FORMAT_DESCRIPTOR。两张 64x64、单 mip、单层、带共享标志的纹理：
 *   A：B8G8R8X8_UNORM（DXGI 88），不在对照表里（规范的表没有它，OpenCL 也没有对应的格式），又在 D3D11.1 保证可
 *      共享的格式里。R32_FLOAT（DXGI 41）在表里，不选它。
 *   B：B5G6R5_UNORM（DXGI 85），在对照表里，对照出 CL_RGB + CL_UNORM_SHORT_565，rusticl 不报这个格式。
 * D3D11 一侧建不出的那张写一行 NOTE、不判（那是 D3D11 一侧的限制，CL 一侧还没被问到）；两张都建不出时
 * 记 SKIP。要按 D3D11 设备建的上下文，只能在开发板上判。 */
static int
RunD3d11Fmt(const API *api, HMODULE mod, PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    static const struct {
        DXGI_FORMAT Format;
        const char *Object;
        const char *Why;
    } cases[2] = {
        {DXGI_FORMAT_B8G8R8X8_UNORM, "image2d (D3D11, shared, B8G8R8X8_UNORM)",
         "DXGI format 88 is not in the format table"},
        {DXGI_FORMAT_B5G6R5_UNORM, "image2d (D3D11, shared, B5G6R5_UNORM)",
         "CL_RGB + CL_UNORM_SHORT_565 is not a format the device supports"},
    };
    D3D11_API iapi;
    D3D11_TEXTURE2D_DESC td;
    unsigned i;
    int judged = 0;
    int ok = 1;

    if (!D3d11InteropReady(api, mod, extPlatform, &iapi)) {
        return TEST_SKIP;
    }
    for (i = 0; i < 2; i++) {
        ID3D11Texture2D *tex = NULL;

        memset(&td, 0, sizeof td);
        td.Width = IMG_W;
        td.Height = IMG_H;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = cases[i].Format;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
        if (!D3dCreateTexture2DNote(&td, cases[i].Object, &tex)) {
            /* D3D11 一侧建不出这张纹理：写 NOTE、不判，这一项只看另一张 */
            continue;
        }
        judged++;
        ok = ExpectCreateReject(api, &iapi, g_d3dctx, tex, 0, CL_INVALID_IMAGE_FORMAT_DESCRIPTOR, cases[i].Object,
                                cases[i].Why) && ok;
        tex->lpVtbl->Release(tex);
    }
    if (judged == 0) {
        g_skipWhy = "the D3D11 side could create neither shared texture (see the lines above)";
        return TEST_SKIP;
    }
    return ok ? TEST_PASS : TEST_FAIL;
}

/* extmemargs：外部内存 acquire 与 release 的参数检查，用普通上下文（ctx、queue）与普通缓冲，不用共享资源。
 *   1. 0 个对象、对象表为 NULL：期望 CL_SUCCESS，事件类型对，clFinish 后为 CL_COMPLETE。
 *   2. 0 个对象而表不为 NULL、1 个对象而表为 NULL：期望 CL_INVALID_VALUE。
 *   3. 交普通缓冲（不是按外部句柄导入的）：期望 CL_INVALID_MEM_OBJECT。
 * 设备不报 cl_khr_external_memory 时记 SKIP（电脑上的 x64 档不报）。 */
static int
RunExtmemArgs(const API *api, cl_context ctx, cl_command_queue queue, HMODULE mod,
              PFN_GetExtensionFunctionAddressForPlatform extPlatform)
{
    clEnqueueAcquireExternalMemObjectsKHR_fn acquire;
    clEnqueueReleaseExternalMemObjectsKHR_fn release;
    cl_mem buf = NULL;
    cl_int err = CL_SUCCESS;
    int ok = 1;

    if (!HasExtension(g_devExt, "cl_khr_external_memory")) {
        g_skipWhy = "the device does not report cl_khr_external_memory";
        return TEST_SKIP;
    }
    acquire = (clEnqueueAcquireExternalMemObjectsKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform,
                                                                          "clEnqueueAcquireExternalMemObjectsKHR");
    release = (clEnqueueReleaseExternalMemObjectsKHR_fn)ResolveExtFunction(mod, g_platform, extPlatform,
                                                                          "clEnqueueReleaseExternalMemObjectsKHR");
    if (acquire == NULL || release == NULL) {
        printf("   FAIL step=resolve object=clEnqueueAcquire/ReleaseExternalMemObjectsKHR err=0 "
               "(the extension is reported but the entry points are not resolvable)\n");
        return TEST_FAIL;
    }
    buf = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, 256, NULL, &err);
    if (buf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer", "256 bytes", err);
        return TEST_FAIL;
    }

    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)acquire, "clEnqueueAcquireExternalMemObjectsKHR",
                            CL_COMMAND_ACQUIRE_EXTERNAL_MEM_OBJECTS_KHR) && ok;
    ok = ExpectEmptyInterop(api, queue, (PFN_InteropEnqueue)release, "clEnqueueReleaseExternalMemObjectsKHR",
                            CL_COMMAND_RELEASE_EXTERNAL_MEM_OBJECTS_KHR) && ok;

    err = acquire(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireExternalMemObjectsKHR", "queue", "num_mem_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = acquire(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireExternalMemObjectsKHR", "queue", "num_mem_objects=1 mem_objects=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = release(queue, 0, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseExternalMemObjectsKHR", "queue", "num_mem_objects=0 mem_objects!=NULL", err,
                   CL_INVALID_VALUE) && ok;
    err = release(queue, 1, NULL, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseExternalMemObjectsKHR", "queue", "num_mem_objects=1 mem_objects=NULL", err,
                   CL_INVALID_VALUE) && ok;

    err = acquire(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueAcquireExternalMemObjectsKHR", "plain buffer", "not imported from an external handle",
                   err, CL_INVALID_MEM_OBJECT) && ok;
    err = release(queue, 1, &buf, 0, NULL, NULL);
    ok = ExpectErr("clEnqueueReleaseExternalMemObjectsKHR", "plain buffer", "not imported from an external handle",
                   err, CL_INVALID_MEM_OBJECT) && ok;

    api->ReleaseMemObject(buf);
    return ok ? TEST_PASS : TEST_FAIL;
}

int
main(int argc, char **argv)
{
    const char *icdPath = NULL;
    int useLoader = 0;
    int i;
    HMODULE mod = NULL;
    clIcdGetPlatformIDsKHR_fn icdGetPlatforms = NULL;
    clGetPlatformIDs_fn getPlatforms = NULL;
    PFN_GetExtensionFunctionAddressForPlatform extPlatform = NULL;
    API api;
    cl_platform_id *platforms = NULL;
    cl_uint platformCount = 0;
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_int err = CL_SUCCESS;
    int loadOk;
    int setupOk;
    int exitCode;

    /* stdout 不带缓冲：每次 printf 当场写出一整次。带缓冲时（重定向到管道或文件，CRT 缺省
     * 按 4096 字节整块写）RESULT 行可能跨在块边界上：前半随缓冲写满写出，后半留在缓冲里等
     * 进程退出时写，采集的输出里读不到整行。不带缓冲时 RESULT 行在 main 返回之前一次写完，
     * 不靠退出时的收尾；stderr 上 mesa 的日志行也按先后穿插，不会整块错位。 */
    setvbuf(stdout, NULL, _IONBF, 0);

    memset(&api, 0, sizeof api);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-icd") == 0) {
            if (i + 1 >= argc) {
                printf("clinterop: -icd needs a DLL path\n");
                return 64;
            }
            icdPath = argv[++i];
        } else if (strcmp(argv[i], "-loader") == 0) {
            useLoader = 1;
        } else if (strcmp(argv[i], "-help") == 0 || strcmp(argv[i], "--help") == 0) {
            Usage();
            return 0;
        } else {
            printf("clinterop: unknown argument '%s'\n", argv[i]);
            Usage();
            return 64;
        }
    }
    if (icdPath != NULL && useLoader) {
        printf("clinterop: -icd and -loader are exclusive\n");
        return 64;
    }
    if (icdPath == NULL && !useLoader) {
        Usage();
        return 64;
    }

    printf("clinterop %s\n", CLINTEROP_VERSION);
    if (useLoader) {
        printf("mode=loader dll=OpenCL.dll\n");
    } else {
        printf("mode=icd dll=%s\n", icdPath);
    }

    /* ---- load：载入模块、解析入口 ---- */
    printf("== load\n");
    if (useLoader) {
        mod = LoadLibraryW(L"OpenCL.dll");
        if (mod == NULL) {
            printf("   FAIL step=LoadLibraryW object=OpenCL.dll param=-loader werr=%lu (Win32 error)\n",
                   (unsigned long)GetLastError());
        }
    } else {
        WCHAR wide[MAX_PATH * 2];
        int wideLen = MultiByteToWideChar(CP_UTF8, 0, icdPath, -1, wide, (int)(sizeof wide / sizeof wide[0]));

        if (wideLen <= 0) {
            printf("   FAIL step=MultiByteToWideChar object=%s param=-icd werr=%lu (Win32 error)\n", icdPath,
                   (unsigned long)GetLastError());
        } else {
            mod = LoadLibraryW(wide);
            if (mod == NULL) {
                printf("   FAIL step=LoadLibraryW object=%s param=-icd werr=%lu (Win32 error)\n", icdPath,
                       (unsigned long)GetLastError());
            }
        }
    }
    loadOk = (mod != NULL);
    if (loadOk && useLoader) {
        ResolveFromModule(mod, &api);
        loadOk = CheckApi(&api, "ResolveFromModule");
        getPlatforms = (clGetPlatformIDs_fn)(void *)GetProcAddress(mod, "clGetPlatformIDs");
        extPlatform = (PFN_GetExtensionFunctionAddressForPlatform)(void *)GetProcAddress(mod,
                                                                                       "clGetExtensionFunctionAddressForPlatform");
        if (getPlatforms == NULL) {
            printf("   FAIL step=GetProcAddress object=OpenCL.dll param=clGetPlatformIDs err=0 (export missing)\n");
            loadOk = 0;
        }
        if (extPlatform == NULL) {
            printf("   WARN GetProcAddress object=OpenCL.dll param=clGetExtensionFunctionAddressForPlatform err=0 (export missing)\n");
        }
    } else if (loadOk) {
        icdGetPlatforms = (clIcdGetPlatformIDsKHR_fn)(void *)GetProcAddress(mod, "clIcdGetPlatformIDsKHR");
        if (icdGetPlatforms == NULL) {
            printf("   FAIL step=GetProcAddress object=ICD param=clIcdGetPlatformIDsKHR err=0 (export missing)\n");
            loadOk = 0;
        }
    }
    TestResult("load", loadOk);
    if (!loadOk) {
        printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
        return 1;
    }

    /* ---- platform 与 device：取第一个平台的第一个设备 ---- */
    printf("== device\n");
    if (useLoader) {
        err = getPlatforms(0, NULL, &platformCount);
    } else {
        err = icdGetPlatforms(0, NULL, &platformCount);
    }
    if (err != CL_SUCCESS || platformCount == 0) {
        FailStep(useLoader ? "clGetPlatformIDs" : "clIcdGetPlatformIDsKHR", "platform list", "num_entries=0", err);
        TestResult("platforms", 0);
        printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
        return 1;
    }
    platforms = (cl_platform_id *)calloc(platformCount, sizeof *platforms);
    if (platforms == NULL) {
        printf("   FAIL step=calloc object=platform list param=%u entries err=0 (out of host memory)\n",
               (unsigned)platformCount);
        TestResult("platforms", 0);
        printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
        return 1;
    }
    if (useLoader) {
        err = getPlatforms(platformCount, platforms, NULL);
    } else {
        err = icdGetPlatforms(platformCount, platforms, NULL);
    }
    if (err != CL_SUCCESS) {
        FailStep(useLoader ? "clGetPlatformIDs" : "clIcdGetPlatformIDsKHR", "platform list", "num_entries=platformCount",
                 err);
        TestResult("platforms", 0);
        free(platforms);
        printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
        return 1;
    }
    printf("   %u platform(s)\n", (unsigned)platformCount);
    g_platform = platforms[0];
    if (!useLoader) {
        if (!ResolveFromDispatch(&api, g_platform)) {
            TestResult("platforms", 0);
            free(platforms);
            printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
            return 1;
        }
        extPlatform = IcdExtensionLookup(g_platform);
        if (extPlatform == NULL) {
            printf("   WARN the dispatch table has no clGetExtensionFunctionAddressForPlatform; falling back to module exports\n");
        }
    }
    if (!CheckApi(&api, "ResolveFromDispatch")) {
        TestResult("platforms", 0);
        free(platforms);
        printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
        return 1;
    }
    PrintPlatform(&api, g_platform, 0);

    {
        cl_uint devCount = 0;

        err = api.GetDeviceIDs(g_platform, CL_DEVICE_TYPE_ALL, 0, NULL, &devCount);
        if (err != CL_SUCCESS || devCount == 0) {
            FailStep("clGetDeviceIDs", "platform[0]", "CL_DEVICE_TYPE_ALL", err);
            TestResult("devices", 0);
            free(platforms);
            printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
            return 1;
        }
        {
            cl_device_id *devs = (cl_device_id *)calloc(devCount, sizeof *devs);
            char name[INFO_BUF];

            if (devs == NULL) {
                printf("   FAIL step=calloc object=device list param=%u entries err=0 (out of host memory)\n",
                       (unsigned)devCount);
                TestResult("devices", 0);
                free(platforms);
                printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
                return 1;
            }
            err = api.GetDeviceIDs(g_platform, CL_DEVICE_TYPE_ALL, devCount, devs, NULL);
            if (err != CL_SUCCESS) {
                FailStep("clGetDeviceIDs", "platform[0]", "CL_DEVICE_TYPE_ALL num_entries=deviceCount", err);
                free(devs);
                TestResult("devices", 0);
                free(platforms);
                printf("RESULT pass=%d fail=%d skip=%d exit=1\n", g_pass, g_fail, g_skip);
                return 1;
            }
            g_device = devs[0];
            free(devs);
            name[0] = '\0';
            if (api.GetDeviceInfo(g_device, CL_DEVICE_NAME, sizeof name, name, NULL) == CL_SUCCESS) {
                name[sizeof name - 1] = '\0';
                printf("   device[0] name=%s\n", name);
            }
            g_devExt[0] = '\0';
            err = api.GetDeviceInfo(g_device, CL_DEVICE_EXTENSIONS, sizeof g_devExt, g_devExt, NULL);
            if (err != CL_SUCCESS) {
                FailStep("clGetDeviceInfo", "device[0]", "CL_DEVICE_EXTENSIONS", err);
                g_devExt[0] = '\0';
            } else {
                g_devExt[sizeof g_devExt - 1] = '\0';
                printf("   extensions %s\n", g_devExt);
            }
        }
    }
    TestResult("devices", 1);

    /* ---- 上下文与队列：普通上下文给 extmem、extsema 用，d3d11tex 的反向检查也用它；
     * 第二部分四项用 D3d11InteropReady 里带 CL_CONTEXT_D3D11_DEVICE_KHR 建的上下文 ---- */
    setupOk = 0;
    ctx = api.CreateContext(NULL, 1, &g_device, NULL, NULL, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context", "num_devices=1 pfn_notify=NULL", err);
    } else if (api.CreateCommandQueueWithProperties != NULL) {
        cl_queue_properties qprops = 0;

        queue = api.CreateCommandQueueWithProperties(ctx, g_device, &qprops, &err);
        if (queue == NULL || err != CL_SUCCESS) {
            FailStep("clCreateCommandQueueWithProperties", "command queue", "CL_QUEUE_PROPERTIES=0", err);
        } else {
            setupOk = 1;
        }
    } else {
        queue = api.CreateCommandQueue(ctx, g_device, 0, &err);
        if (queue == NULL || err != CL_SUCCESS) {
            FailStep("clCreateCommandQueue", "command queue", "properties=0", err);
        } else {
            setupOk = 1;
        }
    }

    /* ---- 第一部分：设备、外部内存与同步、普通图像的映射 ---- */
    printf("== luid\n");
    ReportTest("luid", RunLuid(&api));

    printf("== extmem\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("extmem", TEST_SKIP);
    } else {
        ReportTest("extmem", RunExtmem(&api, ctx, queue));
    }

    printf("== vkexport\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("vkexport", TEST_SKIP);
    } else {
        ReportTest("vkexport", RunVkExport(&api, ctx, queue));
    }

    printf("== vkuuid\n");
    ReportTest("vkuuid", RunVkUuid(&api));

    printf("== extsema\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("extsema", TEST_SKIP);
    } else {
        ReportTest("extsema", RunExtsema(&api, ctx, queue, mod, extPlatform));
    }

    printf("== extsema12\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("extsema12", TEST_SKIP);
    } else {
        ReportTest("extsema12", RunExtsema12(&api, ctx, queue, mod, extPlatform));
    }

    printf("== extsemaexp\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("extsemaexp", TEST_SKIP);
    } else {
        ReportTest("extsemaexp", RunExtsemaexp(&api, ctx, queue, mod, extPlatform));
    }

    printf("== imgmap\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("imgmap", TEST_SKIP);
    } else {
        ReportTest("imgmap", RunImgMap(&api, ctx, queue));
    }

    printf("== extmemargs\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("extmemargs", TEST_SKIP);
    } else {
        ReportTest("extmemargs", RunExtmemArgs(&api, ctx, queue, mod, extPlatform));
    }

    /* ---- 第二部分：四项 D3D11 共享资源，用带 CL_CONTEXT_D3D11_DEVICE_KHR 的上下文 ---- */
    printf("== d3d11buf\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11buf", TEST_SKIP);
    } else {
        ReportTest("d3d11buf", RunD3d11Buf(&api, mod, extPlatform));
    }

    printf("== d3d11ctxinfo\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11ctxinfo", TEST_SKIP);
    } else {
        ReportTest("d3d11ctxinfo", RunD3d11CtxInfo(&api, ctx));
    }

    printf("== d3d11ctx\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11ctx", TEST_SKIP);
    } else {
        ReportTest("d3d11ctx", RunD3d11Ctx(&api));
    }

    printf("== d3d11args\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11args", TEST_SKIP);
    } else {
        ReportTest("d3d11args", RunD3d11Args(&api, ctx, queue, mod, extPlatform));
    }

    printf("== d3d11tex\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11tex", TEST_SKIP);
    } else {
        ReportTest("d3d11tex", RunD3d11Tex(&api, ctx, mod, extPlatform));
    }

    printf("== d3d11map\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11map", TEST_SKIP);
    } else {
        ReportTest("d3d11map", RunD3d11Map(&api, mod, extPlatform));
    }

    printf("== d3d11noshare\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11noshare", TEST_SKIP);
    } else {
        ReportTest("d3d11noshare", RunD3d11Noshare(&api, mod, extPlatform));
    }

    printf("== d3d11subres\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11subres", TEST_SKIP);
    } else {
        ReportTest("d3d11subres", RunD3d11Subres(&api, mod, extPlatform));
    }

    printf("== d3d11xdev\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11xdev", TEST_SKIP);
    } else {
        ReportTest("d3d11xdev", RunD3d11Xdev(&api, mod, extPlatform));
    }

    printf("== d3d11misc\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11misc", TEST_SKIP);
    } else {
        ReportTest("d3d11misc", RunD3d11Misc(&api, mod, extPlatform));
    }

    printf("== d3d11fmt\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11fmt", TEST_SKIP);
    } else {
        ReportTest("d3d11fmt", RunD3d11Fmt(&api, mod, extPlatform));
    }

    printf("== d3d11sync\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11sync", TEST_SKIP);
    } else {
        ReportTest("d3d11sync", RunD3d11Sync(&api, mod, extPlatform));
    }

    printf("== d3d11sync2q\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11sync2q", TEST_SKIP);
    } else {
        ReportTest("d3d11sync2q", RunD3d11Sync2q(&api, mod, extPlatform));
    }

    printf("== d3d11waitlist\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11waitlist", TEST_SKIP);
    } else {
        ReportTest("d3d11waitlist", RunD3d11WaitList(&api, mod, extPlatform));
    }

    /* 排在 d3d11sync 与 d3d11sync2q 之后：GPU 影子的导入与释放不落在那两项之前 */
    printf("== d3d11shadow\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11shadow", TEST_SKIP);
    } else {
        ReportTest("d3d11shadow", RunD3d11Shadow(&api, mod, extPlatform));
    }

    /* 取证项排在 D3D11 一组的最后：不改 d3d11sync 之前的历史；CL 信号失败时 D3D11 一侧停在它的
     * Wait 上，也只影响它之后的项 */
    printf("== d3d11waithold\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d11waithold", TEST_SKIP);
    } else {
        ReportTest("d3d11waithold", RunD3d11WaitHold(&api, ctx, queue, mod, extPlatform));
    }

    /* ---- 第三部分：D3D10 的共享资源，设备与上下文按 CL_DEVICE_LUID_KHR 对上 ---- */
    printf("== d3d10dev\n");
    ReportTest("d3d10dev", RunD3d10Dev(&api, mod, extPlatform));

    printf("== d3d10ctx\n");
    ReportTest("d3d10ctx", RunD3d10Ctx(&api, mod, extPlatform));

    printf("== d3d10tex\n");
    ReportTest("d3d10tex", RunD3d10Tex(&api, mod, extPlatform));

    printf("== d3d10noshare\n");
    ReportTest("d3d10noshare", RunD3d10Noshare(&api, mod, extPlatform));

    printf("== d3d10args\n");
    if (!setupOk) {
        g_skipWhy = "the context or the command queue could not be created";
        ReportTest("d3d10args", TEST_SKIP);
    } else {
        ReportTest("d3d10args", RunD3d10Args(&api, ctx, queue, mod, extPlatform));
    }

    /* ---- 第四部分：D3D9Ex 的媒体表面，隐藏窗口从不显示、不 Present ---- */
    printf("== dx9dev\n");
    ReportTest("dx9dev", RunDx9Dev(&api, mod, extPlatform));

    printf("== dx9rgb\n");
    ReportTest("dx9rgb", RunDx9Rgb(&api, mod, extPlatform));

    printf("== dx9nv12\n");
    ReportTest("dx9nv12", RunDx9Nv12(&api, mod, extPlatform));

    printf("== dx9noshare\n");
    ReportTest("dx9noshare", RunDx9Noshare(&api, mod, extPlatform));

    /* ---- 第五部分：OpenGL 的缓冲、纹理、取得时的同步与两种拒绝，WGL 窗口从不显示 ---- */
    printf("== glctx\n");
    ReportTest("glctx", RunGlCtx(&api, mod, extPlatform));

    printf("== glbuf\n");
    ReportTest("glbuf", RunGlBuf(&api, mod, extPlatform));

    printf("== gltex\n");
    ReportTest("gltex", RunGlTex(&api, mod, extPlatform));

    printf("== glsync\n");
    ReportTest("glsync", RunGlSync(&api, mod, extPlatform));

    printf("== glreject\n");
    ReportTest("glreject", RunGlReject(&api, mod, extPlatform));

    /* ---- 收尾：先关自己打开的句柄，再放 D3D11 与 CL 对象 ---- */
    if (g_texNt != NULL) {
        CloseHandle(g_texNt);
        g_texNt = NULL;
    }
    if (g_tex != NULL) {
        g_tex->lpVtbl->Release(g_tex);
        g_tex = NULL;
    }
    if (g_ctx4 != NULL) {
        g_ctx4->lpVtbl->Release(g_ctx4);
        g_ctx4 = NULL;
    }
    if (g_dev5 != NULL) {
        g_dev5->lpVtbl->Release(g_dev5);
        g_dev5 = NULL;
    }
    if (g_ctx != NULL) {
        g_ctx->lpVtbl->Release(g_ctx);
        g_ctx = NULL;
    }
    if (g_d3d != NULL) {
        g_d3d->lpVtbl->Release(g_d3d);
        g_d3d = NULL;
    }
    if (g_adapter != NULL) {
        g_adapter->lpVtbl->Release(g_adapter);
        g_adapter = NULL;
    }
    if (g_factory != NULL) {
        g_factory->lpVtbl->Release(g_factory);
        g_factory = NULL;
    }
    if (queue != NULL) {
        api.ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api.ReleaseContext(ctx);
    }
    if (g_d3dqueue != NULL) {
        api.ReleaseCommandQueue(g_d3dqueue);
        g_d3dqueue = NULL;
    }
    if (g_d3dctx != NULL) {
        api.ReleaseContext(g_d3dctx);
        g_d3dctx = NULL;
    }
    ClinteropD3d10Release();
    ClinteropDx9Release();
    ClinteropGlRelease(&api);
    free(platforms);

    exitCode = (g_fail == 0) ? 0 : 1;
    printf("RESULT pass=%d fail=%d skip=%d exit=%d\n", g_pass, g_fail, g_skip, exitCode);
    fflush(stdout);
    return exitCode;
}
